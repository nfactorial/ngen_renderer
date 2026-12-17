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
    draw.vertexBuffers = {{0, b, 16}, {1, c, 8}};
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
        BindVertexBufferCommand{1, c, 8},
        DrawCommand{9, 4, 2, 3},
        EndRenderingCommand{},
    };
    EXPECT_EQ(onlyFrame(), expected);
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
    // Each frame makes its own frame group, so the two differ only in that handle.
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
