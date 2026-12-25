// Spec: material-store. Behaviour changes go through it.
#include "forwarding_device.h"

#include <ngen/renderer/material.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::platform::NativeWindow;
using ngen::platform::PixelSize;
using ngen::platform::Win32Handles;
using ngen::renderer::tests::Destroyed;
using ngen::renderer::tests::ForwardingDevice;

namespace
{
    const std::array<std::byte, 4> kSpirv{};

    // Distinct from the frame layout, so a pipeline that swapped the two would show it.
    const BindGroupLayout kPassLayout{{{0, BindingKind::UniformBuffer}, {1, BindingKind::UniformBuffer}}};

    // `count` bytes holding 0, 1, 2, ...
    std::vector<std::byte> counting(const size_t count)
    {
        std::vector<std::byte> bytes(count);
        for (size_t i = 0; i < count; ++i)
        {
            bytes[i] = static_cast<std::byte>(i);
        }
        return bytes;
    }

    // A texture and its sampler, as the two resource fields they are.
    std::vector<MaterialResource> pair(const TextureHandle texture, const SamplerHandle sampler)
    {
        return {{{texture}}, {{sampler}}};
    }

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

    bool mentions(const ngen::Error &error, const std::string &text)
    {
        return error.message.find(text) != std::string::npos;
    }

    // What the device holds, freed or not.
    struct LiveCounts
    {
        size_t shaders;
        size_t pipelines;
        size_t buffers;
        size_t groups;

        friend bool operator==(const LiveCounts &, const LiveCounts &) = default;
    };

    // The forward shader's fragment constants: alphaTest, alphaCutoff and alphaFades, at ids 0, 1 and 2.
    std::vector<ShaderConstant> forwardConstants(const uint32_t alphaTest, const float cutoff, const uint32_t fades)
    {
        return {{0, alphaTest}, {1, std::bit_cast<uint32_t>(cutoff)}, {2, fades}};
    }

    // The buffer range a group's entry 0, the parameter block, names; a null range when it names none.
    BufferRange parameterRange(const BindGroupDescription &group)
    {
        if (group.entries.empty() || group.entries[0].binding != 0 ||
            !std::holds_alternative<BufferRange>(group.entries[0].resource))
        {
            ADD_FAILURE() << "entry 0 of the group is not a buffer range";
            return {};
        }
        return std::get<BufferRange>(group.entries[0].resource);
    }

    class MaterialStoreTest : public ::testing::Test
    {
    protected:
        explicit MaterialStoreTest(const uint32_t sampleCount = 1)
            : device([this, sampleCount] {
                  DeviceDescription description;
                  description.sampleCount = sampleCount;
                  description.messageSink = [this](const Severity severity, const std::string_view text) {
                      if (severity != Severity::Info)
                      {
                          problems.emplace_back(text);
                      }
                  };
                  return FakeDevice(std::move(description));
              }()),
              forwarding(device)
        {
            EXPECT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, PixelSize{640, 480}).has_value());
        }

        // Nothing the store does should make the device report a warning or error.
        void TearDown() override
        {
            EXPECT_TRUE(problems.empty()) << (problems.empty() ? "" : problems.front());
        }

        LiveCounts live() const
        {
            return {device.liveShaders(), device.livePipelines(), device.liveBuffers(), device.liveBindGroups()};
        }

        // Ends a frame so resources destroyed now wait for it, as they would on a GPU.
        void runFrame()
        {
            ASSERT_TRUE(device.beginFrame().has_value());
            ASSERT_TRUE(device.endFrame().has_value());
        }

        // Finishes every frame, then begins and ends one, which frees what the finished frames were keeping.
        void finishFrames()
        {
            device.completeFrames();
            runFrame();
        }

        MaterialStore makeStore()
        {
            return MaterialStore(forwarding, Renderer::frameGroupLayout(), kPassLayout);
        }

        static MaterialDescription plain()
        {
            MaterialDescription description;
            description.spirv = kSpirv;
            return description;
        }

        // The pipeline the store makes for the description.
        GraphicsPipelineDescription pipelineFor(MaterialStore &store, const MaterialDescription &description)
        {
            const auto created = store.create(description);
            EXPECT_TRUE(created.has_value()) << (created.has_value() ? "" : created.error().message);
            EXPECT_TRUE(forwarding.lastPipeline.has_value());
            return forwarding.lastPipeline.value_or(GraphicsPipelineDescription{});
        }

        std::vector<std::string> problems;
        FakeDevice device;
        ForwardingDevice forwarding;
    };

    class MultisampledMaterialStoreTest : public MaterialStoreTest
    {
    protected:
        MultisampledMaterialStoreTest() : MaterialStoreTest(4) {}
    };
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
    const std::array<VertexAttribute, 4> attributes{{
        {0, 0, Format::R32G32B32Float, 0},
        {1, 0, Format::R32G32B32Float, 12},
        {2, 0, Format::R32G32B32A32Float, 24},
        {3, 0, Format::R32G32Float, 40},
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
        const GraphicsPipelineDescription pipeline = pipelineFor(store, description);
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
    const GraphicsPipelineDescription pipeline = pipelineFor(store, description);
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
        EXPECT_EQ(pipelineFor(store, description).fragment.constants, forwardConstants(0, cutoff, 0)) << cutoff;
        for (const MaterialBlend blend : {MaterialBlend::Opaque, MaterialBlend::Masked, MaterialBlend::Premultiplied,
                                          MaterialBlend::Additive, MaterialBlend::Multiply})
        {
            SCOPED_TRACE(static_cast<int>(blend));
            description.blend = blend;
            const std::vector<ShaderConstant> constants = pipelineFor(store, description).fragment.constants;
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
        EXPECT_EQ(pipelineFor(store, description).depth, c.want);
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
            EXPECT_EQ(pipelineFor(store, description).depth, DepthState{});
        }
    }
}

TEST_F(MaterialStoreTest, PipelineTakesTheDescriptionsCullAndFrontFace)
{
    MaterialStore store = makeStore();

    MaterialDescription description = plain();
    description.cull = CullMode::Front;
    description.frontFace = FrontFace::Clockwise;
    const GraphicsPipelineDescription front = pipelineFor(store, description);
    EXPECT_EQ(front.cull, CullMode::Front);
    EXPECT_EQ(front.frontFace, FrontFace::Clockwise);

    description.cull = CullMode::None; // two-sided
    EXPECT_EQ(pipelineFor(store, description).cull, CullMode::None);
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

TEST_F(MaterialStoreTest, DestroyFreesTheMaterialOnceItsFramesFinishAndIgnoresItsHandleAfterwards)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    runFrame();
    const LiveCounts before = live();

    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const MaterialHandle material = store.create(description).value();
    const LiveCounts created = live();
    EXPECT_EQ(created, (LiveCounts{before.shaders + 1, before.pipelines + 1, before.buffers + 1, before.groups + 1}));

    store.destroy(material);
    EXPECT_EQ(store.size(), 0u);
    EXPECT_EQ(store.find(material), nullptr);
    // A frame in flight may still use them, so the device keeps them until it finishes.
    EXPECT_EQ(live(), created);

    finishFrames();
    // The store keeps its page.
    const LiveCounts freed{before.shaders, before.pipelines, before.buffers + 1, before.groups};
    EXPECT_EQ(live(), freed);
    EXPECT_EQ(store.find(material), nullptr);

    store.destroy(material);
    store.destroy(MaterialHandle{});
    EXPECT_EQ(live(), freed);
    EXPECT_EQ(store.size(), 0u);
}

TEST_F(MaterialStoreTest, DestroyingAMaterialDestroysItsGroupThenPipelineThenShader)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    const MaterialHandle material = store.create(description).value();
    forwarding.destroyed.clear();

    store.destroy(material);

    EXPECT_EQ(forwarding.destroyed,
              (std::vector<Destroyed>{Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader}));
}

TEST_F(MaterialStoreTest, ADestroyedMaterialsPlaceIsTakenAgainOnceItsFramesHaveFinished)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    const MaterialHandle first = store.create(description).value();
    ASSERT_TRUE(device.beginFrame().has_value());
    store.destroy(first);

    // The frame being recorded may read the first material's parameters.
    ASSERT_TRUE(store.create(description).has_value());
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 256u);

    ASSERT_TRUE(device.endFrame().has_value());
    finishFrames();
    ASSERT_TRUE(store.create(description).has_value());
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 0u);
}

TEST_F(MaterialStoreTest, DestroyingTheStoreDestroysItsPagesAfterEveryMaterialsGroup)
{
    {
        MaterialStore store = makeStore();
        MaterialDescription description = plain();
        description.parameters = counting(16);
        ASSERT_TRUE(store.create(description).has_value());
        ASSERT_TRUE(store.create(description).has_value());
        forwarding.destroyed.clear();
    }
    EXPECT_EQ(forwarding.destroyed,
              (std::vector<Destroyed>{Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader,
                                      Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader,
                                      Destroyed::Buffer}));
}

TEST_F(MaterialStoreTest, InstancesShareTheBasesShaderAndPipelineAndHaveTheirOwnValuesAndResources)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const TextureHandle u = device.createTexture(TextureDescription{4, 4}).value();
    const TextureHandle v = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();

    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const MaterialHandle base = store.create(description).value();
    const LiveCounts before = live();

    const std::vector<std::byte> firstBytes(16, std::byte{1});
    const std::vector<std::byte> secondBytes(16, std::byte{2});
    const auto first = store.createInstance(base, {firstBytes, pair(u, s)});
    ASSERT_TRUE(first.has_value()) << first.error().message;
    const auto second = store.createInstance(base, {secondBytes, pair(v, s)});
    ASSERT_TRUE(second.has_value()) << second.error().message;

    EXPECT_EQ(live(), (LiveCounts{before.shaders, before.pipelines, before.buffers, before.groups + 2}));
    EXPECT_EQ(store.size(), 3u);
    EXPECT_EQ(forwarding.pipelineDescriptions.size(), 1u);

    const std::array<MaterialHandle, 3> materials{base, *first, *second};
    const std::array<TextureHandle, 3> textures{t, u, v};
    const std::array<std::vector<std::byte>, 3> bytes{description.parameters, firstBytes, secondBytes};
    ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 3u);
    ASSERT_EQ(forwarding.createdBindGroups.size(), 3u);
    ASSERT_EQ(forwarding.bufferWrites.size(), 3u);
    for (size_t i = 0; i < materials.size(); ++i)
    {
        SCOPED_TRACE(i);
        const MaterialBinding *const binding = store.find(materials[i]);
        ASSERT_NE(binding, nullptr);
        EXPECT_EQ(binding->pipeline, forwarding.createdPipelines[0]);
        EXPECT_EQ(binding->group, forwarding.createdBindGroups[i]);
        const BindGroupDescription &group = forwarding.bindGroupDescriptions[i];
        EXPECT_EQ(group.layout, MaterialStore::groupLayout(description));
        EXPECT_EQ(parameterRange(group).offset, i * 256);
        EXPECT_EQ(parameterRange(group).size, 16u);
        EXPECT_EQ(forwarding.bufferWriteOffsets[i], i * 256);
        EXPECT_EQ(forwarding.bufferWrites[i], bytes[i]);
        ASSERT_EQ(group.entries.size(), 3u);
        EXPECT_EQ(std::get<TextureHandle>(group.entries[1].resource), textures[i]);
        EXPECT_EQ(std::get<SamplerHandle>(group.entries[2].resource), s);
    }
    EXPECT_NE(store.find(base)->group, store.find(*first)->group);
    EXPECT_NE(store.find(base)->group, store.find(*second)->group);
    EXPECT_NE(store.find(*first)->group, store.find(*second)->group);
}

TEST_F(MaterialStoreTest, TheSharedShaderAndPipelineLiveUntilTheLastMaterialSharingThemIsDestroyed)
{
    for (const bool baseFirst : {true, false})
    {
        SCOPED_TRACE(baseFirst ? "base first" : "base last");
        MaterialStore store = makeStore();
        finishFrames();
        const LiveCounts before = live();
        MaterialDescription description = plain();
        description.parameters = counting(16);
        const MaterialHandle base = store.create(description).value();
        const MaterialHandle first = store.createInstance(base, {counting(16), {}}).value();
        const MaterialHandle second = store.createInstance(base, {counting(16), {}}).value();
        const std::array<MaterialHandle, 3> order =
            baseFirst ? std::array{base, first, second} : std::array{first, second, base};

        forwarding.destroyed.clear();
        store.destroy(order[0]);
        finishFrames();
        EXPECT_EQ(store.find(order[0]), nullptr);
        EXPECT_NE(store.find(order[1]), nullptr);
        EXPECT_NE(store.find(order[2]), nullptr);
        EXPECT_EQ(device.livePipelines(), before.pipelines + 1);
        EXPECT_EQ(device.liveShaders(), before.shaders + 1);
        EXPECT_EQ(forwarding.destroyed, std::vector<Destroyed>{Destroyed::BindGroup});

        store.destroy(order[1]);
        forwarding.destroyed.clear();
        store.destroy(order[2]);
        EXPECT_EQ(forwarding.destroyed,
                  (std::vector<Destroyed>{Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader}));
        finishFrames();
        EXPECT_EQ(store.size(), 0u);
        EXPECT_EQ(device.liveShaders(), before.shaders);
        EXPECT_EQ(device.livePipelines(), before.pipelines);
        EXPECT_EQ(device.liveBindGroups(), before.groups);
    }
}

TEST_F(MaterialStoreTest, DestroyingAMaterialReleasesItsPlaceWhileOthersStillShareItsPipeline)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    const MaterialHandle base = store.create(description).value();
    const MaterialHandle instance = store.createInstance(base, {counting(16), {}}).value();
    ASSERT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 256u);

    store.destroy(instance);
    finishFrames();
    const MaterialHandle survivor = store.createInstance(base, {counting(16), {}}).value();
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 256u);

    store.destroy(base);
    finishFrames();
    ASSERT_TRUE(store.createInstance(survivor, {counting(16), {}}).has_value());
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 0u);
}

TEST_F(MaterialStoreTest, AnInstanceOfAnInstanceWhoseBaseWasDestroyedHasTheSamePipeline)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    const MaterialHandle base = store.create(description).value();
    const PipelineHandle pipeline = store.find(base)->pipeline;
    const MaterialHandle instance = store.createInstance(base, {counting(16), {}}).value();
    store.destroy(base);
    finishFrames();

    const auto second = store.createInstance(instance, {counting(16), {}});
    ASSERT_TRUE(second.has_value()) << second.error().message;
    EXPECT_EQ(store.find(*second)->pipeline, pipeline);
    EXPECT_EQ(forwarding.createdPipelines.size(), 1u);
}

TEST_F(MaterialStoreTest, CreateInstanceRejectsABadBaseOrDescriptionNamingItAndCreatesNothing)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const MaterialHandle base = store.create(description).value();
    const MaterialHandle destroyed = store.create(plain()).value();
    store.destroy(destroyed);
    finishFrames();

    struct Case
    {
        const char *what;
        MaterialHandle base;
        MaterialInstanceDescription description;
        const char *named;
    };
    const std::array<Case, 4> cases{{
        {"null base", MaterialHandle{}, {counting(16), pair(t, s)}, "base"},
        {"destroyed base", destroyed, {counting(16), pair(t, s)}, "base"},
        {"32 bytes", base, {counting(32), pair(t, s)}, "parameters"},
        {"no resources", base, {counting(16), {}}, "resources"},
    }};
    const LiveCounts before = live();
    forwarding.forgetResourceCalls();
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.what);
        const auto created = store.createInstance(c.base, c.description);
        ASSERT_FALSE(created.has_value());
        EXPECT_EQ(created.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(created.error().message.starts_with("createInstance:")) << created.error().message;
        EXPECT_TRUE(mentions(created.error(), c.named)) << created.error().message;
    }
    EXPECT_EQ(live(), before);
    EXPECT_EQ(store.size(), 1u);
    EXPECT_TRUE(forwarding.bufferWrites.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_EQ(forwarding.createdPipelines.size(), 2u);
}

TEST_F(MaterialStoreTest, AFailingStepOfCreateInstanceFreesWhatItTookAndLeavesTheBase)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const MaterialHandle base = store.create(description).value();
    const MaterialBinding binding = *store.find(base);
    const MaterialInstanceDescription values{counting(16), pair(t, s)};

    struct Case
    {
        const char *message;
        void (*arrange)(ForwardingDevice &);
    };
    const std::array<Case, 2> cases{{
        {"writeBuffer failed for the test", [](ForwardingDevice &d) { d.failWriteBuffer = true; }},
        {"createBindGroup failed for the test", [](ForwardingDevice &d) { d.bindGroupsAllowed = 0; }},
    }};
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.message);
        const LiveCounts before = live();
        c.arrange(forwarding);
        const auto failed = store.createInstance(base, values);
        ASSERT_FALSE(failed.has_value());
        EXPECT_EQ(failed.error().message, c.message);
        forwarding.failWriteBuffer = false;
        forwarding.bindGroupsAllowed = SIZE_MAX;
        finishFrames();
        EXPECT_EQ(live(), before);
        EXPECT_EQ(store.size(), 1u);
        ASSERT_NE(store.find(base), nullptr);
        EXPECT_EQ(store.find(base)->pipeline, binding.pipeline);
        EXPECT_EQ(store.find(base)->group, binding.group);
    }

    // The failed instances' place is the one after the base's, and the next one takes it.
    ASSERT_TRUE(store.createInstance(base, values).has_value());
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 256u);
}

TEST_F(MaterialStoreTest, AnInstanceOfAMaterialWithNoParametersOrResourcesHasANullGroup)
{
    MaterialStore store = makeStore();
    const MaterialHandle base = store.create(plain()).value();
    const auto instance = store.createInstance(base, {});
    ASSERT_TRUE(instance.has_value()) << instance.error().message;

    const MaterialBinding *const binding = store.find(*instance);
    ASSERT_NE(binding, nullptr);
    EXPECT_TRUE(binding->group.isNull());
    EXPECT_EQ(binding->pipeline, store.find(base)->pipeline);
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_TRUE(forwarding.bindGroupDescriptions.empty());
}

TEST_F(MaterialStoreTest, FindReturnsNullForANullHandle)
{
    MaterialStore store = makeStore();
    ASSERT_TRUE(store.create(plain()).has_value());
    EXPECT_EQ(store.find(MaterialHandle{}), nullptr);
}

TEST_F(MaterialStoreTest, DestroyingTheStoreDestroysEveryLiveMaterial)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    runFrame();
    const LiveCounts before = live();
    {
        MaterialStore store = makeStore();
        MaterialDescription description = plain();
        description.parameters = counting(16);
        description.resources = pair(t, s);
        ASSERT_TRUE(store.create(description).has_value());
        ASSERT_TRUE(store.create(plain()).has_value());
        EXPECT_EQ(store.size(), 2u);
        EXPECT_EQ(live(), (LiveCounts{before.shaders + 2, before.pipelines + 2, before.buffers + 1, before.groups + 1}));
    }
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(MaterialStoreTest, AMovedStoreOwnsTheMaterialsAndTheSourceIsEmpty)
{
    runFrame();
    const LiveCounts before = live();
    MaterialStore source = makeStore();
    const MaterialHandle material = source.create(plain()).value();
    {
        MaterialStore moved = std::move(source);
        EXPECT_EQ(source.size(), 0u);
        EXPECT_EQ(source.find(material), nullptr);
        EXPECT_EQ(moved.size(), 1u);
        EXPECT_NE(moved.find(material), nullptr);
    }
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(MaterialStoreTest, MoveAssigningAStoreDestroysWhatItHeldAndEmptiesTheSource)
{
    runFrame();
    const LiveCounts before = live();
    {
        MaterialStore target = makeStore();
        ASSERT_TRUE(target.create(plain()).has_value());
        MaterialStore source = makeStore();
        const MaterialHandle material = source.create(plain()).value();

        target = std::move(source);
        EXPECT_EQ(source.size(), 0u);
        EXPECT_EQ(source.find(material), nullptr);
        EXPECT_EQ(target.size(), 1u);
        EXPECT_NE(target.find(material), nullptr);
        finishFrames();
        EXPECT_EQ(live(), (LiveCounts{before.shaders + 1, before.pipelines + 1, before.buffers, before.groups}));
    }
    finishFrames();
    EXPECT_EQ(live(), before);
}

namespace
{
    // The (execution model, name) of each OpEntryPoint in a SPIR-V module.
    std::set<std::pair<uint32_t, std::string>> entryPoints(const std::vector<uint32_t> &words)
    {
        constexpr uint32_t kOpEntryPoint = 15;
        std::set<std::pair<uint32_t, std::string>> found;
        for (size_t i = 5; i < words.size();)
        {
            const uint32_t count = words[i] >> 16;
            if (count == 0 || i + count > words.size())
            {
                break;
            }
            if ((words[i] & 0xffff) == kOpEntryPoint && count > 3)
            {
                // The name is a nul-terminated string packed into the words after the execution model and id.
                const std::string_view packed(reinterpret_cast<const char *>(&words[i + 3]),
                                              (count - 3) * sizeof(uint32_t));
                found.emplace(words[i + 1], std::string(packed.substr(0, packed.find('\0'))));
            }
            i += count;
        }
        return found;
    }

    std::vector<uint32_t> readWords(const char *const path)
    {
        std::ifstream file(path, std::ios::binary);
        const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        std::vector<uint32_t> words(bytes.size() / sizeof(uint32_t));
        std::memcpy(words.data(), bytes.data(), words.size() * sizeof(uint32_t));
        return words;
    }
} // namespace

TEST(MaterialBuildTest, EachTestMaterialIsSpirv13WithVertexMainAndFragmentMain)
{
    constexpr uint32_t kVertex = 0;
    constexpr uint32_t kFragment = 4;
    const std::set<std::pair<uint32_t, std::string>> expected{{kVertex, "vertexMain"}, {kFragment, "fragmentMain"}};
    for (const char *const path :
         {NGEN_TEST_UNLIT_MATERIAL_PATH, NGEN_TEST_STANDARD_MATERIAL_PATH, NGEN_TEST_MODEL_MATERIAL_PATH})
    {
        const std::vector<uint32_t> words = readWords(path);
        ASSERT_GE(words.size(), 5u) << path << " is missing or too short";
        EXPECT_EQ(words[0], 0x07230203u) << path << " is not SPIR-V";
        EXPECT_EQ(words[1], 0x00010300u) << path << " is not SPIR-V 1.3";
        EXPECT_EQ(entryPoints(words), expected) << path;
    }
}
