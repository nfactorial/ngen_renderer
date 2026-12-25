// Spec: rhi-descriptions, rhi-vulkan. Behaviour changes go through them.
// What a shader reads from a texture of each dimension, and the dimension a bind group's layout asks for.
#include "offscreen_test.h"
#include "test_support.h"

#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using ngen::ErrorCode;
using test_support::Color;
using test_support::expectColor;
using test_support::MessageLog;
using test_support::Pixel;
using test_support::VulkanDeviceOffscreenTest;

namespace
{
    // A shader's coordinate, as the push constants carry it; each dimension reads the leading components it needs.
    using Coordinate = std::array<float, 4>;

    // A texture to draw from, and for each of its layers, slices or faces, in the order its pixels are given, the
    // coordinate that asks for it.
    struct Case
    {
        const char *shader; // tests/shaders/<shader>.slang
        TextureDescription description;
        std::vector<Coordinate> coordinates;
    };

    // The directions of a cube's faces, in the order +X, -X, +Y, -Y, +Z, -Z.
    constexpr std::array<std::array<float, 3>, 6> kFaces = {
        {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};

    // A colour of its own for each layer, slice or face, up to 12.
    std::array<uint8_t, 4> colorOf(const size_t index)
    {
        return {static_cast<uint8_t>(20 + index * 20), static_cast<uint8_t>(250 - index * 20),
                static_cast<uint8_t>((index % 3) * 100), 255};
    }

    Color expected(const size_t index)
    {
        const std::array<uint8_t, 4> color = colorOf(index);
        return {color[0] / 255.0, color[1] / 255.0, color[2] / 255.0, color[3] / 255.0};
    }

    // Each layer, slice or face filled with its own colour.
    std::vector<std::byte> pixelsOf(const TextureDescription &description)
    {
        const size_t parts = size_t{description.depth} * description.layers;
        const size_t texels = size_t{description.width} * description.height;
        std::vector<std::byte> pixels;
        for (size_t part = 0; part < parts; ++part)
        {
            for (size_t texel = 0; texel < texels; ++texel)
            {
                for (const uint8_t byte : colorOf(part))
                {
                    pixels.push_back(static_cast<std::byte>(byte));
                }
            }
        }
        return pixels;
    }

    TextureDescription shaped(const TextureDimension dimension, const uint32_t width, const uint32_t height,
                              const uint32_t depth = 1, const uint32_t layers = 1)
    {
        return TextureDescription{width, height, TextureFormat::R8G8B8A8Unorm, dimension, depth, layers};
    }

    // A new texture made just after one of the same description was filled and destroyed, so that it is likely to take
    // that memory, where anything its creation leaves uncleared reads as other than zero. Where it takes other memory,
    // a zero check on it may prove nothing.
    std::expected<TextureHandle, ngen::Error> createOverUsedMemory(Device &device,
                                                                   const TextureDescription &description)
    {
        const auto used = device.createTexture(description);
        if (!used)
        {
            return used;
        }
        EXPECT_TRUE(device.writeTexture(*used, std::vector<std::byte>(textureBytes(description), std::byte{0xff}))
                        .has_value());
        device.destroy(*used);
        // With no window there is no frame to record, but beginFrame still frees what has been destroyed.
        EXPECT_TRUE(device.beginFrame().has_value());
        return device.createTexture(description);
    }

    // A pipeline of the case's shader, with a layout asking for its texture's dimension.
    GraphicsPipelineDescription pipelineOf(VulkanDeviceOffscreenTest &test, const Case &current)
    {
        const std::string path = std::string(NGEN_TEST_SHADER_DIRECTORY) + "/" + current.shader + ".spv";
        const std::vector<std::byte> code = test_support::loadSpirv(path.c_str());
        EXPECT_FALSE(code.empty()) << path;
        GraphicsPipelineDescription description = test_support::testPipelineDescription(test.makeShader(code));
        description.groups[static_cast<uint32_t>(BindingSlot::Frame)] = BindGroupLayout{
            {{0, BindingKind::SampledTexture, 1, current.description.dimension}, {1, BindingKind::Sampler}}};
        description.pushConstantSize = sizeof(Coordinate);
        return description;
    }

    // Draws from the case's texture, not yet written, which is transparent black in every part; then writes it with
    // one writeTexture and draws from it again, once for each coordinate both times.
    void expectEachPartDrawn(VulkanDeviceOffscreenTest &test, const Case &current, const TextureHandle texture,
                             const SamplerDescription &sampling = {Filter::Nearest, Filter::Nearest})
    {
        Device &device = test.device();
        const GraphicsPipelineDescription description = pipelineOf(test, current);
        const BindGroupLayout &layout = description.groups[static_cast<uint32_t>(BindingSlot::Frame)];
        const PipelineHandle pipeline = test.makePipeline(description);
        const auto group = device.createBindGroup(
            BindGroupDescription{layout, {{0, texture}, {1, device.createSampler(sampling).value()}}});
        ASSERT_TRUE(group.has_value()) << group.error().message;

        const auto draw = [&](const size_t part) {
            return test.render([&](CommandList &commands) {
                test.drawWithGroup(commands, pipeline, *group, std::as_bytes(std::span(current.coordinates[part])));
            });
        };
        for (size_t part = 0; part < current.coordinates.size(); ++part)
        {
            SCOPED_TRACE("never written, part " + std::to_string(part));
            expectColor(draw(part), {0.0, 0.0, 0.0, 0.0}, 0);
        }

        const auto written = device.writeTexture(texture, pixelsOf(current.description));
        ASSERT_TRUE(written.has_value()) << written.error().message;
        for (size_t part = 0; part < current.coordinates.size(); ++part)
        {
            SCOPED_TRACE(part);
            expectColor(draw(part), expected(part), 2);
        }
    }

    // A device must refuse a group whose texture is not of its binding's dimension, naming the binding.
    void expectDimensionRefused(Device &device)
    {
        const auto texture = device.createTexture(shaped(TextureDimension::Texture2DArray, 2, 2, 1, 2));
        ASSERT_TRUE(texture.has_value()) << texture.error().message;
        const BindGroupLayout layout{{{3, BindingKind::SampledTexture, 1, TextureDimension::Texture2D}}};

        const auto group = device.createBindGroup(BindGroupDescription{layout, {{3, *texture}}});

        ASSERT_FALSE(group.has_value());
        EXPECT_EQ(group.error().code, ErrorCode::InvalidArgument);
        EXPECT_NE(group.error().message.find("binding 3"), std::string::npos) << group.error().message;
    }
} // namespace

TEST_F(VulkanDeviceOffscreenTest, AShaderReadsEachLayerSliceAndFaceOfATextureOfEveryDimension)
{
    ASSERT_NO_FATAL_FAILURE(create(1));

    std::vector<Coordinate> faces;
    for (const auto &face : kFaces)
    {
        faces.push_back({face[0], face[1], face[2]});
    }
    // An array's layer is its coordinate's last component; a slice's is its centre's depth, from 0 to 1.
    const std::vector<Case> cases = {
        {"test_sample_1d", shaped(TextureDimension::Texture1D, 4, 1), {{0.5f}}},
        {"test_sample_1d_array", shaped(TextureDimension::Texture1DArray, 4, 1, 1, 3),
         {{0.5f, 0}, {0.5f, 1}, {0.5f, 2}}},
        {"test_sample_2d", shaped(TextureDimension::Texture2D, 4, 2), {{0.5f, 0.5f}}},
        {"test_sample_2d_array", shaped(TextureDimension::Texture2DArray, 4, 2, 1, 3),
         {{0.5f, 0.5f, 0}, {0.5f, 0.5f, 1}, {0.5f, 0.5f, 2}}},
        {"test_sample_3d", shaped(TextureDimension::Texture3D, 4, 2, 3),
         {{0.5f, 0.5f, 0.5f / 3}, {0.5f, 0.5f, 1.5f / 3}, {0.5f, 0.5f, 2.5f / 3}}},
        {"test_sample_cube", shaped(TextureDimension::TextureCube, 2, 2, 1, 6), faces},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.shader);
        const auto texture = createOverUsedMemory(device(), current.description);
        ASSERT_TRUE(texture.has_value()) << texture.error().message;
        expectEachPartDrawn(*this, current, *texture);
    }
}

TEST_F(VulkanDeviceOffscreenTest, AShaderReadsEachFaceOfAnArrayOfCubes)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    Case current{"test_sample_cube_array", shaped(TextureDimension::TextureCubeArray, 2, 2, 1, 12), {}};
    for (const float cube : {0.0f, 1.0f})
    {
        for (const auto &face : kFaces)
        {
            current.coordinates.push_back({face[0], face[1], face[2], cube});
        }
    }
    const auto texture = createOverUsedMemory(device(), current.description);
    if (!texture && texture.error().code == ErrorCode::Unsupported)
    {
        // A device that refuses the texture refuses a pipeline that reads one, too.
        const auto pipeline = device().createPipeline(pipelineOf(*this, current));
        ASSERT_FALSE(pipeline.has_value());
        EXPECT_EQ(pipeline.error().code, ErrorCode::Unsupported) << pipeline.error().message;
        GTEST_SKIP() << texture.error().message;
    }
    ASSERT_TRUE(texture.has_value()) << texture.error().message;
    expectEachPartDrawn(*this, current, *texture);
}

// A depth coordinate a whole texture past the first slice's centre wraps to that slice only when W repeats.
TEST_F(VulkanDeviceOffscreenTest, ASamplersAddressModeForWAppliesToA3DTexturesDepth)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    Case current{"test_sample_3d", shaped(TextureDimension::Texture3D, 2, 2, 3), {{0.5f, 0.5f, 1.0f + 0.5f / 3}}};
    const auto texture = device().createTexture(current.description);
    ASSERT_TRUE(texture.has_value()) << texture.error().message;

    SamplerDescription repeating{Filter::Nearest, Filter::Nearest};
    repeating.addressW = AddressMode::Repeat;
    expectEachPartDrawn(*this, current, *texture, repeating);
}

TEST_F(VulkanDeviceOffscreenTest, ATextureOfAnotherDimensionThanItsBindingsIsRefusedAsByAFakeDevice)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    expectDimensionRefused(device());

    const MessageLog fakeLog;
    FakeDevice fake(DeviceDescription{"ngen_rhi_vulkan_tests", false, fakeLog.sink()});
    expectDimensionRefused(fake);
    EXPECT_EQ(fakeLog.problems(), "");
}
