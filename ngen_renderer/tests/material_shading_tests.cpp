// Spec: material, material-store. Behaviour changes go through them.
// What ngen's forward shader and its built-in shading models draw, on a real Vulkan device with validation on: a triangle
// covering a small image is drawn with a linked material and the image is read back. It also draws through the
// pipelines MaterialStore describes for each blend. Labelled gpu.
#include "forwarding_device.h"
#include "offscreen_test.h"
#include "spirv_file.h"

#include <ngen/renderer/lighting.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::ForwardingDevice;
using ngen::rhi::vulkan::test_support::Color;
using ngen::rhi::vulkan::test_support::expectColor;
using ngen::rhi::vulkan::test_support::kExtent;
using ngen::rhi::vulkan::test_support::loadSpirv;
using ngen::rhi::vulkan::test_support::Pixel;
using ngen::rhi::vulkan::test_support::VulkanDeviceOffscreenTest;

namespace
{
    // The forward shader's specialization constant ids.
    constexpr uint32_t kAlphaTest = 0;
    constexpr uint32_t kAlphaCutoff = 1;
    constexpr uint32_t kAlphaFades = 2;

    // The triangle faces +z, and a colour the shader never gives is behind it.
    constexpr Color kBehind{1.0, 0.0, 1.0, 0.2};
    constexpr std::array<float, 4> kClearColor{1.0f, 0.0f, 1.0f, 0.2f};

    // unlit_probe.slang's parameters.
    struct UnlitParameters
    {
        std::array<float, 4> colorAlpha{};
        std::array<float, 4> variation{};
    };

    // standard_probe.slang's parameters: white, opaque, flat and fully rough by default.
    struct StandardParameters
    {
        std::array<float, 4> albedoAlpha{1, 1, 1, 1};
        std::array<float, 4> normalRoughness{0, 0, 1, 1};
        std::array<float, 4> emissiveMetalness{0, 0, 0, 0};
    };

    struct Scene
    {
        std::vector<ShaderConstant> constants;
        std::array<float, 3> ambient{};
        std::vector<Light> lights;
        // Draws the triangle's back, seen by a camera on its other side.
        bool back = false;
        std::array<float, 4> clearColor = kClearColor;
    };

    [[nodiscard]] ShaderConstant floatConstant(const uint32_t id, const float value)
    {
        return {id, std::bit_cast<uint32_t>(value)};
    }

    // A white light of that radiance shining from the direction given, a unit vector towards the light.
    [[nodiscard]] DirectionalLight lightFrom(const std::array<float, 3> &towards, const double radiance)
    {
        DirectionalLight light;
        light.direction = {-towards[0], -towards[1], -towards[2]};
        light.intensity = static_cast<float>(radiance);
        return light;
    }

    class VulkanRendererShadingTest : public VulkanDeviceOffscreenTest
    {
    protected:
        explicit VulkanRendererShadingTest(const uint32_t sampleCount = 1) : sampleCount_(sampleCount) {}

        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(create(sampleCount_));
        }

        // Draws unlit_probe through the pipeline MaterialStore gives the description, whose spirv, parameters, front
        // face and depth are set here: the offscreen pass has no depth, and the triangle turns clockwise. The store
        // takes a Device, which the backend's internal device is not, so it makes the material on a FakeDevice of the
        // same sample count and the pipeline it asked for is made again on the real one.
        [[nodiscard]] std::vector<Pixel> drawStored(MaterialDescription description, const UnlitParameters &parameters,
                                                    const std::array<float, 4> &clearColor)
        {
            const std::vector<std::byte> code = loadSpirv(NGEN_TEST_UNLIT_PROBE_PATH);
            EXPECT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_UNLIT_PROBE_PATH;
            const std::span<const std::byte> bytes = std::as_bytes(std::span(&parameters, 1));
            description.spirv = code;
            description.parameters.assign(bytes.begin(), bytes.end());
            description.frontFace = FrontFace::Clockwise;
            description.depth = false;

            DeviceDescription fakeDescription;
            fakeDescription.sampleCount = sampleCount_;
            FakeDevice fake(std::move(fakeDescription));
            ForwardingDevice forwarding(fake);
            MaterialStore store(forwarding, Renderer::frameGroupLayout(), Renderer::passGroupLayout());
            const auto material = store.create(description);
            EXPECT_TRUE(material.has_value()) << (material.has_value() ? "" : material.error().message);
            if (!forwarding.lastPipeline)
            {
                return {};
            }

            GraphicsPipelineDescription pipeline = *forwarding.lastPipeline;
            pipeline.vertex.shader = pipeline.fragment.shader = makeShader(code);
            const BindGroupLayout materialLayout = pipeline.groups[static_cast<size_t>(BindingSlot::Material)];
            Scene scene;
            scene.clearColor = clearColor;
            return drawBound(makePipeline(pipeline), makeGroup(materialLayout, {bytes}), scene);
        }

        [[nodiscard]] std::vector<Pixel> drawUnlit(const UnlitParameters &parameters, const Scene &scene)
        {
            return draw(NGEN_TEST_UNLIT_PROBE_PATH, std::as_bytes(std::span(&parameters, 1)), scene);
        }

        [[nodiscard]] std::vector<Pixel> drawStandard(const StandardParameters &parameters, const Scene &scene)
        {
            return draw(NGEN_TEST_STANDARD_PROBE_PATH, std::as_bytes(std::span(&parameters, 1)), scene);
        }

    private:
        [[nodiscard]] BufferHandle makeBuffer(const std::span<const std::byte> data, const BufferUsage usage)
        {
            const auto buffer = device().createBuffer({data.size(), usage});
            EXPECT_TRUE(buffer.has_value()) << (buffer.has_value() ? "" : buffer.error().message);
            const BufferHandle handle = buffer.value_or(BufferHandle{});
            EXPECT_TRUE(device().writeBuffer(handle, 0, data).has_value());
            return handle;
        }

        // A group of one uniform buffer for each block, at bindings 0, 1, ...
        [[nodiscard]] BindGroupHandle makeGroup(const BindGroupLayout &layout,
                                                const std::vector<std::span<const std::byte>> &blocks)
        {
            BindGroupDescription description{layout, {}};
            for (uint32_t i = 0; i < blocks.size(); ++i)
            {
                description.entries.push_back({i, makeBuffer(blocks[i], BufferUsage::Uniform)});
            }
            const auto group = device().createBindGroup(description);
            EXPECT_TRUE(group.has_value()) << (group.has_value() ? "" : group.error().message);
            return group.value_or(BindGroupHandle{});
        }

        // Draws the material's SPIR-V through a pipeline with the scene's constants.
        [[nodiscard]] std::vector<Pixel> draw(const char *const materialPath,
                                              const std::span<const std::byte> parameters, const Scene &scene)
        {
            const std::vector<std::byte> code = loadSpirv(materialPath);
            EXPECT_FALSE(code.empty()) << "the compiled material is missing: " << materialPath;
            const ShaderHandle shader = makeShader(code);

            GraphicsPipelineDescription description;
            description.vertex = {shader, "vertexMain"};
            description.fragment = {shader, "fragmentMain", scene.constants};
            description.bindings = {{0, 48}};
            description.attributes = {{0, 0, Format::R32G32B32Float, 0},
                                      {1, 0, Format::R32G32B32Float, 12},
                                      {2, 0, Format::R32G32B32A32Float, 24},
                                      {3, 0, Format::R32G32Float, 40}};
            description.cull = CullMode::None;
            // The vertices below turn clockwise in the image.
            description.frontFace = scene.back ? FrontFace::CounterClockwise : FrontFace::Clockwise;
            const BindGroupLayout materialLayout{{{0, BindingKind::UniformBuffer}}};
            description.groups = {Renderer::frameGroupLayout(), Renderer::passGroupLayout(), materialLayout};
            description.pushConstantSize = 112;
            const PipelineHandle pipeline = makePipeline(description);
            return drawBound(pipeline, makeGroup(materialLayout, {parameters}), scene);
        }

        // Draws with every matrix the identity, so the triangle's positions are its clip positions.
        [[nodiscard]] std::vector<Pixel> drawBound(const PipelineHandle pipeline, const BindGroupHandle materialGroup,
                                                   const Scene &scene)
        {
            const std::array<float, 4> rotation{1, 0, 0, 1};
            const auto pool = packLightPool(scene.ambient, scene.lights);
            EXPECT_TRUE(pool.has_value()) << (pool.has_value() ? "" : pool.error().message);
            // The view, the projection, then a camera so far away that it is in one direction from every pixel.
            const std::array<float, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            std::array<float, 36> camera{};
            std::ranges::copy(identity, camera.begin());
            std::ranges::copy(identity, camera.begin() + 16);
            camera[34] = scene.back ? -1e6f : 1e6f;
            const BindGroupHandle frameGroup =
                makeGroup(Renderer::frameGroupLayout(),
                          {std::as_bytes(std::span(rotation)), pool.value_or(std::vector<std::byte>(kLightPoolBytes))});
            const BindGroupHandle cameraGroup =
                makeGroup(Renderer::passGroupLayout(), {std::as_bytes(std::span(camera))});
            LightSet set;
            set.count = static_cast<uint32_t>(scene.lights.size());
            for (uint32_t i = 0; i < set.count; ++i)
            {
                set.indices[i] = i;
            }
            const auto packedSet = packLightSet(set, scene.lights.size());
            EXPECT_TRUE(packedSet.has_value()) << (packedSet.has_value() ? "" : packedSet.error().message);
            std::array<std::byte, 112> mesh{};
            std::ranges::copy(std::as_bytes(std::span(identity)), mesh.begin());
            std::ranges::copy(packedSet.value_or(std::array<std::byte, kLightSetBytes>{}), mesh.begin() + 64);

            // Position, normal, tangent with its sign, then uv, which goes from 0 to 1 across and down the image.
            const std::array<float, 36> vertices{-1, -1, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0,  //
                                                 3,  -1, 0, 0, 0, 1, 1, 0, 0, 1, 2, 0,  //
                                                 -1, 3,  0, 0, 0, 1, 1, 0, 0, 1, 0, 2};
            const BufferHandle vertexBuffer = makeBuffer(std::as_bytes(std::span(vertices)), BufferUsage::Vertex);

            return render([&](CommandList &commands) {
                commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, scene.clearColor});
                commands.bindPipeline(pipeline);
                commands.bindGroup(BindingSlot::Frame, frameGroup);
                commands.bindGroup(BindingSlot::Pass, cameraGroup);
                commands.bindGroup(BindingSlot::Material, materialGroup);
                commands.pushConstants(mesh);
                commands.bindVertexBuffer(0, vertexBuffer);
                commands.draw(3);
                commands.endRendering();
            });
        }

        uint32_t sampleCount_;
    };

    class VulkanRendererMultisampledShadingTest : public VulkanRendererShadingTest
    {
    protected:
        VulkanRendererMultisampledShadingTest() : VulkanRendererShadingTest(4) {}
    };
} // namespace

TEST_F(VulkanRendererShadingTest, ByDefaultASurfaceIsDrawnOpaqueWhateverItsAlpha)
{
    expectColor(drawUnlit({{0.8f, 0.4f, 0.2f, 0.0f}}, {}), {0.8, 0.4, 0.2, 1.0}, 1);

    StandardParameters parameters;
    parameters.albedoAlpha = {0.5f, 0.25f, 1.0f, 0.0f};
    Scene ambientOnly;
    ambientOnly.ambient = {0.2f, 0.2f, 0.2f};
    expectColor(drawStandard(parameters, ambientOnly), {0.1, 0.05, 0.2, 1.0}, 1);
}

TEST_F(VulkanRendererShadingTest, WithAlphaFadesUnlitsWholeColourIsScaledByItsAlphaWhichIsWritten)
{
    Scene scene;
    scene.constants = {{kAlphaFades, 1}};
    expectColor(drawUnlit({{0.8f, 0.4f, 0.2f, 0.25f}}, scene), {0.2, 0.1, 0.05, 0.25}, 1);
}

// Radiance (pi, pi, pi) gives 1.01 at opacity 1 and 0.01 at opacity 0. The image holds 0 to 1 in 8 bits, so the light is
// scaled to where each is measurable; the colour is in proportion to it.
TEST_F(VulkanRendererShadingTest, WithAlphaFadesStandardKeepsItsSpecularAndScalesItsDiffuse)
{
    const std::array<float, 3> towards{0, 0, 1};
    Scene scene;
    scene.lights = {lightFrom(towards, 0.9 * std::numbers::pi)};
    expectColor(drawStandard({}, scene), {0.909, 0.909, 0.909, 1.0}, 1);

    scene.constants = {{kAlphaFades, 1}};
    StandardParameters parameters;
    parameters.albedoAlpha = {1, 1, 1, 0.5f};
    expectColor(drawStandard(parameters, scene), {0.459, 0.459, 0.459, 0.5}, 1);

    scene.lights = {lightFrom(towards, 20 * std::numbers::pi)};
    parameters.albedoAlpha = {1, 1, 1, 0};
    expectColor(drawStandard(parameters, scene), {0.2, 0.2, 0.2, 0.0}, 1);
}

TEST_F(VulkanRendererShadingTest, WithAlphaFadesStandardScalesItsAmbientAndNotItsEmissive)
{
    Scene scene;
    scene.constants = {{kAlphaFades, 1}};
    scene.ambient = {0.4f, 0.4f, 0.4f};
    StandardParameters parameters;
    parameters.albedoAlpha = {0.5f, 0.25f, 1.0f, 0.5f};
    parameters.emissiveMetalness = {0.1f, 0.2f, 0.3f, 0.0f};
    expectColor(drawStandard(parameters, scene), {0.2, 0.25, 0.5, 0.5}, 1);
}

TEST_F(VulkanRendererShadingTest, WithAlphaTest1APixelBelowTheCutoffIsDiscarded)
{
    const Color drawn{0.8, 0.4, 0.2, 1.0};
    struct Case
    {
        const char *name;
        float alpha;
        std::vector<ShaderConstant> constants;
        Color want;
    };
    const std::vector<Case> cases = {
        {"below the default cutoff", 0.49f, {{kAlphaTest, 1}}, kBehind},
        {"at the default cutoff", 0.5f, {{kAlphaTest, 1}}, drawn},
        {"above a cutoff given", 0.49f, {{kAlphaTest, 1}, floatConstant(kAlphaCutoff, 0.25f)}, drawn},
        {"below a cutoff given", 0.7f, {{kAlphaTest, 1}, floatConstant(kAlphaCutoff, 0.75f)}, kBehind},
        {"below the cutoff with no test", 0.49f, {{kAlphaTest, 0}}, drawn},
        {"kept and fading", 0.75f, {{kAlphaTest, 1}, {kAlphaFades, 1}}, {0.6, 0.3, 0.15, 0.75}},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        Scene scene;
        scene.constants = current.constants;
        expectColor(drawUnlit({{0.8f, 0.4f, 0.2f, current.alpha}}, scene), current.want, 1);
    }
}

// An alpha that is the same everywhere has no fwidth, so coverage is 0 or 1, but for an alpha at the cutoff itself.
TEST_F(VulkanRendererShadingTest, WithAlphaTest2AnEvenAlphaIsCoveredByWhichSideOfTheCutoffItIs)
{
    struct Case
    {
        const char *name;
        float alpha;
        uint32_t fades;
        Color want;
    };
    const std::array<Case, 4> cases = {{
        {"below", 0.2f, 0, kBehind},
        {"at", 0.25f, 0, {0.8, 0.4, 0.2, 0.5}},
        {"above", 0.3f, 0, {0.8, 0.4, 0.2, 1.0}},
        {"at, and fading: the colour by its alpha, and the coverage written", 0.25f, 1, {0.2, 0.1, 0.05, 0.5}},
    }};
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        Scene scene;
        scene.constants = {{kAlphaTest, 2}, floatConstant(kAlphaCutoff, 0.25f), {kAlphaFades, current.fades}};
        expectColor(drawUnlit({{0.8f, 0.4f, 0.2f, current.alpha}}, scene), current.want, 1);
    }
}

// The alpha is (u + v) / 2, so it grows by 1/32 with each pixel across and each down: its fwidth is 1/16. With the cutoff
// a quarter of that above a half, the coverage at pixel (x, y) is saturate((x + y + 1) / 2 - 8.25 + 0.5).
TEST_F(VulkanRendererShadingTest, WithAlphaTest2TheAlphasEdgeIsCoveredOverItsFwidth)
{
    Scene scene;
    scene.constants = {{kAlphaTest, 2}, floatConstant(kAlphaCutoff, 0.5f + 0.25f / 16.0f)};
    UnlitParameters parameters;
    parameters.colorAlpha = {0.8f, 0.4f, 0.2f, 0.0f};
    parameters.variation = {0.5f, 0.5f, 0.0f, 0.0f};
    const std::vector<Pixel> pixels = drawUnlit(parameters, scene);
    for (uint32_t y = 0; y < kExtent.height; ++y)
    {
        for (uint32_t x = 0; x < kExtent.width; ++x)
        {
            SCOPED_TRACE(::testing::Message() << "pixel " << x << ", " << y);
            const double coverage = std::clamp((x + y + 1) / 2.0 - 8.25 + 0.5, 0.0, 1.0);
            const Color want = coverage == 0.0 ? kBehind : Color{0.8, 0.4, 0.2, coverage};
            ASSERT_NO_FATAL_FAILURE(expectColor({pixels[size_t{y} * kExtent.width + x]}, want, 2));
        }
    }
}

TEST_F(VulkanRendererShadingTest, OnABackFaceTheMaterialIsGivenTheNormalReversed)
{
    UnlitParameters parameters;
    parameters.colorAlpha = {0.5f, 0.5f, 0.5f, 1.0f};
    parameters.variation = {0.0f, 0.0f, 0.25f, 0.0f};
    Scene scene;
    expectColor(drawUnlit(parameters, scene), {0.5, 0.5, 0.75, 1.0}, 1);
    scene.back = true;
    expectColor(drawUnlit(parameters, scene), {0.5, 0.5, 0.25, 1.0}, 1);
}

// The material's normal leans both ways across the surface, so the back is lit as the front is only when the normal, the
// tangent and the bitangent are each reversed. A light along the shading normal n = (0.48, 0.6, 0.64), seen from
// v = (0, 0, 1), has NoL = 1 and NoV = 0.64, so the specular over the diffuse is Vis x F = 0.5 / 1.64 x 0.04.
TEST_F(VulkanRendererShadingTest, OnABackFaceTheShadingNormalIsExactlyReversed)
{
    StandardParameters parameters;
    parameters.normalRoughness = {0.48f, 0.6f, 0.64f, 1.0f};
    const double lit = 0.9 * (1.0 + 0.5 / 1.64 * 0.04);
    const Color bright{lit, lit, lit, 1.0};
    const Color dark{0.0, 0.0, 0.0, 1.0};
    const double radiance = 0.9 * std::numbers::pi;
    Scene alongNormal;
    alongNormal.lights = {lightFrom({0.48f, 0.6f, 0.64f}, radiance)};
    Scene againstNormal;
    againstNormal.lights = {lightFrom({-0.48f, -0.6f, -0.64f}, radiance)};

    expectColor(drawStandard(parameters, alongNormal), bright, 1);
    expectColor(drawStandard(parameters, againstNormal), dark, 1);
    alongNormal.back = true;
    againstNormal.back = true;
    expectColor(drawStandard(parameters, alongNormal), dark, 1);
    expectColor(drawStandard(parameters, againstNormal), bright, 1);
}

// Over a grey, so that what a blend does with what is behind shows in every channel.
TEST_F(VulkanRendererShadingTest, AStoredMaterialMeetsWhatIsBehindItAsItsBlendSays)
{
    constexpr std::array<float, 4> kGrey{0.5f, 0.5f, 0.5f, 0.2f};
    constexpr Color kGreyColor{0.5, 0.5, 0.5, 0.2};
    struct Case
    {
        const char *name;
        MaterialBlend blend;
        float alpha;
        float cutoff;
        Color want;
    };
    const std::array<Case, 7> cases{{
        {"Opaque ignores alpha", MaterialBlend::Opaque, 0.25f, 0.5f, {0.8, 0.4, 0.2, 1.0}},
        {"Masked at the cutoff", MaterialBlend::Masked, 0.25f, 0.25f, {0.8, 0.4, 0.2, 1.0}},
        {"Masked below the cutoff", MaterialBlend::Masked, 0.25f, 0.5f, kGreyColor},
        {"Premultiplied", MaterialBlend::Premultiplied, 0.25f, 0.5f, {0.575, 0.475, 0.425, 0.4}},
        {"Additive", MaterialBlend::Additive, 0.25f, 0.5f, {0.7, 0.6, 0.55, 0.2}},
        {"Multiply", MaterialBlend::Multiply, 0.25f, 0.5f, {0.4, 0.2, 0.1, 0.2}},
        {"Multiply with no alpha", MaterialBlend::Multiply, 0.0f, 0.5f, {0.4, 0.2, 0.1, 0.2}},
    }};
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        MaterialDescription description;
        description.blend = current.blend;
        description.cutoff = current.cutoff;
        expectColor(drawStored(description, {{0.8f, 0.4f, 0.2f, current.alpha}}, kGrey), current.want, 2);
    }
}

// An even alpha at the cutoff covers half of each pixel's samples, so the red resolved is between the grey's 0.5 and the
// surface's 0.8. Which samples are covered is the GPU's to choose, so the mean is allowed a sample either way.
TEST_F(VulkanRendererMultisampledShadingTest, AStoredMaskedMaterialWithAlphaToCoverageCoversPartOfEachPixel)
{
    constexpr std::array<float, 4> kGrey{0.5f, 0.5f, 0.5f, 0.2f};
    const UnlitParameters parameters{{0.8f, 0.4f, 0.2f, 0.5f}};
    MaterialDescription description;
    description.blend = MaterialBlend::Masked;
    expectColor(drawStored(description, parameters, kGrey), {0.8, 0.4, 0.2, 1.0}, 1);

    description.alphaToCoverage = true;
    const std::vector<Pixel> pixels = drawStored(description, parameters, kGrey);
    ASSERT_FALSE(pixels.empty());
    EXPECT_GT(meanRed(pixels), 0.55);
    EXPECT_LT(meanRed(pixels), 0.75);
}
