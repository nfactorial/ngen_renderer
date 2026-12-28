// Spec: tone-mapper. Behaviour changes go through it.
// What the tone mapper draws, on a real Vulkan device with validation on: its items are recorded into an image and read
// back. Labelled gpu.
#include "half_float.h"
#include "material_draw.h"

#include <ngen/renderer/tone_mapper.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::halfFloat;
using ngen::rhi::vulkan::test_support::expectColor;
using ngen::rhi::vulkan::test_support::kExtent;
using ngen::rhi::vulkan::test_support::Pixel;
using ngen::rhi::vulkan::test_support::VulkanDeviceOffscreenTest;

namespace
{
    using Rgb = std::array<float, 3>;

    // Unlike anything the tests draw, so that what is left of it is what was not drawn over.
    constexpr std::array<float, 4> kClearColor{0, 0, 1, 1};

    // What white, (1, 1, 1), is tone mapped to.
    constexpr double kWhite = 0.888;

    class VulkanRendererToneMapper : public VulkanDeviceOffscreenTest
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(create(1));
            auto created = ToneMapper::create(device());
            ASSERT_TRUE(created.has_value()) << created.error().message;
            mapper.emplace(std::move(*created));
        }

        // The tone mapper's resources go before the device.
        void TearDown() override
        {
            mapper.reset();
            VulkanDeviceOffscreenTest::TearDown();
        }

        // A float texture of the size, its texel (x, y) being colourAt(x, y).
        template <typename ColourAt>
        [[nodiscard]] TextureHandle makeSource(const uint32_t width, const uint32_t height, const ColourAt &colourAt)
        {
            std::vector<uint16_t> texels;
            for (uint32_t y = 0; y < height; ++y)
            {
                for (uint32_t x = 0; x < width; ++x)
                {
                    const Rgb colour = colourAt(x, y);
                    texels.insert(texels.end(), {halfFloat(colour[0]), halfFloat(colour[1]), halfFloat(colour[2]),
                                                 halfFloat(1)});
                }
            }
            const auto texture = device().createTexture({width, height, TextureFormat::R16G16B16A16Float});
            EXPECT_TRUE(texture.has_value());
            const TextureHandle handle = texture.value_or(TextureHandle{});
            EXPECT_TRUE(device().writeTexture(handle, std::as_bytes(std::span(texels))).has_value());
            return handle;
        }

        // Clears the image, draws the tone mapper's item of the texture over the area, and gives the pixels.
        [[nodiscard]] std::vector<Pixel> drawItem(const TextureHandle source,
                                                  const std::array<float, 4> &area = {0, 0, 1, 1},
                                                  const std::array<float, 4> &rotation = {1, 0, 0, 1})
        {
            const auto group = mapper->createGroup(source);
            EXPECT_TRUE(group.has_value()) << (group.has_value() ? "" : group.error().message);
            FrameConstants constants(16);
            const auto item =
                mapper->item(StageId{0}, group.value_or(BindGroupHandle{}), constants, area);
            EXPECT_TRUE(item.has_value()) << (item.has_value() ? "" : item.error().message);
            if (!item)
            {
                return {};
            }
            const std::vector<std::byte> pool(kLightPoolBytes);
            const BindGroupHandle frameGroup = ngen::renderer::tests::makeUniformGroup(
                device(), Renderer::frameGroupLayout(), {std::as_bytes(std::span(rotation)), pool});

            return render([&](CommandList &commands) {
                commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, kClearColor});
                commands.bindPipeline(item->pipeline);
                commands.bindGroup(BindingSlot::Frame, frameGroup);
                commands.bindGroup(BindingSlot::Material, item->group);
                commands.pushConstants(constants.bytes(item->pushConstants).value());
                commands.draw(item->vertexCount, item->instanceCount, item->firstVertex, item->firstInstance);
                commands.endRendering();
            });
        }

        // Every pixel for which `inside(x, y)` holds is `want`, and every other is the clear colour.
        template <typename Inside>
        static void expectDrawn(const std::vector<Pixel> &pixels, const Inside &inside, const double want)
        {
            ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
            for (uint32_t i = 0; i < pixels.size(); ++i)
            {
                SCOPED_TRACE(i);
                if (inside(i % kExtent.width, i / kExtent.width))
                {
                    expectColor({pixels[i]}, {want, want, want, 1}, 2);
                }
                else
                {
                    expectColor({pixels[i]}, {kClearColor[0], kClearColor[1], kClearColor[2], 1}, 2);
                }
            }
        }

        std::optional<ToneMapper> mapper;
    };
} // namespace

TEST_F(VulkanRendererToneMapper, OneColourComesOutThroughTheFittedCurveSrgbEncoded)
{
    struct Case
    {
        Rgb texture;
        Rgb output;
    };
    const std::vector<Case> cases{
        {{0, 0, 0}, {0, 0, 0}},
        {{0.18f, 0.18f, 0.18f}, {0.499f, 0.499f, 0.499f}},
        {{1, 1, 1}, {0.888f, 0.888f, 0.888f}},
        {{1, 0.5f, 0.25f}, {0.901f, 0.779f, 0.638f}},
        {{4, 0.5f, 0.1f}, {1, 0.838f, 0.586f}},
        {{100, 100, 100}, {1, 1, 1}},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(testing::Message() << current.texture[0] << ", " << current.texture[1] << ", "
                                        << current.texture[2]);
        const TextureHandle source =
            makeSource(kExtent.width, kExtent.height, [&](uint32_t, uint32_t) { return current.texture; });
        expectColor(drawItem(source), {current.output[0], current.output[1], current.output[2], 1}, 2);
    }
}

TEST_F(VulkanRendererToneMapper, AnAreaOfTheRightHalfLeavesTheLeftHalfAsItWas)
{
    const TextureHandle white =
        makeSource(kExtent.width, kExtent.height, [](uint32_t, uint32_t) { return Rgb{1, 1, 1}; });
    expectDrawn(drawItem(white, {0.5f, 0, 0.5f, 1}),
                [](const uint32_t x, uint32_t) { return x >= kExtent.width / 2; }, kWhite);
}

// The texture has a texel for each pixel of the area, so each pixel reads one texel.
TEST_F(VulkanRendererToneMapper, TheTexturesTopLeftTexelIsAtTheAreasTopLeft)
{
    const TextureHandle source = makeSource(kExtent.width / 2, kExtent.height / 2, [](const uint32_t x,
                                                                                      const uint32_t y) {
        const float value = x == 0 && y == 0 ? 1.0f : 0.0f;
        return Rgb{value, value, value};
    });
    const std::vector<Pixel> pixels = drawItem(source, {0.5f, 0.5f, 0.5f, 0.5f});
    ASSERT_EQ(pixels.size(), size_t{kExtent.width} * kExtent.height);
    for (uint32_t i = 0; i < pixels.size(); ++i)
    {
        SCOPED_TRACE(i);
        const uint32_t x = i % kExtent.width;
        const uint32_t y = i / kExtent.width;
        if (x < kExtent.width / 2 || y < kExtent.height / 2)
        {
            expectColor({pixels[i]}, {0, 0, 1, 1}, 2);
        }
        else
        {
            const double want = x == kExtent.width / 2 && y == kExtent.height / 2 ? kWhite : 0;
            expectColor({pixels[i]}, {want, want, want, 1}, 2);
        }
    }
}

// Rotate90 takes clip (x, y) to (-y, x), so the window's right half is the image's bottom half.
TEST_F(VulkanRendererToneMapper, TheAreaIsInTheWindowsOrientationUnderTheFramesRotation)
{
    const TextureHandle white =
        makeSource(kExtent.width, kExtent.height, [](uint32_t, uint32_t) { return Rgb{1, 1, 1}; });
    expectDrawn(drawItem(white, {0.5f, 0, 0.5f, 1}, {0, -1, 1, 0}),
                [](uint32_t, const uint32_t y) { return y >= kExtent.height / 2; }, kWhite);
}
