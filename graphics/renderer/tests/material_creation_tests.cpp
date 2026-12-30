// Spec: material-store. Behaviour changes go through it.
#include "material_test_fixture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // `count` texture and sampler pairs, each texture ahead of its sampler.
    std::vector<MaterialResource> pairs(const size_t count, const TextureHandle texture, const SamplerHandle sampler)
    {
        std::vector<MaterialResource> resources;
        for (size_t i = 0; i < count; ++i)
        {
            resources.push_back({{texture}});
            resources.push_back({{sampler}});
        }
        return resources;
    }
} // namespace

TEST_F(MaterialStoreTest, CreateWithParametersAndATextureMakesItsShaderPipelinePageAndGroup)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    const LiveCounts before = live();

    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const auto created = store.create(description);
    ASSERT_TRUE(created.has_value()) << created.error().message;

    EXPECT_EQ(live(), (LiveCounts{before.shaders + 1, before.pipelines + 1, before.buffers + 1, before.groups + 1}));
    EXPECT_EQ(store.size(), 1u);

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 1u);
    const GraphicsPipelineDescription &pipeline = forwarding.pipelineDescriptions[0];
    EXPECT_FALSE(pipeline.vertex.shader.isNull());
    EXPECT_EQ(pipeline.vertex.entryPoint, "vertexMain");
    EXPECT_EQ(pipeline.fragment.shader, pipeline.vertex.shader);
    EXPECT_EQ(pipeline.fragment.entryPoint, "fragmentMain");
    ASSERT_EQ(pipeline.bindings.size(), 1u);
    EXPECT_EQ(pipeline.bindings[0].binding, 0u);
    EXPECT_EQ(pipeline.bindings[0].stride, 48u);
    EXPECT_FALSE(pipeline.bindings[0].perInstance);
    const std::array<VertexAttribute, 5> attributes{{
        {0, 0, Format::R32G32B32Float, 0},
        {1, 0, Format::R32G32B32Float, 12},
        {2, 0, Format::R32G32B32A32Float, 24},
        {3, 0, Format::R32G32Float, 40},
        {4, 0, Format::R32G32Float, 40},
    }};
    ASSERT_EQ(pipeline.attributes.size(), attributes.size());
    for (size_t i = 0; i < attributes.size(); ++i)
    {
        EXPECT_EQ(pipeline.attributes[i].location, attributes[i].location) << "attribute " << i;
        EXPECT_EQ(pipeline.attributes[i].binding, attributes[i].binding) << "attribute " << i;
        EXPECT_EQ(pipeline.attributes[i].format, attributes[i].format) << "attribute " << i;
        EXPECT_EQ(pipeline.attributes[i].offset, attributes[i].offset) << "attribute " << i;
    }
    EXPECT_EQ(pipeline.topology, Topology::TriangleList);
    EXPECT_EQ(pipeline.cull, CullMode::Back);
    EXPECT_EQ(pipeline.frontFace, FrontFace::CounterClockwise);
    EXPECT_EQ(pipeline.blend, BlendMode::Opaque);
    EXPECT_FALSE(pipeline.alphaToCoverage);
    EXPECT_TRUE(pipeline.vertex.constants.empty());
    EXPECT_EQ(pipeline.fragment.constants, forwardConstants(0, 0.5f, 0)); // the shader's defaults
    const BindGroupLayout materialLayout{
        {{0, BindingKind::UniformBuffer}, {1, BindingKind::SampledTexture}, {2, BindingKind::Sampler}}};
    EXPECT_EQ(pipeline.groups[static_cast<size_t>(BindingSlot::Frame)], Renderer::frameGroupLayout());
    EXPECT_EQ(pipeline.groups[static_cast<size_t>(BindingSlot::Pass)], kPassLayout);
    EXPECT_EQ(pipeline.groups[static_cast<size_t>(BindingSlot::Material)], materialLayout);
    EXPECT_EQ(pipeline.pushConstantSize, 112u);
    EXPECT_EQ(pipeline.depth, (DepthState{true, true, CompareOp::Greater}));

    ASSERT_EQ(forwarding.bufferDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 65536u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].usage, BufferUsage::Uniform);
    ASSERT_EQ(forwarding.bufferWrites.size(), 1u);
    EXPECT_EQ(forwarding.bufferWrites[0], counting(16));
    EXPECT_EQ(forwarding.bufferWriteOffsets[0], 0u);

    // The FakeDevice accepted entry 0 only as a live buffer with Uniform usage, and the page is the only one.
    ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 1u);
    const BindGroupDescription &group = forwarding.bindGroupDescriptions[0];
    EXPECT_EQ(group.layout, materialLayout);
    ASSERT_EQ(group.entries.size(), 3u);
    EXPECT_EQ(group.entries[0].binding, 0u);
    const BufferRange first = parameterRange(group);
    EXPECT_FALSE(first.buffer.isNull());
    EXPECT_EQ(first.offset, 0u);
    EXPECT_EQ(first.size, 16u);
    EXPECT_EQ(group.entries[1].binding, 1u);
    ASSERT_TRUE(std::holds_alternative<TextureHandle>(group.entries[1].resource));
    EXPECT_EQ(std::get<TextureHandle>(group.entries[1].resource), t);
    EXPECT_EQ(group.entries[2].binding, 2u);
    ASSERT_TRUE(std::holds_alternative<SamplerHandle>(group.entries[2].resource));
    EXPECT_EQ(std::get<SamplerHandle>(group.entries[2].resource), s);

    const MaterialBinding *const binding = store.find(*created);
    ASSERT_NE(binding, nullptr);
    ASSERT_EQ(forwarding.createdPipelines.size(), 1u);
    EXPECT_EQ(binding->pipeline, forwarding.createdPipelines[0]);
    ASSERT_EQ(forwarding.createdBindGroups.size(), 1u);
    EXPECT_EQ(binding->group, forwarding.createdBindGroups[0]);

    // A second such material shares the page.
    ASSERT_TRUE(store.create(description).has_value());
    EXPECT_EQ(forwarding.bufferDescriptions.size(), 1u);
    EXPECT_EQ(live().buffers, before.buffers + 1);
    ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 2u);
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions[1]), (BufferRange{first.buffer, 256, 16}));
    ASSERT_EQ(forwarding.bufferWriteOffsets.size(), 2u);
    EXPECT_EQ(forwarding.bufferWriteOffsets[1], 256u);
}

TEST_F(MaterialStoreTest, CreateWithNoParametersOrResourcesMakesNoBufferOrGroup)
{
    MaterialStore store = makeStore();
    const LiveCounts before = live();

    const auto created = store.create(plain());
    ASSERT_TRUE(created.has_value()) << created.error().message;

    EXPECT_EQ(live(), (LiveCounts{before.shaders + 1, before.pipelines + 1, before.buffers, before.groups}));
    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 1u);
    EXPECT_TRUE(forwarding.pipelineDescriptions[0].groups[static_cast<size_t>(BindingSlot::Material)].bindings.empty());
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_TRUE(forwarding.bindGroupDescriptions.empty());

    const MaterialBinding *const binding = store.find(*created);
    ASSERT_NE(binding, nullptr);
    EXPECT_EQ(binding->pipeline, forwarding.createdPipelines[0]);
    EXPECT_TRUE(binding->group.isNull());
}

TEST_F(MaterialStoreTest, CreateWithTexturesAndNoParametersMakesAGroupOfTheTexturesAlone)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();

    MaterialDescription description = plain();
    description.resources = pair(t, s);
    const auto created = store.create(description);
    ASSERT_TRUE(created.has_value()) << created.error().message;

    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 1u);
    const BindGroupDescription &group = forwarding.bindGroupDescriptions[0];
    EXPECT_EQ(group.layout, (BindGroupLayout{{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}}));
    ASSERT_EQ(group.entries.size(), 2u);
    EXPECT_EQ(group.entries[0].binding, 0u);
    EXPECT_EQ(std::get<TextureHandle>(group.entries[0].resource), t);
    EXPECT_EQ(group.entries[1].binding, 1u);
    EXPECT_EQ(std::get<SamplerHandle>(group.entries[1].resource), s);
    EXPECT_EQ(store.find(*created)->group, forwarding.createdBindGroups[0]);
}

TEST_F(MaterialStoreTest, CreateRejectsABadDescriptionNamingTheFieldAndCreatesNothing)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    const std::array<std::byte, 6> unaligned{};

    struct Case
    {
        const char *what;
        MaterialDescription description;
        const char *field;
    };
    std::vector<Case> cases;
    cases.push_back({"empty spirv", MaterialDescription{}, "spirv"});
    cases.push_back({"spirv of 6 bytes", plain(), "spirv"});
    cases.back().description.spirv = unaligned;
    cases.push_back({"12 parameter bytes", plain(), "parameters"});
    cases.back().description.parameters = counting(12);
    cases.push_back({"16400 parameter bytes", plain(), "parameters"});
    cases.back().description.parameters = counting(16400);
    cases.push_back({"a resource with no elements", plain(), "create: resources[0] has no elements"});
    cases.back().description.resources = {MaterialResource{}};
    cases.push_back({"a resource mixing a texture and a sampler", plain(), "create: resources[0]"});
    cases.back().description.resources = {{{t, s}}};
    cases.push_back({"a sampler with a dimension", plain(), "create: resources[0]"});
    cases.back().description.resources = {{{s}, TextureDimension::Texture3D}};
    cases.push_back({"a third resource with no elements", plain(), "create: resources[2] has no elements"});
    cases.back().description.resources = {{{t}}, {{s}}, {}};
    for (const float cutoff : {-0.1f, 1.1f, std::numeric_limits<float>::quiet_NaN()})
    {
        cases.push_back({"a cutoff outside 0 to 1", plain(), "cutoff"});
        cases.back().description.cutoff = cutoff;
    }
    for (const MaterialBlend blend : {MaterialBlend::Opaque, MaterialBlend::Premultiplied, MaterialBlend::Additive,
                                      MaterialBlend::Multiply})
    {
        cases.push_back({"alphaToCoverage without Masked", plain(), "alphaToCoverage"});
        cases.back().description.blend = blend;
        cases.back().description.alphaToCoverage = true;
    }

    MaterialStore store = makeStore();
    const LiveCounts before = live();
    for (const Case &c : cases)
    {
        const auto created = store.create(c.description);
        ASSERT_FALSE(created.has_value()) << c.what;
        EXPECT_EQ(created.error().code, ngen::ErrorCode::InvalidArgument) << c.what;
        EXPECT_TRUE(mentions(created.error(), c.field)) << c.what << ": " << created.error().message;
    }
    EXPECT_EQ(live(), before);
    EXPECT_EQ(store.size(), 0u);
    EXPECT_TRUE(forwarding.pipelineDescriptions.empty());
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
}

TEST_F(MaterialStoreTest, CreateAcceptsTheLargestParameterBlockAndSixteenTexturesAndSamplers)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();

    MaterialDescription largest = plain();
    largest.parameters = counting(16384);
    EXPECT_TRUE(store.create(largest).has_value());

    MaterialDescription sixteen = plain();
    sixteen.parameters = counting(16);
    sixteen.resources = pairs(16, t, s);
    const auto created = store.create(sixteen);
    ASSERT_TRUE(created.has_value()) << created.error().message;

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 2u);
    const BindGroupLayout &layout =
        forwarding.pipelineDescriptions[1].groups[static_cast<size_t>(BindingSlot::Material)];
    EXPECT_EQ(layout.bindings.size(), 33u);
    EXPECT_EQ(layout, MaterialStore::groupLayout(sixteen));
    EXPECT_EQ(store.size(), 2u);

    MaterialDescription noValues = plain();
    noValues.resources = pairs(16, t, s);
    ASSERT_TRUE(store.create(noValues).has_value());
    const BindGroupLayout &noValuesLayout =
        forwarding.pipelineDescriptions.back().groups[static_cast<size_t>(BindingSlot::Material)];
    ASSERT_EQ(noValuesLayout.bindings.size(), 32u);
    for (uint32_t i = 0; i < 32; ++i)
    {
        EXPECT_EQ(noValuesLayout.bindings[i].binding, i);
    }
}

TEST_F(MaterialStoreTest, ASeventeenthTextureReturnsTheDevicesErrorAndLeavesNothingOfTheMaterial)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    finishFrames();
    const LiveCounts before = live();

    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pairs(16, t, s);
    description.resources.push_back({{t}});
    const auto created = store.create(description);
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(created.error(), "SampledTexture")) << created.error().message;
    EXPECT_EQ(store.size(), 0u);
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(MaterialStoreTest, EveryKindOfResourceIsBoundAtItsFieldsBindingElementByElement)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const TextureHandle u = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    const BufferHandle storage = device.createBuffer(BufferDescription{512, BufferUsage::Storage}).value();
    const BufferHandle texels = device.createBuffer(BufferDescription{64, BufferUsage::Texel}).value();
    const BufferRange r{storage, 256, 64};
    const TexelBuffer x{{texels, 0, 64}, TexelFormat::R32G32B32A32Float};
    MaterialStore store = makeStore();

    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = {{{t, u}}, {{s}}, {{r}}, {{x}}};
    const auto created = store.create(description);
    ASSERT_TRUE(created.has_value()) << created.error().message;

    const BindGroupLayout layout{{{0, BindingKind::UniformBuffer},
                                  {1, BindingKind::SampledTexture, 2},
                                  {2, BindingKind::Sampler},
                                  {3, BindingKind::StorageBuffer},
                                  {4, BindingKind::TexelBuffer}}};
    EXPECT_EQ(forwarding.lastPipeline->groups[static_cast<size_t>(BindingSlot::Material)], layout);
    ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 1u);
    const BindGroupDescription &group = forwarding.bindGroupDescriptions[0];
    EXPECT_EQ(group.layout, layout);
    ASSERT_EQ(group.entries.size(), 6u);
    EXPECT_EQ(parameterRange(group).size, 16u);
    const std::array<BindGroupEntry, 5> want{{{1, t, 0}, {1, u, 1}, {2, s, 0}, {3, r, 0}, {4, x, 0}}};
    for (size_t i = 0; i < want.size(); ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(group.entries[i + 1].binding, want[i].binding);
        EXPECT_EQ(group.entries[i + 1].resource, want[i].resource);
        EXPECT_EQ(group.entries[i + 1].element, want[i].element);
    }

    // An instance's resources must give the same layout, and pass create's checks.
    struct Case
    {
        const char *what;
        std::vector<MaterialResource> resources;
    };
    const std::array<Case, 5> cases{{
        {"one element of two", {{{t}}, {{s}}, {{r}}, {{x}}}},
        {"another kind", {{{t, u}}, {{s}}, {{x}}, {{x}}}},
        {"another dimension", {{{t, u}, TextureDimension::Texture3D}, {{s}}, {{r}}, {{x}}}},
        {"one resource more", {{{t, u}}, {{s}}, {{r}}, {{x}}, {{s}}}},
        {"no elements", {{{t, u}}, {}, {{r}}, {{x}}}},
    }};
    const LiveCounts before = live();
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.what);
        const auto instance = store.createInstance(*created, {counting(16), c.resources});
        ASSERT_FALSE(instance.has_value());
        EXPECT_EQ(instance.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(instance.error().message.starts_with("createInstance:")) << instance.error().message;
        EXPECT_TRUE(mentions(instance.error(), "resources")) << instance.error().message;
    }
    EXPECT_EQ(live(), before);
    EXPECT_EQ(store.size(), 1u);

    // A whole buffer is a StorageBuffer as a range is.
    EXPECT_TRUE(store.createInstance(*created, {counting(16), {{{u, t}}, {{s}}, {{storage}}, {{x}}}}).has_value());
}

TEST(MaterialStoreGroupLayoutTest, HoldsTheParameterBlockThenABindingForEachResource)
{
    MaterialDescription description;
    description.parameters = counting(32);
    description.resources = pairs(2, TextureHandle{}, SamplerHandle{});
    EXPECT_EQ(MaterialStore::groupLayout(description),
              (BindGroupLayout{{{0, BindingKind::UniformBuffer},
                                {1, BindingKind::SampledTexture},
                                {2, BindingKind::Sampler},
                                {3, BindingKind::SampledTexture},
                                {4, BindingKind::Sampler}}}));

    description.parameters.clear();
    EXPECT_EQ(MaterialStore::groupLayout(description),
              (BindGroupLayout{{{0, BindingKind::SampledTexture},
                                {1, BindingKind::Sampler},
                                {2, BindingKind::SampledTexture},
                                {3, BindingKind::Sampler}}}));

    description.resources = {{{TextureHandle{}, TextureHandle{}, TextureHandle{}}, TextureDimension::TextureCube},
                             {{BufferHandle{}}}};
    EXPECT_EQ(MaterialStore::groupLayout(description),
              (BindGroupLayout{{{0, BindingKind::SampledTexture, 3, TextureDimension::TextureCube},
                                {1, BindingKind::StorageBuffer}}}));

    description.resources.clear();
    EXPECT_TRUE(MaterialStore::groupLayout(description).bindings.empty());

    description.resources = pairs(16, TextureHandle{}, SamplerHandle{});
    const BindGroupLayout sixteen = MaterialStore::groupLayout(description);
    ASSERT_EQ(sixteen.bindings.size(), 32u);
    EXPECT_EQ(sixteen.bindings.front(), (LayoutBinding{0, BindingKind::SampledTexture}));
    EXPECT_EQ(sixteen.bindings[30], (LayoutBinding{30, BindingKind::SampledTexture}));
    EXPECT_EQ(sixteen.bindings[31], (LayoutBinding{31, BindingKind::Sampler}));
}

TEST_F(MaterialStoreTest, CreateReturnsTheDevicesErrorAndFreesWhatItMadeWhenTheBindGroupFails)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    // A material before the failing one, so the failed one's place is not the first.
    MaterialDescription values = plain();
    values.parameters = counting(16);
    ASSERT_TRUE(store.create(values).has_value());
    device.destroy(t); // a destroyed texture makes createBindGroup fail
    runFrame();
    const LiveCounts before = live();

    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const auto created = store.create(description);
    ASSERT_FALSE(created.has_value());

    // The device's own error for that group.
    BindGroupDescription group;
    group.layout = MaterialStore::groupLayout(description);
    group.entries = {{0, device.createBuffer(BufferDescription{16, BufferUsage::Uniform}).value()}, {1, t}, {2, s}};
    const auto expected = device.createBindGroup(group);
    ASSERT_FALSE(expected.has_value());
    device.destroy(std::get<BufferHandle>(group.entries[0].resource));
    EXPECT_EQ(created.error().code, expected.error().code);
    EXPECT_EQ(created.error().message, expected.error().message);

    EXPECT_EQ(store.size(), 1u);
    finishFrames();
    EXPECT_EQ(live(), before);

    // The failed material had the place after the first one's, and the next one takes it.
    ASSERT_TRUE(store.create(values).has_value());
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 256u);
}

TEST_F(MaterialStoreTest, CreateReturnsTheDevicesErrorAndFreesWhatItMadeWhenAnyStepFails)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);

    struct Case
    {
        const char *message;
        void (*arrange)(ForwardingDevice &);
        size_t pages; // the pages the failure leaves in the store's parameter storage
    };
    const std::array<Case, 5> cases{{
        {"createShader failed for the test", [](ForwardingDevice &d) { d.failCreateShader = true; }, 0},
        {"createPipeline failed for the test", [](ForwardingDevice &d) { d.failCreatePipeline = true; }, 0},
        {"createBuffer failed for the test", [](ForwardingDevice &d) { d.failCreateBuffer = true; }, 0},
        {"writeBuffer failed for the test", [](ForwardingDevice &d) { d.failWriteBuffer = true; }, 1},
        {"createBindGroup failed for the test", [](ForwardingDevice &d) { d.bindGroupsAllowed = 0; }, 1},
    }};
    for (const Case &c : cases)
    {
        runFrame();
        const LiveCounts before = live();
        {
            ForwardingDevice failing(device);
            c.arrange(failing);
            MaterialStore store(failing, Renderer::frameGroupLayout(), kPassLayout);

            const auto created = store.create(description);
            ASSERT_FALSE(created.has_value()) << c.message;
            EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost) << c.message;
            EXPECT_EQ(created.error().message, c.message);
            EXPECT_EQ(store.size(), 0u) << c.message;

            finishFrames();
            EXPECT_EQ(live(), (LiveCounts{before.shaders, before.pipelines, before.buffers + c.pages, before.groups}))
                << c.message;

            // With the failure gone, the next material's parameters take the first place.
            failing.failCreateShader = false;
            failing.failCreatePipeline = false;
            failing.failCreateBuffer = false;
            failing.failWriteBuffer = false;
            failing.bindGroupsAllowed = SIZE_MAX;
            ASSERT_TRUE(store.create(description).has_value()) << c.message;
            EXPECT_EQ(parameterRange(failing.bindGroupDescriptions.back()).offset, 0u) << c.message;
        }
        finishFrames();
        EXPECT_EQ(live(), before) << c.message;
    }
}

TEST_F(MaterialStoreTest, FindReturnsNullForANullHandle)
{
    MaterialStore store = makeStore();
    ASSERT_TRUE(store.create(plain()).has_value());
    EXPECT_EQ(store.find(MaterialHandle{}), nullptr);
}

TEST_F(MaterialStoreTest, ATwoUvSetsMaterialsPipelineReadsUv1AfterUv0AndItsInstanceHasItsLayout)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.vertexLayout = VertexLayout::TwoUvSets;
    const auto base = store.create(description);
    ASSERT_TRUE(base.has_value()) << base.error().message;
    const auto instance = store.createInstance(*base, {});
    ASSERT_TRUE(instance.has_value()) << instance.error().message;

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 1u);
    const GraphicsPipelineDescription &pipeline = forwarding.pipelineDescriptions[0];
    ASSERT_EQ(pipeline.bindings.size(), 1u);
    EXPECT_EQ(pipeline.bindings[0].binding, 0u);
    EXPECT_EQ(pipeline.bindings[0].stride, 56u);
    ASSERT_EQ(pipeline.attributes.size(), 5u);
    for (const auto &[location, offset] : {std::pair{3u, 40u}, std::pair{4u, 48u}})
    {
        SCOPED_TRACE(::testing::Message() << "location " << location);
        EXPECT_EQ(pipeline.attributes[location].location, location);
        EXPECT_EQ(pipeline.attributes[location].binding, 0u);
        EXPECT_EQ(pipeline.attributes[location].format, Format::R32G32Float);
        EXPECT_EQ(pipeline.attributes[location].offset, offset);
    }
    ASSERT_NE(store.find(*base), nullptr);
    ASSERT_NE(store.find(*instance), nullptr);
    EXPECT_EQ(store.find(*base)->vertexLayout, VertexLayout::TwoUvSets);
    EXPECT_EQ(store.find(*instance)->vertexLayout, VertexLayout::TwoUvSets);
}

TEST_F(MaterialStoreTest, VertexLayoutIsOneUvSetUnlessSet)
{
    EXPECT_EQ(MaterialDescription{}.vertexLayout, VertexLayout::OneUvSet);
    EXPECT_EQ(MaterialBinding{}.vertexLayout, VertexLayout::OneUvSet);
    EXPECT_EQ(MeshItem{}.vertexLayout, VertexLayout::OneUvSet);

    MaterialStore store = makeStore();
    const MaterialHandle material = store.create(plain()).value();
    EXPECT_EQ(store.find(material)->vertexLayout, VertexLayout::OneUvSet);
}
