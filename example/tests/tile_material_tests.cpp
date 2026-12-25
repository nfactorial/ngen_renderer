// Spec: example. Behaviour changes go through it.
// What tile_material.slang outputs, on a real Vulkan device with validation on: a quad covering a small image, its uv
// running over the image, is drawn with the material and read back. Labelled gpu.
#include "material_quad.h"
#include "spirv_file.h"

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
    // The material's block: albedo and alpha, roughness and metalness, then the alpha rings and checkerboard squares.
    struct Parameters
    {
        std::array<float, 4> albedoAlpha{0.8f, 0.6f, 0.4f, 0.8f};
        std::array<float, 4> roughnessMetalness{1, 0, 0, 0};
        std::array<float, 4> pattern{};
    };

    class TileMaterial : public VulkanDeviceOffscreenTest
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(create(1));
        }

        // Draws the material with that blend.
        [[nodiscard]] std::vector<Pixel> drawTile(const MaterialBlend blend, const Parameters &parameters,
                                                  const std::array<float, 3> &ambient,
                                                  const std::vector<Light> &lights = {})
        {
            const std::vector<std::byte> code = loadSpirv(NGEN_TEST_TILE_MATERIAL_PATH);
            EXPECT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_TILE_MATERIAL_PATH;
            const std::span<const std::byte> block = std::as_bytes(std::span(&parameters, 1));

            MaterialDescription description;
            description.spirv = code;
            description.parameters.assign(block.begin(), block.end());
            description.blend = blend;
            return drawQuad(*this, description, ambient, lights);
        }
    };
} // namespace

// With an ambient light of 1 and no others, the Standard model gives albedo times opacity. A premultiplied material's
// opacity is its alpha, which is also what it writes over a transparent black image.
TEST_F(TileMaterial, WithoutAPatternGivesItsBlocksAlbedoAndAlpha)
{
    const auto pixels = drawTile(MaterialBlend::Premultiplied, {}, {1, 1, 1});
    ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        SCOPED_TRACE(i);
        expectPixel(pixels[i], {0.8 * 0.8, 0.6 * 0.8, 0.4 * 0.8, 0.8});
    }
}

TEST_F(TileMaterial, RingsShapeTheAlphaByItsDistanceFromTheMiddleOfUv)
{
    Parameters parameters;
    parameters.pattern = {2, 0, 0, 0};
    const auto pixels = drawTile(MaterialBlend::Premultiplied, parameters, {1, 1, 1});
    ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        SCOPED_TRACE(i);
        const auto uv = uvOf(i);
        const double r = std::hypot(uv[0] - 0.5, uv[1] - 0.5);
        const double alpha = 0.8 * (0.5 + 0.5 * std::cos(2 * std::numbers::pi * 2 * r));
        expectPixel(pixels[i], {0.8 * alpha, 0.6 * alpha, 0.4 * alpha, alpha});
    }
}

TEST_F(TileMaterial, ACheckerboardQuartersTheAlbedoOfEveryOtherSquare)
{
    Parameters parameters;
    parameters.pattern = {0, 4, 0, 0};
    const auto pixels = drawTile(MaterialBlend::Opaque, parameters, {1, 1, 1});
    ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
    // Which of the two colours the first square has is not fixed; each neighbour has the other.
    const bool firstIsDark = pixels[0][2] < 128;
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        SCOPED_TRACE(i);
        const auto uv = uvOf(i);
        const bool likeFirst = (static_cast<int>(uv[0] * 4) + static_cast<int>(uv[1] * 4)) % 2 == 0;
        const double scale = likeFirst == firstIsDark ? 0.25 : 1.0;
        expectPixel(pixels[i], {0.8 * scale, 0.6 * scale, 0.4 * scale, 1});
    }
}

TEST_F(TileMaterial, EmitsNothingWithNoLight)
{
    const auto pixels = drawTile(MaterialBlend::Opaque, {}, {0, 0, 0});
    ASSERT_FALSE(pixels.empty());
    for (const Pixel &pixel : pixels)
    {
        expectPixel(pixel, {0, 0, 0, 1});
    }
}

// A light of intensity pi straight along the normal, seen from the same side, with roughness r and metalness m gives
// the Standard model's albedo * (1 - m) of diffuse light and f0 / (4 r^4) of highlight, f0 being 0.04 (1 - m) + albedo m.
TEST_F(TileMaterial, UsesItsBlocksRoughnessAndMetalness)
{
    Parameters parameters;
    parameters.roughnessMetalness = {0.8f, 0.25f, 0, 0};
    DirectionalLight light;
    light.direction = {0, 0, -1};
    light.intensity = std::numbers::pi_v<float>;
    const auto pixels = drawTile(MaterialBlend::Opaque, parameters, {0, 0, 0}, {light});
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

TEST_F(TileMaterial, ItsNormalIsFlat)
{
    expectFlatNormal([this](const std::vector<Light> &lights) {
        return drawTile(MaterialBlend::Opaque, {}, {0, 0, 0}, lights);
    });
}
