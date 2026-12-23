// Spec: example. Behaviour changes go through it.
// What tile_material.slang outputs, on a real Vulkan device with validation on: a quad covering a small image, its uv
// running over the image, is drawn with the material and read back. Labelled gpu.
#include "forwarding_device.h"
#include "offscreen_test.h"
#include "spirv_file.h"

#include "../support/geometry.h"

#include <ngen/renderer/lighting.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <span>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::ForwardingDevice;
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

    constexpr double kSteps = 3.0 / 255.0;

    class TileMaterial : public VulkanDeviceOffscreenTest
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(create(1));
        }

        // Draws with the pipeline MaterialStore makes for the blend, with every matrix the identity and the camera far
        // along +z. The store takes a Device, which the backend's internal device is not, so it makes the material on a
        // FakeDevice and the pipeline it asked for is made again on the real one.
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
            // The quad turns clockwise in the image.
            description.frontFace = FrontFace::Clockwise;
            description.depth = false;
            FakeDevice fake;
            ForwardingDevice forwarding(fake);
            MaterialStore store(forwarding, Renderer::frameGroupLayout(), Renderer::passGroupLayout());
            const auto material = store.create(description);
            EXPECT_TRUE(material.has_value()) << (material.has_value() ? "" : material.error().message);
            if (!forwarding.lastPipeline)
            {
                return {};
            }

            GraphicsPipelineDescription pipelineDescription = *forwarding.lastPipeline;
            pipelineDescription.vertex.shader = pipelineDescription.fragment.shader = makeShader(code);
            const PipelineHandle pipeline = makePipeline(pipelineDescription);

            const std::array<float, 4> rotation{1, 0, 0, 1};
            const auto pool = packLightPool(ambient, lights);
            EXPECT_TRUE(pool.has_value());
            std::array<float, 36> camera{};
            for (const size_t diagonal : {0u, 5u, 10u, 15u})
            {
                camera[diagonal] = camera[16 + diagonal] = 1;
            }
            camera[34] = 1e6f;
            camera[35] = 1;

            const BindGroupHandle frameGroup = makeGroup(Renderer::frameGroupLayout(),
                                                         {std::as_bytes(std::span(rotation)), std::span(*pool)});
            const BindGroupHandle passGroup =
                makeGroup(Renderer::passGroupLayout(), {std::as_bytes(std::span(camera))});
            const BindGroupHandle materialGroup =
                makeGroup(pipelineDescription.groups[static_cast<size_t>(BindingSlot::Material)], {block});

            // The world doubles the unit quad to cover clip space, so pixel (x, y) is at uv ((x + 0.5) / width,
            // (y + 0.5) / height); the light set after it names the lights.
            std::array<std::byte, 112> pushConstants{};
            const std::array<float, 16> world{2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            std::memcpy(pushConstants.data(), world.data(), sizeof(world));
            LightSet set;
            set.count = static_cast<uint32_t>(lights.size());
            const auto packed = packLightSet(set, lights.size());
            EXPECT_TRUE(packed.has_value());
            static_assert(sizeof(*packed) == 48);
            std::memcpy(pushConstants.data() + sizeof(world), &*packed, sizeof(*packed));

            const std::array<example::Vertex, 4> quad = {{
                {{-0.5f, -0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {0, 0}},
                {{0.5f, -0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {1, 0}},
                {{0.5f, 0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {1, 1}},
                {{-0.5f, 0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {0, 1}},
            }};
            const std::array<uint16_t, 6> indices = {0, 1, 2, 0, 2, 3};
            const BufferHandle vertices = makeBuffer(std::as_bytes(std::span(quad)), BufferUsage::Vertex);
            const BufferHandle indexBuffer = makeBuffer(std::as_bytes(std::span(indices)), BufferUsage::Index);

            return render([&](CommandList &commands) {
                commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0, 0, 0, 0}});
                commands.bindPipeline(pipeline);
                commands.bindGroup(BindingSlot::Frame, frameGroup);
                commands.bindGroup(BindingSlot::Pass, passGroup);
                commands.bindGroup(BindingSlot::Material, materialGroup);
                commands.pushConstants(pushConstants);
                commands.bindVertexBuffer(0, vertices);
                commands.bindIndexBuffer(indexBuffer, IndexType::Uint16);
                commands.drawIndexed(6);
                commands.endRendering();
            });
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
    };

    // The pixel's centre in uv.
    [[nodiscard]] std::array<double, 2> uvOf(const size_t index)
    {
        return {(static_cast<double>(index % kExtent.width) + 0.5) / kExtent.width,
                (static_cast<double>(index / kExtent.width) + 0.5) / kExtent.height};
    }

    // The pixel is blue, green, red, alpha.
    void expectPixel(const Pixel &pixel, const std::array<double, 4> &rgba)
    {
        EXPECT_NEAR(pixel[2] / 255.0, rgba[0], kSteps);
        EXPECT_NEAR(pixel[1] / 255.0, rgba[1], kSteps);
        EXPECT_NEAR(pixel[0] / 255.0, rgba[2], kSteps);
        EXPECT_NEAR(pixel[3] / 255.0, rgba[3], kSteps);
    }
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

// A normal tilted towards +x, -x, +y or -y would light one of each mirrored pair more than the other.
TEST_F(TileMaterial, ItsNormalIsFlat)
{
    const auto lit = [this](const float x, const float y) {
        DirectionalLight light;
        light.direction = {-x, -y, -0.6f};
        light.intensity = 2;
        return drawTile(MaterialBlend::Opaque, {}, {0, 0, 0}, {light});
    };
    const auto right = lit(0.8f, 0);
    const auto left = lit(-0.8f, 0);
    const auto up = lit(0, 0.8f);
    const auto down = lit(0, -0.8f);
    ASSERT_FALSE(right.empty());
    EXPECT_GT(right[0][2], 0);
    const size_t middle = right.size() / 2 + kExtent.width / 2;
    for (const auto *const other : {&left, &up, &down})
    {
        EXPECT_NEAR(right[middle][2], (*other)[middle][2], 1);
    }
}
