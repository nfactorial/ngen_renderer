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

    // Builds the graph of a list's draws as `render` does, with no device frame, and compiles it.
    CompiledGraph compiled(const Renderer &renderer, const RenderList &list, const RendererConfiguration &config,
                           const SpriteFrame &sprites)
    {
        const ListDraws draws{
            {}, {}, {}, stageDraws(list, config.stages.size()), &sprites, BindGroupHandle{}, list.lights().size()};
        const RenderGraph graph = buildFrameGraph(config, {&draws, 1}, renderer.materials(), renderer.frameConstants());
        auto result = graph.compile();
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
    const std::vector<ListDraws> lists{
        {kView, color, depth, stageDraws(viewList, 2), &sprites, {}, 0},
        {kView, color, depth, stageDraws(RenderList{}, 2), &sprites, {}, 0},
        {kView, color, depth, stageDraws(viewList, 2), &sprites, {}, 0},
        {{}, {}, {}, stageDraws(mainList, 5), &sprites, {}, 0},
    };
    const DeviceCounts before = snapshot(device);

    const auto graph =
        buildFrameGraph(withView(), lists, renderer->materials(), renderer->frameConstants()).compile();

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
    const std::vector<ListDraws> lists{
        {kView, color, depth, stageDraws(list, 2), &sprites, {}, 0},
        {kView, color, depth, stageDraws(list, 2), &sprites, {}, 0},
    };

    const auto graph = buildFrameGraph(config, lists, renderer->materials(), renderer->frameConstants()).compile();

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

    const std::vector<StageDraws> stages = stageDraws(list, renderer->configuration().stages.size());

    ASSERT_EQ(stages.size(), 5u);
    ASSERT_EQ(stages[1].items.size(), 2u);
    EXPECT_EQ(stages[1].items[0], &list.items()[0]);
    EXPECT_EQ(stages[1].items[1], &list.items()[1]);
    ASSERT_EQ(stages[4].items.size(), 1u);
    EXPECT_EQ(stages[4].items[0], &list.items()[2]);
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
