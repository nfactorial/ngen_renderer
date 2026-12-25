// Spec: example. Behaviour changes go through it.
// What cube_material.slang outputs, on a real Vulkan device with validation on: a quad covering a small image, its uv
// running over the image, is drawn with the material and read back. Labelled gpu.
#include "material_quad.h"
#include "spirv_file.h"

#include "../support/texture.h"

#include <ngen/rhi/descriptions.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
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
    // The values of the material's block: albedo (rgb, its a unused), then roughness and metalness.
    struct Parameters
    {
        std::array<float, 4> albedo{0.8f, 0.6f, 0.4f, 0.5f};
        std::array<float, 4> roughnessMetalness{1, 0, 0, 0};
    };

    constexpr uint32_t kPatternSize = 4;

    // A texel of a pattern that differs from every other, across u and across v, and in each channel. Its alpha is one
    // the material must not use.
    [[nodiscard]] std::array<uint8_t, 4> texel(const uint32_t x, const uint32_t y)
    {
        return {static_cast<uint8_t>(60 + 60 * x), static_cast<uint8_t>(60 + 60 * y),
                static_cast<uint8_t>(255 - 12 * (y * kPatternSize + x)), 128};
    }

    class CubeMaterial : public VulkanDeviceOffscreenTest
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(create(1));
        }

        // Draws the material with a square pattern of `size` texels a side, `pixels` being its bytes.
        [[nodiscard]] std::vector<Pixel> drawCube(const MaterialBlend blend, const Parameters &parameters,
                                                  const uint32_t size, const std::span<const uint8_t> pixels,
                                                  const std::array<float, 3> &ambient,
                                                  const std::vector<Light> &lights = {})
        {
            const std::vector<std::byte> code = loadSpirv(NGEN_TEST_CUBE_MATERIAL_PATH);
            EXPECT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_CUBE_MATERIAL_PATH;
            const auto pattern = example::createFilledTexture(
                device(), {size, size, TextureFormat::R8G8B8A8Unorm}, std::as_bytes(pixels));
            EXPECT_TRUE(pattern.has_value());
            const auto sampler = device().createSampler(
                {Filter::Nearest, Filter::Nearest, AddressMode::Repeat, AddressMode::Repeat});
            EXPECT_TRUE(sampler.has_value());
            if (!pattern || !sampler)
            {
                return {};
            }

            const std::span<const std::byte> block = std::as_bytes(std::span(&parameters, 1));
            MaterialDescription description;
            description.spirv = code;
            description.parameters.assign(block.begin(), block.end());
            description.resources = {{.elements = {*pattern}}, {.elements = {*sampler}}};
            description.blend = blend;
            return drawQuad(*this, description, ambient, lights);
        }

        // Draws it with a pattern of one white texel, so its albedo is the block's.
        [[nodiscard]] std::vector<Pixel> drawPlain(const Parameters &parameters, const std::array<float, 3> &ambient,
                                                   const std::vector<Light> &lights)
        {
            constexpr std::array<uint8_t, 4> white = {255, 255, 255, 255};
            return drawCube(MaterialBlend::Opaque, parameters, 1, white, ambient, lights);
        }
    };
} // namespace

// With an ambient light of 1 and no others, the Standard model gives albedo times opacity. A premultiplied material's
// opacity is its alpha, which is also what it writes over a transparent black image.
TEST_F(CubeMaterial, ItsAlbedoIsTheBlocksTimesThePatternAtUvAndItsAlphaOne)
{
    std::array<uint8_t, kPatternSize * kPatternSize * 4> pattern{};
    for (uint32_t y = 0; y < kPatternSize; ++y)
    {
        for (uint32_t x = 0; x < kPatternSize; ++x)
        {
            std::ranges::copy(texel(x, y), pattern.begin() + (y * kPatternSize + x) * 4);
        }
    }
    const auto pixels = drawCube(MaterialBlend::Premultiplied, {}, kPatternSize, pattern, {1, 1, 1});
    ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        SCOPED_TRACE(i);
        const auto uv = uvOf(i);
        const auto sampled = texel(static_cast<uint32_t>(uv[0] * kPatternSize),
                                   static_cast<uint32_t>(uv[1] * kPatternSize));
        expectPixel(pixels[i], {0.8 * sampled[0] / 255.0, 0.6 * sampled[1] / 255.0, 0.4 * sampled[2] / 255.0, 1});
    }
}

TEST_F(CubeMaterial, EmitsNothingWithNoLight)
{
    const auto pixels = drawPlain({}, {0, 0, 0}, {});
    ASSERT_FALSE(pixels.empty());
    for (const Pixel &pixel : pixels)
    {
        expectPixel(pixel, {0, 0, 0, 1});
    }
}

// A light of intensity pi straight along the normal, seen from the same side, with roughness r and metalness m gives
// the Standard model's albedo * (1 - m) of diffuse light and f0 / (4 r^4) of highlight, f0 being 0.04 (1 - m) + albedo m.
TEST_F(CubeMaterial, UsesItsBlocksRoughnessAndMetalness)
{
    Parameters parameters;
    parameters.roughnessMetalness = {0.8f, 0.25f, 0, 0};
    DirectionalLight light;
    light.direction = {0, 0, -1};
    light.intensity = std::numbers::pi_v<float>;
    const auto pixels = drawPlain(parameters, {0, 0, 0}, {light});
    ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
    const auto lit = [](const double albedo) {
        return albedo * 0.75 + (0.03 + 0.25 * albedo) * 0.25 / std::pow(0.8, 4);
    };
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        SCOPED_TRACE(i);
        expectPixel(pixels[i], {lit(0.8), lit(0.6), lit(0.4), 1});
    }
}

TEST_F(CubeMaterial, ItsNormalIsFlat)
{
    expectFlatNormal([this](const std::vector<Light> &lights) { return drawPlain({}, {0, 0, 0}, lights); });
}
