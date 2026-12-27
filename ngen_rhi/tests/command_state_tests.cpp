// Spec: rhi-command-state. Behaviour changes go through it.
#include <ngen/rhi/command_state.h>

#include <gtest/gtest.h>

#include <cmath>
#include <expected>
#include <string>

using namespace ngen::rhi;

namespace
{
    // The message of a check that must fail with InvalidArgument; empty (and a test failure) when it passed.
    template <typename T>
    std::string failure(const std::expected<T, ngen::Error> &check)
    {
        EXPECT_FALSE(check.has_value());
        if (check.has_value())
        {
            return {};
        }
        EXPECT_EQ(check.error().code, ngen::ErrorCode::InvalidArgument);
        return check.error().message;
    }

    ResourceState stateOf(const CommandState &state, const BarrierTarget &target)
    {
        const auto tracked = state.state(target);
        EXPECT_TRUE(tracked.has_value());
        return tracked.value_or(ResourceState::Undefined);
    }

    // Opens a pass, making the transitions it needs.
    void openPass(CommandState &state, const DepthTarget *const depth = nullptr)
    {
        const auto pass = state.checkBeginRendering(depth);
        ASSERT_TRUE(pass.has_value()) << pass.error().message;
        state.beginRendering(*pass);
    }

    GraphicsPipelineDescription depthPipeline()
    {
        GraphicsPipelineDescription pipeline;
        pipeline.depth = DepthState{true, true};
        return pipeline;
    }
} // namespace

TEST(CommandState, BeginFrameStartsRecordingWithNoPassOpenAndEveryTargetUndefined)
{
    CommandState state;
    state.beginFrame();
    EXPECT_TRUE(state.require("setViewport", false).has_value());
    EXPECT_EQ(failure(state.require("draw", true)), "draw: called outside beginRendering and endRendering");
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::Undefined);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::Undefined);
}

TEST(CommandState, BeginFrameResetsTheTrackedStatesAndTheBindingsOfTheFrameBefore)
{
    CommandState state;
    state.beginFrame();
    const DepthTarget depth;
    openPass(state, &depth);
    ASSERT_TRUE(state.bindings().bindPipeline(depthPipeline()).has_value());
    ASSERT_TRUE(state.bindings().pipelineBound());
    (void)state.endFrame();

    state.beginFrame();
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::Undefined);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::Undefined);
    EXPECT_FALSE(state.bindings().pipelineBound());
    EXPECT_TRUE(state.require("draw", false).has_value());
    EXPECT_FALSE(state.require("draw", true).has_value());
}

TEST(CommandState, RequireWhenNotRecordingFailsAsCalledAfterEndFrameBeforeCheckingThePass)
{
    CommandState state;
    EXPECT_EQ(failure(state.require("draw", true)), "draw called after endFrame");

    state.beginFrame();
    openPass(state);
    EXPECT_TRUE(state.require("draw", true).has_value());
    (void)state.endFrame();
    EXPECT_EQ(failure(state.require("draw", true)), "draw called after endFrame");
    EXPECT_EQ(failure(state.require("setViewport", false)), "setViewport called after endFrame");
}

TEST(CommandState, StateOfATestImageIsAnErrorNamingTheTestOnlyTarget)
{
    CommandState state;
    state.beginFrame();
    EXPECT_EQ(failure(state.state(TestImage{1})), "barrier: a TestImage is a test-only target with no image behind it");
}

TEST(CommandState, BarrierLeavesItsTargetInAfterAndOtherTargetsAlone)
{
    CommandState state;
    state.beginFrame();
    ASSERT_TRUE(state.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment}).has_value());
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::ColorAttachment);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::Undefined);

    ASSERT_TRUE(state.barrier({SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment}).has_value());
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::DepthAttachment);
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::ColorAttachment);
}

TEST(CommandState, BarrierChecksRecordingThenNoPassThenATrackedTargetThenValidate)
{
    CommandState state;
    const Barrier toColor{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment};
    EXPECT_EQ(failure(state.barrier(toColor)), "barrier called after endFrame");

    state.beginFrame();
    // A TestImage barrier that validate would also refuse (after Undefined) gets the test-only target's message.
    EXPECT_EQ(failure(state.barrier({TestImage{1}, ResourceState::Undefined, ResourceState::Undefined})),
              "barrier: a TestImage is a test-only target with no image behind it");

    const Barrier fromWrongState{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::Present};
    EXPECT_EQ(failure(state.barrier(fromWrongState)),
              validate(fromWrongState, ResourceState::Undefined).error().message);
    const Barrier toUndefined{SwapChainImage{}, ResourceState::Undefined, ResourceState::Undefined};
    EXPECT_EQ(failure(state.barrier(toUndefined)), validate(toUndefined, ResourceState::Undefined).error().message);
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::Undefined);

    openPass(state);
    // Inside a pass, even a barrier on a TestImage gets the pass's message.
    EXPECT_EQ(failure(state.barrier({TestImage{1}, ResourceState::Undefined, ResourceState::ShaderRead})),
              "barrier: called inside beginRendering and endRendering");
    EXPECT_EQ(failure(state.barrier({SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment})),
              "barrier: called inside beginRendering and endRendering");
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::ColorAttachment);
}

TEST(CommandState, CheckBeginRenderingReturnsTheTransitionsColourFirstWithoutMakingThem)
{
    CommandState state;
    state.beginFrame();
    const DepthTarget depth;

    const auto pass = state.checkBeginRendering(&depth);
    ASSERT_TRUE(pass.has_value()) << pass.error().message;
    EXPECT_EQ(pass->target.color, PipelineTarget(SwapChainTarget{}));
    EXPECT_TRUE(pass->target.hasDepth);
    EXPECT_EQ(pass->color, (Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment}));
    EXPECT_EQ(pass->depth, (Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment}));
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::Undefined);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::Undefined);
    EXPECT_FALSE(state.require("draw", true).has_value());

    const auto colorOnly = state.checkBeginRendering(nullptr);
    ASSERT_TRUE(colorOnly.has_value());
    EXPECT_FALSE(colorOnly->target.hasDepth);
    EXPECT_EQ(colorOnly->color, (Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment}));
    EXPECT_FALSE(colorOnly->depth.has_value());
}

TEST(CommandState, CheckBeginRenderingStartsTransitionsFromTheTrackedStates)
{
    CommandState state;
    state.beginFrame();
    ASSERT_TRUE(state.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::Present}).has_value());
    const auto pass = state.checkBeginRendering(nullptr);
    ASSERT_TRUE(pass.has_value());
    EXPECT_EQ(pass->color, (Barrier{SwapChainImage{}, ResourceState::Present, ResourceState::ColorAttachment}));
}

TEST(CommandState, BeginRenderingMakesTheTransitionsAndOpensAPassWithItsDepthUse)
{
    CommandState state;
    state.beginFrame();
    const DepthTarget depth;
    openPass(state, &depth);
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::ColorAttachment);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::DepthAttachment);
    EXPECT_TRUE(state.require("draw", true).has_value());
    // The pass has depth: a pipeline using depth is accepted, one that does not is refused.
    EXPECT_TRUE(state.bindings().bindPipeline(depthPipeline()).has_value());
    EXPECT_FALSE(state.bindings().bindPipeline(GraphicsPipelineDescription{}).has_value());
    // It draws to the swap chain: a pipeline made only for a texture is refused.
    GraphicsPipelineDescription texturePipeline = depthPipeline();
    texturePipeline.targets = {TextureTarget{TextureFormat::R8G8B8A8Unorm}};
    EXPECT_FALSE(state.bindings().bindPipeline(texturePipeline).has_value());

    // The images are already attachments, so the next pass makes no transition.
    ASSERT_TRUE(state.endRendering().has_value());
    const auto next = state.checkBeginRendering(&depth);
    ASSERT_TRUE(next.has_value());
    EXPECT_FALSE(next->color.has_value());
    EXPECT_FALSE(next->depth.has_value());
}

TEST(CommandState, BeginRenderingOpensThePassWithTheTargetItIsGiven)
{
    CommandState state;
    state.beginFrame();
    const TextureTarget texture{TextureFormat::R16G16B16A16Float, 4};
    CommandState::PassBegin pass;
    pass.target = PassTarget{texture, true};
    state.beginRendering(pass);

    GraphicsPipelineDescription pipeline = depthPipeline();
    EXPECT_NE(failure(state.bindings().bindPipeline(pipeline)).find("R16G16B16A16Float, 4"), std::string::npos);
    pipeline.targets = {texture};
    EXPECT_TRUE(state.bindings().bindPipeline(pipeline).has_value());
}

TEST(CommandState, BeginRenderingClearsThePassBindings)
{
    CommandState state;
    state.beginFrame();
    openPass(state);
    ASSERT_TRUE(state.bindings().bindIndexBuffer(BufferUsage::Index, 64, IndexType::Uint16, 0).has_value());
    ASSERT_TRUE(state.endRendering().has_value());
    openPass(state);
    EXPECT_EQ(failure(state.bindings().drawIndexed(0, 0, 0, 0)), "drawIndexed: no index buffer is bound in this pass");
}

TEST(CommandState, CheckBeginRenderingFailsWhenNotRecordingWhileRenderingOrWithAnInvalidDepthTargetChangingNothing)
{
    CommandState state;
    EXPECT_EQ(failure(state.checkBeginRendering(nullptr)), "beginRendering called after endFrame");

    state.beginFrame();
    const DepthTarget bad{LoadOp::Clear, StoreOp::Store, std::nanf("")};
    EXPECT_EQ(failure(state.checkBeginRendering(&bad)), "beginRendering: " + validate(bad).error().message);
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::Undefined);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::Undefined);
    EXPECT_FALSE(state.require("draw", true).has_value());

    openPass(state);
    EXPECT_EQ(failure(state.checkBeginRendering(nullptr)), "beginRendering: already rendering");
    EXPECT_TRUE(state.require("draw", true).has_value());
}

TEST(CommandState, EndRenderingChecksRecordingThenAnOpenPass)
{
    CommandState state;
    EXPECT_EQ(failure(state.endRendering()), "endRendering called after endFrame");

    state.beginFrame();
    EXPECT_EQ(failure(state.endRendering()), "endRendering: not rendering");
    openPass(state);
    EXPECT_TRUE(state.endRendering().has_value());
    EXPECT_FALSE(state.require("draw", true).has_value());
}

TEST(CommandState, SetScissorChecksRecordingThenThatXAndYAreNotNegative)
{
    CommandState state;
    EXPECT_EQ(failure(state.setScissor(-1, 0)), "setScissor called after endFrame");

    state.beginFrame();
    EXPECT_TRUE(state.setScissor(0, 0).has_value());
    EXPECT_TRUE(state.setScissor(5, 7).has_value());
    EXPECT_NE(failure(state.setScissor(-1, 0)).find("setScissor: "), std::string::npos);
    EXPECT_NE(failure(state.setScissor(0, -1)).find("setScissor: "), std::string::npos);
}

TEST(CommandState, EndFrameClosesAnOpenPassWithAnErrorAndMovesTheImageToPresent)
{
    CommandState state;
    state.beginFrame();
    const DepthTarget depth;
    openPass(state, &depth);

    const CommandState::FrameEnd end = state.endFrame();
    ASSERT_TRUE(end.openPass.has_value());
    EXPECT_EQ(end.openPass->message, "endFrame: beginRendering has no matching endRendering");
    EXPECT_EQ(end.present, (Barrier{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::Present}));
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::Present);
    // The depth image is left as it is.
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::DepthAttachment);
    EXPECT_EQ(failure(state.require("draw", true)), "draw called after endFrame");
}

TEST(CommandState, EndFrameWithNoPassMovesTheImageFromUndefinedAndReportsNothing)
{
    CommandState state;
    state.beginFrame();
    const CommandState::FrameEnd end = state.endFrame();
    EXPECT_FALSE(end.openPass.has_value());
    EXPECT_EQ(end.present, (Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::Present}));
}

TEST(CommandState, EndFrameMakesNoTransitionForAnImageAlreadyInPresent)
{
    CommandState state;
    state.beginFrame();
    ASSERT_TRUE(state.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::Present}).has_value());
    const CommandState::FrameEnd end = state.endFrame();
    EXPECT_FALSE(end.openPass.has_value());
    EXPECT_FALSE(end.present.has_value());
}

TEST(CommandState, AbandonFrameEndsRecordingWithNoTransition)
{
    CommandState state;
    state.beginFrame();
    openPass(state);
    state.abandonFrame();
    EXPECT_EQ(failure(state.require("draw", false)), "draw called after endFrame");
    // No move to Present.
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::ColorAttachment);
}
