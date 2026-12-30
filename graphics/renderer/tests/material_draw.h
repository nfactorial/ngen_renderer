// Spec: renderer. Behaviour changes go through it.
// Draws a material into the offscreen image of the Vulkan backend's fixture, with everything the forward shader reads
// bound, so that the image can be read back. Shared by the test programs that do so.
#pragma once

#include "offscreen_test.h"
#include "packed_light_pool.h"

#include <ngen/renderer/lighting.h>
#include <ngen/renderer/render_list.h>
#include <ngen/renderer/renderer.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ngen::renderer::tests
{
    inline constexpr Matrix4 kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    // A buffer of the device's holding data; a failure when it cannot be made or written.
    [[nodiscard]] inline rhi::BufferHandle makeFilledBuffer(rhi::Device &device, const std::span<const std::byte> data,
                                                            const rhi::BufferUsage usage)
    {
        const auto buffer = device.createBuffer({data.size(), usage});
        EXPECT_TRUE(buffer.has_value()) << (buffer.has_value() ? "" : buffer.error().message);
        const rhi::BufferHandle handle = buffer.value_or(rhi::BufferHandle{});
        EXPECT_TRUE(device.writeBuffer(handle, 0, data).has_value());
        return handle;
    }

    // A group of one uniform buffer for each block, at bindings 0, 1, ...
    [[nodiscard]] inline rhi::BindGroupHandle makeUniformGroup(rhi::Device &device, const rhi::BindGroupLayout &layout,
                                                               const std::vector<std::span<const std::byte>> &blocks)
    {
        rhi::BindGroupDescription description{layout, {}};
        for (uint32_t i = 0; i < blocks.size(); ++i)
        {
            description.entries.push_back({i, makeFilledBuffer(device, blocks[i], rhi::BufferUsage::Uniform)});
        }
        const auto group = device.createBindGroup(description);
        EXPECT_TRUE(group.has_value()) << (group.has_value() ? "" : group.error().message);
        return group.value_or(rhi::BindGroupHandle{});
    }

    // What to draw, and under which lights. The view and the projection are the identity, so the world matrix takes the
    // vertices to their clip positions.
    struct MaterialDraw
    {
        rhi::PipelineHandle pipeline;
        // Null for a material with no parameters and no resources.
        rhi::BindGroupHandle materialGroup;
        // In the vertex layout of the pipeline: position, normal, tangent with its sign, uv0 and, with two UV sets, uv1.
        std::span<const std::byte> vertices;
        std::span<const uint16_t> indices;
        Matrix4 world = kIdentity;
        std::array<float, 3> ambient{};
        // At most kMaxLightsPerSet; all of them light the mesh.
        std::span<const Light> lights;
        float exposure = 1;
        // The camera is so far along +z that it is in one direction from every pixel; with `back`, along -z.
        bool back = false;
        std::array<float, 4> clearColor{};
    };

    // Clears the image, draws, and gives the pixels left in it.
    [[nodiscard]] inline std::vector<rhi::vulkan::test_support::Pixel> drawMaterial(
        rhi::vulkan::test_support::VulkanDeviceOffscreenTest &test, const MaterialDraw &draw)
    {
        rhi::Device &device = test.device();
        const std::array<float, 4> rotation{1, 0, 0, 1};
        const auto pool = packedLightPool(draw.ambient, draw.lights, draw.exposure);
        EXPECT_TRUE(pool.has_value()) << (pool.has_value() ? "" : pool.error().message);
        // The view, the projection, then the camera's position.
        std::array<float, 36> camera{};
        std::ranges::copy(kIdentity, camera.begin());
        std::ranges::copy(kIdentity, camera.begin() + 16);
        camera[34] = draw.back ? -1e6f : 1e6f;
        camera[35] = 1;
        const rhi::BindGroupHandle frameGroup = makeUniformGroup(
            device, Renderer::frameGroupLayout(),
            {std::as_bytes(std::span(rotation)), pool.value_or(std::vector<std::byte>(kLightPoolBytes))});
        const rhi::BindGroupHandle cameraGroup =
            makeUniformGroup(device, Renderer::passGroupLayout(), {std::as_bytes(std::span(camera))});

        LightSet set;
        set.count = static_cast<uint32_t>(draw.lights.size());
        for (uint32_t i = 0; i < set.count; ++i)
        {
            set.indices[i] = i;
        }
        const auto packedSet = packLightSet(set, draw.lights.size());
        EXPECT_TRUE(packedSet.has_value()) << (packedSet.has_value() ? "" : packedSet.error().message);
        // The push constants: the world matrix, then the light set.
        std::array<std::byte, 112> mesh{};
        std::ranges::copy(std::as_bytes(std::span(draw.world)), mesh.begin());
        std::ranges::copy(packedSet.value_or(std::array<std::byte, kLightSetBytes>{}), mesh.begin() + 64);

        const rhi::BufferHandle vertexBuffer = makeFilledBuffer(device, draw.vertices, rhi::BufferUsage::Vertex);
        const rhi::BufferHandle indexBuffer =
            makeFilledBuffer(device, std::as_bytes(draw.indices), rhi::BufferUsage::Index);

        return test.render([&](rhi::CommandList &commands) {
            commands.beginRendering(rhi::ColorTarget{rhi::LoadOp::Clear, rhi::StoreOp::Store, draw.clearColor});
            commands.bindPipeline(draw.pipeline);
            commands.bindGroup(rhi::BindingSlot::Frame, frameGroup);
            commands.bindGroup(rhi::BindingSlot::Pass, cameraGroup);
            if (!draw.materialGroup.isNull())
            {
                commands.bindGroup(rhi::BindingSlot::Material, draw.materialGroup);
            }
            commands.pushConstants(mesh);
            commands.bindVertexBuffer(0, vertexBuffer);
            commands.bindIndexBuffer(indexBuffer, rhi::IndexType::Uint16);
            commands.drawIndexed(static_cast<uint32_t>(draw.indices.size()));
            commands.endRendering();
        });
    }
} // namespace ngen::renderer::tests
