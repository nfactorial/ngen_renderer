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

        // A store whose lists 0 to 3 draw to the swap chain, to two 4-sample floating point targets that are the same,
        // and between them to a 1-sample one.
        MaterialStore makeListStore()
        {
            return MaterialStore(forwarding, Renderer::frameGroupLayout(), kPassLayout,
                                 {kSwapChain, kFloat4, kUnorm1, kFloat4});
        }

        static MaterialDescription inEveryList()
        {
            MaterialDescription description = plain();
            description.stageLists = {{0}, {1}, {2}, {3}};
            return description;
        }

        const PipelineTarget kSwapChain = SwapChainTarget{};
        const PipelineTarget kFloat4 = TextureTarget{TextureFormat::R16G16B16A16Float, 4};
        const PipelineTarget kUnorm1 = TextureTarget{TextureFormat::R8G8B8A8Unorm, 1};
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
    EXPECT_EQ(description.stageLists, std::vector<StageListId>{StageListId{0}});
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

TEST_F(MultisampledMaterialStoreTest, ADefaultDescriptionMakesOnePipelineForTheMainListAlone)
{
    MaterialStore store = makeListStore();
    const auto created = store.create(plain());
    ASSERT_TRUE(created.has_value()) << created.error().message;

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.pipelineDescriptions[0].targets, std::vector<PipelineTarget>{kSwapChain});
    ASSERT_NE(store.find(*created), nullptr);
    EXPECT_EQ(store.find(*created)->pipeline, forwarding.createdPipelines[0]);
    EXPECT_EQ(store.find(*created, StageListId{0}), store.find(*created));
    EXPECT_EQ(store.find(*created, StageListId{1}), nullptr);
    EXPECT_EQ(store.find(*created, StageListId{4}), nullptr);
}

TEST_F(MultisampledMaterialStoreTest, ListsShareOnePipelineOfEachDistinctTargetAndAnInstanceIsFoundInEveryList)
{
    MaterialStore store = makeListStore();
    MaterialDescription description = inEveryList();
    description.parameters = counting(16);
    const auto base = store.create(description);
    ASSERT_TRUE(base.has_value()) << base.error().message;
    const auto instance = store.createInstance(*base, {counting(16), {}});
    ASSERT_TRUE(instance.has_value()) << instance.error().message;

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.pipelineDescriptions[0].targets,
              (std::vector<PipelineTarget>{kSwapChain, kFloat4, kUnorm1}));
    ASSERT_EQ(forwarding.createdBindGroups.size(), 2u);
    for (uint32_t list = 0; list < 4; ++list)
    {
        SCOPED_TRACE(list);
        const std::array<MaterialHandle, 2> materials{*base, *instance};
        for (size_t i = 0; i < materials.size(); ++i)
        {
            const MaterialBinding *const binding = store.find(materials[i], StageListId{list});
            ASSERT_NE(binding, nullptr);
            EXPECT_EQ(binding->pipeline, forwarding.createdPipelines[0]);
            EXPECT_EQ(binding->group, forwarding.createdBindGroups[i]);
        }
    }
    store.destroy(*base);
    EXPECT_EQ(store.find(*base, StageListId{1}), nullptr);
}

TEST_F(MultisampledMaterialStoreTest, AMaskedMaterialWithAlphaToCoverageMakesAPipelineForEachAlphaTest)
{
    MaterialStore store = makeListStore();
    finishFrames();
    const LiveCounts before = live();
    MaterialDescription description = inEveryList();
    description.blend = MaterialBlend::Masked;
    description.alphaToCoverage = true;
    const auto base = store.create(description);
    ASSERT_TRUE(base.has_value()) << base.error().message;
    const auto instance = store.createInstance(*base, {});
    ASSERT_TRUE(instance.has_value()) << instance.error().message;

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 2u);
    const GraphicsPipelineDescription &covered = forwarding.pipelineDescriptions[0];
    EXPECT_EQ(covered.fragment.constants, forwardConstants(2, 0.5f, 0));
    EXPECT_TRUE(covered.alphaToCoverage);
    EXPECT_EQ(covered.targets, (std::vector<PipelineTarget>{kSwapChain, kFloat4}));
    const GraphicsPipelineDescription &discarding = forwarding.pipelineDescriptions[1];
    EXPECT_EQ(discarding.fragment.constants, forwardConstants(1, 0.5f, 0));
    EXPECT_FALSE(discarding.alphaToCoverage);
    EXPECT_EQ(discarding.targets, std::vector<PipelineTarget>{kUnorm1});
    EXPECT_EQ(covered.depth, (DepthState{true, true, CompareOp::Greater}));
    EXPECT_EQ(discarding.depth, (DepthState{true, true, CompareOp::Greater}));

    for (const MaterialHandle material : {*base, *instance})
    {
        for (uint32_t list = 0; list < 4; ++list)
        {
            SCOPED_TRACE(list);
            const MaterialBinding *const binding = store.find(material, StageListId{list});
            ASSERT_NE(binding, nullptr);
            EXPECT_EQ(binding->pipeline, forwarding.createdPipelines[list == 2 ? 1 : 0]);
        }
    }

    store.destroy(*base);
    forwarding.destroyed.clear();
    store.destroy(*instance);
    EXPECT_EQ(forwarding.destroyed,
              (std::vector<Destroyed>{Destroyed::Pipeline, Destroyed::Pipeline, Destroyed::Shader}));
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(MultisampledMaterialStoreTest, AMaskedMaterialWithoutAlphaToCoverageMakesOnePipelineWhateverItsTargetsSamples)
{
    MaterialStore store = makeListStore();
    MaterialDescription description = inEveryList();
    description.blend = MaterialBlend::Masked;
    const GraphicsPipelineDescription pipeline = pipelineFor(forwarding, store, description);
    EXPECT_EQ(forwarding.pipelineDescriptions.size(), 1u);
    EXPECT_EQ(pipeline.fragment.constants, forwardConstants(1, 0.5f, 0));
    EXPECT_EQ(pipeline.targets, (std::vector<PipelineTarget>{kSwapChain, kFloat4, kUnorm1}));
}

TEST_F(MultisampledMaterialStoreTest, WhenTheSecondPipelineFailsTheFirstAndTheShaderAreDestroyed)
{
    MaterialStore store = makeListStore();
    finishFrames();
    const LiveCounts before = live();
    MaterialDescription description = inEveryList();
    description.blend = MaterialBlend::Masked;
    description.alphaToCoverage = true;
    forwarding.pipelinesAllowed = 1;

    const auto failed = store.create(description);
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(failed.error().message, "createPipeline failed for the test");
    EXPECT_EQ(forwarding.createdPipelines.size(), 1u);
    EXPECT_EQ(forwarding.destroyed, (std::vector<Destroyed>{Destroyed::Pipeline, Destroyed::Shader}));
    EXPECT_EQ(store.size(), 0u);
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(MaterialStoreTest, AlphaToCoverageFollowsTheSamplesOfATextureTargetNotTheDevices)
{
    const PipelineTarget multisampled = TextureTarget{TextureFormat::R8G8B8A8Unorm, 4};
    MaterialStore store(forwarding, Renderer::frameGroupLayout(), kPassLayout, {SwapChainTarget{}, multisampled});
    MaterialDescription description = plain();
    description.blend = MaterialBlend::Masked;
    description.alphaToCoverage = true;
    description.stageLists = {{1}};
    const auto created = store.create(description);
    ASSERT_TRUE(created.has_value()) << created.error().message;

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.pipelineDescriptions[0].fragment.constants, forwardConstants(2, 0.5f, 0));
    EXPECT_TRUE(forwarding.pipelineDescriptions[0].alphaToCoverage);
    EXPECT_EQ(forwarding.pipelineDescriptions[0].targets, std::vector<PipelineTarget>{multisampled});
    EXPECT_EQ(store.find(*created), nullptr);
    ASSERT_NE(store.find(*created, StageListId{1}), nullptr);
    EXPECT_EQ(store.find(*created, StageListId{1})->pipeline, forwarding.createdPipelines[0]);
}

TEST_F(MultisampledMaterialStoreTest, CreateRejectsBadStageListsNamingThemAndCreatesNothing)
{
    MaterialStore store = makeListStore();
    const LiveCounts before = live();
    struct Case
    {
        const char *what;
        std::vector<StageListId> stageLists;
    };
    const std::array<Case, 3> cases{{
        {"empty", {}},
        {"list 1 twice", {{1}, {0}, {1}}},
        {"list 4", {{0}, {4}}},
    }};
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.what);
        MaterialDescription description = plain();
        description.stageLists = c.stageLists;
        const auto created = store.create(description);
        ASSERT_FALSE(created.has_value());
        EXPECT_EQ(created.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(created.error().message.starts_with("create:")) << created.error().message;
        EXPECT_TRUE(mentions(created.error(), "stageLists")) << created.error().message;
    }
    EXPECT_EQ(live(), before);
    EXPECT_EQ(store.size(), 0u);
    EXPECT_TRUE(forwarding.createdPipelines.empty());
}

TEST_F(MaterialStoreTest, AStoreGivenNoTargetsDrawsToTheSwapChainAlone)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    EXPECT_EQ(pipelineFor(forwarding, store, description).targets,
              std::vector<PipelineTarget>{PipelineTarget{SwapChainTarget{}}});

    description.stageLists = {{1}};
    const auto refused = store.create(description);
    ASSERT_FALSE(refused.has_value());
    EXPECT_TRUE(mentions(refused.error(), "stageLists")) << refused.error().message;
}
