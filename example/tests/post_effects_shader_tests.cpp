// Spec: example-post-effects. Behaviour changes go through it.
// What post_effects.slang and glow_material.slang output, on a real Vulkan device with validation on: each effect is
// drawn over an image with the scene's own pipeline description, and read back. Labelled gpu.
#include "post_effects.h"

#include "material_quad.h"
#include "spirv_file.h"

#include "../support/parameters.h"

#include <ngen/renderer/renderer.h>
#include <ngen/rhi/descriptions.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using example::tests::drawQuad;
using example::tests::expectPixel;
using ngen::rhi::vulkan::test_support::expectColor;
using ngen::rhi::vulkan::test_support::kExtent;
using ngen::rhi::vulkan::test_support::loadSpirv;
using ngen::rhi::vulkan::test_support::Pixel;
using ngen::rhi::vulkan::test_support::VulkanDeviceOffscreenTest;

namespace
{
    using Rgb = std::array<float, 3>;

    // The 16-bit float of a value from 0 up, rounded to the nearest, for values no smaller than a 16-bit float's
    // smallest normal one, and 0.
    [[nodiscard]] uint16_t halfFloat(const float value)
    {
        if (value == 0)
        {
            return 0;
        }
        int exponent = 0;
        const float fraction = std::frexp(value, &exponent); // from 0.5 up to 1
        const auto mantissa = static_cast<int>(std::lround((fraction * 2 - 1) * 1024));
        // A mantissa rounded up to 1024 carries into the exponent, as it should.
        return static_cast<uint16_t>(((exponent - 1 + 15) << 10) + mantissa);
    }

    class PostEffectsShader : public VulkanDeviceOffscreenTest
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(create(1));
            const std::vector<std::byte> code = loadSpirv(NGEN_TEST_POST_EFFECTS_SHADER_PATH);
            ASSERT_FALSE(code.empty()) << "the compiled shader is missing: " << NGEN_TEST_POST_EFFECTS_SHADER_PATH;
            shader = makeShader(code);
        }

        // A float texture of the image's size, its texel (x, y) being colourAt(x, y).
        template <typename ColourAt> [[nodiscard]] TextureHandle makeSource(const ColourAt &colourAt)
        {
            std::vector<uint16_t> texels;
            for (uint32_t y = 0; y < kExtent.height; ++y)
            {
                for (uint32_t x = 0; x < kExtent.width; ++x)
                {
                    const Rgb colour = colourAt(x, y);
                    texels.insert(texels.end(), {halfFloat(colour[0]), halfFloat(colour[1]), halfFloat(colour[2]),
                                                 halfFloat(1)});
                }
            }
            const auto texture = device().createTexture(
                {kExtent.width, kExtent.height, TextureFormat::R16G16B16A16Float});
            EXPECT_TRUE(texture.has_value());
            const TextureHandle handle = texture.value_or(TextureHandle{});
            EXPECT_TRUE(device().writeTexture(handle, std::as_bytes(std::span(texels))).has_value());
            return handle;
        }

        [[nodiscard]] TextureHandle makeFlatSource(const Rgb &colour)
        {
            return makeSource([&](uint32_t, uint32_t) { return colour; });
        }

        // Draws the entry over the image, reading `textures`.
        [[nodiscard]] std::vector<Pixel> drawEffect(const char *const entry,
                                                    const std::vector<TextureHandle> &textures,
                                                    const std::array<float, 4> &values,
                                                    const std::array<float, 4> &rotation = {1, 0, 0, 1})
        {
            const GraphicsPipelineDescription description = example::effectPipelineDescription(
                shader, entry, static_cast<uint32_t>(textures.size()), SwapChainTarget{});
            const PipelineHandle pipeline = makePipeline(description);
            const auto sampler = device().createSampler(
                {Filter::Linear, Filter::Linear, AddressMode::ClampToEdge, AddressMode::ClampToEdge});
            EXPECT_TRUE(sampler.has_value());
            BindGroupDescription groupDescription{
                description.groups[static_cast<uint32_t>(BindingSlot::Material)],
                {{0, sampler.value_or(SamplerHandle{})}}};
            for (uint32_t i = 0; i < textures.size(); ++i)
            {
                groupDescription.entries.push_back({i + 1, textures[i]});
            }
            const auto group = device().createBindGroup(groupDescription);
            EXPECT_TRUE(group.has_value()) << (group.has_value() ? "" : group.error().message);
            const std::vector<std::byte> pool(kLightPoolBytes);
            const BindGroupHandle frameGroup = ngen::renderer::tests::makeUniformGroup(
                device(), Renderer::frameGroupLayout(), {std::as_bytes(std::span(rotation)), pool});

            return render([&](CommandList &commands) {
                commands.beginRendering(ColorTarget{});
                commands.bindPipeline(pipeline);
                commands.bindGroup(BindingSlot::Frame, frameGroup);
                commands.bindGroup(BindingSlot::Material, group.value_or(BindGroupHandle{}));
                commands.pushConstants(std::as_bytes(std::span(values)));
                commands.draw(3);
                commands.endRendering();
            });
        }

        ShaderHandle shader;
    };

    // The blur's weight of the sample k steps away: exp(-k^2 / 8) over the sum of the nine.
    [[nodiscard]] double blurWeight(const int k)
    {
        if (std::abs(k) > 4)
        {
            return 0;
        }
        double sum = 0;
        for (int j = -4; j <= 4; ++j)
        {
            sum += std::exp(-j * j / 8.0);
        }
        return std::exp(-k * k / 8.0) / sum;
    }
} // namespace

TEST_F(PostEffectsShader, TheBrightPassKeepsWhatIsAboveTheThresholdKeepingTheHue)
{
    expectColor(drawEffect("brightMain", {makeFlatSource({0.8f, 0.4f, 0.2f})}, {0.4f, 0, 0, 0}),
                {0.4, 0.2, 0.1, 1}, 2);
}

TEST_F(PostEffectsShader, TheBrightPassGivesBlackForWhatIsAtTheThreshold)
{
    expectColor(drawEffect("brightMain", {makeFlatSource({0.4f, 0.4f, 0.4f})}, {0.4f, 0, 0, 0}), {0, 0, 0, 1}, 2);
    // Below it too, and black stays black rather than dividing by 0.
    expectColor(drawEffect("brightMain", {makeFlatSource({0, 0, 0})}, {0, 0, 0, 0}), {0, 0, 0, 1}, 2);
}

TEST_F(PostEffectsShader, ABlurOfOneColourGivesItWithAnyStep)
{
    const TextureHandle source = makeFlatSource({0.8f, 0.4f, 0.2f});
    for (const std::array<float, 4> &step :
         {std::array<float, 4>{0.0f, 0, 0, 0}, std::array<float, 4>{0.1f, 0, 0, 0},
          std::array<float, 4>{0, 0.37f, 0, 0}})
    {
        expectColor(drawEffect("blurMain", {source}, step), {0.8, 0.4, 0.2, 1}, 2);
    }
}

// A step of one texel over an image the source's size reads whole texels, so a line 1 texel wide spreads into the
// weights themselves.
TEST_F(PostEffectsShader, ABlurSpreadsALineByItsWeightsAlongItsStep)
{
    for (const bool across : {true, false})
    {
        SCOPED_TRACE(across ? "across" : "down");
        const TextureHandle source = makeSource([across](const uint32_t x, const uint32_t y) {
            const float value = (across ? x : y) == 8 ? 1.0f : 0.0f;
            return Rgb{value, value, value};
        });
        const float texel = 1.0f / kExtent.width;
        const auto pixels = drawEffect("blurMain", {source}, {across ? texel : 0, across ? 0 : texel, 0, 0});
        ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
        for (uint32_t i = 0; i < pixels.size(); ++i)
        {
            SCOPED_TRACE(i);
            const int place = static_cast<int>(across ? i % kExtent.width : i / kExtent.width);
            const double want = blurWeight(place - 8);
            expectPixel(pixels[i], {want, want, want, 1});
        }
    }
}

TEST_F(PostEffectsShader, ToneMappingAddsTheBloomExposesAndEncodesSrgb)
{
    const TextureHandle sceneTexture = makeFlatSource({0.75f, 0.25f, 0});
    const TextureHandle bloom = makeFlatSource({0.5f, 0.5f, 0});
    expectColor(drawEffect("toneMapMain", {sceneTexture, bloom}, {1, 0.5f, 0, 0}), {0.817, 0.660, 0, 1}, 2);
    // Twice the exposure: 1 - exp(-2) and 1 - exp(-1), encoded.
    expectColor(drawEffect("toneMapMain", {sceneTexture, bloom}, {2, 0.5f, 0, 0}), {0.938, 0.817, 0, 1}, 2);
}

// The source's quarters each have a colour of their own: red top left, green top right, blue bottom left and white
// bottom right. A bright pass with no threshold copies it.
TEST_F(PostEffectsShader, TheTriangleCoversTheImageWithUvFromItsTopLeftAndFollowsTheFramesRotation)
{
    const Rgb red{1, 0, 0};
    const Rgb green{0, 1, 0};
    const Rgb blue{0, 0, 1};
    const Rgb white{1, 1, 1};
    const TextureHandle source = makeSource([&](const uint32_t x, const uint32_t y) {
        const bool right = x >= kExtent.width / 2;
        return y < kExtent.height / 2 ? (right ? green : red) : (right ? white : blue);
    });

    // The colours expected in the image's quarters: top left, top right, bottom left, bottom right.
    const auto expectQuarters = [](const std::vector<Pixel> &pixels, const std::array<Rgb, 4> &quarters) {
        ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
        for (uint32_t i = 0; i < pixels.size(); ++i)
        {
            SCOPED_TRACE(i);
            const size_t quarter = (i / kExtent.width >= kExtent.height / 2 ? 2 : 0) +
                                   (i % kExtent.width >= kExtent.width / 2 ? 1 : 0);
            const Rgb &want = quarters[quarter];
            expectPixel(pixels[i], {want[0], want[1], want[2], 1});
        }
    };
    expectQuarters(drawEffect("brightMain", {source}, {0, 0, 0, 0}), {red, green, blue, white});
    // Rotate90, which takes clip (1, 0) to (0, 1).
    expectQuarters(drawEffect("brightMain", {source}, {0, 0, 0, 0}, {0, -1, 1, 0}), {blue, red, white, green});
}

// With an ambient light of 1 and no others the Standard model gives the albedo, plus what is emitted.
TEST_F(PostEffectsShader, TheGlowMaterialGivesItsAlbedoAndItsGlowTimesItsStrength)
{
    const std::vector<std::byte> code = loadSpirv(NGEN_TEST_GLOW_MATERIAL_PATH);
    ASSERT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_GLOW_MATERIAL_PATH;
    MaterialDescription description;
    description.spirv = code;
    // Albedo, roughness and metalness, then the glow's colour and strength.
    description.parameters = example::parameterBytes(
        std::array<float, 12>{0.3f, 0.2f, 0.1f, 1, 1, 0, 0, 0, 0.2f, 0.1f, 0.05f, 2});
    const auto pixels = drawQuad(*this, description, {1, 1, 1}, {});
    ASSERT_FALSE(pixels.empty());
    for (const Pixel &pixel : pixels)
    {
        expectPixel(pixel, {0.7, 0.4, 0.2, 1});
    }
}
