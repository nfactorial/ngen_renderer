// Spec: material-store. Behaviour changes go through it.
#include "material_test_fixture.h"

#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace ngen::renderer::tests
{
    class MultisampledMaterialStoreTest : public MaterialStoreTest
    {
    protected:
        MultisampledMaterialStoreTest() : MaterialStoreTest(4) {}
    };
} // namespace ngen::renderer::tests

namespace
{
    // The pipeline the store makes for the description.
    GraphicsPipelineDescription pipelineFor(const ForwardingDevice &forwarding, MaterialStore &store,
                                            const MaterialDescription &description)
    {
        const auto created = store.create(description);
        EXPECT_TRUE(created.has_value()) << (created.has_value() ? "" : created.error().message);
        EXPECT_TRUE(forwarding.lastPipeline.has_value());
        return forwarding.lastPipeline.value_or(GraphicsPipelineDescription{});
    }
} // namespace

TEST(MaterialDescriptionTest, DefaultsToAnOpaqueBackCulledSurfaceWithDepthTested)
{
    const MaterialDescription description;
    EXPECT_EQ(description.domain, MaterialDomain::Surface);
    EXPECT_EQ(description.blend, MaterialBlend::Opaque);
    EXPECT_EQ(description.cutoff, 0.5f);
    EXPECT_FALSE(description.alphaToCoverage);
    EXPECT_EQ(description.cull, CullMode::Back);
    EXPECT_EQ(description.frontFace, FrontFace::CounterClockwise);
    EXPECT_TRUE(description.depth);
    EXPECT_TRUE(description.depthTest);
    EXPECT_EQ(description.depthWrite, std::nullopt);
}

TEST_F(MultisampledMaterialStoreTest, PipelinesBlendConstantsCoverageAndDepthWriteFollowTheMaterialsBlend)
{
    struct Case
    {
        const char *name;
        MaterialBlend blend;
        bool alphaToCoverage;
        float cutoff;
        BlendMode wantBlend;
        std::vector<ShaderConstant> wantConstants;
        bool wantAlphaToCoverage;
        bool wantDepthWrite;
    };
    const std::array<Case, 6> cases{{
        {"Opaque", MaterialBlend::Opaque, false, 0.5f, BlendMode::Opaque, forwardConstants(0, 0.5f, 0), false, true},
        {"Masked", MaterialBlend::Masked, false, 0.5f, BlendMode::Opaque, forwardConstants(1, 0.5f, 0), false, true},
        {"Masked with alphaToCoverage", MaterialBlend::Masked, true, 0.25f, BlendMode::Opaque,
         forwardConstants(2, 0.25f, 0), true, true},
        {"Premultiplied", MaterialBlend::Premultiplied, false, 0.5f, BlendMode::Premultiplied,
         forwardConstants(0, 0.5f, 1), false, false},
        {"Additive", MaterialBlend::Additive, false, 0.5f, BlendMode::Additive, forwardConstants(0, 0.5f, 1), false,
         false},
        {"Multiply", MaterialBlend::Multiply, false, 0.5f, BlendMode::Multiply, forwardConstants(0, 0.5f, 0), false,
         false},
    }};
    MaterialStore store = makeStore();
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.name);
        MaterialDescription description = plain();
        description.blend = c.blend;
        description.alphaToCoverage = c.alphaToCoverage;
        description.cutoff = c.cutoff;
        const GraphicsPipelineDescription pipeline = pipelineFor(forwarding, store, description);
        EXPECT_EQ(pipeline.blend, c.wantBlend);
        EXPECT_EQ(pipeline.fragment.constants, c.wantConstants);
        EXPECT_EQ(pipeline.alphaToCoverage, c.wantAlphaToCoverage);
        EXPECT_EQ(pipeline.depth, (DepthState{true, c.wantDepthWrite, CompareOp::Greater}));
    }
}

TEST_F(MaterialStoreTest, OnOneSampleAMaskedMaterialWithAlphaToCoverageDiscardsInstead)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.blend = MaterialBlend::Masked;
    description.alphaToCoverage = true;
    const GraphicsPipelineDescription pipeline = pipelineFor(forwarding, store, description);
    EXPECT_EQ(pipeline.fragment.constants, forwardConstants(1, 0.5f, 0));
    EXPECT_FALSE(pipeline.alphaToCoverage);
}

TEST_F(MaterialStoreTest, TheCutoffIsGivenToTheShaderWhateverTheBlendAndMayBeZeroOrOne)
{
    MaterialStore store = makeStore();
    for (const float cutoff : {0.0f, 1.0f})
    {
        MaterialDescription description = plain();
        description.cutoff = cutoff;
        EXPECT_EQ(pipelineFor(forwarding, store, description).fragment.constants, forwardConstants(0, cutoff, 0))
            << cutoff;
        for (const MaterialBlend blend : {MaterialBlend::Opaque, MaterialBlend::Masked, MaterialBlend::Premultiplied,
                                          MaterialBlend::Additive, MaterialBlend::Multiply})
        {
            SCOPED_TRACE(static_cast<int>(blend));
            description.blend = blend;
            const std::vector<ShaderConstant> constants =
                pipelineFor(forwarding, store, description).fragment.constants;
            ASSERT_EQ(constants.size(), 3u);
            EXPECT_EQ(constants[1], (ShaderConstant{1, std::bit_cast<uint32_t>(cutoff)})) << cutoff;
        }
    }
}

TEST_F(MaterialStoreTest, WithDepthTheStateFollowsDepthTestAndDepthWrite)
{
    struct Case
    {
        const char *name;
        MaterialBlend blend;
        bool depthTest;
        std::optional<bool> depthWrite;
        DepthState want;
    };
    const std::array<Case, 4> cases{{
        {"untested Opaque", MaterialBlend::Opaque, false, std::nullopt, {true, true, CompareOp::Always}},
        {"writing Premultiplied", MaterialBlend::Premultiplied, true, true, {true, true, CompareOp::Greater}},
        {"Opaque that does not write", MaterialBlend::Opaque, true, false, {true, false, CompareOp::Greater}},
        {"untested Additive", MaterialBlend::Additive, false, std::nullopt, {true, false, CompareOp::Always}},
    }};
    MaterialStore store = makeStore();
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.name);
        MaterialDescription description = plain();
        description.blend = c.blend;
        description.depthTest = c.depthTest;
        description.depthWrite = c.depthWrite;
        EXPECT_EQ(pipelineFor(forwarding, store, description).depth, c.want);
    }
}

TEST_F(MaterialStoreTest, WithoutDepthDepthTestAndDepthWriteChangeNothing)
{
    MaterialStore store = makeStore();
    for (const bool depthTest : {true, false})
    {
        for (const std::optional<bool> depthWrite : {std::optional<bool>{}, std::optional<bool>{true},
                                                     std::optional<bool>{false}})
        {
            MaterialDescription description = plain();
            description.depth = false;
            description.depthTest = depthTest;
            description.depthWrite = depthWrite;
            EXPECT_EQ(pipelineFor(forwarding, store, description).depth, DepthState{});
        }
    }
}

TEST_F(MaterialStoreTest, PipelineTakesTheDescriptionsCullAndFrontFace)
{
    MaterialStore store = makeStore();

    MaterialDescription description = plain();
    description.cull = CullMode::Front;
    description.frontFace = FrontFace::Clockwise;
    const GraphicsPipelineDescription front = pipelineFor(forwarding, store, description);
    EXPECT_EQ(front.cull, CullMode::Front);
    EXPECT_EQ(front.frontFace, FrontFace::Clockwise);

    description.cull = CullMode::None; // two-sided
    EXPECT_EQ(pipelineFor(forwarding, store, description).cull, CullMode::None);
}
