// Spec: material-reload. Behaviour changes go through it.
// What a reloaded material draws, on a real Vulkan device with validation on: a triangle covering a small image is drawn
// and the image is read back. Labelled gpu.
#include <ngen/renderer/material_reloader.h>

#include "material_draw.h"
#include "material_folder.h"

#include <ngen/renderer/material.h>
#include <ngen/renderer/renderer.h>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using ngen::rhi::vulkan::test_support::expectColor;
using ngen::rhi::vulkan::test_support::Pixel;
using ngen::rhi::vulkan::test_support::VulkanDeviceOffscreenTest;

namespace
{
    class VulkanMaterialReloaderTest : public VulkanDeviceOffscreenTest
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(create(1));
        }

        // The triangle turns clockwise in the image. Each vertex is a position, a normal, a tangent with its sign and a
        // uv0.
        [[nodiscard]] std::vector<Pixel> drawnWith(const MaterialBinding &binding)
        {
            const std::array<float, 36> vertices{-1, -1, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0,  //
                                                 3,  -1, 0, 0, 0, 1, 1, 0, 0, 1, 2, 0,  //
                                                 -1, 3,  0, 0, 0, 1, 1, 0, 0, 1, 0, 2};
            const std::array<uint16_t, 3> indices{0, 1, 2};
            MaterialDraw draw;
            draw.pipeline = binding.pipeline;
            draw.materialGroup = binding.group;
            draw.vertices = std::as_bytes(std::span(vertices));
            draw.indices = indices;
            return drawMaterial(*this, draw);
        }

        MaterialFolder folder;
    };
} // namespace

// The fixture fails the test on any Warning or Error the device reports.
TEST_F(VulkanMaterialReloaderTest, AMaterialEditedToHalveItsColourDrawsHalfOnceReloaded)
{
    // unlit_probe's block: the colour with its alpha, then a variation that is none.
    const std::array<float, 8> parameters{0.8f, 0.4f, 0.2f, 1.0f};
    const std::span<const std::byte> parameterBytes = std::as_bytes(std::span(parameters));
    const std::vector<std::byte> spirv = builtSpirv(kUnlitProbe);
    MaterialDescription description;
    description.spirv = spirv;
    description.parameters.assign(parameterBytes.begin(), parameterBytes.end());
    description.frontFace = ngen::rhi::FrontFace::Clockwise;
    description.depth = false;

    MaterialStore store(device(), Renderer::frameGroupLayout(), Renderer::passGroupLayout());
    const auto material = store.create(description);
    ASSERT_TRUE(material.has_value()) << material.error().message;
    expectColor(drawnWith(*store.find(*material)), {0.8, 0.4, 0.2, 1.0}, 2);

    auto reloader = MaterialReloader::create();
    ASSERT_TRUE(reloader.has_value()) << reloader.error().message;
    ASSERT_TRUE(reloader->watch(*material, folder.source(kUnlitProbe).view(), kUnlitProbe.layout).has_value());
    ASSERT_NO_FATAL_FAILURE(
        folder.edit("materials/unlit_probe.slang", "pins.color = parameters.colorAlpha.rgb",
                    "pins.color = 0.5 * parameters.colorAlpha.rgb"));
    const std::chrono::steady_clock::time_point start{};
    EXPECT_TRUE(reloader->update(store, start).empty());
    const std::vector<MaterialReload> reloads = reloader->update(store, start + std::chrono::milliseconds(250));
    ASSERT_EQ(reloads.size(), 1u);
    ASSERT_TRUE(reloads[0].result.has_value()) << reloads[0].result.error().message;

    expectColor(drawnWith(*store.find(*material)), {0.4, 0.2, 0.1, 1.0}, 2);
}
