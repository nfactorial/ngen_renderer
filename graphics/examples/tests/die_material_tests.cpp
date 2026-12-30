// Spec: example-upscaled. Behaviour changes go through it.
// What die_material.slang outputs, on a real Vulkan device with validation on: a quad covering a small image, its uv0
// running over the image, is drawn with the material and read back. Labelled gpu.
#include "material_quad.h"
#include "spirv_file.h"

#include "../support/parameters.h"
#include "../support/texture.h"

#include <ngen/rhi/descriptions.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using example::tests::drawQuad;
using example::tests::expectPixel;
using example::tests::uvOf;
using ngen::rhi::vulkan::test_support::kExtent;
using ngen::rhi::vulkan::test_support::loadSpirv;
using ngen::rhi::vulkan::test_support::Pixel;
using ngen::rhi::vulkan::test_support::VulkanDeviceOffscreenTest;

namespace
{
    // The values of the material's block.
    struct Parameters
    {
        std::array<float, 4> albedoRoughness{0.6f, 0.4f, 0.2f, 0.8f};
        std::array<float, 4> spotAlbedo{0.1f, 0.3f, 0.5f, 0};
    };

    // Three texels, differing in red: a whole spot, part of one as at a spot's edge, and none. Their green and blue
    // differ from their red.
    constexpr uint8_t kPartRed = 64;
    constexpr std::array<uint8_t, 12> kSpots = {255, 0, 0, 255, kPartRed, 200, 230, 255, 0, 255, 255, 255};

    constexpr double kPart = kPartRed / 255.0;

    // uv1 is uv0 with its components swapped, so that the texels cover the image in bands from top to bottom when the
    // texture is read at uv1, and from left to right at uv0.
    constexpr std::array<std::array<float, 2>, 4> kSwapped = {{{0, 0}, {0, 1}, {1, 1}, {1, 0}}};

    // 0.04 / (4 r^4), the highlight of a non-metal of roughness 0.8 lit and seen head on by a light of intensity pi.
    constexpr double kHighlight = 0.0244;

    class DieMaterial : public VulkanDeviceOffscreenTest
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(create(1));
        }

        // Premultiplied, so that the alpha read back is the material's.
        [[nodiscard]] std::vector<Pixel> drawDie(const std::array<float, 3> &ambient, const std::vector<Light> &lights)
        {
            const std::vector<std::byte> code = loadSpirv(NGEN_TEST_DIE_MATERIAL_PATH);
            EXPECT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_DIE_MATERIAL_PATH;
            const auto spots = example::createFilledTexture(device(), {3, 1, TextureFormat::R8G8B8A8Unorm},
                                                            std::as_bytes(std::span(kSpots)));
            EXPECT_TRUE(spots.has_value());
            const auto sampler = device().createSampler(
                {Filter::Nearest, Filter::Nearest, AddressMode::ClampToEdge, AddressMode::ClampToEdge});
            EXPECT_TRUE(sampler.has_value());
            if (!spots || !sampler)
            {
                return {};
            }

            const Parameters parameters;
            MaterialDescription description;
            description.spirv = code;
            description.parameters = example::parameterBytes(parameters);
            description.resources = {{.elements = {*spots}}, {.elements = {*sampler}}};
            description.blend = MaterialBlend::Premultiplied;
            return drawQuad(*this, description, ambient, lights, kSwapped);
        }

        // Each pixel is `spot` where the whole spot's texel is sampled, `part` where the part spot's is and `elsewhere`
        // where the last is.
        static void expectBands(const std::vector<Pixel> &pixels, const std::array<double, 4> &spot,
                                const std::array<double, 4> &part, const std::array<double, 4> &elsewhere)
        {
            ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
            const std::array<std::array<double, 4>, 3> bands = {spot, part, elsewhere};
            for (size_t i = 0; i < pixels.size(); ++i)
            {
                SCOPED_TRACE(i);
                expectPixel(pixels[i], bands[static_cast<size_t>(uvOf(i)[1] * bands.size())]);
            }
        }
    };
} // namespace

// With an ambient light of 1 and no others, the Standard model gives the albedo, which is s of the way from the die's
// (0.6, 0.4, 0.2) to the spots' (0.1, 0.3, 0.5).
TEST_F(DieMaterial, ItsAlbedoIsTheDiesAwayFromTheSpotsAndTheSpotsOnThem)
{
    expectBands(drawDie({1, 1, 1}, {}), {0.1, 0.3, 0.5, 1}, {0.6 - 0.5 * kPart, 0.4 - 0.1 * kPart, 0.2 + 0.3 * kPart, 1},
                {0.6, 0.4, 0.2, 1});
}

TEST_F(DieMaterial, ItEmitsNothing)
{
    expectBands(drawDie({0, 0, 0}, {}), {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1});
}

TEST_F(DieMaterial, ItsRoughnessIsItsBlocks)
{
    DirectionalLight light;
    light.direction = {0, 0, -1};
    light.intensity = std::numbers::pi_v<float>;
    expectBands(drawDie({0, 0, 0}, {light}), {0.1 + kHighlight, 0.3 + kHighlight, 0.5 + kHighlight, 1},
                {0.6 - 0.5 * kPart + kHighlight, 0.4 - 0.1 * kPart + kHighlight, 0.2 + 0.3 * kPart + kHighlight, 1},
                {0.6 + kHighlight, 0.4 + kHighlight, 0.2 + kHighlight, 1});
}
