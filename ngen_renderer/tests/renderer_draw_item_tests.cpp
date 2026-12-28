// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    const ColorTarget kLoad{LoadOp::Load, StoreOp::Store, {0, 0, 0, 1}};
} // namespace

TEST_F(RendererTest, RenderRecordsStagesInConfigurationOrderWhenListOrderDiffers)
{
    const PipelineHandle p = makePipeline();
    const PipelineHandle q = makePipeline();
    const BufferHandle b = makeBuffer();
    const BufferHandle c = makeBuffer();

    RenderList list;
    list.add(item("UI", p, b, 3));
    list.add(item("Opaque", q, c, 6));

    const auto result = renderer->render(list);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const BindGroupHandle f = frameGroupIn(onlyFrame());
    EXPECT_FALSE(f.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        BeginRenderingCommand{kClear},
        BindPipelineCommand{q},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, c, 0},
        DrawCommand{6, 1, 0, 0},
        EndRenderingCommand{},
        kBetween,
        BeginRenderingCommand{kLoad},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, b, 0},
        DrawCommand{3, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererTest, RenderBindsPipelineOnceWhenConsecutiveItemsShareIt)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    const BufferHandle c = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("Opaque", p, c, 6));
    ASSERT_TRUE(renderer->render(list).has_value());

    const BindGroupHandle f = frameGroupIn(onlyFrame());
    EXPECT_FALSE(f.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        BeginRenderingCommand{kClear},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, b, 0},
        DrawCommand{3, 1, 0, 0},
        BindVertexBufferCommand{0, c, 0},
        DrawCommand{6, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererTest, RenderBindsAgainWhenThePipelineChangesWithinAStage)
{
    const PipelineHandle p = makePipeline();
    const PipelineHandle q = makePipeline();
    const BufferHandle b = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("Opaque", q, b, 3));
    list.add(item("Opaque", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    size_t binds = 0;
    for (const RecordedCommand &command : onlyFrame())
    {
        binds += std::holds_alternative<BindPipelineCommand>(command) ? 1 : 0;
    }
    EXPECT_EQ(binds, 3u);
}

TEST_F(RendererTest, RenderBindsAgainWhenTheSamePipelineStartsANewStage)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("UI", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    size_t binds = 0;
    for (const RecordedCommand &command : onlyFrame())
    {
        binds += std::holds_alternative<BindPipelineCommand>(command) ? 1 : 0;
    }
    EXPECT_EQ(binds, 2u);
}

TEST_F(RendererTest, RenderPassesDrawArgumentsAndBufferOffsetsThrough)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    const BufferHandle c = makeBuffer();

    DrawItem draw = item("Opaque", p, b, 9);
    draw.vertexBuffers[0] = {b, 16};
    draw.vertexBuffers[2] = {c, 8};
    draw.instanceCount = 4;
    draw.firstVertex = 2;
    draw.firstInstance = 3;
    RenderList list;
    list.add(draw);
    ASSERT_TRUE(renderer->render(list).has_value());

    const BindGroupHandle f = frameGroupIn(onlyFrame());
    EXPECT_FALSE(f.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        BeginRenderingCommand{kClear},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, b, 16},
        BindVertexBufferCommand{2, c, 8},
        DrawCommand{9, 4, 2, 3},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererTest, RenderBindsADrawItemsVertexBufferInItsLastBinding)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();

    DrawItem draw = item("Opaque", p, b, 3);
    draw.vertexBuffers[kMaxItemVertexBuffers - 1] = {b, 4};
    RenderList list;
    list.add(draw);
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<BindVertexBufferCommand> expected{{0, b, 0}, {3, b, 4}};
    EXPECT_EQ(commandsOf<BindVertexBufferCommand>(onlyFrame()), expected);
}

TEST_F(RendererTest, ClearKeepsTheListsStorageForAsMuchAgain)
{
    RenderList list;
    const auto fill = [&list]
    {
        for (uint32_t i = 0; i < 32; ++i)
        {
            list.add(DrawItem{});
            list.add(MeshItem{});
            list.add(Sprite{});
            list.setCamera(StageId{i}, Camera{});
            list.addLight(Light{});
        }
    };
    fill();
    const DrawItem *const items = list.items().data();
    const MeshItem *const meshes = list.meshes().data();
    const Sprite *const sprites = list.sprites().data();
    const StageCamera *const cameras = list.cameras().data();
    const Light *const lights = list.lights().data();

    list.clear();
    fill();

    EXPECT_EQ(list.items().data(), items);
    EXPECT_EQ(list.meshes().data(), meshes);
    EXPECT_EQ(list.sprites().data(), sprites);
    EXPECT_EQ(list.cameras().data(), cameras);
    EXPECT_EQ(list.lights().data(), lights);
}

namespace
{
    class RendererDrawItemResourceTest : public RendererTest
    {
    protected:
        // A pipeline with no vertex input, a Material group of a texture and a sampler, and 16 bytes of push constants.
        PipelineHandle makeResourcePipeline()
        {
            GraphicsPipelineDescription description = resourcePipeline();
            description.bindings.clear();
            description.attributes.clear();
            return device.createPipeline(description).value();
        }

        // drawItemPipeline(), its vertex binding kept, with that Material group and those push constants.
        GraphicsPipelineDescription resourcePipeline()
        {
            GraphicsPipelineDescription description = drawItemPipeline();
            description.groups[static_cast<size_t>(BindingSlot::Material)] = resourceLayout();
            description.pushConstantSize = 16;
            return description;
        }

        BindGroupHandle makeGroup()
        {
            return device
                .createBindGroup({resourceLayout(), {{0, makeTexture()}, {1, makeSampler()}}})
                .value();
        }

        DrawItem resourceItem(const PipelineHandle pipeline, const BindGroupHandle group, const std::byte value)
        {
            DrawItem draw;
            draw.stage = renderer->stage("UI").value();
            draw.pipeline = pipeline;
            draw.vertexCount = 3;
            draw.group = group;
            draw.pushConstants = renderer->frameConstants().add(std::vector<std::byte>(16, value)).value();
            return draw;
        }

    private:
        static BindGroupLayout resourceLayout()
        {
            return {{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}};
        }
    };

    const std::vector<std::byte> kFirstPush(16, std::byte{1});
    const std::vector<std::byte> kSecondPush(16, std::byte{2});
} // namespace

TEST_F(RendererDrawItemResourceTest, RenderBindsEachDrawItemsGroupAndPushesItsConstants)
{
    const PipelineHandle p = makeResourcePipeline();
    const BindGroupHandle g = makeGroup();
    const BindGroupHandle h = makeGroup();

    RenderList list;
    list.add(resourceItem(p, g, std::byte{1}));
    list.add(resourceItem(p, h, std::byte{2}));
    ASSERT_TRUE(renderer->render(list).has_value());

    const BindGroupHandle f = frameGroupIn(onlyFrame());
    EXPECT_FALSE(f.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        BeginRenderingCommand{kClear},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindGroupCommand{BindingSlot::Material, g},
        PushConstantsCommand{kFirstPush},
        DrawCommand{3, 1, 0, 0},
        BindGroupCommand{BindingSlot::Material, h},
        PushConstantsCommand{kSecondPush},
        DrawCommand{3, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererDrawItemResourceTest, RenderBindsTheGroupThenTheVertexBuffersThenPushesTheConstants)
{
    const PipelineHandle p = device.createPipeline(resourcePipeline()).value();
    const BindGroupHandle g = makeGroup();
    const BufferHandle b = makeBuffer();

    DrawItem draw = resourceItem(p, g, std::byte{1});
    draw.vertexBuffers[0] = {b};
    RenderList list;
    list.add(draw);
    ASSERT_TRUE(renderer->render(list).has_value());

    const BindGroupHandle f = frameGroupIn(onlyFrame());
    EXPECT_FALSE(f.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        BeginRenderingCommand{kClear},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindGroupCommand{BindingSlot::Material, g},
        BindVertexBufferCommand{0, b, 0},
        PushConstantsCommand{kFirstPush},
        DrawCommand{3, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererDrawItemResourceTest, RenderBindsAGroupOnceWhenDrawItemsOfOnePipelineShareIt)
{
    const PipelineHandle p = makeResourcePipeline();
    const BindGroupHandle g = makeGroup();

    RenderList list;
    list.add(resourceItem(p, g, std::byte{1}));
    list.add(resourceItem(p, g, std::byte{2}));
    ASSERT_TRUE(renderer->render(list).has_value());

    EXPECT_EQ(groupsAt(onlyFrame(), BindingSlot::Material), std::vector<BindGroupHandle>{g});
    EXPECT_EQ(commandsOf<PushConstantsCommand>(onlyFrame()).size(), 2u);
}

TEST_F(RendererDrawItemResourceTest, RenderBindsASharedGroupAgainAfterAnotherPipeline)
{
    const PipelineHandle p = makeResourcePipeline();
    const PipelineHandle q = makeResourcePipeline();
    const BindGroupHandle g = makeGroup();

    RenderList list;
    list.add(resourceItem(p, g, std::byte{1}));
    list.add(resourceItem(q, g, std::byte{2}));
    ASSERT_TRUE(renderer->render(list).has_value());

    EXPECT_EQ(groupsAt(onlyFrame(), BindingSlot::Material), (std::vector<BindGroupHandle>{g, g}));
}

TEST_F(RendererTest, TheFrameConstantsHaveTheCapacityOfTheConfiguredBudget)
{
    EXPECT_EQ(RendererConfiguration{}.budget, (FrameBudget{65536, 16, 1024, 4096}));
    EXPECT_NE((FrameBudget{32, 16}), FrameBudget{});
    EXPECT_NE((FrameBudget{65536, 15}), FrameBudget{});
    EXPECT_NE((FrameBudget{65536, 16, 1023}), FrameBudget{});
    EXPECT_NE((FrameBudget{65536, 16, 1024, 4095}), FrameBudget{});
    EXPECT_EQ(renderer->frameConstants().capacity(), 65536u);

    RendererConfiguration custom;
    custom.budget.pushConstantBytes = 32;
    const auto created = Renderer::create(device, custom);
    ASSERT_TRUE(created.has_value());
    EXPECT_EQ((*created)->frameConstants().capacity(), 32u);
}

TEST_F(RendererTest, ANewRenderersUsageIsAllZeroWhateverItsBudget)
{
    EXPECT_EQ(FrameAmounts{}, (FrameAmounts{0, 0, 0, 0}));
    EXPECT_NE((FrameAmounts{1, 0, 0, 0}), FrameAmounts{});
    EXPECT_NE((FrameAmounts{0, 1, 0, 0}), FrameAmounts{});
    EXPECT_NE((FrameAmounts{0, 0, 1, 0}), FrameAmounts{});
    EXPECT_NE((FrameAmounts{0, 0, 0, 1}), FrameAmounts{});
    EXPECT_EQ(renderer->usage().last, FrameAmounts{});
    EXPECT_EQ(renderer->usage().most, FrameAmounts{});

    RendererConfiguration custom;
    custom.budget = {32, 3, 5, 7};
    const auto created = Renderer::create(device, custom);
    ASSERT_TRUE(created.has_value());
    EXPECT_EQ((*created)->usage().last, FrameAmounts{});
    EXPECT_EQ((*created)->usage().most, FrameAmounts{});
}

TEST_F(RendererDrawItemResourceTest, RenderDrawsEachItemsBytesWithinTheBudgetAndReportsWhatFramesUse)
{
    RendererConfiguration custom;
    custom.budget.pushConstantBytes = 32;
    auto created = Renderer::create(device, custom);
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    EXPECT_EQ(renderer->usage().last, (FrameAmounts{0, 0, 0, 0}));
    EXPECT_EQ(renderer->usage().most, (FrameAmounts{0, 0, 0, 0}));
    const PipelineHandle p = makeResourcePipeline();
    const BindGroupHandle g = makeGroup();

    const DrawItem first = resourceItem(p, g, std::byte{1});
    RenderList list;
    list.add(first);
    list.add(resourceItem(p, g, std::byte{2}));
    const auto over = renderer->frameConstants().add(std::vector<std::byte>(16));
    ASSERT_FALSE(over.has_value());
    EXPECT_EQ(over.error().code, ngen::ErrorCode::InvalidArgument);
    ASSERT_TRUE(renderer->render(list).has_value());

    std::vector<std::vector<std::byte>> pushed;
    for (const PushConstantsCommand &command : commandsOf<PushConstantsCommand>(onlyFrame()))
    {
        pushed.push_back(command.data);
    }
    EXPECT_EQ(pushed, (std::vector{kFirstPush, kSecondPush}));
    EXPECT_EQ(renderer->usage().last, (FrameAmounts{32, 1, 0, 2}));
    EXPECT_EQ(renderer->usage().most, (FrameAmounts{32, 1, 0, 2}));

    RenderList smaller;
    smaller.add(resourceItem(p, g, std::byte{2}));
    ASSERT_TRUE(renderer->render(smaller).has_value());
    EXPECT_EQ(renderer->usage().last, (FrameAmounts{16, 1, 0, 1}));
    EXPECT_EQ(renderer->usage().most, (FrameAmounts{32, 1, 0, 2}));

    RenderList stale;
    stale.add(first);
    const auto result = renderer->render(stale);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "draw item 0")) << result.error().message;
    EXPECT_EQ(device.frames().size(), 2u);
}

TEST_F(RendererTest, RenderGivesTheConstantsBackAndRecordsThemWhenItDrawsNothing)
{
    const std::vector<std::byte> bytes(16);
    DrawItem bad = item("Opaque", makePipeline(), makeBuffer(), 3);
    bad.stage = StageId{9};
    RenderList refused;
    refused.add(bad);
    ASSERT_TRUE(renderer->frameConstants().add(bytes).has_value());
    ASSERT_FALSE(renderer->render(refused).has_value());
    EXPECT_EQ(renderer->frameConstants().used(), 0u);
    EXPECT_EQ(renderer->usage().last, (FrameAmounts{16, 1, 0, 1}));

    device.onSuspended();
    ASSERT_TRUE(renderer->frameConstants().add(std::vector<std::byte>(8)).has_value());
    ASSERT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Presented), FrameResult::Skipped);
    EXPECT_EQ(renderer->frameConstants().used(), 0u);
    EXPECT_EQ(renderer->usage().last, (FrameAmounts{8, 1, 0, 0}));
    EXPECT_EQ(renderer->usage().most, (FrameAmounts{16, 1, 0, 1}));
}

TEST_F(RendererTest, RenderGivesTheConstantsBackWhenItFailsAfterBeginningAFrame)
{
    ForwardingDevice failing(device);
    auto created = Renderer::create(failing, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    failing.failWriteBuffer = true;
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    ASSERT_TRUE((*created)->frameConstants().add(std::vector<std::byte>(16)).has_value());

    ASSERT_FALSE((*created)->render(list).has_value());

    EXPECT_EQ((*created)->frameConstants().used(), 0u);
    EXPECT_EQ((*created)->usage().last, (FrameAmounts{16, 1, 0, 1}));
}

TEST_F(RendererTest, RenderClearsToConfiguredColorOnTheFirstPassOnly)
{
    RendererConfiguration custom;
    custom.clearColor = {0.1f, 0.2f, 0.3f, 1};
    auto created = Renderer::create(device, custom);
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);

    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("UI", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    std::vector<ColorTarget> targets;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *begin = std::get_if<BeginRenderingCommand>(&command))
        {
            targets.push_back(begin->target);
        }
    }
    ASSERT_EQ(targets.size(), 2u);
    EXPECT_EQ(targets[0].load, LoadOp::Clear);
    EXPECT_EQ(targets[0].clearColor, custom.clearColor);
    EXPECT_EQ(targets[1].load, LoadOp::Load);
}

TEST_F(RendererTest, RenderClearsWhenTheListIsEmpty)
{
    const auto result = renderer->render(RenderList{});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> expected{kInitial, BeginRenderingCommand{kClear}, EndRenderingCommand{}};
    EXPECT_EQ(onlyFrame(), expected);
}

TEST_F(RendererTest, RenderClearsToConfiguredColorWhenTheListIsEmpty)
{
    RendererConfiguration custom;
    custom.clearColor = {0.1f, 0.2f, 0.3f, 1};
    auto created = Renderer::create(device, custom);
    ASSERT_TRUE(created.has_value());
    ASSERT_TRUE((*created)->render(RenderList{}).has_value());
    ASSERT_EQ(device.frames().size(), 1u);
    const auto *const begin = std::get_if<BeginRenderingCommand>(&device.frames().front()[1]);
    ASSERT_NE(begin, nullptr);
    EXPECT_EQ(begin->target.clearColor, custom.clearColor);
}

TEST_F(RendererTest, RenderSkipsWhenTheDeviceIsSuspended)
{
    device.onSuspended();
    const auto result = renderer->render(RenderList{});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Skipped);
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, RenderNamesTheItemAndBeginsNoFrameWhenItsStageIsUnknown)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();

    RenderList list;
    DrawItem bad = item("Opaque", p, b, 3);
    bad.stage = StageId{9};
    list.add(bad);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());

    // No frame was left begun: a valid list renders afterwards.
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheItemAndBeginsNoFrameWhenItsVertexCountIsZero)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(item("UI", p, b, 0));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "item 1")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderRecordsTheSameFrameTwiceWhenGivenTheSameListTwice)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    RenderList list;
    list.add(item("Opaque", p, b, 3));

    ASSERT_TRUE(renderer->render(list).has_value());
    ASSERT_TRUE(renderer->render(list).has_value());
    ASSERT_EQ(device.frames().size(), 2u);
    // The two frames may be in flight at once, so each has its own frame group, and they differ only in that handle.
    std::vector<RecordedCommand> first = device.frames()[0];
    std::vector<RecordedCommand> second = device.frames()[1];
    EXPECT_NE(frameGroupIn(first), frameGroupIn(second));
    for (std::vector<RecordedCommand> *frame : {&first, &second})
    {
        for (RecordedCommand &command : *frame)
        {
            if (auto *bind = std::get_if<BindGroupCommand>(&command))
            {
                bind->group = {};
            }
        }
    }
    EXPECT_EQ(first, second);
}

TEST_F(RendererTest, RenderReturnsBeginFrameErrorUnchangedWhenAFrameIsAlreadyOpen)
{
    ASSERT_TRUE(device.beginFrame().has_value());
    expectedProblems = 1; // the device reports the second beginFrame

    const auto result = renderer->render(RenderList{});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message, "beginFrame: a frame is already being recorded");

    ASSERT_TRUE(device.endFrame().has_value());
}

TEST_F(RendererTest, RenderReturnsEndFrameErrorUnchangedWhenEndFrameFails)
{
    ForwardingDevice failing(device);
    failing.failEndFrame = true;
    auto created = Renderer::create(failing, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());

    const auto result = (*created)->render(RenderList{});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(result.error().message, "endFrame failed for the test");
}
