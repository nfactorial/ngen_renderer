// Spec: rhi. Behaviour changes go through it.
#include <ngen/rhi/binding_state.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace ngen::rhi;

namespace
{
    // Every handle is live except those named dead.
    class TestLiveness final : public ResourceLiveness
    {
    public:
        [[nodiscard]] bool isLive(const BufferHandle buffer) const override
        {
            return !contains(deadBuffers, buffer);
        }

        [[nodiscard]] bool isLive(const TextureHandle texture) const override
        {
            return !contains(deadTextures, texture);
        }

        [[nodiscard]] bool isLive(const SamplerHandle sampler) const override
        {
            return !contains(deadSamplers, sampler);
        }

        std::vector<BufferHandle> deadBuffers;
        std::vector<TextureHandle> deadTextures;
        std::vector<SamplerHandle> deadSamplers;

    private:
        template <typename Tag>
        static bool contains(const std::vector<Handle<Tag>> &handles, const Handle<Tag> handle)
        {
            return std::ranges::find(handles, handle) != handles.end();
        }
    };

    constexpr TextureHandle kTexture{0, 1};
    constexpr SamplerHandle kSampler{0, 1};
    constexpr BufferHandle kUniform{0, 1};

    BindGroupLayout textureAndSampler()
    {
        return BindGroupLayout{{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}};
    }

    // Frame: a uniform buffer; Material: a texture and a sampler; 8 bytes of push constants.
    GraphicsPipelineDescription framedMaterialPipeline()
    {
        GraphicsPipelineDescription pipeline;
        pipeline.groups[0] = BindGroupLayout{{{0, BindingKind::UniformBuffer}}};
        pipeline.groups[2] = textureAndSampler();
        pipeline.pushConstantSize = 8;
        return pipeline;
    }

    const BindGroupDescription kFrameGroup{BindGroupLayout{{{0, BindingKind::UniformBuffer}}}, {{0, kUniform}}};
    const BindGroupDescription kMaterialGroup{textureAndSampler(), {{0, kTexture}, {1, kSampler}}};

    void expectInvalidSaying(const std::expected<void, ngen::Error> &result, const std::string &message)
    {
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_EQ(result.error().message, message);
    }

    // A frame and pass with the pipeline bound.
    BindingState boundTo(const GraphicsPipelineDescription &pipeline)
    {
        BindingState state;
        state.beginFrame();
        state.beginPass(false);
        EXPECT_TRUE(state.bindPipeline(pipeline).has_value());
        return state;
    }
} // namespace

TEST(BindingState, WithEverythingBoundADrawIsAccepted)
{
    const TestLiveness resources;
    BindingState state = boundTo(framedMaterialPipeline());
    EXPECT_TRUE(state.bindGroup(BindingSlot::Frame, &kFrameGroup, resources).has_value());
    EXPECT_TRUE(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources).has_value());
    EXPECT_TRUE(state.pushConstants(8).has_value());
    EXPECT_TRUE(state.draw().has_value());
}

TEST(BindingState, ADrawWithNoPipelineBoundInTheFrameIsRejected)
{
    BindingState state;
    state.beginFrame();
    state.beginPass(false);
    EXPECT_FALSE(state.pipelineBound());
    expectInvalidSaying(state.draw(), "draw: no pipeline is bound");
}

TEST(BindingState, BeginFrameUnbindsThePipeline)
{
    BindingState state = boundTo(framedMaterialPipeline());
    EXPECT_TRUE(state.pipelineBound());
    state.beginFrame();
    state.beginPass(false);
    EXPECT_FALSE(state.pipelineBound());
    expectInvalidSaying(state.draw(), "draw: no pipeline is bound");
}

TEST(BindingState, BindGroupAndPushConstantsNeedAPipelineBoundInThisPass)
{
    const TestLiveness resources;
    BindingState state;
    state.beginFrame();
    state.beginPass(false);
    expectInvalidSaying(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources),
                        "bindGroup: no pipeline is bound in this pass");
    expectInvalidSaying(state.pushConstants(8), "pushConstants: no pipeline is bound in this pass");

    // A pipeline bound in an earlier pass stays bound for the frame, but not in this pass.
    ASSERT_TRUE(state.bindPipeline(framedMaterialPipeline()).has_value());
    state.beginPass(false);
    EXPECT_TRUE(state.pipelineBound());
    expectInvalidSaying(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources),
                        "bindGroup: no pipeline is bound in this pass");
    expectInvalidSaying(state.pushConstants(8), "pushConstants: no pipeline is bound in this pass");
}

TEST(BindingState, ASlotThatIsNotABindingSlotIsRejected)
{
    const TestLiveness resources;
    BindingState state = boundTo(framedMaterialPipeline());
    expectInvalidSaying(state.bindGroup(static_cast<BindingSlot>(3), &kMaterialGroup, resources),
                        "bindGroup: slot 3 is not a BindingSlot");
}

TEST(BindingState, ANullOrStaleGroupIsRejected)
{
    const TestLiveness resources;
    BindingState state = boundTo(framedMaterialPipeline());
    expectInvalidSaying(state.bindGroup(BindingSlot::Material, nullptr, resources),
                        "bindGroup: the bind group handle is null or stale");
}

TEST(BindingState, AGroupWithADestroyedResourceIsRejectedNamingItsBinding)
{
    TestLiveness resources;
    resources.deadSamplers = {kSampler};
    BindingState state = boundTo(framedMaterialPipeline());
    expectInvalidSaying(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources),
                        "bindGroup: the resource at binding 1 has been destroyed");

    resources.deadSamplers.clear();
    resources.deadBuffers = {kUniform};
    expectInvalidSaying(state.bindGroup(BindingSlot::Frame, &kFrameGroup, resources),
                        "bindGroup: the resource at binding 0 has been destroyed");
}

TEST(BindingState, AGroupWhoseLayoutDiffersFromThePipelinesAtTheSlotIsRejected)
{
    const TestLiveness resources;
    BindingState state = boundTo(framedMaterialPipeline());
    expectInvalidSaying(state.bindGroup(BindingSlot::Pass, &kMaterialGroup, resources),
                        "bindGroup: the group's layout differs from the bound pipeline's layout at slot 1");
    expectInvalidSaying(state.bindGroup(BindingSlot::Frame, &kMaterialGroup, resources),
                        "bindGroup: the group's layout differs from the bound pipeline's layout at slot 0");
}

TEST(BindingState, PushConstantsMustBeExactlyThePipelinesSize)
{
    BindingState state = boundTo(framedMaterialPipeline());
    expectInvalidSaying(state.pushConstants(4), "pushConstants: 4 bytes, but the bound pipeline's pushConstantSize is 8");
    expectInvalidSaying(state.pushConstants(12),
                        "pushConstants: 12 bytes, but the bound pipeline's pushConstantSize is 8");
    EXPECT_TRUE(state.pushConstants(8).has_value());

    BindingState none = boundTo(GraphicsPipelineDescription{});
    EXPECT_TRUE(none.pushConstants(0).has_value());
}

TEST(BindingState, ADrawNeedsAGroupInEachNonEmptySlotBeforeItsPushConstants)
{
    const TestLiveness resources;
    BindingState state = boundTo(framedMaterialPipeline());
    expectInvalidSaying(state.draw(),
                        "draw: the bound pipeline's layout at slot 0 has bindings, but no group is bound there in this "
                        "pass");
    ASSERT_TRUE(state.bindGroup(BindingSlot::Frame, &kFrameGroup, resources).has_value());
    expectInvalidSaying(state.draw(),
                        "draw: the bound pipeline's layout at slot 2 has bindings, but no group is bound there in this "
                        "pass");
    ASSERT_TRUE(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources).has_value());
    expectInvalidSaying(state.draw(),
                        "draw: the bound pipeline has push constants, but none were set in this pass since it was bound");
}

TEST(BindingState, AFailedCheckChangesNothing)
{
    TestLiveness resources;
    BindingState state = boundTo(framedMaterialPipeline());
    ASSERT_TRUE(state.bindGroup(BindingSlot::Frame, &kFrameGroup, resources).has_value());
    ASSERT_TRUE(state.pushConstants(8).has_value());
    resources.deadTextures = {kTexture};
    EXPECT_FALSE(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources).has_value());
    EXPECT_FALSE(state.pushConstants(4).has_value());

    // The Material slot is still empty, and the push constants are still set.
    expectInvalidSaying(state.draw(),
                        "draw: the bound pipeline's layout at slot 2 has bindings, but no group is bound there in this "
                        "pass");
    resources.deadTextures.clear();
    ASSERT_TRUE(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources).has_value());
    EXPECT_TRUE(state.draw().has_value());
}

TEST(BindingState, BindPipelineClearsTheGroupsAndThePushConstants)
{
    const TestLiveness resources;
    BindingState state = boundTo(framedMaterialPipeline());
    ASSERT_TRUE(state.bindGroup(BindingSlot::Frame, &kFrameGroup, resources).has_value());
    ASSERT_TRUE(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources).has_value());
    ASSERT_TRUE(state.pushConstants(8).has_value());
    ASSERT_TRUE(state.bindPipeline(framedMaterialPipeline()).has_value());
    expectInvalidSaying(state.draw(),
                        "draw: the bound pipeline's layout at slot 0 has bindings, but no group is bound there in this "
                        "pass");

    // With the groups bound again, only the push constants are missing.
    ASSERT_TRUE(state.bindGroup(BindingSlot::Frame, &kFrameGroup, resources).has_value());
    ASSERT_TRUE(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources).has_value());
    expectInvalidSaying(state.draw(),
                        "draw: the bound pipeline has push constants, but none were set in this pass since it was bound");
}

TEST(BindingState, BeginPassClearsTheGroupsAndThePushConstants)
{
    const TestLiveness resources;
    BindingState state = boundTo(framedMaterialPipeline());
    ASSERT_TRUE(state.bindGroup(BindingSlot::Frame, &kFrameGroup, resources).has_value());
    ASSERT_TRUE(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources).has_value());
    ASSERT_TRUE(state.pushConstants(8).has_value());
    state.beginPass(false);
    expectInvalidSaying(state.draw(),
                        "draw: the bound pipeline's layout at slot 0 has bindings, but no group is bound there in this "
                        "pass");

    // A pipeline with push constants and no groups shows the push constants were cleared too.
    GraphicsPipelineDescription pushOnly;
    pushOnly.pushConstantSize = 8;
    BindingState pushState = boundTo(pushOnly);
    ASSERT_TRUE(pushState.pushConstants(8).has_value());
    EXPECT_TRUE(pushState.draw().has_value());
    pushState.beginPass(false);
    expectInvalidSaying(pushState.draw(),
                        "draw: the bound pipeline has push constants, but none were set in this pass since it was bound");
}

TEST(BindingState, ThePipelinesRulesAreACopy)
{
    const TestLiveness resources;
    GraphicsPipelineDescription pipeline = framedMaterialPipeline();
    BindingState state = boundTo(pipeline);
    pipeline.groups = {};
    pipeline.pushConstantSize = 0;
    expectInvalidSaying(state.pushConstants(0), "pushConstants: 0 bytes, but the bound pipeline's pushConstantSize is 8");
    EXPECT_TRUE(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources).has_value());
}

TEST(BindingState, DrawIndexedNeedsAnIndexBufferBoundInThePass)
{
    BindingState state = boundTo(GraphicsPipelineDescription{});
    expectInvalidSaying(state.drawIndexed(), "drawIndexed: no index buffer is bound in this pass");
    EXPECT_TRUE(state.bindIndexBuffer(BufferUsage::Index, 64, IndexType::Uint16, 0).has_value());
    EXPECT_TRUE(state.drawIndexed().has_value());

    state.beginPass(false);
    expectInvalidSaying(state.drawIndexed(), "drawIndexed: no index buffer is bound in this pass");
}

TEST(BindingState, BindPipelineKeepsTheIndexBuffer)
{
    BindingState state = boundTo(GraphicsPipelineDescription{});
    ASSERT_TRUE(state.bindIndexBuffer(BufferUsage::Index, 64, IndexType::Uint32, 4).has_value());
    ASSERT_TRUE(state.bindPipeline(GraphicsPipelineDescription{}).has_value());
    EXPECT_TRUE(state.drawIndexed().has_value());
}

TEST(BindingState, DrawIndexedChecksGroupsAndPushConstantsAsDrawDoes)
{
    const TestLiveness resources;
    BindingState state = boundTo(framedMaterialPipeline());
    ASSERT_TRUE(state.bindIndexBuffer(BufferUsage::Index, 64, IndexType::Uint16, 0).has_value());
    expectInvalidSaying(state.drawIndexed(), "drawIndexed: the bound pipeline's layout at slot 0 has bindings, but no "
                                             "group is bound there in this pass");
    ASSERT_TRUE(state.bindGroup(BindingSlot::Frame, &kFrameGroup, resources).has_value());
    ASSERT_TRUE(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources).has_value());
    expectInvalidSaying(state.drawIndexed(), "drawIndexed: the bound pipeline has push constants, but none were set in "
                                             "this pass since it was bound");
    ASSERT_TRUE(state.pushConstants(8).has_value());
    EXPECT_TRUE(state.drawIndexed().has_value());
}

TEST(BindingState, BindIndexBufferRules)
{
    BindingState state = boundTo(GraphicsPipelineDescription{});
    expectInvalidSaying(state.bindIndexBuffer(BufferUsage::Vertex, 64, IndexType::Uint16, 0),
                        "bindIndexBuffer: the buffer was not created with BufferUsage::Index");
    expectInvalidSaying(state.bindIndexBuffer(BufferUsage::Index, 64, IndexType::Uint16, 64),
                        "bindIndexBuffer: the offset is not inside the buffer");
    expectInvalidSaying(state.bindIndexBuffer(BufferUsage::Index, 64, IndexType::Uint32, 2),
                        "bindIndexBuffer: the offset is not a multiple of the index size (4 bytes)");
    expectInvalidSaying(state.bindIndexBuffer(BufferUsage::Index, 64, IndexType::Uint16, 3),
                        "bindIndexBuffer: the offset is not a multiple of the index size (2 bytes)");
    // A rejected bind changes nothing.
    EXPECT_FALSE(state.drawIndexed().has_value());
    EXPECT_TRUE(state.bindIndexBuffer(BufferUsage::Vertex | BufferUsage::Index, 64, IndexType::Uint16, 62).has_value());
}

TEST(ResourceLiveness, AnEntryIsLiveWhenItsHandleIs)
{
    TestLiveness resources;
    resources.deadTextures = {kTexture};
    EXPECT_FALSE(isLive(resources, BindGroupEntry{0, kTexture}));
    EXPECT_TRUE(isLive(resources, BindGroupEntry{0, TextureHandle{1, 1}}));
    EXPECT_TRUE(isLive(resources, BindGroupEntry{0, kSampler}));
    EXPECT_TRUE(isLive(resources, BindGroupEntry{0, kUniform}));
}

namespace
{
    GraphicsPipelineDescription depthPipeline()
    {
        GraphicsPipelineDescription pipeline;
        pipeline.depth = DepthState{true, true};
        return pipeline;
    }
} // namespace

TEST(BindingState, ADepthPipelineIsBoundInAPassWithDepthAndRefusedInAPassWithout)
{
    BindingState state;
    state.beginFrame();
    state.beginPass(true);
    EXPECT_TRUE(state.bindPipeline(depthPipeline()).has_value());
    EXPECT_TRUE(state.draw().has_value());

    state.beginPass(false);
    expectInvalidSaying(state.bindPipeline(depthPipeline()),
                        "bindPipeline: the pipeline uses depth, but the pass has no depth target");
    expectInvalidSaying(state.draw(), "draw: the pipeline uses depth, but the pass has no depth target");
}

TEST(BindingState, ADepthlessPipelineIsRefusedInAPassWithDepth)
{
    BindingState state;
    state.beginFrame();
    state.beginPass(true);
    expectInvalidSaying(state.bindPipeline(GraphicsPipelineDescription{}),
                        "bindPipeline: the pipeline does not use depth, but the pass has a depth target");
    expectInvalidSaying(state.draw(), "draw: the pipeline does not use depth, but the pass has a depth target");
    expectInvalidSaying(state.drawIndexed(), "drawIndexed: no index buffer is bound in this pass");
}

TEST(BindingState, ARefusedPipelineIsNotBoundInThePassSoGroupsAndPushConstantsAreRefusedToo)
{
    const TestLiveness resources;
    BindingState state;
    state.beginFrame();
    state.beginPass(true);
    ASSERT_FALSE(state.bindPipeline(framedMaterialPipeline()).has_value());
    expectInvalidSaying(state.bindGroup(BindingSlot::Material, &kMaterialGroup, resources),
                        "bindGroup: no pipeline is bound in this pass");
    expectInvalidSaying(state.pushConstants(8), "pushConstants: no pipeline is bound in this pass");
}

TEST(BindingState, ABindThatMatchesAfterARefusedOneAllowsDrawsAgain)
{
    BindingState state;
    state.beginFrame();
    state.beginPass(true);
    ASSERT_FALSE(state.bindPipeline(GraphicsPipelineDescription{}).has_value());
    ASSERT_TRUE(state.bindPipeline(depthPipeline()).has_value());
    EXPECT_TRUE(state.draw().has_value());
}

TEST(BindingState, BeginFrameForgetsTheDepthUseOfThePassAndPipeline)
{
    BindingState state;
    state.beginFrame();
    state.beginPass(true);
    ASSERT_FALSE(state.bindPipeline(GraphicsPipelineDescription{}).has_value());
    state.beginFrame();
    state.beginPass(false);
    // The depth mismatch is forgotten: all that is left to say is that no pipeline is bound.
    expectInvalidSaying(state.draw(), "draw: no pipeline is bound");
}

TEST(BindingState, ARefusedPipelineStillRefusesDrawsInALaterPassThatWouldHaveMatchedIt)
{
    BindingState state;
    state.beginFrame();
    state.beginPass(false);
    ASSERT_FALSE(state.bindPipeline(depthPipeline()).has_value());
    state.beginPass(true);
    EXPECT_FALSE(state.draw().has_value());

    // The mirror: a depthless pipeline refused in a pass with depth, then a pass without depth.
    BindingState mirror;
    mirror.beginFrame();
    mirror.beginPass(true);
    ASSERT_FALSE(mirror.bindPipeline(GraphicsPipelineDescription{}).has_value());
    mirror.beginPass(false);
    EXPECT_FALSE(mirror.draw().has_value());

    // A successful bind clears the refusal.
    ASSERT_TRUE(state.bindPipeline(depthPipeline()).has_value());
    EXPECT_TRUE(state.draw().has_value());
}

TEST(BindingState, BeginFrameClearsARefusedPipeline)
{
    BindingState state;
    state.beginFrame();
    state.beginPass(false);
    ASSERT_FALSE(state.bindPipeline(depthPipeline()).has_value());
    state.beginFrame();
    state.beginPass(true);
    // The refusal is forgotten: all that is left to say is that no pipeline is bound.
    expectInvalidSaying(state.draw(), "draw: no pipeline is bound");
}

namespace
{
    GraphicsPipelineDescription pipelineReadingBindings(const std::vector<uint32_t> &bindings)
    {
        GraphicsPipelineDescription pipeline;
        for (const uint32_t binding : bindings)
        {
            pipeline.bindings.push_back(VertexBinding{binding, 16});
        }
        return pipeline;
    }
} // namespace

TEST(BindingState, BindVertexBufferChecksUsageThenOffsetThenBinding)
{
    BindingState state;
    state.beginFrame();
    state.beginPass(false);
    // Each call breaks every rule at once; the first in the order is the one named.
    expectInvalidSaying(state.bindVertexBuffer(kMaxVertexBindings, BufferUsage::Uniform, 64, 64),
                        "bindVertexBuffer: the buffer was not created with BufferUsage::Vertex");
    expectInvalidSaying(state.bindVertexBuffer(kMaxVertexBindings, BufferUsage::Vertex, 64, 64),
                        "bindVertexBuffer: the offset is not inside the buffer");
    expectInvalidSaying(state.bindVertexBuffer(kMaxVertexBindings, BufferUsage::Vertex, 64, 63),
                        "bindVertexBuffer: binding 16 is not below kMaxVertexBindings (16)");
    EXPECT_TRUE(state.bindVertexBuffer(kMaxVertexBindings - 1, BufferUsage::Vertex | BufferUsage::Uniform, 64, 63)
                    .has_value());
}

TEST(BindingState, ADrawWithAVertexBindingTheBoundPipelineReadsUnboundNamesTheBinding)
{
    BindingState state = boundTo(pipelineReadingBindings({0, 1}));
    ASSERT_TRUE(state.bindVertexBuffer(0, BufferUsage::Vertex, 64, 0).has_value());
    expectInvalidSaying(state.draw(), "draw: the bound pipeline reads vertex binding 1, which has no buffer bound");
    expectInvalidSaying(state.drawIndexed(), "drawIndexed: no index buffer is bound in this pass");

    ASSERT_TRUE(state.bindVertexBuffer(1, BufferUsage::Vertex, 64, 0).has_value());
    EXPECT_TRUE(state.draw().has_value());
}

TEST(BindingState, AFailedBindVertexBufferBindsNothing)
{
    BindingState state = boundTo(pipelineReadingBindings({0}));
    ASSERT_FALSE(state.bindVertexBuffer(0, BufferUsage::Uniform, 64, 0).has_value());
    EXPECT_FALSE(state.draw().has_value());
}

TEST(BindingState, AVertexBufferStaysBoundAcrossPassesAndPipelineBindsButNotFrames)
{
    BindingState state = boundTo(pipelineReadingBindings({0}));
    ASSERT_TRUE(state.bindVertexBuffer(0, BufferUsage::Vertex, 64, 0).has_value());
    state.beginPass(false);
    ASSERT_TRUE(state.bindPipeline(pipelineReadingBindings({0})).has_value());
    EXPECT_TRUE(state.draw().has_value());

    state.beginFrame();
    state.beginPass(false);
    ASSERT_TRUE(state.bindPipeline(pipelineReadingBindings({0})).has_value());
    EXPECT_FALSE(state.draw().has_value());
}

TEST(BindingState, BindPipelineKeepsTheBindingNumbersOfTheNewPipeline)
{
    BindingState state = boundTo(pipelineReadingBindings({0}));
    ASSERT_TRUE(state.bindVertexBuffer(0, BufferUsage::Vertex, 64, 0).has_value());
    ASSERT_TRUE(state.bindPipeline(pipelineReadingBindings({2})).has_value());
    expectInvalidSaying(state.draw(), "draw: the bound pipeline reads vertex binding 2, which has no buffer bound");
}

TEST(BindingState, DrawChecksVertexBindingsAfterDepthUseAndRefusalAndBeforeGroups)
{
    GraphicsPipelineDescription pipeline = pipelineReadingBindings({0});
    pipeline.groups[0] = BindGroupLayout{{{0, BindingKind::UniformBuffer}}};
    BindingState state = boundTo(pipeline);
    expectInvalidSaying(state.draw(), "draw: the bound pipeline reads vertex binding 0, which has no buffer bound");
    ASSERT_TRUE(state.bindVertexBuffer(0, BufferUsage::Vertex, 64, 0).has_value());
    expectInvalidSaying(state.draw(),
                        "draw: the bound pipeline's layout at slot 0 has bindings, but no group is bound there in "
                        "this pass");

    // In a later pass that matches the refused pipeline's depth use, the refusal is named before the unbound
    // vertex binding.
    BindingState refused;
    refused.beginFrame();
    refused.beginPass(true);
    ASSERT_FALSE(refused.bindPipeline(pipelineReadingBindings({0})).has_value());
    refused.beginPass(false);
    expectInvalidSaying(refused.draw(),
                        "draw: the last pipeline bound was refused for its depth use, so no pipeline is bound");
}

TEST(BindingState, ADrawIndexedWithAnIndexBufferButNoPipelineIsRejected)
{
    BindingState state;
    state.beginFrame();
    state.beginPass(false);
    ASSERT_TRUE(state.bindIndexBuffer(BufferUsage::Index, 64, IndexType::Uint16, 0).has_value());
    expectInvalidSaying(state.drawIndexed(), "drawIndexed: no pipeline is bound");
}
