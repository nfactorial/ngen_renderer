// Spec: rhi-command-state. Behaviour changes go through it.
#include "allocation_counter.h"
#include "test_liveness.h"

#include <ngen/rhi/command_state.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace ngen::rhi;
using test_support::TestLiveness;

namespace
{
    // For the tests that name no texture.
    const TestLiveness kResources{};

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

    ResourceState stateOf(const CommandState &state, const BarrierTarget &target,
                          const ResourceLiveness &resources = kResources)
    {
        const auto tracked = state.state(target, resources);
        EXPECT_TRUE(tracked.has_value());
        return tracked.value_or(ResourceState::Undefined);
    }

    // Opens a pass, making the transitions it needs.
    void openPass(CommandState &state, const DepthTarget *const depth = nullptr)
    {
        const auto pass = state.checkBeginRendering(ColorTarget{}, depth, kResources);
        ASSERT_TRUE(pass.has_value()) << pass.error().message;
        state.beginRendering(*pass);
    }

    TextureDescription renderTarget(const TextureFormat format, const uint32_t width = 64, const uint32_t height = 32,
                                    const uint32_t sampleCount = 1)
    {
        TextureDescription description{width, height, format};
        description.renderTarget = true;
        description.sampleCount = sampleCount;
        return description;
    }

    ColorTarget colorTo(const TextureHandle texture)
    {
        ColorTarget target;
        target.texture = texture;
        return target;
    }

    DepthTarget depthTo(const TextureHandle texture)
    {
        DepthTarget target;
        target.texture = texture;
        return target;
    }

    // A pass to textures that opens and ends, leaving them attachments.
    void drawTo(CommandState &state, const ResourceLiveness &resources, const ColorTarget &color,
                const DepthTarget *const depth = nullptr)
    {
        const auto pass = state.checkBeginRendering(color, depth, resources);
        ASSERT_TRUE(pass.has_value()) << pass.error().message;
        state.beginRendering(*pass);
        ASSERT_TRUE(state.endRendering().has_value());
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
    (void)state.endFrame(kResources);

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
    (void)state.endFrame(kResources);
    EXPECT_EQ(failure(state.require("draw", true)), "draw called after endFrame");
    EXPECT_EQ(failure(state.require("setViewport", false)), "setViewport called after endFrame");
}

TEST(CommandState, StateOfATestImageIsAnErrorNamingTheTestOnlyTarget)
{
    CommandState state;
    state.beginFrame();
    EXPECT_EQ(failure(state.state(TestImage{1}, kResources)),
              "barrier: a TestImage is a test-only target with no image behind it");
}

TEST(CommandState, BarrierLeavesItsTargetInAfterAndOtherTargetsAlone)
{
    CommandState state;
    state.beginFrame();
    ASSERT_TRUE(state.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment}, kResources)
                    .has_value());
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::ColorAttachment);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::Undefined);

    ASSERT_TRUE(state.barrier({SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment}, kResources)
                    .has_value());
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::DepthAttachment);
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::ColorAttachment);
}

TEST(CommandState, BarrierChecksRecordingThenNoPassThenATrackedTargetThenValidate)
{
    CommandState state;
    const Barrier toColor{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment};
    EXPECT_EQ(failure(state.barrier(toColor, kResources)), "barrier called after endFrame");

    state.beginFrame();
    // A TestImage barrier that validate would also refuse (after Undefined) gets the test-only target's message.
    EXPECT_EQ(failure(state.barrier({TestImage{1}, ResourceState::Undefined, ResourceState::Undefined}, kResources)),
              "barrier: a TestImage is a test-only target with no image behind it");

    const Barrier fromWrongState{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::Present};
    EXPECT_EQ(failure(state.barrier(fromWrongState, kResources)),
              validate(fromWrongState, ResourceState::Undefined).error().message);
    const Barrier toUndefined{SwapChainImage{}, ResourceState::Undefined, ResourceState::Undefined};
    EXPECT_EQ(failure(state.barrier(toUndefined, kResources)),
              validate(toUndefined, ResourceState::Undefined).error().message);
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::Undefined);

    openPass(state);
    // Inside a pass, even a barrier on a TestImage gets the pass's message.
    EXPECT_EQ(failure(state.barrier({TestImage{1}, ResourceState::Undefined, ResourceState::ShaderRead}, kResources)),
              "barrier: called inside beginRendering and endRendering");
    EXPECT_EQ(failure(state.barrier({SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment},
                                    kResources)),
              "barrier: called inside beginRendering and endRendering");
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::ColorAttachment);
}

TEST(CommandState, CheckBeginRenderingReturnsTheTransitionsColourFirstWithoutMakingThem)
{
    CommandState state;
    state.beginFrame();
    const DepthTarget depth;

    const auto pass = state.checkBeginRendering(ColorTarget{}, &depth, kResources);
    ASSERT_TRUE(pass.has_value()) << pass.error().message;
    EXPECT_EQ(pass->target.color, PipelineTarget(SwapChainTarget{}));
    EXPECT_TRUE(pass->target.hasDepth);
    EXPECT_EQ(pass->color, (Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment}));
    EXPECT_EQ(pass->depth, (Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment}));
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::Undefined);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::Undefined);
    EXPECT_FALSE(state.require("draw", true).has_value());

    const auto colorOnly = state.checkBeginRendering(ColorTarget{}, nullptr, kResources);
    ASSERT_TRUE(colorOnly.has_value());
    EXPECT_FALSE(colorOnly->target.hasDepth);
    EXPECT_EQ(colorOnly->color, (Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment}));
    EXPECT_FALSE(colorOnly->depth.has_value());
}

TEST(CommandState, CheckBeginRenderingStartsTransitionsFromTheTrackedStates)
{
    CommandState state;
    state.beginFrame();
    ASSERT_TRUE(state.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::Present}, kResources)
                    .has_value());
    const auto pass = state.checkBeginRendering(ColorTarget{}, nullptr, kResources);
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
    const auto next = state.checkBeginRendering(ColorTarget{}, &depth, kResources);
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
    EXPECT_EQ(failure(state.checkBeginRendering(ColorTarget{}, nullptr, kResources)),
              "beginRendering called after endFrame");

    state.beginFrame();
    const DepthTarget bad{LoadOp::Clear, StoreOp::Store, std::nanf("")};
    EXPECT_EQ(failure(state.checkBeginRendering(ColorTarget{}, &bad, kResources)),
              "beginRendering: " + validate(bad).error().message);
    EXPECT_EQ(stateOf(state, SwapChainImage{}), ResourceState::Undefined);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}), ResourceState::Undefined);
    EXPECT_FALSE(state.require("draw", true).has_value());

    openPass(state);
    EXPECT_EQ(failure(state.checkBeginRendering(ColorTarget{}, nullptr, kResources)),
              "beginRendering: already rendering");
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

    const CommandState::FrameEnd end = state.endFrame(kResources);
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
    const CommandState::FrameEnd end = state.endFrame(kResources);
    EXPECT_FALSE(end.openPass.has_value());
    EXPECT_EQ(end.present, (Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::Present}));
}

TEST(CommandState, EndFrameMakesNoTransitionForAnImageAlreadyInPresent)
{
    CommandState state;
    state.beginFrame();
    ASSERT_TRUE(state.barrier({SwapChainImage{}, ResourceState::Undefined, ResourceState::Present}, kResources)
                    .has_value());
    const CommandState::FrameEnd end = state.endFrame(kResources);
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

TEST(CommandState, ATextureIsInShaderReadAtEachBeginFrameWhateverTheFrameBeforeLeftItIn)
{
    TestLiveness resources;
    const TextureHandle texture = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    CommandState state;
    state.beginFrame();
    EXPECT_EQ(stateOf(state, texture, resources), ResourceState::ShaderRead);
    drawTo(state, resources, colorTo(texture));
    EXPECT_EQ(stateOf(state, texture, resources), ResourceState::ColorAttachment);

    // An abandoned frame makes no move of its own.
    state.abandonFrame();
    state.beginFrame();
    EXPECT_EQ(stateOf(state, texture, resources), ResourceState::ShaderRead);
}

TEST(CommandState, StateOfATextureThatIsNullStaleOrNoRenderTargetIsAnErrorSayingWhich)
{
    TestLiveness resources;
    const TextureHandle ordinary = resources.makeTexture(TextureDescription{4, 4});
    const TextureHandle destroyed = resources.makeTexture(renderTarget(TextureFormat::Depth));
    CommandState state;
    state.beginFrame();
    const DepthTarget depth = depthTo(destroyed);
    drawTo(state, resources, colorTo(resources.makeTexture(renderTarget(TextureFormat::R8G8B8A8Unorm))), &depth);
    resources.deadTextures = {destroyed};

    EXPECT_EQ(failure(state.state(TextureHandle{}, resources)), "barrier: the texture handle is null or stale");
    EXPECT_EQ(failure(state.state(destroyed, resources)), "barrier: the texture handle is null or stale");
    EXPECT_EQ(failure(state.state(ordinary, resources)), "barrier: the texture is not a render target");
}

TEST(CommandState, BarrierOnATextureTracksItApartFromTheOtherTargets)
{
    TestLiveness resources;
    const TextureHandle color = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    const TextureHandle other = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    const TextureHandle depth = resources.makeTexture(renderTarget(TextureFormat::Depth));
    CommandState state;
    state.beginFrame();
    ASSERT_TRUE(
        state.barrier({color, ResourceState::ShaderRead, ResourceState::ColorAttachment}, resources).has_value());
    ASSERT_TRUE(
        state.barrier({depth, ResourceState::ShaderRead, ResourceState::DepthAttachment}, resources).has_value());
    EXPECT_EQ(stateOf(state, color, resources), ResourceState::ColorAttachment);
    EXPECT_EQ(stateOf(state, depth, resources), ResourceState::DepthAttachment);
    EXPECT_EQ(stateOf(state, other, resources), ResourceState::ShaderRead);
    EXPECT_EQ(stateOf(state, SwapChainImage{}, resources), ResourceState::Undefined);

    ASSERT_TRUE(
        state.barrier({color, ResourceState::ColorAttachment, ResourceState::ShaderRead}, resources).has_value());
    EXPECT_EQ(stateOf(state, color, resources), ResourceState::ShaderRead);
}

TEST(CommandState, BarrierRefusesAStateTheTexturesFormatNeverTakesAndThoseValidateRefusesChangingNothing)
{
    TestLiveness resources;
    const TextureHandle color = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    const TextureHandle depth = resources.makeTexture(renderTarget(TextureFormat::Depth));
    CommandState state;
    state.beginFrame();
    // Named as before or as after, ahead of validate's rule on before.
    for (const Barrier &barrier : {Barrier{color, ResourceState::ShaderRead, ResourceState::DepthAttachment},
                                   Barrier{color, ResourceState::DepthAttachment, ResourceState::ColorAttachment}})
    {
        EXPECT_EQ(failure(state.barrier(barrier, resources)),
                  "barrier: a colour render target texture never takes the state DepthAttachment");
    }
    for (const Barrier &barrier : {Barrier{depth, ResourceState::ShaderRead, ResourceState::ColorAttachment},
                                   Barrier{depth, ResourceState::ColorAttachment, ResourceState::DepthAttachment}})
    {
        EXPECT_EQ(failure(state.barrier(barrier, resources)),
                  "barrier: a Depth render target texture never takes the state ColorAttachment");
    }
    for (const Barrier &barrier : {Barrier{color, ResourceState::ShaderRead, ResourceState::Present},
                                   Barrier{color, ResourceState::Undefined, ResourceState::ColorAttachment}})
    {
        EXPECT_EQ(failure(state.barrier(barrier, resources)),
                  validate(barrier, ResourceState::ShaderRead).error().message);
    }
    EXPECT_EQ(stateOf(state, color, resources), ResourceState::ShaderRead);
    EXPECT_EQ(stateOf(state, depth, resources), ResourceState::ShaderRead);
}

TEST(CommandState, CheckBeginRenderingToTexturesGivesTheirTargetAndTheirMovesFromTheTrackedStates)
{
    TestLiveness resources;
    const TextureHandle color = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float, 64, 32, 4));
    const TextureHandle depth = resources.makeTexture(renderTarget(TextureFormat::Depth, 64, 32, 4));
    const DepthTarget depthTarget = depthTo(depth);
    CommandState state;
    state.beginFrame();

    const auto pass = state.checkBeginRendering(colorTo(color), &depthTarget, resources);
    ASSERT_TRUE(pass.has_value()) << pass.error().message;
    EXPECT_EQ(pass->target.color, PipelineTarget(TextureTarget{TextureFormat::R16G16B16A16Float, 4}));
    EXPECT_TRUE(pass->target.hasDepth);
    EXPECT_EQ(pass->color, (Barrier{color, ResourceState::ShaderRead, ResourceState::ColorAttachment}));
    EXPECT_EQ(pass->depth, (Barrier{depth, ResourceState::ShaderRead, ResourceState::DepthAttachment}));
    EXPECT_EQ(stateOf(state, color, resources), ResourceState::ShaderRead);
    EXPECT_EQ(stateOf(state, depth, resources), ResourceState::ShaderRead);

    // Once made, a second pass to them needs none, and the swap chain's images were left alone.
    state.beginRendering(*pass);
    ASSERT_TRUE(state.endRendering().has_value());
    const auto next = state.checkBeginRendering(colorTo(color), &depthTarget, resources);
    ASSERT_TRUE(next.has_value());
    EXPECT_FALSE(next->color.has_value());
    EXPECT_FALSE(next->depth.has_value());
    EXPECT_EQ(stateOf(state, SwapChainImage{}, resources), ResourceState::Undefined);
    EXPECT_EQ(stateOf(state, SwapChainDepth{}, resources), ResourceState::Undefined);
}

TEST(CommandState, CheckBeginRenderingRefusesTexturesAPassCannotDrawToChangingNothing)
{
    TestLiveness resources;
    const TextureHandle color = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    const TextureHandle depth = resources.makeTexture(renderTarget(TextureFormat::Depth));
    const TextureHandle ordinary = resources.makeTexture(TextureDescription{64, 32});
    const TextureHandle destroyed = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    resources.deadTextures = {destroyed};
    CommandState state;
    state.beginFrame();

    struct Case
    {
        TextureHandle color;
        std::optional<TextureHandle> depth;
        std::string message;
    };
    const auto depthOf = [&resources](const uint32_t width, const uint32_t height, const uint32_t sampleCount) {
        return resources.makeTexture(renderTarget(TextureFormat::Depth, width, height, sampleCount));
    };
    const std::string size = "beginRendering: the colour target's texture is 64 x 32 with sampleCount 1, but the depth "
                             "target's is ";
    const std::vector<Case> cases = {
        {destroyed, std::nullopt, "beginRendering: the colour target's texture handle is stale"},
        {ordinary, std::nullopt, "beginRendering: the colour target's texture is not a render target"},
        {depth, std::nullopt, "beginRendering: the colour target's texture is a Depth texture"},
        {color, destroyed, "beginRendering: the depth target's texture handle is stale"},
        {color, ordinary, "beginRendering: the depth target's texture is not a render target"},
        {color, color, "beginRendering: the depth target's texture is not a Depth texture"},
        {color, TextureHandle{},
         "beginRendering: the colour target is a texture, but the depth target is the swap chain's depth image"},
        {TextureHandle{}, depth,
         "beginRendering: the depth target is a texture, but the colour target is the swap chain image"},
        {color, depthOf(128, 32, 1), size + "128 x 32 with sampleCount 1"},
        {color, depthOf(64, 64, 1), size + "64 x 64 with sampleCount 1"},
        {color, depthOf(64, 32, 4), size + "64 x 32 with sampleCount 4"},
        // The colour target's rules come first, then the depth target's, then those on the two together.
        {ordinary, destroyed, "beginRendering: the colour target's texture is not a render target"},
        {TextureHandle{}, ordinary, "beginRendering: the depth target's texture is not a render target"},
    };
    for (const Case &refused : cases)
    {
        SCOPED_TRACE(refused.message);
        const DepthTarget depthTarget = depthTo(refused.depth.value_or(TextureHandle{}));
        EXPECT_EQ(failure(state.checkBeginRendering(colorTo(refused.color),
                                                    refused.depth ? &depthTarget : nullptr, resources)),
                  refused.message);
    }
    DepthTarget badClear = depthTo(destroyed);
    badClear.clearDepth = 2.0f;
    EXPECT_EQ(failure(state.checkBeginRendering(colorTo(destroyed), &badClear, resources)),
              "beginRendering: " + validate(badClear).error().message);

    EXPECT_EQ(stateOf(state, color, resources), ResourceState::ShaderRead);
    EXPECT_EQ(stateOf(state, depth, resources), ResourceState::ShaderRead);
    EXPECT_EQ(stateOf(state, SwapChainImage{}, resources), ResourceState::Undefined);
    EXPECT_FALSE(state.require("draw", true).has_value());
}

TEST(CommandState, BindGroupRefusesATextureDrawnToUntilABarrierMovesItBackToShaderRead)
{
    TestLiveness resources;
    const TextureHandle texture = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    const BindGroupLayout layout{{{5, BindingKind::SampledTexture}}};
    const BindGroupDescription group{layout, {{5, texture}}};
    GraphicsPipelineDescription pipeline;
    pipeline.groups[static_cast<size_t>(BindingSlot::Material)] = layout;
    CommandState state;
    state.beginFrame();
    drawTo(state, resources, colorTo(texture));

    openPass(state);
    ASSERT_TRUE(state.bindings().bindPipeline(pipeline).has_value());
    EXPECT_EQ(failure(state.bindGroup(BindingSlot::Material, &group, resources)),
              "bindGroup: binding 5's texture is drawn to in this frame and not back in ShaderRead");
    EXPECT_FALSE(state.bindings().draw(0, 0, 0, 0).has_value());
    ASSERT_TRUE(state.endRendering().has_value());

    ASSERT_TRUE(
        state.barrier({texture, ResourceState::ColorAttachment, ResourceState::ShaderRead}, resources).has_value());
    openPass(state);
    ASSERT_TRUE(state.bindings().bindPipeline(pipeline).has_value());
    EXPECT_TRUE(state.bindGroup(BindingSlot::Material, &group, resources).has_value());
    EXPECT_TRUE(state.bindings().draw(0, 0, 0, 0).has_value());
}

TEST(CommandState, ABarrierOnATextureOfAnyHandleAllocatesNothingOnceWarmedUp)
{
    ASSERT_EQ(allocationsDuring([] { ::operator delete(::operator new(1)); }), 1u);

    // The longest handle there is, so that nothing built from it would fit in a string's own storage.
    constexpr uint32_t largest = std::numeric_limits<uint32_t>::max();
    const TextureHandle texture{largest, largest};
    TestLiveness resources;
    resources.addTexture(texture, renderTarget(TextureFormat::R16G16B16A16Float));
    const Barrier toColor{texture, ResourceState::ShaderRead, ResourceState::ColorAttachment};
    CommandState state;
    state.beginFrame();
    ASSERT_TRUE(state.barrier(toColor, resources).has_value());
    static_cast<void>(state.endFrame(resources));

    state.beginFrame();
    bool accepted = false;
    EXPECT_EQ(allocationsDuring([&] { accepted = state.barrier(toColor, resources).has_value(); }), 0u);
    EXPECT_TRUE(accepted);
}

TEST(CommandState, BindGroupPassesOnBindingStatesRefusals)
{
    TestLiveness resources;
    const TextureHandle texture = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    const BindGroupLayout layout{{{5, BindingKind::SampledTexture}}};
    const BindGroupDescription group{layout, {{5, texture}}};
    GraphicsPipelineDescription pipeline;
    pipeline.groups[static_cast<size_t>(BindingSlot::Material)] = layout;
    CommandState state;
    state.beginFrame();
    drawTo(state, resources, colorTo(texture));
    resources.deadTextures = {texture};
    openPass(state);
    ASSERT_TRUE(state.bindings().bindPipeline(pipeline).has_value());
    EXPECT_EQ(failure(state.bindGroup(BindingSlot::Material, nullptr, resources)),
              "bindGroup: the bind group handle is null or stale");
    // A texture drawn to and then destroyed is reported as destroyed.
    EXPECT_EQ(failure(state.bindGroup(BindingSlot::Material, &group, resources)),
              "bindGroup: the resource at binding 5 has been destroyed");
}

TEST(CommandState, EndFrameMovesEachLiveTextureDrawnToBackToShaderReadInTheOrderFirstUsed)
{
    TestLiveness resources;
    const auto makeColor = [&resources] {
        return resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    };
    const TextureHandle last = makeColor();
    const TextureHandle destroyed = makeColor();
    const TextureHandle sampled = makeColor();
    const TextureHandle first = makeColor();
    const TextureHandle depth = resources.makeTexture(renderTarget(TextureFormat::Depth));
    CommandState state;
    state.beginFrame();
    const DepthTarget depthTarget = depthTo(depth);
    drawTo(state, resources, colorTo(first), &depthTarget);
    drawTo(state, resources, colorTo(sampled));
    drawTo(state, resources, colorTo(destroyed));
    drawTo(state, resources, colorTo(last));
    // Moved back and drawn to again, which leaves its place as it was; and moved back for good.
    for (const TextureHandle texture : {first, sampled})
    {
        ASSERT_TRUE(
            state.barrier({texture, ResourceState::ColorAttachment, ResourceState::ShaderRead}, resources).has_value());
    }
    drawTo(state, resources, colorTo(first));
    resources.deadTextures = {destroyed};

    const CommandState::FrameEnd end = state.endFrame(resources);
    EXPECT_EQ(std::vector<Barrier>(end.textures.begin(), end.textures.end()),
              (std::vector<Barrier>{{first, ResourceState::ColorAttachment, ResourceState::ShaderRead},
                                    {depth, ResourceState::DepthAttachment, ResourceState::ShaderRead},
                                    {last, ResourceState::ColorAttachment, ResourceState::ShaderRead}}));
    EXPECT_EQ(stateOf(state, first, resources), ResourceState::ShaderRead);
    EXPECT_EQ(end.present, (Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::Present}));
}

TEST(CommandState, ASecondFramesEndFrameGivesItsOwnTransitionsAloneInTheSameStorage)
{
    TestLiveness resources;
    const TextureHandle first = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    const TextureHandle second = resources.makeTexture(renderTarget(TextureFormat::R16G16B16A16Float));
    CommandState state;
    state.beginFrame();
    drawTo(state, resources, colorTo(first));
    drawTo(state, resources, colorTo(second));
    const CommandState::FrameEnd earlier = state.endFrame(resources);
    ASSERT_EQ(earlier.textures.size(), 2u);
    const Barrier *const storage = earlier.textures.data();

    state.beginFrame();
    drawTo(state, resources, colorTo(second));
    const CommandState::FrameEnd later = state.endFrame(resources);
    EXPECT_EQ(std::vector<Barrier>(later.textures.begin(), later.textures.end()),
              (std::vector<Barrier>{{second, ResourceState::ColorAttachment, ResourceState::ShaderRead}}));
    EXPECT_EQ(later.textures.data(), storage);

    state.beginFrame();
    EXPECT_TRUE(state.endFrame(resources).textures.empty());
}
