// Spec: example-mesh. Behaviour changes go through it.
// What mesh_material.slang outputs, on a real Vulkan device with validation on: a quad covering a small image, its uv0
// running over the image, is drawn with the material and read back. Labelled gpu.
#include "material_quad.h"
#include "spirv_file.h"

#include "../support/parameters.h"
#include "../support/texture.h"

#include <ngen/rhi/descriptions.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using example::tests::drawQuad;
using example::tests::expectFlatNormal;
using example::tests::expectPixel;
using example::tests::uvOf;
using ngen::rhi::vulkan::test_support::kExtent;
using ngen::rhi::vulkan::test_support::loadSpirv;
using ngen::rhi::vulkan::test_support::Pixel;
using ngen::rhi::vulkan::test_support::VulkanDeviceOffscreenTest;

namespace
{
    // The values of the material's block. None of them is what a pin defaults to.
    struct Parameters
    {
        std::array<float, 4> albedoAlpha{0.3f, 0.2f, 0.1f, 1};
        std::array<float, 4> surface{0.8f, 0.25f, 3, 0.5f}; // roughness, metalness, ior, specular weight
        std::array<float, 4> specularColor{0.4f, 0.8f, 1, 0};
        std::array<float, 4> emissive{0, 0, 0, 1}; // the spots' colour, then the emissive strength
    };

    constexpr uint32_t kTextureSize = 4;

    // A texel of a texture that differs across u, across v and in each channel. Its alpha is one the material must not
    // use.
    [[nodiscard]] std::array<uint8_t, 4> texel(const uint32_t x, const uint32_t y)
    {
        return {static_cast<uint8_t>(60 + 60 * x), static_cast<uint8_t>(60 + 60 * y),
                static_cast<uint8_t>(255 - 12 * (y * kTextureSize + x)), 128};
    }

    class MeshMaterial : public VulkanDeviceOffscreenTest
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(create(1));
        }

        // Draws the material with a square spots texture of `size` texels a side, `pixels` being its bytes.
        [[nodiscard]] std::vector<Pixel> drawDie(
            const Parameters &parameters, const uint32_t size, const std::span<const uint8_t> pixels,
            const std::array<float, 3> &ambient, const std::vector<Light> &lights = {},
            const MaterialBlend blend = MaterialBlend::Opaque,
            const std::optional<std::array<std::array<float, 2>, 4>> &uv1 = std::nullopt)
        {
            const std::vector<std::byte> code = loadSpirv(NGEN_TEST_MESH_MATERIAL_PATH);
            EXPECT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_MESH_MATERIAL_PATH;
            const auto spots = example::createFilledTexture(
                device(), {size, size, TextureFormat::R8G8B8A8Unorm}, std::as_bytes(pixels));
            EXPECT_TRUE(spots.has_value());
            const auto sampler = device().createSampler(
                {Filter::Nearest, Filter::Nearest, AddressMode::ClampToEdge, AddressMode::ClampToEdge});
            EXPECT_TRUE(sampler.has_value());
            if (!spots || !sampler)
            {
                return {};
            }

            MaterialDescription description;
            description.spirv = code;
            description.parameters = example::parameterBytes(parameters);
            description.resources = {{.elements = {*spots}}, {.elements = {*sampler}}};
            description.blend = blend;
            return drawQuad(*this, description, ambient, lights, uv1);
        }

        // Draws it with a spots texture of one white texel.
        [[nodiscard]] std::vector<Pixel> drawPlain(const Parameters &parameters, const std::array<float, 3> &ambient,
                                                   const std::vector<Light> &lights,
                                                   const MaterialBlend blend = MaterialBlend::Opaque)
        {
            constexpr std::array<uint8_t, 4> white = {255, 255, 255, 255};
            return drawDie(parameters, 1, white, ambient, lights, blend);
        }
    };
} // namespace

// uv1 is uv0 with its components swapped, so reading the texture at uv0 would give its transpose.
TEST_F(MeshMaterial, EmitsTheSpotsColourTimesTheStrengthTimesTheTextureAtUv1)
{
    std::array<uint8_t, kTextureSize * kTextureSize * 4> spots{};
    for (uint32_t y = 0; y < kTextureSize; ++y)
    {
        for (uint32_t x = 0; x < kTextureSize; ++x)
        {
            std::ranges::copy(texel(x, y), spots.begin() + (y * kTextureSize + x) * 4);
        }
    }
    Parameters parameters;
    parameters.emissive = {0.2f, 0.15f, 0.05f, 4};
    const std::array<std::array<float, 2>, 4> swapped = {{{0, 0}, {0, 1}, {1, 1}, {1, 0}}};
    const auto pixels =
        drawDie(parameters, kTextureSize, spots, {0, 0, 0}, {}, MaterialBlend::Opaque, swapped);
    ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        SCOPED_TRACE(i);
        const auto uv = uvOf(i);
        const auto sampled = texel(static_cast<uint32_t>(uv[1] * kTextureSize),
                                   static_cast<uint32_t>(uv[0] * kTextureSize));
        expectPixel(pixels[i], {0.8 * sampled[0] / 255.0, 0.6 * sampled[1] / 255.0, 0.2 * sampled[2] / 255.0, 1});
    }
}

// With an ambient light of 1 and no others, the Standard model gives albedo times opacity, and a premultiplied
// material's opacity is its alpha.
TEST_F(MeshMaterial, UsesItsBlocksAlbedoAndAlpha)
{
    Parameters parameters;
    parameters.albedoAlpha = {0.8f, 0.6f, 0.4f, 0.5f};
    const auto pixels = drawPlain(parameters, {1, 1, 1}, {}, MaterialBlend::Premultiplied);
    ASSERT_FALSE(pixels.empty());
    for (const Pixel &pixel : pixels)
    {
        expectPixel(pixel, {0.4, 0.3, 0.2, 0.5});
    }
}

// A light of intensity pi straight along the normal, seen from the same side, gives the Standard model's albedo *
// (1 - metalness) of diffuse light and f0 / (4 r^4) of highlight. f0 is a non-metal's reflectance,
// ((ior - 1) / (ior + 1))^2 * specularColor * specularWeight, mixed with the albedo by metalness.
TEST_F(MeshMaterial, UsesItsBlocksRoughnessMetalnessIorAndSpecularPins)
{
    DirectionalLight light;
    light.direction = {0, 0, -1};
    light.intensity = std::numbers::pi_v<float>;
    const auto pixels = drawPlain({}, {0, 0, 0}, {light});
    ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
    const auto lit = [](const double albedo, const double specularColor) {
        const double nonMetal = 0.25 * specularColor * 0.5; // ior 3 reflects 0.25
        return albedo * 0.75 + (nonMetal * 0.75 + albedo * 0.25) * 0.25 / std::pow(0.8, 4);
    };
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        SCOPED_TRACE(i);
        expectPixel(pixels[i], {lit(0.3, 0.4), lit(0.2, 0.8), lit(0.1, 1), 1});
    }
}

TEST_F(MeshMaterial, ItsNormalIsFlat)
{
    expectFlatNormal([this](const std::vector<Light> &lights) { return drawPlain({}, {0, 0, 0}, lights); });
}
