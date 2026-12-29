// Spec: material, material-store. Behaviour changes go through them.
// What ngen's forward shader and its built-in shading models draw, on a real Vulkan device with validation on: a triangle
// covering a small image is drawn with a linked material and the image is read back. It also draws through the
// materials MaterialStore makes for each blend. Labelled gpu.
#include "material_draw.h"
#include "spirv_file.h"
#include "vertex_input.h"

#include <ngen/renderer/lighting.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/renderer.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::drawMaterial;
using ngen::renderer::tests::makeUniformGroup;
using ngen::renderer::tests::MaterialDraw;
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

    // standard_probe.slang's parameters: by default white, opaque, flat, fully rough, emitting nothing, and with glTF's
    // default reflectance.
    struct StandardParameters
    {
        std::array<float, 4> albedoAlpha{1, 1, 1, 1};
        std::array<float, 4> normalRoughness{0, 0, 1, 1};
        std::array<float, 4> emissiveMetalness{0, 0, 0, 0};
        std::array<float, 4> specular{1, 1, 1, 1};
        std::array<float, 4> iorStrength{1.5f, 1, 0, 0};
    };

    // standard_defaults.slang's parameters.
    struct StandardDefaultsParameters
    {
        std::array<float, 4> albedo{1, 1, 1, 0};
        std::array<float, 4> emissive{};
    };

    struct Scene
    {
        std::vector<ShaderConstant> constants;
        std::array<float, 3> ambient{};
        std::vector<Light> lights;
        float exposure = 1;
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

        // Draws unlit_probe as MaterialStore makes it from the description, whose spirv, parameters, front face and
        // depth are set here: the offscreen pass has no depth, and the triangle turns clockwise.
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

            MaterialStore store(device(), Renderer::frameGroupLayout(), Renderer::passGroupLayout());
            const auto material = store.create(description);
            EXPECT_TRUE(material.has_value()) << (material.has_value() ? "" : material.error().message);
            if (!material)
            {
                return {};
            }

            const MaterialBinding &binding = *store.find(*material);
            Scene scene;
            scene.clearColor = clearColor;
            return drawBound(binding.pipeline, binding.group, scene);
        }

        [[nodiscard]] std::vector<Pixel> drawUnlit(const UnlitParameters &parameters, const Scene &scene)
        {
            return draw(NGEN_TEST_UNLIT_PROBE_PATH, std::as_bytes(std::span(&parameters, 1)), scene);
        }

        [[nodiscard]] std::vector<Pixel> drawStandard(const StandardParameters &parameters, const Scene &scene)
        {
            return draw(NGEN_TEST_STANDARD_PROBE_PATH, std::as_bytes(std::span(&parameters, 1)), scene);
        }

        [[nodiscard]] std::vector<Pixel> drawStandardDefaults(const StandardDefaultsParameters &parameters,
                                                              const Scene &scene)
        {
            return draw(NGEN_TEST_STANDARD_DEFAULTS_PATH, std::as_bytes(std::span(&parameters, 1)), scene);
        }

        // Draws what Standard's `shade` gives standard_probe, scaled by scaled_shade.slang: the forward shader's vertex
        // shader, then that fragment shader.
        [[nodiscard]] std::vector<Pixel> drawScaledShade(const StandardParameters &parameters, const Scene &scene)
        {
            return draw(NGEN_TEST_STANDARD_PROBE_PATH, std::as_bytes(std::span(&parameters, 1)), scene,
                        NGEN_TEST_SCALED_SHADE_PATH);
        }

        // Draws with every matrix the identity, so the triangle's positions are its clip positions.
        [[nodiscard]] std::vector<Pixel> drawBound(const PipelineHandle pipeline, const BindGroupHandle materialGroup,
                                                   const Scene &scene)
        {
            // Position, normal, tangent with its sign, then uv0, which goes from 0 to 1 across and down the image.
            const std::array<float, 36> vertices{-1, -1, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0,  //
                                                 3,  -1, 0, 0, 0, 1, 1, 0, 0, 1, 2, 0,  //
                                                 -1, 3,  0, 0, 0, 1, 1, 0, 0, 1, 0, 2};
            const std::array<uint16_t, 3> indices{0, 1, 2};

            MaterialDraw materialDraw;
            materialDraw.pipeline = pipeline;
            materialDraw.materialGroup = materialGroup;
            materialDraw.vertices = std::as_bytes(std::span(vertices));
            materialDraw.indices = indices;
            materialDraw.ambient = scene.ambient;
            materialDraw.lights = scene.lights;
            materialDraw.exposure = scene.exposure;
            materialDraw.back = scene.back;
            materialDraw.clearColor = scene.clearColor;
            return drawMaterial(*this, materialDraw);
        }

    private:
        // Draws the material's SPIR-V through a pipeline with the scene's constants. A fragment path gives SPIR-V whose
        // fragmentMain replaces the material's.
        [[nodiscard]] std::vector<Pixel> draw(const char *const materialPath,
                                              const std::span<const std::byte> parameters, const Scene &scene,
                                              const char *const fragmentPath = nullptr)
        {
            const std::vector<std::byte> code = loadSpirv(materialPath);
            EXPECT_FALSE(code.empty()) << "the compiled material is missing: " << materialPath;
            const ShaderHandle shader = makeShader(code);
            ShaderHandle fragment = shader;
            if (fragmentPath != nullptr)
            {
                const std::vector<std::byte> fragmentCode = loadSpirv(fragmentPath);
                EXPECT_FALSE(fragmentCode.empty()) << "the compiled shader is missing: " << fragmentPath;
                fragment = makeShader(fragmentCode);
            }

            GraphicsPipelineDescription description;
            description.vertex = {shader, "vertexMain"};
            description.fragment = {fragment, "fragmentMain", scene.constants};
            // The layout of drawBound's vertices.
            VertexInput input = vertexInput(VertexLayout::OneUvSet);
            description.bindings = std::move(input.bindings);
            description.attributes = std::move(input.attributes);
            description.cull = CullMode::None;
            // drawBound's vertices turn clockwise in the image.
            description.frontFace = scene.back ? FrontFace::CounterClockwise : FrontFace::Clockwise;
            const BindGroupLayout materialLayout{{{0, BindingKind::UniformBuffer}}};
            description.groups = {Renderer::frameGroupLayout(), Renderer::passGroupLayout(), materialLayout};
            description.pushConstantSize = 112;
            const PipelineHandle pipeline = makePipeline(description);
            return drawBound(pipeline, makeUniformGroup(device(), materialLayout, {parameters}), scene);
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

TEST_F(VulkanRendererShadingTest, UnlitsColourIsScaledByTheExposureUnlessItsMaterialDividesByIt)
{
    Scene scene;
    scene.exposure = 0.5f;
    UnlitParameters parameters{{0.8f, 0.4f, 0.2f, 1.0f}};
    expectColor(drawUnlit(parameters, scene), {0.4, 0.2, 0.1, 1.0}, 1);
    parameters.variation = {0, 0, 0, 1};
    expectColor(drawUnlit(parameters, scene), {0.8, 0.4, 0.2, 1.0}, 1);
}

// The light and the ambient colour arrive exposed, so Standard scales only what it emits.
TEST_F(VulkanRendererShadingTest, StandardShadesLightInPhotometricUnitsAtTheViewsExposure)
{
    Scene sunlit;
    sunlit.exposure = exposureOf(15);
    sunlit.lights = {lightFrom({0, 0, 1}, 100000)};
    expectColor(drawStandard({}, sunlit), {0.818, 0.818, 0.818, 1.0}, 2);

    Scene halved;
    halved.exposure = 0.5f;
    StandardParameters emitting;
    emitting.emissiveMetalness = {0.2f, 0.1f, 0.05f, 0.0f};
    emitting.iorStrength = {1.5f, 4, 0, 0};
    expectColor(drawStandard(emitting, halved), {0.4, 0.2, 0.1, 1.0}, 2);

    halved.ambient = {0.4f, 0.4f, 0.4f};
    StandardParameters albedo;
    albedo.albedoAlpha = {0.5f, 0.25f, 1.0f, 1.0f};
    expectColor(drawStandard(albedo, halved), {0.1, 0.05, 0.2, 1.0}, 1);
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

// Surfaces where the highlight's distribution, visibility and Fresnel terms, metalness and the sum over lights each show.
// The camera is along +z and the surface faces it, so v and N are (0, 0, 1) and the pins' normal is the world's.
TEST_F(VulkanRendererShadingTest, StandardShadesAsItsFormulasSayWhereEachTermOfTheBrdfMatters)
{
    constexpr double kPi = std::numbers::pi;
    const std::array<float, 3> headOn{0, 0, 1};
    struct Case
    {
        const char *name;
        StandardParameters parameters;
        std::vector<Light> lights;
        Color want;
    };
    const std::vector<Case> cases = {
        {"a metal reflects its albedo, in a highlight narrowed by its roughness",
         {{1.0f, 0.5f, 0.25f, 1.0f}, {0, 0, 1, 0.5f}, {0, 0, 0, 1.0f}},
         {lightFrom(headOn, 0.2 * kPi)},
         {0.8, 0.4, 0.2, 1.0}},
        {"part metal, lit at an angle",
         {{0.5f, 0.25f, 1.0f, 1.0f}, {0, 0, 1, 0.5f}, {0, 0, 0, 0.25f}},
         {lightFrom({0.8f, 0, 0.6f}, kPi)},
         {0.263, 0.135, 0.518, 1.0}},
        // h is the pins' normal, so l is v mirrored about it: Fresnel's rise towards grazing angles is nearly all of it.
        {"a grazing highlight",
         {{0, 0, 0, 1.0f}, {0.96f, 0, 0.28f, 1.0f}, {0, 0, 0, 0}},
         {lightFrom({0.5376f, 0, -0.8432f}, 10 * kPi)},
         {0.564, 0.564, 0.564, 1.0}},
        {"a specular weight of a half halves the grazing highlight",
         {{0, 0, 0, 1.0f}, {0.96f, 0, 0.28f, 1.0f}, {0, 0, 0, 0}, {1, 1, 1, 0.5f}},
         {lightFrom({0.5376f, 0, -0.8432f}, 10 * kPi)},
         {0.282, 0.282, 0.282, 1.0}},
        // F90 is 1 for a metal, so it reflects at grazing angles as it does with the default pins.
        {"a metal's grazing highlight ignores its specular weight",
         {{1.0f, 0.5f, 0.25f, 1.0f}, {0.96f, 0, 0.28f, 1.0f}, {0, 0, 0, 1.0f}, {1, 1, 1, 0}},
         {lightFrom({0.5376f, 0, -0.8432f}, 2 * kPi)},
         {0.5, 0.298, 0.198, 1.0}},
        {"the lights facing the surface add up, and one behind it adds nothing",
         {},
         {lightFrom(headOn, 0.4 * kPi), lightFrom(headOn, 0.4 * kPi), lightFrom({0, 0, -1}, 0.4 * kPi)},
         {0.808, 0.808, 0.808, 1.0}},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        Scene scene;
        scene.lights = current.lights;
        expectColor(drawStandard(current.parameters, scene), current.want, 2);
    }
}

// Lit head on at roughness 0.5, D x Vis is 4 / pi, so a light of radiance E adds 4 x E / pi times the reflectance, and
// a black surface shows the reflectance its ior and specular pins give it.
TEST_F(VulkanRendererShadingTest, StandardsReflectanceComesFromItsIorAndSpecularPinsForANonMetal)
{
    constexpr double kPi = std::numbers::pi;
    struct Case
    {
        const char *name;
        StandardParameters parameters;
        double radiance;
        Color want;
    };
    const std::array<float, 4> black{0, 0, 0, 1};
    const std::array<float, 4> flat{0, 0, 1, 0.5f};
    const std::array<float, 4> none{0, 0, 0, 0};
    const std::array<float, 4> white{1, 1, 1, 1};
    const std::vector<Case> cases = {
        {"ior 3", {black, flat, none, white, {3, 1, 0, 0}}, 0.5 * kPi, {0.5, 0.5, 0.5, 1.0}},
        {"ior 1 reflects nothing", {black, flat, none, white, {1, 1, 0, 0}}, 0.5 * kPi, {0.0, 0.0, 0.0, 1.0}},
        {"a specular colour and weight",
         {black, flat, none, {1.0f, 0.5f, 0.25f, 0.5f}, {3, 1, 0, 0}},
         kPi,
         {0.5, 0.25, 0.125, 1.0}},
        {"the coloured reflectance is held at 1",
         {black, flat, none, {8, 1, 1, 1}, {3, 1, 0, 0}},
         0.2 * kPi,
         {0.8, 0.2, 0.2, 1.0}},
        {"the reflectance is held at 1 before the specular weight scales it",
         {black, flat, none, {8, 1, 1, 0.5f}, {3, 1, 0, 0}},
         0.4 * kPi,
         {0.8, 0.2, 0.2, 1.0}},
        {"a metal ignores them",
         {{1.0f, 0.5f, 0.25f, 1.0f}, flat, {0, 0, 0, 1.0f}, {0, 0, 0, 0}, {3, 1, 0, 0}},
         0.2 * kPi,
         {0.8, 0.4, 0.2, 1.0}},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        Scene scene;
        scene.lights = {lightFrom({0, 0, 1}, current.radiance)};
        expectColor(drawStandard(current.parameters, scene), current.want, 2);
    }
}

// D x Vis at the smoothest roughness is about 1268 and F is 0.04, so a light of radiance pi / 200 gives 0.797.
TEST_F(VulkanRendererShadingTest, StandardsRoughnessIsHeldAtItsSmoothest)
{
    Scene scene;
    scene.lights = {lightFrom({0, 0, 1}, std::numbers::pi / 200)};
    for (const float roughness : {0.0f, 0.089f})
    {
        SCOPED_TRACE(::testing::Message() << "roughness " << roughness);
        StandardParameters parameters;
        parameters.albedoAlpha = {0, 0, 0, 1};
        parameters.normalRoughness = {0, 0, 1, roughness};
        expectColor(drawStandard(parameters, scene), {0.797, 0.797, 0.797, 1.0}, 2);
    }
}

// The pins' normal n leans until NoV is 0.01, and l is v mirrored about it, so h = n, NoL = LoH = 0.01 and D x Vis is
// about 10^7 at the smoothest roughness. S is 65504, F is 0.953, and a light of radiance 0.001 adds S x F x 10^-5.
// Limiting S x F instead would give 0.655.
TEST_F(VulkanRendererShadingTest, StandardsSpecularTermIsHeldBeforeFresnelScalesIt)
{
    StandardParameters parameters;
    parameters.albedoAlpha = {0, 0, 0, 1};
    parameters.normalRoughness = {0.99995f, 0, 0.01f, 0.0f};
    Scene scene;
    scene.lights = {lightFrom({0.019999f, 0, -0.9998f}, 0.001)};
    expectColor(drawStandard(parameters, scene), {0.624, 0.624, 0.624, 1.0}, 2);
}

// The pins' normal faces away from the viewer, so h is below the surface: NoH is 0 and 1 - NoH^2 is 1, though |n x h|^2
// is less, so D stays 1 / pi at roughness 1.
TEST_F(VulkanRendererShadingTest, StandardsNormalTurnedFromTheViewerKeepsTheHighlightItHad)
{
    constexpr double kPi = std::numbers::pi;
    StandardParameters parameters;
    parameters.albedoAlpha = {0, 0, 0, 1};
    Scene scene;

    // NoL = 0.28, Vis = 1.785, F = 0.042 and |n x h|^2 = 0.769, which would give 0.712.
    parameters.normalRoughness = {0.28f, 0, -0.96f, 1.0f};
    scene.lights = {lightFrom({1, 0, 0}, 20 * kPi)};
    expectColor(drawStandard(parameters, scene), {0.421, 0.421, 0.421, 1.0}, 2);

    // The light 20 degrees above the surface and the viewer 40 degrees below it, on the other side: NoL = 0.342,
    // Vis = 1.461, F = 0.410 and |n x h|^2 = 0.25, which would give 3.3.
    parameters.normalRoughness = {0.766044f, 0, -0.642788f, 1.0f};
    scene.lights = {lightFrom({-0.342020f, 0, -0.939693f}, kPi)};
    expectColor(drawStandard(parameters, scene), {0.205, 0.205, 0.205, 1.0}, 2);
}

// scaled_shade writes the colour over 131008, and an alpha of 1 only where every channel is exactly 65504.
TEST_F(VulkanRendererShadingTest, StandardsColourIsHeldAtTheLargest16BitFloat)
{
    const DirectionalLight bright = lightFrom({0, 0, 1}, 1e6);
    Scene oneLight;
    oneLight.lights = {bright};
    Scene twoLights;
    twoLights.lights = {bright, bright};
    StandardParameters emitting;
    emitting.emissiveMetalness = {1, 1, 1, 0};
    emitting.iorStrength = {1.5f, 1e6f, 0, 0};
    const Color held{0.5, 0.5, 0.5, 1.0};

    expectColor(drawScaledShade({}, oneLight), held, 1);
    expectColor(drawScaledShade({}, twoLights), held, 1);
    expectColor(drawScaledShade(emitting, {}), held, 1);

    // Each channel is held on its own: the green's 32768 is under the limit.
    emitting.emissiveMetalness = {1, 0.032768f, 0, 0};
    expectColor(drawScaledShade(emitting, {}), {0.5, 0.25, 0.0, 0.0}, 1);
}

// Each light's response is limited before the sum, which shows only where an emissive below 0 takes the sum back under
// the limit: 65504 - 32752 is a quarter of 131008, where an unlimited response would still be held at a half.
TEST_F(VulkanRendererShadingTest, StandardsResponseToOneLightIsHeldAtTheLargest16BitFloat)
{
    Scene scene;
    scene.lights = {lightFrom({0, 0, 1}, 1e6)};
    StandardParameters parameters;
    parameters.emissiveMetalness = {-32752, -32752, -32752, 0};
    expectColor(drawScaledShade(parameters, scene), {0.25, 0.25, 0.25, 0.0}, 1);
}

TEST_F(VulkanRendererShadingTest, StandardsEmissiveIsScaledByItsStrengthAtAnyOpacity)
{
    StandardParameters parameters;
    parameters.normalRoughness = {0, 0, 1, 0.5f};
    parameters.emissiveMetalness = {0.2f, 0.1f, 0.05f, 0.0f};
    parameters.iorStrength = {1.5f, 4, 0, 0};
    expectColor(drawStandard(parameters, {}), {0.8, 0.4, 0.2, 1.0}, 2);

    parameters.albedoAlpha = {1, 1, 1, 0};
    Scene scene;
    scene.constants = {{kAlphaFades, 1}};
    expectColor(drawStandard(parameters, scene), {0.8, 0.4, 0.2, 0.0}, 2);
}

// standard_defaults sets its albedo, and an emissive only when given one, so every other pin is StandardPins' default.
TEST_F(VulkanRendererShadingTest, AStandardMaterialThatSetsOnlyItsAlbedoHasTheDefaultPins)
{
    constexpr double kPi = std::numbers::pi;
    Scene headOn;
    headOn.lights = {lightFrom({0, 0, 1}, 0.9 * kPi)};
    expectColor(drawStandardDefaults({}, headOn), {0.909, 0.909, 0.909, 1.0}, 2);

    // A black surface shows only the specular, a hundredth of E / pi with the default roughness, ior and specular pins,
    // and nothing is emitted. The alpha written is the pins'.
    StandardDefaultsParameters black;
    black.albedo = {0, 0, 0, 0};
    headOn.lights = {lightFrom({0, 0, 1}, 50 * kPi)};
    headOn.constants = {{kAlphaFades, 1}};
    expectColor(drawStandardDefaults(black, headOn), {0.5, 0.5, 0.5, 1.0}, 2);

    black.emissive = {0.8f, 0.4f, 0.2f, 0.0f};
    expectColor(drawStandardDefaults(black, {}), {0.8, 0.4, 0.2, 1.0}, 2);
}

TEST_F(VulkanRendererShadingTest, AStoredMaterialAndItsInstanceEachDrawTheSumOfTheirOwnResources)
{
    // What the material adds up, in 255ths of red: the tint, the two textures of the array, the 3D texture, the cube,
    // the storage buffer and the texel buffer. The instance's are others, in green.
    constexpr std::array<uint8_t, 7> kBaseValues{10, 16, 22, 28, 34, 40, 46};
    constexpr std::array<uint8_t, 7> kInstanceValues{6, 10, 14, 18, 22, 26, 30};

    const auto sampler = device().createSampler(SamplerDescription{});
    ASSERT_TRUE(sampler.has_value()) << sampler.error().message;

    // A 1 x 1 texture of the dimension, every layer of it holding `colour`.
    const auto makeTexture = [this](const TextureDimension dimension, const uint32_t layers,
                                    const std::array<uint8_t, 4> &colour) {
        TextureDescription description{1, 1};
        description.dimension = dimension;
        description.layers = layers;
        const auto texture = device().createTexture(description);
        EXPECT_TRUE(texture.has_value()) << (texture.has_value() ? "" : texture.error().message);
        std::vector<std::byte> bytes;
        for (uint32_t layer = 0; layer < layers; ++layer)
        {
            const auto one = std::as_bytes(std::span(colour));
            bytes.insert(bytes.end(), one.begin(), one.end());
        }
        const TextureHandle handle = texture.value_or(TextureHandle{});
        EXPECT_TRUE(device().writeTexture(handle, bytes).has_value());
        return handle;
    };

    // The tint and the resources holding `values`, each in the channel given.
    const auto describe = [&](const std::array<uint8_t, 7> &values, const size_t channel) {
        const auto colour = [&](const size_t source) {
            std::array<uint8_t, 4> bytes{};
            bytes[channel] = values[source];
            return bytes;
        };
        const auto vector = [&](const size_t source) {
            std::array<float, 4> floats{};
            floats[channel] = static_cast<float>(values[source]) / 255.0f;
            return floats;
        };
        const std::array<float, 4> tint = vector(0);
        const std::array<float, 4> item = vector(5);
        const std::array<float, 4> texel = vector(6);
        const BufferHandle items = ngen::renderer::tests::makeFilledBuffer(
            device(), std::as_bytes(std::span(item)), BufferUsage::Storage);
        const BufferHandle texels = ngen::renderer::tests::makeFilledBuffer(
            device(), std::as_bytes(std::span(texel)), BufferUsage::Texel);

        MaterialInstanceDescription description;
        const auto bytes = std::as_bytes(std::span(tint));
        description.parameters.assign(bytes.begin(), bytes.end());
        description.resources = {
            {{makeTexture(TextureDimension::Texture2D, 1, colour(1)),
              makeTexture(TextureDimension::Texture2D, 1, colour(2))}},
            {{makeTexture(TextureDimension::Texture3D, 1, colour(3))}, TextureDimension::Texture3D},
            {{makeTexture(TextureDimension::TextureCube, 6, colour(4))}, TextureDimension::TextureCube},
            {{*sampler}},
            {{items}},
            {{TexelBuffer{{texels, 0, sizeof(texel)}, TexelFormat::R32G32B32A32Float}}},
        };
        return description;
    };

    const std::vector<std::byte> code = loadSpirv(NGEN_TEST_EVERY_RESOURCE_PATH);
    ASSERT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_EVERY_RESOURCE_PATH;
    const MaterialInstanceDescription baseValues = describe(kBaseValues, 0);
    MaterialDescription description;
    description.spirv = code;
    description.parameters = baseValues.parameters;
    description.resources = baseValues.resources;
    description.frontFace = FrontFace::Clockwise;
    description.depth = false;

    MaterialStore store(device(), Renderer::frameGroupLayout(), Renderer::passGroupLayout());
    const auto material = store.create(description);
    ASSERT_TRUE(material.has_value()) << material.error().message;
    const auto instance = store.createInstance(*material, describe(kInstanceValues, 1));
    ASSERT_TRUE(instance.has_value()) << instance.error().message;

    const MaterialBinding base = *store.find(*material);
    const MaterialBinding other = *store.find(*instance);
    expectColor(drawBound(base.pipeline, base.group, {}), {196.0 / 255.0, 0.0, 0.0, 1.0}, 2);
    expectColor(drawBound(other.pipeline, other.group, {}), {0.0, 126.0 / 255.0, 0.0, 1.0}, 2);
}

// unlit_uv_sets' colour is (uv0.x, uv1.x, uv1.y). uv0 runs from 0 to 1 across and down the image; the second set, where
// the vertices have one, holds uv0.y then a quarter.
TEST_F(VulkanRendererShadingTest, AStoredMaterialReadsBothUvSetsWithTwoAndUv0ForUv1WithOne)
{
    // Position, normal, tangent with its sign, uv0 and, in the first, uv1.
    const std::array<float, 42> twoSets{-1, -1, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 0.25f,  //
                                        3,  -1, 0, 0, 0, 1, 1, 0, 0, 1, 2, 0, 0, 0.25f,  //
                                        -1, 3,  0, 0, 0, 1, 1, 0, 0, 1, 0, 2, 2, 0.25f};
    const std::array<float, 36> oneSet{-1, -1, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0,  //
                                       3,  -1, 0, 0, 0, 1, 1, 0, 0, 1, 2, 0,  //
                                       -1, 3,  0, 0, 0, 1, 1, 0, 0, 1, 0, 2};
    const std::array<uint16_t, 3> indices{0, 1, 2};
    const std::vector<std::byte> code = loadSpirv(NGEN_TEST_UV_SETS_PATH);
    ASSERT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_UV_SETS_PATH;

    MaterialStore store(device(), Renderer::frameGroupLayout(), Renderer::passGroupLayout());
    const auto drawn = [&](const VertexLayout layout, const std::span<const std::byte> vertices) {
        MaterialDescription description;
        description.spirv = code;
        description.frontFace = FrontFace::Clockwise;
        description.depth = false;
        description.vertexLayout = layout;
        const auto material = store.create(description);
        EXPECT_TRUE(material.has_value()) << (material.has_value() ? "" : material.error().message);
        if (!material)
        {
            return std::vector<Pixel>{};
        }
        MaterialDraw materialDraw;
        materialDraw.pipeline = store.find(*material)->pipeline;
        materialDraw.vertices = vertices;
        materialDraw.indices = indices;
        return drawMaterial(*this, materialDraw);
    };
    const std::vector<Pixel> two = drawn(VertexLayout::TwoUvSets, std::as_bytes(std::span(twoSets)));
    const std::vector<Pixel> one = drawn(VertexLayout::OneUvSet, std::as_bytes(std::span(oneSet)));
    ASSERT_EQ(two.size(), size_t{kExtent.width} * kExtent.height);
    ASSERT_EQ(one.size(), two.size());

    for (uint32_t y = 0; y < kExtent.height; ++y)
    {
        for (uint32_t x = 0; x < kExtent.width; ++x)
        {
            SCOPED_TRACE(::testing::Message() << "pixel " << x << ", " << y);
            const double u = (x + 0.5) / kExtent.width;
            const double v = (y + 0.5) / kExtent.height;
            const size_t index = size_t{y} * kExtent.width + x;
            ASSERT_NO_FATAL_FAILURE(expectColor({two[index]}, {u, v, 0.25, 1.0}, 2));
            ASSERT_NO_FATAL_FAILURE(expectColor({one[index]}, {u, u, v, 1.0}, 2));
        }
    }
}

// unlit_probe_swapped has unlit_probe's block and gives its colour with red and blue swapped.
TEST_F(VulkanRendererShadingTest, AStoredMaterialWhoseShaderIsReplacedDrawsAsTheOtherShaderWithItsOwnParameters)
{
    const UnlitParameters parameters{{0.8f, 0.4f, 0.2f, 1.0f}};
    const std::span<const std::byte> bytes = std::as_bytes(std::span(&parameters, 1));
    const std::vector<std::byte> code = loadSpirv(NGEN_TEST_UNLIT_PROBE_PATH);
    ASSERT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_UNLIT_PROBE_PATH;
    const std::vector<std::byte> swapped = loadSpirv(NGEN_TEST_UNLIT_PROBE_SWAPPED_PATH);
    ASSERT_FALSE(swapped.empty()) << "the compiled material is missing: " << NGEN_TEST_UNLIT_PROBE_SWAPPED_PATH;

    MaterialDescription description;
    description.spirv = code;
    description.parameters.assign(bytes.begin(), bytes.end());
    description.frontFace = FrontFace::Clockwise;
    description.depth = false;
    MaterialStore store(device(), Renderer::frameGroupLayout(), Renderer::passGroupLayout());
    const auto material = store.create(description);
    ASSERT_TRUE(material.has_value()) << material.error().message;
    description.spirv = swapped;
    const auto other = store.create(description);
    ASSERT_TRUE(other.has_value()) << other.error().message;

    const auto drawn = [&](const MaterialHandle handle) {
        const MaterialBinding binding = *store.find(handle);
        return drawBound(binding.pipeline, binding.group, {});
    };
    expectColor(drawn(*material), {0.8, 0.4, 0.2, 1.0}, 1);

    const auto replaced = store.replaceShader(*material, swapped);
    ASSERT_TRUE(replaced.has_value()) << replaced.error().message;

    expectColor(drawn(*other), {0.2, 0.4, 0.8, 1.0}, 1);
    expectColor(drawn(*material), {0.2, 0.4, 0.8, 1.0}, 1);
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
