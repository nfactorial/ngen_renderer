// Spec: renderer. Behaviour changes go through it.
#include "packed_light_pool.h"
#include "renderer_test_fixture.h"
#include "uncounted_device.h"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // The renderer is made from withView() on a forwarding device.
    class RendererTextureActionTest : public RendererTest
    {
    protected:
        explicit RendererTextureActionTest(const uint32_t sampleCount = 1) : RendererTest(sampleCount)
        {
            recreate(withView());
        }

        // The renderer uses the forwarding device, which goes before the base's members do.
        ~RendererTextureActionTest() override
        {
            renderer.reset();
        }

        void recreate(const RendererConfiguration &configuration)
        {
            renderer = Renderer::create(forwarding, configuration).value();
        }

        // A list holding one mesh item of that material in "View"'s Opaque stage, and its camera.
        RenderList viewMeshList(const MaterialHandle material)
        {
            RenderList list;
            list.setCamera(kViewOpaque, camera());
            list.add(mesh(kViewOpaque, material, makeBuffer(), makeIndexBuffer()));
            return list;
        }

        MaterialHandle makeViewMaterial()
        {
            return makeMaterial(*renderer, true, 16, {kView});
        }

        // The list with one sprite of the texture in that stage.
        RenderList spriteList(const StageId stage, const TextureHandle texture)
        {
            RenderList list;
            list.add(sprite(stage, texture, sampler));
            return list;
        }

        // The render is refused with a message that starts with `start` and holds `mention`, and begins no frame.
        void expectRefused(const RenderList &list, const std::vector<RenderToTextureAction> &actions,
                           const std::string &start, const std::string &mention)
        {
            const auto result = renderer->render(list, actions);
            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
            EXPECT_TRUE(result.error().message.starts_with(start)) << result.error().message;
            EXPECT_TRUE(mentions(result.error(), mention)) << result.error().message;
            EXPECT_EQ(device.framesBegun(), 0u);
        }

        ForwardingDevice forwarding{device};
        const SamplerHandle sampler = makeSampler();
    };

    class RendererTextureActionMultisampledTest : public RendererTextureActionTest
    {
    protected:
        RendererTextureActionMultisampledTest() : RendererTextureActionTest(4) {}
    };

    Barrier barrier(const TextureHandle texture, const ResourceState before, const ResourceState after)
    {
        return {texture, before, after};
    }

    constexpr ResourceState kRead = ResourceState::ShaderRead;
    constexpr ResourceState kColor = ResourceState::ColorAttachment;
    constexpr ResourceState kDepth = ResourceState::DepthAttachment;
} // namespace

TEST_F(RendererTextureActionTest, RenderDrawsAnActionIntoItsTexturesThenTheMainListThatSamplesIt)
{
    const MaterialHandle m = makeViewMaterial();
    const MaterialBinding material = *renderer->materials().find(m, kView);
    const TextureHandle t = makeViewColor();
    const TextureHandle d = makeViewDepth();
    const TextureHandle u = makeTexture();
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    forwarding.forgetResourceCalls();

    RenderToTextureAction action{kView, t, d, {}};
    action.list.setCamera(kViewOpaque, camera());
    action.list.add(mesh(kViewOpaque, m, v, i));
    action.list.add(sprite(kViewUi, u, sampler));
    const auto result = renderer->render(spriteList(StageId{4}, t), {&action, 1});
    ASSERT_TRUE(result.has_value()) << result.error().message;
    EXPECT_EQ(*result, FrameResult::Presented);

    // The action's sprite group, then the main list's.
    const std::vector<BindGroupHandle> &groups = forwarding.createdBindGroups;
    ASSERT_EQ(groups.size(), 2u);
    EXPECT_EQ(forwarding.bindGroupDescriptions[0].entries[0].resource, BoundResource(u));
    EXPECT_EQ(forwarding.bindGroupDescriptions[1].entries[0].resource, BoundResource(t));
    const std::vector<RecordedCommand> &frame = onlyFrame();
    // The action's, after its mesh item's pipeline and its sprite's, then the main list's.
    const std::vector<BindGroupHandle> frameGroups = groupsAt(frame, BindingSlot::Frame);
    ASSERT_EQ(frameGroups.size(), 3u);
    EXPECT_NE(frameGroups[0], frameGroups[2]);
    const std::vector<BindGroupHandle> passGroups = groupsAt(frame, BindingSlot::Pass);
    ASSERT_EQ(passGroups.size(), 1u);
    const std::vector<BindVertexBufferCommand> vertexBuffers = commandsOf<BindVertexBufferCommand>(frame);
    ASSERT_EQ(vertexBuffers.size(), 3u);
    const PipelineHandle spritePipeline = forwarding.createdPipelines[0];

    const std::vector<RecordedCommand> expected{
        barrier(t, kRead, kColor),
        barrier(d, kRead, kDepth),
        BeginRenderingCommand{ColorTarget{LoadOp::Clear, StoreOp::Store, {0, 0, 1, 1}, t},
                              DepthTarget{LoadOp::Clear, StoreOp::DontCare, 0, d}},
        BindPipelineCommand{material.pipeline},
        BindGroupCommand{BindingSlot::Frame, frameGroups[0]},
        BindGroupCommand{BindingSlot::Pass, passGroups[0]},
        BindGroupCommand{BindingSlot::Material, material.group},
        BindVertexBufferCommand{0, v, 0},
        BindIndexBufferCommand{i, IndexType::Uint16, 0},
        PushConstantsCommand{meshPushBytes(countingMatrix(33), {})},
        DrawIndexedCommand{36, 1, 0, 0, 0},
        EndRenderingCommand{},
        barrier(t, kColor, kColor),
        BeginRenderingCommand{ColorTarget{LoadOp::Load, StoreOp::Store, {0, 0, 0, 1}, t}},
        BindPipelineCommand{spritePipeline},
        BindGroupCommand{BindingSlot::Frame, frameGroups[0]},
        BindVertexBufferCommand{0, vertexBuffers[1].buffer, 0},
        PushConstantsCommand{floatBytes({64, 32})},
        BindGroupCommand{BindingSlot::Material, groups[0]},
        DrawCommand{4, 1, 0, 0},
        EndRenderingCommand{},
        kInitial,
        barrier(t, kColor, kRead),
        BeginRenderingCommand{kClear},
        BindPipelineCommand{spritePipeline},
        BindGroupCommand{BindingSlot::Frame, frameGroups[2]},
        BindVertexBufferCommand{0, vertexBuffers[1].buffer, 48}, // after the action's sprite
        PushConstantsCommand{floatBytes({640, 480})},
        BindGroupCommand{BindingSlot::Material, groups[1]},
        DrawCommand{4, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(frame, expected);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTextureActionTest, RenderDrawsAnActionUnrotatedWithItsOwnLightPool)
{
    device.setSurfaceTransform(SurfaceTransform::Rotate90);
    const TextureHandle t = makeViewColor();
    forwarding.forgetResourceCalls();

    RenderToTextureAction action{kView, t, makeViewDepth(), spriteList(kViewUi, makeTexture())};
    action.list.setAmbient({0.1f, 0.2f, 0.3f});
    action.list.addLight(PointLight{});
    ASSERT_TRUE(renderer->render(spriteList(StageId{4}, t), {&action, 1}).has_value());

    // Each list's draws bind its own frame group, the action's first.
    const std::vector<BindGroupHandle> bound = groupsAt(onlyFrame(), BindingSlot::Frame);
    ASSERT_EQ(bound.size(), 2u);
    EXPECT_NE(bound[0], bound[1]);
    EXPECT_EQ(floatsOf(forwarding.boundBytes(bound[0], 0)), (std::vector<float>{1, 0, 0, 1}));
    EXPECT_EQ(floatsOf(forwarding.boundBytes(bound[1], 0)), (std::vector<float>{0, -1, 1, 0}));
    EXPECT_EQ(forwarding.boundBytes(bound[0], 1), packedLightPool({0.1f, 0.2f, 0.3f}, action.list.lights()).value());
    EXPECT_EQ(forwarding.boundBytes(bound[1], 1), packedLightPool({0, 0, 0}, {}).value());
    // Each list's rotation, light pool and sprite instances, and no more.
    EXPECT_EQ(forwarding.bufferWrites.size(), 6u);
}

TEST_F(RendererTextureActionTest, RenderPacksEachListsOwnExposureIntoItsLightPool)
{
    const TextureHandle t = makeViewColor();
    forwarding.forgetResourceCalls();

    RenderToTextureAction action{kView, t, makeViewDepth(), spriteList(kViewUi, makeTexture())};
    action.list.setEv100(15);
    action.list.setAmbient({100, 200, 300});
    RenderList main = spriteList(StageId{4}, t);
    main.setEv100(3);
    main.setAmbient({100, 200, 300});
    ASSERT_TRUE(renderer->render(main, {&action, 1}).has_value());

    const std::vector<BindGroupHandle> bound = groupsAt(onlyFrame(), BindingSlot::Frame);
    ASSERT_EQ(bound.size(), 2u);
    EXPECT_EQ(forwarding.boundBytes(bound[0], 1), packedLightPool({100, 200, 300}, {}, exposureOf(15)).value());
    EXPECT_EQ(forwarding.boundBytes(bound[1], 1), packedLightPool({100, 200, 300}, {}, exposureOf(3)).value());
}

TEST_F(RendererTextureActionTest, RenderLeavesClearColoursAndSpriteTintsUnscaledByAListsExposure)
{
    RendererConfiguration configuration = withView();
    configuration.clearColor = {0.5f, 0.25f, 0.75f, 1.0f};
    configuration.textureLists[0].clearColor = {0.2f, 0.4f, 0.6f, 1.0f};
    recreate(configuration);
    const TextureHandle t = makeViewColor();
    const auto tinted = [this](const StageId stage, const TextureHandle texture, const std::array<float, 4> &tint) {
        Sprite result = sprite(stage, texture, sampler);
        result.tint = tint;
        return result;
    };
    RenderToTextureAction action{kView, t, makeViewDepth(), {}};
    action.list.setEv100(15);
    action.list.add(tinted(kViewUi, makeTexture(), {0.1f, 0.3f, 0.5f, 0.7f}));
    RenderList main;
    main.setEv100(3);
    main.add(tinted(StageId{4}, t, {0.9f, 0.8f, 0.6f, 0.4f}));
    forwarding.forgetResourceCalls();
    ASSERT_TRUE(renderer->render(main, {&action, 1}).has_value());

    // The action's clear, then the main list's.
    std::vector<std::array<float, 4>> clears;
    for (const BeginRenderingCommand &begin : commandsOf<BeginRenderingCommand>(onlyFrame()))
    {
        if (begin.target.load == LoadOp::Clear)
        {
            clears.push_back(begin.target.clearColor);
        }
    }
    EXPECT_EQ(clears, (std::vector<std::array<float, 4>>{{0.2f, 0.4f, 0.6f, 1.0f}, {0.5f, 0.25f, 0.75f, 1.0f}}));

    // One instance of 12 floats for each list, its tint the last 4.
    const std::vector<BindVertexBufferCommand> bound = commandsOf<BindVertexBufferCommand>(onlyFrame());
    ASSERT_EQ(bound.size(), 2u);
    const std::vector<float> instances = floatsOf(forwarding.bytesIn({bound[0].buffer, 0, 2 * 48}));
    ASSERT_EQ(instances.size(), 24u);
    EXPECT_EQ(std::vector<float>(instances.begin() + 8, instances.begin() + 12),
              (std::vector<float>{0.1f, 0.3f, 0.5f, 0.7f}));
    EXPECT_EQ(std::vector<float>(instances.begin() + 20, instances.end()),
              (std::vector<float>{0.9f, 0.8f, 0.6f, 0.4f}));
}

TEST_F(RendererTextureActionTest, RenderBindsAFrameGroupOverItsOwnPoolForEachActionOfOneStageList)
{
    const TextureHandle u = makeTexture();
    std::vector<RenderToTextureAction> actions{
        {kView, makeViewColor(), makeViewDepth(), spriteList(kViewUi, u)},
        {kView, makeViewColor(), makeViewDepth(), spriteList(kViewUi, u)},
    };
    actions[0].list.setAmbient({1, 0, 0});
    actions[1].list.setAmbient({0, 1, 0});
    forwarding.forgetResourceCalls();
    ASSERT_TRUE(renderer->render(RenderList{}, actions).has_value());

    const std::vector<BindGroupHandle> bound = groupsAt(onlyFrame(), BindingSlot::Frame);
    ASSERT_EQ(bound.size(), 2u);
    EXPECT_NE(bound[0], bound[1]);
    EXPECT_NE(forwarding.boundRange(bound[0], 1), forwarding.boundRange(bound[1], 1));
    EXPECT_EQ(forwarding.boundBytes(bound[0], 1), packedLightPool({1, 0, 0}, {}).value());
    EXPECT_EQ(forwarding.boundBytes(bound[1], 1), packedLightPool({0, 1, 0}, {}).value());
}

TEST_F(RendererTextureActionTest, RenderClearsTheDepthOfEachActionThatDrawsToOnePairOfTextures)
{
    const MaterialHandle m = makeViewMaterial();
    const TextureHandle t = makeViewColor();
    const TextureHandle d = makeViewDepth();
    const std::vector<RenderToTextureAction> actions{{kView, t, d, viewMeshList(m)}, {kView, t, d, viewMeshList(m)}};
    ASSERT_TRUE(renderer->render(RenderList{}, actions).has_value());

    const std::vector<BeginRenderingCommand> begins = commandsOf<BeginRenderingCommand>(onlyFrame());
    ASSERT_EQ(begins.size(), 3u); // the two actions' passes, then the main list's
    for (size_t i = 0; i < 2; ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(begins[i].target, (ColorTarget{LoadOp::Clear, StoreOp::Store, {0, 0, 1, 1}, t}));
        EXPECT_EQ(begins[i].depth, (DepthTarget{LoadOp::Clear, StoreOp::DontCare, 0, d}));
    }
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(onlyFrame()).size(), 2u);
}

TEST_F(RendererTextureActionTest, RenderClearsTheTextureOfAnActionWhoseListIsEmpty)
{
    const TextureHandle t = makeViewColor();
    forwarding.forgetResourceCalls();
    const RenderToTextureAction action{kView, t, makeViewDepth(), {}};
    ASSERT_TRUE(renderer->render(RenderList{}, {&action, 1}).has_value());

    const std::vector<RecordedCommand> expected{
        barrier(t, kRead, kColor),
        BeginRenderingCommand{ColorTarget{LoadOp::Clear, StoreOp::Store, {0, 0, 1, 1}, t}},
        EndRenderingCommand{},
        kInitial,
        barrier(t, kColor, kRead),
        BeginRenderingCommand{kClear},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
}

TEST_F(RendererTextureActionTest, RenderReadiesWhatAnActionDrewBeforeThePassesThatMaySampleIt)
{
    const TextureHandle t = makeViewColor();
    const TextureHandle v = makeViewColor();
    const TextureHandle d = makeViewDepth();
    const std::vector<RenderToTextureAction> actions{
        {kView, t, d, spriteList(kViewUi, makeTexture())},
        {kView, v, d, spriteList(kViewUi, t)},
    };
    RenderList list = spriteList(StageId{4}, t);
    list.add(sprite(StageId{4}, v, sampler));
    ASSERT_TRUE(renderer->render(list, actions).has_value());

    EXPECT_EQ(commandsOf<Barrier>(onlyFrame()),
              (std::vector<Barrier>{barrier(t, kRead, kColor), barrier(v, kRead, kColor), barrier(t, kColor, kRead),
                                    kInitial, barrier(v, kColor, kRead)}));
    EXPECT_EQ(commandsOf<DrawCommand>(onlyFrame()).size(), 4u);
}

TEST_F(RendererTextureActionTest, RenderDrawsAgainToTheTextureOfAnEarlierActionWithoutReadingIt)
{
    const TextureHandle t = makeViewColor();
    const TextureHandle v = makeViewColor();
    const TextureHandle d = makeViewDepth();
    const std::vector<RenderToTextureAction> actions{
        {kView, t, d, spriteList(kViewUi, makeTexture())},
        {kView, v, d, spriteList(kViewUi, t)},
        {kView, t, d, spriteList(kViewUi, v)},
    };
    ASSERT_TRUE(renderer->render(spriteList(StageId{4}, t), actions).has_value());

    EXPECT_EQ(commandsOf<Barrier>(onlyFrame()),
              (std::vector<Barrier>{barrier(t, kRead, kColor), barrier(v, kRead, kColor), barrier(t, kColor, kRead),
                                    barrier(t, kRead, kColor), barrier(v, kColor, kRead), kInitial,
                                    barrier(t, kColor, kRead)}));
}

TEST_F(RendererTextureActionTest, RenderNamesTheActionAndBeginsNoFrameWhenItsStageListOrTexturesAreWrong)
{
    const TextureHandle t = makeViewColor();
    const TextureHandle d = makeViewDepth();
    const auto texture = [this](const TextureFormat format, const uint32_t samples) {
        TextureDescription description{64, 32, format};
        description.renderTarget = true;
        description.sampleCount = samples;
        return device.createTexture(description).value();
    };
    const TextureHandle destroyed = makeViewColor();
    device.destroy(destroyed);
    const TextureHandle notDrawnTo =
        device.createTexture(TextureDescription{64, 32, TextureFormat::R16G16B16A16Float}).value();

    struct Case
    {
        const char *name;
        RenderToTextureAction action;
        const char *mention;
    };
    const std::vector<Case> cases{
        {"the main stage list", {StageListId{0}, t, d, {}}, "stageList 0"},
        {"a stage list past the last", {StageListId{2}, t, d, {}}, "stageList 2"},
        {"no color", {kView, {}, d, {}}, "color is a null or destroyed texture"},
        {"a destroyed color", {kView, destroyed, d, {}}, "color is a null or destroyed texture"},
        {"a color that is no render target", {kView, notDrawnTo, d, {}}, "color is not a render target"},
        {"a color of another format", {kView, texture(TextureFormat::R8G8B8A8Unorm, 1), d, {}}, "color does not have"},
        {"a color of 4 samples", {kView, texture(kViewTarget.format, 4), d, {}}, "color does not have"},
        {"no depth", {kView, t, {}, {}}, "depth is a null or destroyed texture"},
        {"a depth of another size", {kView, t, makeViewDepth(64, 64), {}}, "depth does not have"},
        {"a depth of another width", {kView, t, makeViewDepth(32, 32), {}}, "depth does not have"},
        {"a depth of 4 samples", {kView, t, texture(TextureFormat::Depth, 4), {}}, "depth does not have"},
        {"a depth that is a colour texture", {kView, t, makeViewColor(), {}}, "depth is not a Depth texture"},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        expectRefused(RenderList{}, {current.action}, "render: action 0: ", current.mention);
    }
    // The action at fault is the one named.
    expectRefused(RenderList{}, {{kView, t, d, {}}, {kView, t, {}, {}}}, "render: action 1: ", "depth");

    RendererConfiguration flat = withView();
    flat.textureLists[0].stages = {{"UI"}};
    recreate(flat);
    expectRefused(RenderList{}, {{kView, t, d, {}}}, "render: action 0: ", "depth is given");
    EXPECT_TRUE(renderer->render(RenderList{}, std::vector<RenderToTextureAction>{{kView, t, {}, {}}}).has_value());
}

TEST_F(RendererTextureActionTest, RenderNamesBothNumbersAndBeginsNoFrameWhenThereAreMoreListsThanTheBudgetHas)
{
    RendererConfiguration configuration = withView();
    configuration.budget.renderLists = 2;
    recreate(configuration);
    const RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), {}};
    expectRefused(RenderList{}, {action, action}, "render: ", "has 3 render lists");
    expectRefused(RenderList{}, {action, action}, "render: ", "renderLists of 2");
    // The number of lists is checked before the lists are.
    expectRefused(RenderList{}, {action, {StageListId{9}, {}, {}, {}}}, "render: ", "has 3 render lists");
    EXPECT_EQ(renderer->usage().last.renderLists, 3u);
    EXPECT_EQ(renderer->usage().most.renderLists, 3u);

    EXPECT_EQ(renderer->render(RenderList{}, {&action, 1}).value_or(FrameResult::Skipped), FrameResult::Presented);
    EXPECT_EQ(renderer->usage().last.renderLists, 2u);
    EXPECT_EQ(renderer->usage().most.renderLists, 3u);
}

TEST_F(RendererTextureActionTest, RenderNamesBothNumbersAndBeginsNoFrameWhenItsListsHoldMoreSpritesThanTheBudgetHas)
{
    RendererConfiguration configuration = withView();
    configuration.budget.sprites = 2;
    recreate(configuration);
    const TextureHandle u = makeTexture();
    const RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), spriteList(kViewUi, u)};
    RenderList list = spriteList(StageId{4}, u);
    list.add(sprite(StageId{4}, u, sampler));
    expectRefused(list, {action}, "render: ", "has 3 sprites");
    expectRefused(list, {action}, "render: ", "sprites of 2");
    // The number of sprites is checked before the lists are.
    expectRefused(list, {{StageListId{9}, {}, {}, spriteList(kViewUi, u)}}, "render: ", "has 3 sprites");
    EXPECT_EQ(renderer->usage().last.sprites, 3u);

    EXPECT_EQ(renderer->render(spriteList(StageId{4}, u), {&action, 1}).value_or(FrameResult::Skipped),
              FrameResult::Presented);
    EXPECT_EQ(commandsOf<DrawCommand>(onlyFrame()).size(), 2u);
    EXPECT_EQ(renderer->usage().last.sprites, 2u);
    EXPECT_EQ(renderer->usage().most.sprites, 3u);

    // Too many lists are named before too many sprites.
    configuration.budget.renderLists = 1;
    recreate(configuration);
    const auto result = renderer->render(list, {&action, 1});
    ASSERT_FALSE(result.has_value());
    EXPECT_TRUE(mentions(result.error(), "2 render lists")) << result.error().message;
}

TEST_F(RendererTextureActionTest, RenderNamesBothNumbersAndBeginsNoFrameWhenItsListsHoldMoreDrawsThanTheBudgetHas)
{
    RendererConfiguration configuration = withView();
    configuration.budget.draws = 2;
    recreate(configuration);
    const MaterialHandle m = makeViewMaterial();
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    const RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), viewMeshList(m)};
    // The instances of a draw item are one draw.
    DrawItem instanced = item("UI", p, b, 3);
    instanced.instanceCount = 100;
    RenderList list;
    list.add(instanced);
    list.add(item("UI", p, b, 3));
    expectRefused(list, {action}, "render: ", "has 3 draw items and mesh items");
    expectRefused(list, {action}, "render: ", "the budget's draws of 2");
    // The number of draws is checked before the lists are.
    expectRefused(list, {{StageListId{9}, {}, {}, viewMeshList(m)}}, "render: ", "has 3 draw items and mesh items");
    EXPECT_EQ(renderer->usage().last.draws, 3u);

    RenderList fewer;
    fewer.add(instanced);
    EXPECT_EQ(renderer->render(fewer, {&action, 1}).value_or(FrameResult::Skipped), FrameResult::Presented);
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(onlyFrame()).size(), 1u);
    EXPECT_EQ(commandsOf<DrawCommand>(onlyFrame()).size(), 1u);
    EXPECT_EQ(renderer->usage().last.draws, 2u);
    EXPECT_EQ(renderer->usage().most.draws, 3u);
}

TEST_F(RendererTextureActionTest, RenderCountsTheDrawItemsAndTheMeshItemsOfEveryListAgainstTheDrawBudget)
{
    RendererConfiguration configuration = withView();
    configuration.budget.draws = 3;
    recreate(configuration);
    // One of each kind in each list, so the frame is within the budget if any one of the four is left out.
    const DrawItem draw = item("UI", makePipeline(), makeBuffer(), 3);
    RenderList list = viewMeshList(makeViewMaterial());
    list.add(draw);
    RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), viewMeshList(makeViewMaterial())};
    action.list.add(draw);

    expectRefused(list, {action}, "render: ", "has 4 draw items and mesh items");
    EXPECT_EQ(renderer->usage().last.draws, 4u);
}

TEST_F(RendererTextureActionTest, RenderReportsTheSpritesOfAFrameOverBothThoseAndTheDraws)
{
    RendererConfiguration configuration = withView();
    configuration.budget.sprites = 0;
    configuration.budget.draws = 0;
    recreate(configuration);
    RenderList list = spriteList(StageId{4}, makeTexture());
    list.add(item("UI", makePipeline(), makeBuffer(), 3));
    expectRefused(list, {}, "render: ", "sprites of 0");

    // Too many lists are named before too many draws.
    configuration.budget.renderLists = 1;
    recreate(configuration);
    expectRefused(list, {{kView, makeViewColor(), makeViewDepth(), {}}}, "render: ", "2 render lists");
}

TEST_F(RendererTextureActionTest, RenderDrawsAFrameOfSpritesAloneWithABudgetOfNoDraws)
{
    RendererConfiguration configuration = withView();
    configuration.budget.draws = 0;
    recreate(configuration);

    EXPECT_EQ(renderer->render(spriteList(StageId{4}, makeTexture())).value_or(FrameResult::Skipped),
              FrameResult::Presented);
    EXPECT_EQ(commandsOf<DrawCommand>(onlyFrame()).size(), 1u);
}

TEST_F(RendererTextureActionTest, RenderDrawsTheNextFrameAfterRefusingOneForEachOfItsBudgets)
{
    RendererConfiguration configuration = withView();
    configuration.budget.renderLists = 1;
    configuration.budget.sprites = 1;
    configuration.budget.draws = 1;
    recreate(configuration);
    const TextureHandle u = makeTexture();
    const RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), {}};
    const DrawItem draw = item("UI", makePipeline(), makeBuffer(), 3);
    RenderList within = spriteList(StageId{4}, u);
    within.add(draw);
    RenderList tooManySprites = within;
    tooManySprites.add(sprite(StageId{4}, u, sampler));
    RenderList tooManyDraws = within;
    tooManyDraws.add(draw);

    const std::vector<std::pair<const char *, std::function<std::expected<FrameResult, ngen::Error>()>>> refused{
        {"renderLists of 1", [&] { return renderer->render(within, {&action, 1}); }},
        {"sprites of 1", [&] { return renderer->render(tooManySprites); }},
        {"draws of 1", [&] { return renderer->render(tooManyDraws); }},
    };
    size_t drawn = 0;
    for (const auto &[mention, renderOver] : refused)
    {
        SCOPED_TRACE(mention);
        const auto result = renderOver();
        ASSERT_FALSE(result.has_value());
        EXPECT_TRUE(mentions(result.error(), mention)) << result.error().message;

        EXPECT_EQ(renderer->render(within).value_or(FrameResult::Skipped), FrameResult::Presented);
        ASSERT_EQ(device.frames().size(), ++drawn);
        EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 2u);
    }
}

TEST_F(RendererTextureActionTest, RenderDrawsTheSpritesOfEveryListFromOneInstanceBuffer)
{
    const TextureHandle u = makeTexture();
    const TextureHandle v = makeTexture();
    const auto numbered = [this](const StageId stage, const TextureHandle texture, const float number) {
        Sprite result = sprite(stage, texture, sampler);
        result.position[0] = number;
        return result;
    };
    RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), {}};
    action.list.add(numbered(kViewUi, u, 1));
    action.list.add(numbered(kViewUi, u, 2));
    RenderList list;
    list.add(numbered(StageId{4}, u, 3));
    list.add(numbered(StageId{4}, v, 4));
    list.add(numbered(StageId{4}, v, 5));
    forwarding.forgetResourceCalls();
    ASSERT_TRUE(renderer->render(list, {&action, 1}).has_value());

    const std::vector<BindVertexBufferCommand> bound = commandsOf<BindVertexBufferCommand>(onlyFrame());
    ASSERT_EQ(bound.size(), 2u);
    EXPECT_EQ(bound[0].buffer, bound[1].buffer);
    EXPECT_EQ(bound[0].offset, 0u);
    EXPECT_EQ(bound[1].offset, 96u);
    EXPECT_EQ(commandsOf<DrawCommand>(onlyFrame()),
              (std::vector<DrawCommand>{{4, 2, 0, 0}, {4, 1, 0, 0}, {4, 2, 0, 1}}));
    const std::vector<float> instances = floatsOf(forwarding.bytesIn({bound[0].buffer, 0, 5 * 48}));
    ASSERT_EQ(instances.size(), 60u);
    for (size_t i = 0; i < 5; ++i)
    {
        EXPECT_EQ(instances[i * 12], static_cast<float>(i + 1));
    }
    // The pair both lists draw has one group.
    EXPECT_EQ(forwarding.bindGroupsCreated, 2u);
    const std::vector<BindGroupHandle> groups = groupsAt(onlyFrame(), BindingSlot::Material);
    ASSERT_EQ(groups.size(), 3u);
    EXPECT_EQ(groups[0], groups[1]);
}

TEST_F(RendererTextureActionTest, RenderTakesItsPlacesForTheListsInTheOrderTheyAreDrawnTheEmptyOnesToo)
{
    const TextureHandle t = makeViewColor();
    const TextureHandle d = makeViewDepth();
    const RenderToTextureAction drawing{kView, t, d, spriteList(kViewUi, makeTexture())};
    const RenderToTextureAction empty{kView, t, d, {}};
    const RenderList list = spriteList(StageId{4}, t);

    // The first, third and fifth frames use one region.
    ASSERT_TRUE(renderer->render(list).has_value());
    checked.runFrame();
    ASSERT_TRUE(renderer->render(list, {&drawing, 1}).has_value());
    checked.runFrame();
    ASSERT_TRUE(renderer->render(list, {&empty, 1}).has_value());

    ASSERT_EQ(device.frames().size(), 5u);
    const std::vector<BindGroupHandle> alone = groupsAt(device.frames()[0], BindingSlot::Frame);
    const std::vector<BindGroupHandle> afterDrawing = groupsAt(device.frames()[2], BindingSlot::Frame);
    const std::vector<BindGroupHandle> afterEmpty = groupsAt(device.frames()[4], BindingSlot::Frame);
    ASSERT_EQ(alone.size(), 1u);
    ASSERT_EQ(afterDrawing.size(), 2u);
    ASSERT_EQ(afterEmpty.size(), 1u);
    EXPECT_EQ(afterDrawing[0], alone[0]);
    EXPECT_NE(afterDrawing[1], alone[0]);
    EXPECT_EQ(afterEmpty[0], afterDrawing[1]);
}

TEST_F(RendererTextureActionTest, RenderNamesTheActionAndBeginsNoFrameWhenItsListIsNotForItsStageList)
{
    const TextureHandle t = makeViewColor();
    const TextureHandle d = makeViewDepth();
    // In range for "View"'s two stages too, so only its list is wrong.
    const StageId mainOpaque{1};
    DrawItem draw;
    draw.stage = mainOpaque;
    draw.pipeline = makePipeline();
    draw.vertexCount = 3;
    const MeshItem strayMesh = mesh(mainOpaque, makeViewMaterial(), makeBuffer(), makeIndexBuffer());
    const MaterialHandle mainOnly = makeMaterial(*renderer);
    const MaterialHandle destroyed = makeViewMaterial();
    renderer->materials().destroy(destroyed);
    const TextureHandle u = makeTexture();
    PointLight unreaching;
    unreaching.range = 0;

    struct Case
    {
        const char *name;
        std::function<void(RenderList &)> fill;
        const char *mention;
    };
    const std::vector<Case> cases{
        {"draw item", [&](RenderList &list) { list.add(draw); }, "draw item 0"},
        {"camera", [&](RenderList &list) { list.setCamera(mainOpaque, camera()); }, "a camera is set for stage 1"},
        {"mesh item", [&](RenderList &list) { list.add(strayMesh); }, "mesh item 0 names stage 1"},
        {"sprite", [&](RenderList &list) { list.add(sprite(mainOpaque, u, sampler)); }, "sprite 0"},
        {"material of the main list alone", [&](RenderList &list) { list = viewMeshList(mainOnly); },
         "mesh item 0 has a material that does not name the stage list"},
        {"destroyed material", [&](RenderList &list) { list = viewMeshList(destroyed); }, "not live"},
        {"light", [&](RenderList &list) { list.addLight(unreaching); }, "light 0"},
        {"exposure", [&](RenderList &list) { list.setEv100(std::numeric_limits<float>::quiet_NaN()); }, "exposure"},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        RenderToTextureAction action{kView, t, d, {}};
        current.fill(action.list);
        expectRefused(RenderList{}, {action}, "render: action 0: ", current.mention);
    }
}

TEST_F(RendererTextureActionTest, RenderGivesAnActionsLightPoolErrorAfterItsNameAndBeginsNoFrame)
{
    const TextureHandle t = makeViewColor();
    const TextureHandle d = makeViewDepth();
    PointLight unreaching;
    unreaching.range = 0;
    std::vector<RenderToTextureAction> actions{{kView, t, d, {}}, {kView, t, d, {}}};
    actions[1].list.addLight(unreaching);

    const auto result = renderer->render(RenderList{}, actions);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message,
              "render: action 1: " + packedLightPool({0, 0, 0}, actions[1].list.lights()).error().message);
    EXPECT_EQ(device.framesBegun(), 0u);
}

TEST_F(RendererTextureActionTest, RenderGivesTheLightPoolErrorOfTheFirstListDrawnThatHasOneAndBeginsNoFrame)
{
    const TextureHandle t = makeViewColor();
    const TextureHandle d = makeViewDepth();
    PointLight unreaching;
    unreaching.range = 0;
    // Each list's light of range 0 is at an index of its own, so no list's error reads as another's.
    const auto addLights = [&unreaching](RenderList &list, const size_t before) {
        for (size_t i = 0; i < before; ++i)
        {
            list.addLight(PointLight{});
        }
        list.addLight(unreaching);
    };
    std::vector<RenderToTextureAction> actions{{kView, t, d, {}}, {kView, t, d, {}}};
    addLights(actions[0].list, 0);
    addLights(actions[1].list, 1);
    RenderList main;
    addLights(main, 2);
    const auto poolError = [](const RenderList &list) {
        return packedLightPool({0, 0, 0}, list.lights()).error().message;
    };
    const auto expectError = [&](const std::string &message) {
        const auto result = renderer->render(main, actions);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_EQ(result.error().message, message);
        EXPECT_EQ(device.framesBegun(), 0u);
    };

    expectError("render: action 0: " + poolError(actions[0].list));
    actions[0].list.clear();
    expectError("render: action 1: " + poolError(actions[1].list));
    actions[1].list.clear();
    expectError(poolError(main));
}

TEST_F(RendererTextureActionTest, RenderNamesTheSpriteOfAMainListInATextureStageListsStageAfterCheckingTheActions)
{
    const TextureHandle t = makeViewColor();
    const RenderList stray = spriteList(kViewUi, makeTexture());
    expectRefused(stray, {{kView, t, makeViewDepth(), {}}}, "render: sprite 0", "stage list 1");
    expectRefused(stray, {{kView, t, {}, {}}}, "render: action 0: ", "depth");
}

TEST_F(RendererTextureActionMultisampledTest, RenderDrawsAMaterialOfTwoStageListsWithItsPipelineForEach)
{
    RendererConfiguration configuration = withView();
    configuration.stages[1].depth = true;
    recreate(configuration);
    MaterialDescription description;
    description.spirv = kBytecode;
    description.blend = MaterialBlend::Masked;
    description.alphaToCoverage = true;
    description.stageLists = {StageListId{}, kView};
    const MaterialHandle m = renderer->materials().create(description).value();
    const PipelineHandle inMain = renderer->materials().find(m)->pipeline;
    const PipelineHandle inView = renderer->materials().find(m, kView)->pipeline;
    ASSERT_NE(inMain, inView);

    const RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), viewMeshList(m)};
    RenderList list;
    list.setCamera(StageId{1}, camera());
    list.add(mesh(StageId{1}, m, makeBuffer(), makeIndexBuffer()));
    ASSERT_TRUE(renderer->render(list, {&action, 1}).has_value());

    EXPECT_EQ(pipelinesBoundIn(onlyFrame()), (std::vector<PipelineHandle>{inView, inMain}));
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(onlyFrame()).size(), 2u);
}

TEST_F(RendererTextureActionTest, CreateMakesItsSpritePipelinesForEachDistinctTargetOfTheStageLists)
{
    RendererConfiguration twoAlike = withView();
    twoAlike.textureLists.push_back(twoAlike.textureLists[0]);
    twoAlike.textureLists[1].name = "Mirror";
    RendererConfiguration flatToo = withView();
    const TextureTarget flatTarget{TextureFormat::R8G8B8A8Unorm, 4};
    flatToo.stages[1].depth = true;
    flatToo.textureLists.push_back({"Flat", flatTarget});

    struct Case
    {
        const char *name;
        RendererConfiguration configuration;
        std::vector<PipelineTarget> targets;
        std::vector<PipelineTarget> depthTargets;
    };
    const std::vector<Case> cases{
        {"one texture list", withView(), {SwapChainTarget{}, kViewTarget}, {kViewTarget}},
        {"two alike", twoAlike, {SwapChainTarget{}, kViewTarget}, {kViewTarget}},
        {"one more without depth", flatToo, {SwapChainTarget{}, kViewTarget, flatTarget}, {SwapChainTarget{}, kViewTarget}},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        ForwardingDevice watched(device);
        const auto created = Renderer::create(watched, current.configuration);
        ASSERT_TRUE(created.has_value());
        ASSERT_EQ(watched.pipelineDescriptions.size(), 2u);
        EXPECT_FALSE(watched.pipelineDescriptions[0].depth.test);
        EXPECT_EQ(watched.pipelineDescriptions[0].targets, current.targets);
        EXPECT_TRUE(watched.pipelineDescriptions[1].depth.test);
        EXPECT_EQ(watched.pipelineDescriptions[1].targets, current.depthTargets);
    }
}

TEST_F(RendererTextureActionTest, RenderDrawsASpriteInAnActionsStageWithDepthWithTheDepthSpritePipeline)
{
    ASSERT_EQ(forwarding.createdPipelines.size(), 2u);
    const RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), spriteList(kViewOpaque, makeTexture())};
    ASSERT_TRUE(renderer->render(RenderList{}, {&action, 1}).has_value());

    EXPECT_EQ(pipelinesBoundIn(onlyFrame()), std::vector<PipelineHandle>{forwarding.createdPipelines[1]});
    EXPECT_EQ(commandsOf<DrawCommand>(onlyFrame()).size(), 1u);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTextureActionTest, RenderCreatesNoBufferAndNoGroupForASecondFrameOfAnActionAndAMainList)
{
    const MaterialHandle m = makeViewMaterial();
    const TextureHandle t = makeViewColor();
    RenderToTextureAction action{kView, t, makeViewDepth(), viewMeshList(m)};
    action.list.add(sprite(kViewUi, makeTexture(), sampler));
    const RenderList list = spriteList(StageId{4}, t);
    forwarding.forgetResourceCalls();
    ASSERT_TRUE(renderer->render(list, {&action, 1}).has_value());
    // A sprite group for each list.
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 2u);

    forwarding.forgetResourceCalls();
    forwarding.destroyed.clear();
    ASSERT_TRUE(renderer->render(list, {&action, 1}).has_value());
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_TRUE(forwarding.destroyed.empty());
    ASSERT_EQ(device.frames().size(), 2u);
    EXPECT_EQ(groupsAt(device.frames()[1], BindingSlot::Material), groupsAt(device.frames()[0], BindingSlot::Material));
}

TEST_F(RendererTextureActionTest, RenderDrawsEachListsOwnDrawsWhenTheirStagesAreInDifferentOrders)
{
    const auto drawItem = [this](const StageId stage, const uint32_t vertexCount) {
        GraphicsPipelineDescription description =
            drawItemPipeline(stage == kViewOpaque ? DepthState{true, true, CompareOp::Greater} : DepthState{});
        if (stage.list == kView)
        {
            description.targets = {kViewTarget};
        }
        DrawItem draw;
        draw.stage = stage;
        draw.pipeline = device.createPipeline(description).value();
        draw.vertexBuffers[0] = {makeBuffer()};
        draw.vertexCount = vertexCount;
        return draw;
    };
    // The action's items are not in the order of their stages, and the main list's are.
    RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), {}};
    action.list.add(drawItem(kViewUi, 11));
    action.list.add(drawItem(kViewOpaque, 12));
    RenderList list;
    list.add(drawItem(StageId{1}, 13));
    list.add(drawItem(StageId{4}, 14));
    ASSERT_TRUE(renderer->render(list, {&action, 1}).has_value());

    EXPECT_EQ(commandsOf<DrawCommand>(onlyFrame()),
              (std::vector<DrawCommand>{{12, 1, 0, 0}, {11, 1, 0, 0}, {13, 1, 0, 0}, {14, 1, 0, 0}}));
}

TEST_F(RendererTextureActionTest, RenderDrawsThePairsOfEveryListWhenAnActionsNewOneTakesAKeptOnesPlace)
{
    RendererConfiguration configuration = withView();
    configuration.budget.sprites = 2;
    const TextureHandle a = makeTexture();
    const TextureHandle b = makeTexture();
    const TextureHandle c = makeTexture();
    // Whichever of a and b was drawn least recently, whose place c takes.
    struct Case
    {
        TextureHandle older;
        TextureHandle newer;
        size_t made; // c's group, and a's again when c took its place
    };
    for (const Case &current : {Case{a, b, 2}, Case{b, a, 1}})
    {
        SCOPED_TRACE(current.made);
        recreate(configuration);
        ASSERT_TRUE(renderer->render(spriteList(StageId{4}, current.older)).has_value());
        ASSERT_TRUE(renderer->render(spriteList(StageId{4}, current.newer)).has_value());
        const size_t before = forwarding.bindGroupsCreated;

        const RenderToTextureAction action{kView, makeViewColor(), makeViewDepth(), spriteList(kViewUi, c)};
        EXPECT_EQ(renderer->render(spriteList(StageId{4}, a), {&action, 1}).value_or(FrameResult::Skipped),
                  FrameResult::Presented);

        EXPECT_EQ(forwarding.bindGroupsCreated - before, current.made);
        std::vector<BoundResource> drawn;
        for (const BindGroupHandle group : groupsAt(device.frames().back(), BindingSlot::Material))
        {
            drawn.push_back(forwarding.firstResource(group));
        }
        EXPECT_EQ(drawn, (std::vector<BoundResource>{c, a}));
        EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 2u);
    }
    // TearDown checks that no warning or error reached the sink.
}

namespace
{
    // Frames whose allocations are counted, on a renderer with a budget of 3 lists, 8 sprites and 8 draws.
    class RendererAllocationTest : public RendererTextureActionTest
    {
    protected:
        void makeCounted(RendererConfiguration configuration)
        {
            configuration.budget = {.renderLists = 3, .sprites = 8, .draws = 8};
            renderer = Renderer::create(counted, configuration).value();
        }

        ~RendererAllocationTest() override
        {
            renderer.reset();
        }

        // Adds a mesh item of the material in that stage, with a light of its own, and the stage's camera.
        void addMesh(RenderList &list, const StageId stage, const MaterialHandle material)
        {
            list.setCamera(stage, camera());
            MeshItem drawn = mesh(stage, material, vertices, indices);
            drawn.lights.count = 1;
            drawn.lights.indices[0] = list.addLight(PointLight{});
            list.add(drawn);
        }

        UncountedDevice counted{device};
        const BufferHandle vertices = makeBuffer();
        const BufferHandle indices = makeIndexBuffer();
    };
} // namespace

TEST_F(RendererAllocationTest, TheCountLeavesOutOnlyWhatIsMadeDuringAPause)
{
    const auto allocate = [] { ::operator delete(::operator new(1)); };
    EXPECT_EQ(counted.count.during([&] {
        allocate();
        {
            const PausableCount::Pause pause(counted.count);
            allocate();
        }
        allocate();
    }),
              2u);

    // What the renderer allocates is counted: here, the text of an error.
    makeCounted(withView());
    RenderList refused;
    refused.setCamera(StageId{99}, camera());
    EXPECT_GT(counted.count.during([&] { EXPECT_FALSE(renderer->render(refused).has_value()); }), 0u);
}

TEST_F(RendererAllocationTest, FramesOfAnyShapeWithinTheBudgetAllocateNothingFromTheFirstOn)
{
    makeCounted(withView());
    const MaterialHandle viewMaterial = makeViewMaterial();
    const MaterialHandle mainMaterial = makeMaterial(*renderer, false);
    GraphicsPipelineDescription description = drawItemPipeline();
    description.pushConstantSize = 16;
    const PipelineHandle mainPipeline = device.createPipeline(description).value();
    description.targets = {kViewTarget};
    const PipelineHandle viewPipeline = device.createPipeline(description).value();
    const auto drawItem = [&](const StageId stage, const PipelineHandle pipeline) {
        DrawItem draw;
        draw.stage = stage;
        draw.pipeline = pipeline;
        draw.vertexBuffers[0] = {vertices};
        draw.vertexCount = 3;
        draw.pushConstants = renderer->frameConstants().add(std::vector<std::byte>(16)).value();
        return draw;
    };

    RenderList one;
    one.add(drawItem(StageId{1}, mainPipeline));
    EXPECT_EQ(allocationsOf(counted, *renderer, one), 0u);
    EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 1u);

    // Six of the 8 draws in one stage of the first action.
    std::vector<RenderToTextureAction> actions{{kView, makeViewColor(), makeViewDepth(), {}},
                                               {kView, makeViewColor(), makeViewDepth(), {}}};
    for (size_t i = 0; i < 6; ++i)
    {
        addMesh(actions[0].list, kViewOpaque, viewMaterial);
    }
    actions[1].list.add(drawItem(kViewUi, viewPipeline));
    RenderList last;
    last.add(drawItem(StageId{1}, mainPipeline));
    EXPECT_EQ(allocationsOf(counted, *renderer, last, actions), 0u);
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(device.frames().back()).size(), 6u);
    EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 2u);

    RenderList alone;
    for (size_t i = 0; i < 4; ++i)
    {
        alone.add(drawItem(StageId{2}, mainPipeline));
        addMesh(alone, StageId{2}, mainMaterial);
    }
    EXPECT_EQ(allocationsOf(counted, *renderer, alone), 0u);
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(device.frames().back()).size(), 4u);
    EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 4u);
}

TEST_F(RendererAllocationTest, TheFullestFrameOfTheBudgetAllocatesNothing)
{
    // Every list draws in every stage, each with depth, to images of its own: 15 passes, the most there can be.
    RendererConfiguration configuration = withView();
    for (StageDescription &stage : configuration.stages)
    {
        stage.depth = true;
    }
    configuration.textureLists[0].stages = configuration.stages;
    makeCounted(configuration);
    const MaterialHandle material = makeMaterial(*renderer, true, 16, {StageListId{}, kView});
    const std::array<TextureHandle, 2> textures{makeTexture(), makeTexture()};
    // Makes the two pairs' groups, in a frame that gives nothing else more room than this one needs.
    RenderList pairs = spriteList(StageId{4}, textures[0]);
    pairs.add(sprite(StageId{4}, textures[1], sampler));
    ASSERT_TRUE(renderer->render(pairs).has_value());

    std::vector<RenderToTextureAction> actions{{kView, makeViewColor(), makeViewDepth(), {}},
                                               {kView, makeViewColor(), makeViewDepth(), {}}};
    RenderList main;
    const std::array<RenderList *, 3> lists{&actions[0].list, &actions[1].list, &main};
    for (size_t place = 0; place < 16; ++place)
    {
        // The 16th is a second draw in the last list's first stage.
        const size_t list = std::min<size_t>(place / 5, 2);
        const StageId stage{static_cast<uint32_t>(place % 5), list < 2 ? kView : StageListId{}};
        if (place < 8)
        {
            addMesh(*lists[list], stage, material);
        }
        else
        {
            lists[list]->add(sprite(stage, textures[place % 2], sampler));
        }
    }
    EXPECT_EQ(allocationsOf(counted, *renderer, main, actions), 0u);

    const std::vector<RecordedCommand> &frame = device.frames().back();
    EXPECT_EQ(commandsOf<BeginRenderingCommand>(frame).size(), 15u);
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(frame).size(), 8u);
    EXPECT_EQ(commandsOf<DrawCommand>(frame).size(), 8u);
}

namespace
{
    class RendererReuseTest : public RendererTextureActionTest
    {
    protected:
        enum class Frame
        {
            ActionAndMain,      // an action with a mesh item and a sprite, and a main list with a draw item
            MeshInAnotherStage, // a main list alone, with a mesh item
        };

        // What a frame recorded, and what the uniforms it bound held.
        struct Drawn
        {
            std::vector<RecordedCommand> commands;
            std::vector<std::vector<std::byte>> uniforms;
        };

        // A renderer of withView() on a device of its own, with what its frames draw made in one order, so that two of
        // these have the same handles.
        class OwnDevice
        {
        public:
            Drawn draw(const Frame frame)
            {
                RenderList list;
                std::vector<RenderToTextureAction> actions;
                switch (frame)
                {
                case Frame::ActionAndMain:
                {
                    actions.push_back({kView, color_, depth_, {}});
                    RenderToTextureAction &action = actions.back();
                    action.list.setCamera(kViewOpaque, camera());
                    action.list.add(mesh(kViewOpaque, viewMaterial_, vertices_, indices_));
                    action.list.add(sprite(kViewUi, texture_, sampler_));
                    DrawItem item;
                    item.stage = StageId{1};
                    item.pipeline = pipeline_;
                    item.vertexBuffers[0] = {vertices_};
                    item.vertexCount = 3;
                    list.add(item);
                    break;
                }
                case Frame::MeshInAnotherStage:
                    list.setCamera(StageId{2}, {countingMatrix(50), countingMatrix(70)});
                    list.add(mesh(StageId{2}, mainMaterial_, vertices_, indices_));
                    break;
                }
                EXPECT_EQ(renderer_.render(list, actions).value_or(FrameResult::Skipped), FrameResult::Presented);

                Drawn drawn{checked_.device.frames().back(), {}};
                for (const RecordedCommand &command : drawn.commands)
                {
                    const auto *const bind = std::get_if<BindGroupCommand>(&command);
                    if (bind != nullptr && bind->slot != BindingSlot::Material)
                    {
                        drawn.uniforms.push_back(forwarding_.boundBytes(bind->group, 0));
                        drawn.uniforms.push_back(forwarding_.boundBytes(bind->group, 1));
                    }
                }
                return drawn;
            }

            // Moves the renderer to another place and back.
            void moveRenderer()
            {
                Renderer moved = std::move(renderer_);
                renderer_ = std::move(moved);
            }

            void runFrame()
            {
                checked_.runFrame();
            }

            const std::vector<std::string> &problems() const
            {
                return checked_.problems;
            }

        private:
            CheckedFakeDevice checked_;
            ForwardingDevice forwarding_{checked_.device};
            Renderer renderer_ = std::move(*Renderer::create(forwarding_, withView()).value());
            MaterialHandle viewMaterial_ = makeMaterial(renderer_, true, 16, {kView});
            MaterialHandle mainMaterial_ = makeMaterial(renderer_, false);
            BufferHandle vertices_ =
                checked_.device.createBuffer(BufferDescription{256, BufferUsage::Vertex}).value();
            BufferHandle indices_ = checked_.device.createBuffer(BufferDescription{128, BufferUsage::Index}).value();
            PipelineHandle pipeline_ = checked_.device.createPipeline(drawItemPipelineOn(checked_.device)).value();
            TextureHandle color_ = target(kViewTarget.format);
            TextureHandle depth_ = target(TextureFormat::Depth);
            TextureHandle texture_ = checked_.device.createTexture(TextureDescription{4, 4}).value();
            SamplerHandle sampler_ = checked_.device.createSampler(SamplerDescription{}).value();

            TextureHandle target(const TextureFormat format)
            {
                TextureDescription description{64, 32, format};
                description.renderTarget = true;
                return checked_.device.createTexture(description).value();
            }
        };
    };
} // namespace

TEST_F(RendererReuseTest, RenderRecordsWhatANewRendererDoesAfterAFrameOfAnotherShape)
{
    OwnDevice used;
    const Drawn first = used.draw(Frame::ActionAndMain);
    ASSERT_EQ(commandsOf<DrawIndexedCommand>(first.commands).size(), 1u);
    ASSERT_EQ(commandsOf<DrawCommand>(first.commands).size(), 2u);
    const Drawn second = used.draw(Frame::MeshInAnotherStage);

    // A frame of the device's own first, so that the new renderer draws its frame from the same uniforms.
    OwnDevice fresh;
    fresh.runFrame();
    const Drawn alone = fresh.draw(Frame::MeshInAnotherStage);
    ASSERT_EQ(commandsOf<DrawIndexedCommand>(alone.commands).size(), 1u);
    EXPECT_EQ(second.commands, alone.commands);
    EXPECT_EQ(second.uniforms, alone.uniforms);

    // The larger frame again, from a renderer that has moved.
    used.moveRenderer();
    const Drawn third = used.draw(Frame::ActionAndMain);
    EXPECT_EQ(third.commands, first.commands);
    EXPECT_EQ(third.uniforms, first.uniforms);
    EXPECT_TRUE(used.problems().empty());
    EXPECT_TRUE(fresh.problems().empty());
}
