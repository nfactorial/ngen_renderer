// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

#include "frame_steps.h"

#include <algorithm>
#include <array>
#include <numeric>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // The steps run with no frame begun, so the device must see nothing of them.
    struct DeviceCounts
    {
        size_t buffers = 0;
        size_t groups = 0;
    };

    // Takes the device's counts after the test has made what it needs, before the step runs.
    DeviceCounts snapshot(const FakeDevice &device)
    {
        return {device.liveBuffers(), device.liveBindGroups()};
    }

    void expectDeviceUntouched(const FakeDevice &device, const DeviceCounts &before)
    {
        EXPECT_TRUE(device.frames().empty());
        EXPECT_EQ(device.liveBuffers(), before.buffers);
        EXPECT_EQ(device.liveBindGroups(), before.groups);
    }

    // A list's draws of each stage, as stageDraws gives them, with the storage that holds them.
    struct StagedDraws
    {
        StagedDraws(const RenderList &list, const size_t stageCount)
            : places(list.items().size() + list.meshes().size()), stages(stageCount)
        {
            EXPECT_EQ(stageDraws(list, places, stages), places.size());
        }

        std::vector<uint32_t> places;
        std::vector<StageDraws> stages;
    };

    // Builds the graph of a list's draws as `render` does, with no device frame, and compiles it.
    CompiledGraph compiled(const Renderer &renderer, const RenderList &list, const RendererConfiguration &config,
                           const SpriteFrame &sprites)
    {
        const StagedDraws staged(list, config.stages.size());
        const ListDraws draws{{}, {}, {}, &list, staged.stages, &sprites, BindGroupHandle{}, list.lights().size()};
        FrameGraph frame(config);
        auto result =
            buildFrameGraph(config, {&draws, 1}, renderer.materials(), renderer.frameConstants(), frame).compile();
        return std::move(result).value();
    }
}

TEST_F(RendererTest, CheckListNamesDrawItemZeroForAnItemOfAStageThatIsNotConfigured)
{
    RenderList list;
    DrawItem draw = item("Opaque", makePipeline(), makeBuffer(), 3);
    draw.stage = StageId{9};
    list.add(draw);
    const DeviceCounts before = snapshot(device);

    const auto result = checkList(list, renderer->configuration(), renderer->materials(), renderer->frameConstants());

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "draw item 0"));
    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, CheckListNamesMeshItemZeroForAMeshItemWhoseStageHasNoCamera)
{
    RenderList list;
    list.add(mesh("Opaque", makeMaterial(*renderer), makeBuffer(), makeIndexBuffer()));
    const DeviceCounts before = snapshot(device);

    const auto result = checkList(list, renderer->configuration(), renderer->materials(), renderer->frameConstants());

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0"));
    EXPECT_TRUE(mentions(result.error(), "no camera"));
    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, CheckListNamesSpriteZeroForASpriteOfWidthZero)
{
    RenderList list;
    Sprite flat = sprite("UI", makeTexture(), makeSampler());
    flat.size = {0, 40};
    list.add(flat);
    const DeviceCounts before = snapshot(device);

    const auto result = checkList(list, renderer->configuration(), renderer->materials(), renderer->frameConstants());

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "sprite 0"));
    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, CheckListSucceedsOnAListWithOneValidDrawItem)
{
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    const DeviceCounts before = snapshot(device);

    EXPECT_TRUE(
        checkList(list, renderer->configuration(), renderer->materials(), renderer->frameConstants()).has_value());

    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, CheckActionsNamesTheActionAtFaultAndSucceedsOnAValidOne)
{
    const TextureHandle color = makeViewColor();
    const TextureHandle depth = makeViewDepth();
    const std::vector<RenderToTextureAction> valid{{kView, color, depth, {}}};
    const std::vector<RenderToTextureAction> wrong{{kView, color, depth, {}}, {StageListId{2}, color, depth, {}}};
    const DeviceCounts before = snapshot(device);

    const FrameConstants &constants = renderer->frameConstants();
    EXPECT_TRUE(checkActions(valid, withView(), renderer->materials(), constants, device).has_value());
    const auto result = checkActions(wrong, withView(), renderer->materials(), constants, device);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(result.error().message.starts_with("render: action 1: ")) << result.error().message;
    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, CheckListAndCheckActionsNameADrawItemWhoseConstantsAreFromAnEarlierFrame)
{
    FrameConstants constants(16);
    DrawItem draw = item("Opaque", makePipeline(), makeBuffer(), 3);
    draw.pushConstants = constants.add(std::vector<std::byte>(16)).value();
    RenderList list;
    list.add(draw);
    draw.stage = kViewOpaque;
    std::vector<RenderToTextureAction> actions{{kView, makeViewColor(), makeViewDepth(), {}}};
    actions[0].list.add(draw);
    EXPECT_TRUE(checkList(list, withView(), renderer->materials(), constants).has_value());
    EXPECT_TRUE(checkActions(actions, withView(), renderer->materials(), constants, device).has_value());

    constants.nextFrame();
    const DeviceCounts before = snapshot(device);
    const auto inList = checkList(list, withView(), renderer->materials(), constants);
    const auto inAction = checkActions(actions, withView(), renderer->materials(), constants, device);

    ASSERT_FALSE(inList.has_value());
    EXPECT_EQ(inList.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(inList.error(), "draw item 0")) << inList.error().message;
    EXPECT_TRUE(mentions(inList.error(), "earlier frame")) << inList.error().message;
    ASSERT_FALSE(inAction.has_value());
    EXPECT_EQ(inAction.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(inAction.error().message.starts_with("render: action 0: draw item 0")) << inAction.error().message;
    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, CheckListTakesTheStagesOfTheStageListGiven)
{
    RenderList list;
    list.add(sprite(kViewUi, makeTexture(), makeSampler()));

    EXPECT_TRUE(checkList(list, withView(), renderer->materials(), renderer->frameConstants(), kView).has_value());
    const auto inMain = checkList(list, withView(), renderer->materials(), renderer->frameConstants());
    ASSERT_FALSE(inMain.has_value());
    EXPECT_TRUE(mentions(inMain.error(), "sprite 0")) << inMain.error().message;
}

TEST_F(RendererTest, BuildFrameGraphGivesTheActionsPassesInOrderBeforeTheMainLists)
{
    const PipelineHandle pipeline = makePipeline();
    RenderList viewList;
    DrawItem draw = item("Opaque", pipeline, makeBuffer(), 3);
    draw.stage = kViewUi;
    viewList.add(draw);
    draw.stage = kViewOpaque;
    viewList.add(draw);
    RenderList mainList;
    mainList.add(item("Shadow", pipeline, makeBuffer(), 3));
    const TextureHandle color = makeViewColor();
    const TextureHandle depth = makeViewDepth();
    const SpriteFrame sprites;
    const RenderList empty;
    const StagedDraws viewDraws(viewList, 2);
    const StagedDraws noDraws(empty, 2);
    const StagedDraws mainDraws(mainList, 5);
    const std::vector<ListDraws> lists{
        {kView, color, depth, &viewList, viewDraws.stages, &sprites, {}, 0},
        {kView, color, depth, &empty, noDraws.stages, &sprites, {}, 0},
        {kView, color, depth, &viewList, viewDraws.stages, &sprites, {}, 0},
        {{}, {}, {}, &mainList, mainDraws.stages, &sprites, {}, 0},
    };
    FrameGraph frame(withView());
    const DeviceCounts before = snapshot(device);

    const auto graph =
        buildFrameGraph(withView(), lists, renderer->materials(), renderer->frameConstants(), frame).compile();

    ASSERT_TRUE(graph.has_value()) << graph.error().message;
    struct Expected
    {
        const char *name;
        LoadOp load;
        TextureHandle color;
        bool depth;
    };
    const std::vector<Expected> expected{
        {"action 0: Opaque", LoadOp::Clear, color, true},  {"action 0: UI", LoadOp::Load, color, false},
        {"action 1: Clear", LoadOp::Clear, color, false},  {"action 2: Opaque", LoadOp::Clear, color, true},
        {"action 2: UI", LoadOp::Load, color, false},      {"Shadow", LoadOp::Clear, {}, false},
    };
    ASSERT_EQ(graph->passes.size(), expected.size());
    for (size_t i = 0; i < expected.size(); ++i)
    {
        const CompiledPass &pass = graph->passes[i];
        EXPECT_EQ(pass.name, expected[i].name);
        EXPECT_EQ(pass.colorTarget.load, expected[i].load) << pass.name;
        EXPECT_EQ(pass.colorTarget.texture, expected[i].color) << pass.name;
        ASSERT_EQ(pass.depthTarget.has_value(), expected[i].depth) << pass.name;
        if (pass.depthTarget)
        {
            EXPECT_EQ(pass.depthTarget->load, LoadOp::Clear) << pass.name;
            EXPECT_EQ(pass.depthTarget->texture, depth) << pass.name;
        }
    }
    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, BuildFrameGraphClearsOneDepthOnlyInTheFirstDepthPassOfEachAction)
{
    RendererConfiguration config = withView();
    config.textureLists[0].stages = {{"Opaque", true}, {"Transparent", true}};
    RenderList list;
    DrawItem draw = item("Opaque", makePipeline(), makeBuffer(), 3);
    draw.stage = StageId{0, kView};
    list.add(draw);
    draw.stage = StageId{1, kView};
    list.add(draw);
    const TextureHandle color = makeViewColor();
    const TextureHandle depth = makeViewDepth();
    const SpriteFrame sprites;
    const StagedDraws draws(list, 2);
    const std::vector<ListDraws> lists{
        {kView, color, depth, &list, draws.stages, &sprites, {}, 0},
        {kView, color, depth, &list, draws.stages, &sprites, {}, 0},
    };
    FrameGraph frame(config);

    const auto graph =
        buildFrameGraph(config, lists, renderer->materials(), renderer->frameConstants(), frame).compile();

    ASSERT_TRUE(graph.has_value()) << graph.error().message;
    ASSERT_EQ(graph->passes.size(), 4u);
    const std::array<LoadOp, 4> loads{LoadOp::Clear, LoadOp::Load, LoadOp::Clear, LoadOp::Load};
    for (size_t i = 0; i < loads.size(); ++i)
    {
        const CompiledPass &pass = graph->passes[i];
        ASSERT_TRUE(pass.depthTarget.has_value()) << pass.name;
        EXPECT_EQ(pass.depthTarget->texture, depth) << pass.name;
        EXPECT_EQ(pass.depthTarget->load, loads[i]) << pass.name;
    }
}

TEST(GraphLimitsOfConfiguration, AreWhatAFrameOfEveryListDrawingInEveryStageNeeds)
{
    RendererConfiguration configuration;
    configuration.textureLists = {{"View"}};
    configuration.budget.renderLists = 3;
    EXPECT_EQ(graphLimits(configuration),
              (GraphLimits{.passes = 15, .imports = 6, .reads = 15, .nameBytes = 15 * 21})); // "action 2: Transparent"

    // An action's index of two digits.
    configuration.budget.renderLists = 11;
    EXPECT_EQ(graphLimits(configuration),
              (GraphLimits{.passes = 55, .imports = 22, .reads = 275, .nameBytes = 55 * 22})); // "action 10: Trans..."
}

TEST(GraphLimitsOfConfiguration, TakeTheMostStagesAndTheLongestNameFromWhicheverListHasThem)
{
    // The texture list has the most stages, and the main one the longest name.
    RendererConfiguration configuration;
    configuration.stages = {{"The main stage"}};
    configuration.textureLists = {{"Short", {}, {{"A"}, {"B"}}}, {"Long", {}, {{"A"}, {"B"}, {"C"}}}};
    configuration.budget.renderLists = 2;
    EXPECT_EQ(graphLimits(configuration), (GraphLimits{.passes = 6, .imports = 4, .reads = 3, .nameBytes = 6 * 24}));

    // The other way round.
    configuration.stages = {{"A"}, {"B"}, {"C"}, {"D"}};
    configuration.textureLists = {{"Named", {}, {{"The view stage"}}}, {"Short", {}, {{"A"}, {"B"}}}};
    EXPECT_EQ(graphLimits(configuration), (GraphLimits{.passes = 8, .imports = 4, .reads = 4, .nameBytes = 8 * 24}));
}

TEST(GraphLimitsOfConfiguration, HaveRoomForAClearPassWhoseNameIsLongerThanEveryStages)
{
    RendererConfiguration configuration;
    configuration.stages = {{"UI"}};
    configuration.budget.renderLists = 1;
    EXPECT_EQ(graphLimits(configuration),
              (GraphLimits{.passes = 1, .imports = 2, .reads = 0, .nameBytes = 15})); // "action 0: Clear"
}

TEST_F(RendererTest, BuildFrameGraphOfTheLargestFrameOfTheBudgetFillsTheGraphsLimits)
{
    constexpr size_t kActions = 29;
    RendererConfiguration configuration;
    for (StageDescription &stage : configuration.stages)
    {
        stage.depth = true;
    }
    configuration.textureLists = {{"View", kViewTarget, configuration.stages}};
    configuration.budget.renderLists = kActions + 1;
    // The names are at most 150 of "action 29: Transparent".
    ASSERT_EQ(graphLimits(configuration),
              (GraphLimits{.passes = 150, .imports = 60, .reads = 2175, .nameBytes = 150 * 22}));

    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();
    const auto drawingIn = [&](const size_t stageCount) {
        RenderList list;
        for (uint32_t stage = 0; stage < stageCount; ++stage)
        {
            DrawItem draw = item("Opaque", pipeline, buffer, 3);
            draw.stage = StageId{stage};
            list.add(draw);
        }
        return list;
    };
    const RenderList everyStage = drawingIn(5);
    const RenderList allButTheLast = drawingIn(4);
    const StagedDraws inEveryStage(everyStage, 5);
    const StagedDraws inAllButTheLast(allButTheLast, 5);
    const SpriteFrame sprites;
    std::vector<ListDraws> lists;
    for (size_t i = 0; i < kActions; ++i)
    {
        lists.push_back(
            {kView, makeViewColor(), makeViewDepth(), &everyStage, inEveryStage.stages, &sprites, {}, 0});
    }
    lists.push_back({{}, {}, {}, &everyStage, inEveryStage.stages, &sprites, {}, 0});
    FrameGraph frame(configuration);
    const auto build = [&]() -> RenderGraph & {
        return buildFrameGraph(configuration, lists, renderer->materials(), renderer->frameConstants(), frame);
    };

    RenderGraph &graph = build();
    const auto compiled = graph.compile();
    ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
    EXPECT_EQ(compiled->passes.size(), 150u);

    // It has 60 imports: one more is refused.
    graph.importTarget(TestImage{1}, ResourceState::ShaderRead);
    const auto oneImportMore = graph.compile();
    ASSERT_FALSE(oneImportMore.has_value());
    EXPECT_TRUE(mentions(oneImportMore.error(), "61 imports, above its limit of 60")) << oneImportMore.error().message;

    // It has 2175 reads: with the main list's last pass, which reads the 29 actions' colours, replaced by one of 30
    // reads, there is one too many.
    lists.back().list = &allButTheLast;
    lists.back().stages = inAllButTheLast.stages;
    RenderGraph &oneReadMore = build();
    PassDescription last;
    last.name = "last";
    last.reads.assign(kActions + 1, ResourceId{0});
    oneReadMore.addPass(last);
    const auto refused = oneReadMore.compile();
    ASSERT_FALSE(refused.has_value());
    EXPECT_TRUE(mentions(refused.error(), "2176 reads, above its limit of 2175")) << refused.error().message;
}

TEST_F(RendererTest, BuildFrameGraphGivesOneClearingPassForOpaqueThenALoadingOneForUi)
{
    RenderList list;
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();
    list.add(item("UI", pipeline, buffer, 3));
    list.add(item("Opaque", pipeline, buffer, 6));

    const CompiledGraph graph = compiled(*renderer, list, renderer->configuration(), SpriteFrame{});

    ASSERT_EQ(graph.passes.size(), 2u);
    EXPECT_EQ(graph.passes[0].name, "Opaque");
    EXPECT_EQ(graph.passes[0].colorTarget, (ColorTarget{LoadOp::Clear, StoreOp::Store, {0, 0, 0, 1}}));
    EXPECT_EQ(graph.passes[1].name, "UI");
    EXPECT_EQ(graph.passes[1].colorTarget.load, LoadOp::Load);
}

TEST_F(RendererTest, BuildFrameGraphWithNothingToDrawGivesOneClearPassOfTheConfiguredColourAndNoDepth)
{
    RendererConfiguration config = opaqueDepth();
    config.clearColor = {0.25f, 0.5f, 0.75f, 1};

    const CompiledGraph graph = compiled(*renderer, RenderList{}, config, SpriteFrame{});

    ASSERT_EQ(graph.passes.size(), 1u);
    EXPECT_EQ(graph.passes[0].name, "Clear");
    EXPECT_EQ(graph.passes[0].colorTarget.load, LoadOp::Clear);
    EXPECT_EQ(graph.passes[0].colorTarget.clearColor, config.clearColor);
    EXPECT_FALSE(graph.passes[0].depthTarget.has_value());
}

TEST_F(RendererTest, BuildFrameGraphClearsTheDepthOfAnOpaqueMeshPassFromUndefined)
{
    RenderList list;
    list.setCamera(StageId{1}, camera());
    list.add(mesh("Opaque", makeMaterial(*renderer), makeBuffer(), makeIndexBuffer()));

    const CompiledGraph graph = compiled(*renderer, list, opaqueDepth(), SpriteFrame{});

    ASSERT_EQ(graph.passes.size(), 1u);
    EXPECT_EQ(graph.passes[0].name, "Opaque");
    ASSERT_TRUE(graph.passes[0].depthTarget.has_value());
    EXPECT_EQ(graph.passes[0].depthTarget->load, LoadOp::Clear);
    EXPECT_EQ(graph.passes[0].depthTarget->clearDepth, 0.0f);
    const Barrier depthBarrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment};
    EXPECT_NE(std::ranges::find(graph.passes[0].barriers, depthBarrier), graph.passes[0].barriers.end());
}

TEST_F(RendererTest, StageDrawsHoldsEachStagesItemsInListOrderAndLeavesTheOthersEmpty)
{
    RenderList list;
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();
    list.add(item("Opaque", pipeline, buffer, 3));
    list.add(item("Opaque", pipeline, buffer, 6));
    list.add(item("UI", pipeline, buffer, 9));

    const StagedDraws staged(list, renderer->configuration().stages.size());
    const std::vector<StageDraws> &stages = staged.stages;

    ASSERT_EQ(stages.size(), 5u);
    ASSERT_EQ(stages[1].items.size(), 2u);
    EXPECT_EQ(&list.items()[stages[1].items[0]], &list.items()[0]);
    EXPECT_EQ(&list.items()[stages[1].items[1]], &list.items()[1]);
    ASSERT_EQ(stages[4].items.size(), 1u);
    EXPECT_EQ(&list.items()[stages[4].items[0]], &list.items()[2]);
    for (const size_t empty : {0u, 2u, 3u})
    {
        EXPECT_TRUE(stages[empty].items.empty());
        EXPECT_TRUE(stages[empty].meshes.empty());
    }
    for (const StageDraws &stage : stages)
    {
        EXPECT_TRUE(stage.cameraGroup.isNull());
    }
}

TEST_F(RendererTest, StageDrawsWritesOverAnEarlierListsAtTheFrontOfThePlacesAndGivesHowMany)
{
    const auto listOf = [](const std::vector<uint32_t> &itemStages, const std::vector<uint32_t> &meshStages) {
        RenderList list;
        for (const uint32_t stage : itemStages)
        {
            DrawItem draw;
            draw.stage = StageId{stage};
            list.add(draw);
        }
        for (const uint32_t stage : meshStages)
        {
            MeshItem drawn;
            drawn.stage = StageId{stage};
            list.add(drawn);
        }
        return list;
    };
    constexpr uint32_t kUntouched = 99;
    std::vector<uint32_t> places(12, kUntouched);
    std::vector<StageDraws> stages(3);
    ASSERT_EQ(stageDraws(listOf({0, 0, 0, 1}, {1, 1, 2}), places, stages), 7u);
    for (StageDraws &stage : stages)
    {
        stage.cameraGroup = BindGroupHandle{1, 1};
    }
    std::ranges::fill(places, kUntouched);

    EXPECT_EQ(stageDraws(listOf({2, 0, 2}, {0, 2, 0, 0}), places, stages), 7u);

    const auto held = [](const std::span<const uint32_t> drawn) {
        return std::vector<uint32_t>(drawn.begin(), drawn.end());
    };
    using Places = std::vector<uint32_t>;
    EXPECT_EQ(held(stages[0].items), (Places{1}));
    EXPECT_EQ(held(stages[0].meshes), (Places{0, 2, 3}));
    EXPECT_EQ(held(stages[1].items), Places{});
    EXPECT_EQ(held(stages[1].meshes), Places{});
    EXPECT_EQ(held(stages[2].items), (Places{0, 2}));
    EXPECT_EQ(held(stages[2].meshes), (Places{1}));
    for (const StageDraws &stage : stages)
    {
        EXPECT_TRUE(stage.cameraGroup.isNull());
    }
    EXPECT_EQ(std::ranges::count(places, kUntouched), 5);
    EXPECT_EQ(std::ranges::find(places, kUntouched) - places.begin(), 7);
}

TEST_F(RendererTest, CameraBlockHoldsTheViewThenTheProjectionThenTheWorldPosition)
{
    Camera camera;
    std::iota(camera.view.begin(), camera.view.end(), 1.0f);
    std::iota(camera.projection.begin(), camera.projection.end(), 17.0f);

    const std::array<float, 36> block = cameraBlock(camera);

    std::array<float, 36> expected{};
    std::iota(expected.begin(), expected.begin() + 32, 1.0f);
    expected[32] = -86.0f;
    expected[33] = -254.0f;
    expected[34] = -422.0f;
    expected[35] = 1.0f;
    EXPECT_EQ(block, expected);
}
