// Spec: material-store. Behaviour changes go through it.
#include "material_test_fixture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // Other SPIR-V than the fixture's, to the store: the FakeDevice does not read it.
    const std::array<std::byte, 8> kOtherSpirv{};

    // Field by field, because the RHI's description has no comparison.
    void expectSamePipelineButForTheShader(const GraphicsPipelineDescription &replaced,
                                           const GraphicsPipelineDescription &original)
    {
        EXPECT_NE(replaced.vertex.shader, original.vertex.shader);
        EXPECT_EQ(replaced.fragment.shader, replaced.vertex.shader);
        EXPECT_EQ(replaced.vertex.entryPoint, original.vertex.entryPoint);
        EXPECT_EQ(replaced.fragment.entryPoint, original.fragment.entryPoint);
        EXPECT_EQ(replaced.vertex.constants, original.vertex.constants);
        EXPECT_EQ(replaced.fragment.constants, original.fragment.constants);
        ASSERT_EQ(replaced.bindings.size(), original.bindings.size());
        for (size_t i = 0; i < original.bindings.size(); ++i)
        {
            EXPECT_EQ(replaced.bindings[i].binding, original.bindings[i].binding);
            EXPECT_EQ(replaced.bindings[i].stride, original.bindings[i].stride);
            EXPECT_EQ(replaced.bindings[i].perInstance, original.bindings[i].perInstance);
        }
        ASSERT_EQ(replaced.attributes.size(), original.attributes.size());
        for (size_t i = 0; i < original.attributes.size(); ++i)
        {
            EXPECT_EQ(replaced.attributes[i].location, original.attributes[i].location);
            EXPECT_EQ(replaced.attributes[i].binding, original.attributes[i].binding);
            EXPECT_EQ(replaced.attributes[i].format, original.attributes[i].format);
            EXPECT_EQ(replaced.attributes[i].offset, original.attributes[i].offset);
        }
        EXPECT_EQ(replaced.topology, original.topology);
        EXPECT_EQ(replaced.cull, original.cull);
        EXPECT_EQ(replaced.frontFace, original.frontFace);
        EXPECT_EQ(replaced.polygonMode, original.polygonMode);
        EXPECT_EQ(replaced.blend, original.blend);
        EXPECT_EQ(replaced.alphaToCoverage, original.alphaToCoverage);
        EXPECT_EQ(replaced.groups, original.groups);
        EXPECT_EQ(replaced.pushConstantSize, original.pushConstantSize);
        EXPECT_EQ(replaced.depth, original.depth);
        EXPECT_EQ(replaced.targets, original.targets);
    }

    // A store whose lists 0 to 3 draw to the swap chain, to two 4-sample floating point targets that are the same, and
    // between them to a 1-sample one, on a device of 4 samples.
    class MaterialReplacementListTest : public MaterialStoreTest
    {
    protected:
        MaterialReplacementListTest() : MaterialStoreTest(4) {}

        MaterialStore makeListStore()
        {
            const PipelineTarget float4 = TextureTarget{TextureFormat::R16G16B16A16Float, 4};
            return MaterialStore(forwarding, Renderer::frameGroupLayout(), kPassLayout,
                                 {SwapChainTarget{}, float4, TextureTarget{TextureFormat::R8G8B8A8Unorm, 1}, float4});
        }

        // Drawn with two pipelines: one for lists 0, 1 and 3, another for list 2.
        static MaterialDescription twoPipelines()
        {
            MaterialDescription description = plain();
            description.blend = MaterialBlend::Masked;
            description.alphaToCoverage = true;
            description.stageLists = {{0}, {1}, {2}, {3}};
            return description;
        }
    };
} // namespace

TEST_F(MaterialStoreTest, ReplacingABasesShaderGivesItAndItsInstancesOneNewPipelineAndKeepsTheirGroups)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    description.cull = CullMode::Front;
    description.vertexLayout = VertexLayout::TwoUvSets;
    const MaterialHandle base = store.create(description).value();
    const MaterialHandle first = store.createInstance(base, {counting(16), pair(t, s)}).value();
    const MaterialHandle second = store.createInstance(base, {counting(16), pair(t, s)}).value();
    finishFrames();
    const LiveCounts before = live();
    const std::array<MaterialHandle, 3> materials{base, first, second};
    const PipelineHandle old = store.find(base)->pipeline;
    const size_t writes = forwarding.bufferWrites.size();

    const auto replaced = store.replaceShader(base, kOtherSpirv);
    ASSERT_TRUE(replaced.has_value()) << replaced.error().message;

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 2u);
    expectSamePipelineButForTheShader(forwarding.pipelineDescriptions[1], forwarding.pipelineDescriptions[0]);
    const PipelineHandle made = forwarding.createdPipelines[1];
    EXPECT_NE(made, old);
    for (size_t i = 0; i < materials.size(); ++i)
    {
        SCOPED_TRACE(i);
        const MaterialBinding *const binding = store.find(materials[i]);
        ASSERT_NE(binding, nullptr);
        EXPECT_EQ(binding->pipeline, made);
        EXPECT_EQ(binding->group, forwarding.createdBindGroups[i]);
        EXPECT_EQ(binding->vertexLayout, VertexLayout::TwoUvSets);
    }
    EXPECT_EQ(forwarding.createdBindGroups.size(), 3u);
    EXPECT_EQ(forwarding.bufferWrites.size(), writes);
    EXPECT_EQ(store.size(), 3u);
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(MaterialStoreTest, ReplacingAnInstancesShaderAfterItsBaseWasDestroyedGivesEveryInstanceLeftTheNewPipeline)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    const MaterialHandle base = store.create(description).value();
    const MaterialHandle first = store.createInstance(base, {counting(16), {}}).value();
    const MaterialHandle second = store.createInstance(base, {counting(16), {}}).value();
    store.destroy(base);

    ASSERT_TRUE(store.replaceShader(second, kOtherSpirv).has_value());

    ASSERT_EQ(forwarding.createdPipelines.size(), 2u);
    for (const MaterialHandle material : {first, second})
    {
        ASSERT_NE(store.find(material), nullptr);
        EXPECT_EQ(store.find(material)->pipeline, forwarding.createdPipelines[1]);
    }
    EXPECT_EQ(store.find(base), nullptr);
    EXPECT_FALSE(store.contains(base));
}

TEST_F(MaterialStoreTest, ReplacingAShaderLeavesAMaterialThatTookADestroyedInstancesSlotAsItWas)
{
    MaterialStore store = makeStore();
    const MaterialHandle base = store.create(plain()).value();
    const MaterialHandle instance = store.createInstance(base, {}).value();
    store.destroy(instance);
    const MaterialHandle unrelated = store.create(plain()).value();
    ASSERT_EQ(unrelated.index, instance.index);
    const PipelineHandle its = store.find(unrelated)->pipeline;

    ASSERT_TRUE(store.replaceShader(base, kOtherSpirv).has_value());

    EXPECT_EQ(store.find(unrelated)->pipeline, its);
    EXPECT_NE(store.find(base)->pipeline, its);
}

TEST_F(MaterialStoreTest, AfterAReplacementNewInstancesAndLaterReplacementsAndDestroysUseTheNewShader)
{
    MaterialStore store = makeStore();
    finishFrames();
    const LiveCounts before = live();
    const MaterialHandle base = store.create(plain()).value();
    ASSERT_TRUE(store.replaceShader(base, kOtherSpirv).has_value());

    const MaterialHandle instance = store.createInstance(base, {}).value();
    EXPECT_EQ(store.find(instance)->pipeline, forwarding.createdPipelines[1]);

    ASSERT_TRUE(store.replaceShader(instance, kSpirv).has_value());
    EXPECT_EQ(store.find(base)->pipeline, forwarding.createdPipelines[2]);
    EXPECT_EQ(store.find(instance)->pipeline, forwarding.createdPipelines[2]);

    store.destroy(base);
    forwarding.destroyed.clear();
    store.destroy(instance);
    EXPECT_EQ(forwarding.destroyed, (std::vector<Destroyed>{Destroyed::Pipeline, Destroyed::Shader}));
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(MaterialReplacementListTest, AMaskedMaterialWithAlphaToCoverageGetsBothPipelinesAgainForTheSameLists)
{
    MaterialStore store = makeListStore();
    const MaterialHandle material = store.create(twoPipelines()).value();
    forwarding.destroyed.clear();

    const auto replaced = store.replaceShader(material, kOtherSpirv);
    ASSERT_TRUE(replaced.has_value()) << replaced.error().message;

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 4u);
    for (size_t i = 0; i < 2; ++i)
    {
        SCOPED_TRACE(i);
        const GraphicsPipelineDescription &made = forwarding.pipelineDescriptions[i + 2];
        const GraphicsPipelineDescription &original = forwarding.pipelineDescriptions[i];
        expectSamePipelineButForTheShader(made, original);
    }
    for (uint32_t list = 0; list < 4; ++list)
    {
        SCOPED_TRACE(list);
        const MaterialBinding *const binding = store.find(material, StageListId{list});
        ASSERT_NE(binding, nullptr);
        EXPECT_EQ(binding->pipeline, forwarding.createdPipelines[list == 2 ? 3 : 2]);
    }
    EXPECT_EQ(forwarding.destroyed,
              (std::vector<Destroyed>{Destroyed::Pipeline, Destroyed::Pipeline, Destroyed::Shader}));
}

TEST_F(MaterialReplacementListTest, AListTheMaterialDoesNotNameStaysUnfoundAfterItsShaderIsReplaced)
{
    MaterialStore store = makeListStore();
    MaterialDescription description = plain();
    description.stageLists = {{1}};
    const MaterialHandle material = store.create(description).value();

    ASSERT_TRUE(store.replaceShader(material, kOtherSpirv).has_value());

    EXPECT_EQ(store.find(material, StageListId{0}), nullptr);
    ASSERT_NE(store.find(material, StageListId{1}), nullptr);
    EXPECT_EQ(store.find(material, StageListId{1})->pipeline, forwarding.createdPipelines[1]);
}

TEST_F(MaterialStoreTest, TheOldPipelineAndShaderLiveWhileAFrameBegunBeforeTheReplacementIsUnfinished)
{
    MaterialStore store = makeStore();
    const MaterialHandle material = store.create(plain()).value();
    const LiveCounts created = live();
    runFrame();

    ASSERT_TRUE(store.replaceShader(material, kOtherSpirv).has_value());

    EXPECT_EQ(device.livePipelines(), created.pipelines + 1);
    EXPECT_EQ(device.liveShaders(), created.shaders + 1);
    finishFrames();
    EXPECT_EQ(live(), created);
}

TEST_F(MaterialReplacementListTest, AFailedReplacementReturnsTheDevicesErrorAndKeepsTheOldPipelines)
{
    MaterialStore store = makeListStore();
    const MaterialHandle material = store.create(twoPipelines()).value();
    const MaterialHandle instance = store.createInstance(material, {}).value();
    finishFrames();
    const LiveCounts before = live();

    struct Case
    {
        const char *what;
        bool failShader;
        // How many more pipelines the device creates before failing.
        size_t pipelines;
        std::string error;
    };
    const std::array<Case, 3> cases{{
        {"the shader", true, 2, "createShader failed for the test"},
        {"the first pipeline", false, 0, "createPipeline failed for the test"},
        {"the second pipeline", false, 1, "createPipeline failed for the test"},
    }};
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.what);
        forwarding.failCreateShader = c.failShader;
        forwarding.pipelinesAllowed = forwarding.createdPipelines.size() + c.pipelines;

        const auto replaced = store.replaceShader(material, kOtherSpirv);

        ASSERT_FALSE(replaced.has_value());
        EXPECT_EQ(replaced.error().code, ngen::ErrorCode::DeviceLost);
        EXPECT_EQ(replaced.error().message, c.error);
        for (const MaterialHandle sharing : {material, instance})
        {
            for (uint32_t list = 0; list < 4; ++list)
            {
                SCOPED_TRACE(list);
                ASSERT_NE(store.find(sharing, StageListId{list}), nullptr);
                EXPECT_EQ(store.find(sharing, StageListId{list})->pipeline,
                          forwarding.createdPipelines[list == 2 ? 1 : 0]);
            }
        }
        finishFrames();
        EXPECT_EQ(live(), before);
    }
}

TEST_F(MaterialStoreTest, ReplaceShaderRejectsADeadMaterialOrBadSpirvNamingItAndCreatesNothing)
{
    MaterialStore store = makeStore();
    const MaterialHandle material = store.create(plain()).value();
    const MaterialHandle destroyed = store.create(plain()).value();
    store.destroy(destroyed);
    finishFrames();
    const LiveCounts before = live();
    const std::array<std::byte, 6> six{};

    struct Case
    {
        const char *what;
        MaterialHandle material;
        std::span<const std::byte> spirv;
        std::string named;
    };
    const std::array<Case, 4> cases{{
        {"null handle", {}, kOtherSpirv, "material"},
        {"destroyed handle", destroyed, kOtherSpirv, "material"},
        {"empty spirv", material, {}, "spirv"},
        {"6 bytes of spirv", material, six, "spirv"},
    }};
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.what);
        const auto replaced = store.replaceShader(c.material, c.spirv);
        ASSERT_FALSE(replaced.has_value());
        EXPECT_EQ(replaced.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(replaced.error().message.starts_with("replaceShader:")) << replaced.error().message;
        EXPECT_TRUE(mentions(replaced.error(), c.named)) << replaced.error().message;
    }
    EXPECT_EQ(live(), before);
    EXPECT_EQ(forwarding.createdPipelines.size(), 2u);
}

TEST_F(MaterialReplacementListTest, ContainsIsTrueForALiveMaterialWhateverListsItNamesAndFalseOtherwise)
{
    MaterialStore store = makeListStore();
    MaterialDescription description = plain();
    description.stageLists = {{1}};
    const MaterialHandle material = store.create(description).value();

    EXPECT_TRUE(store.contains(material));
    EXPECT_FALSE(store.contains(MaterialHandle{}));

    const MaterialStore moved = std::move(store);
    EXPECT_FALSE(store.contains(material));
    EXPECT_TRUE(moved.contains(material));

    MaterialStore other = makeListStore();
    const MaterialHandle gone = other.create(description).value();
    other.destroy(gone);
    EXPECT_FALSE(other.contains(gone));
}
