// Spec: example. Behaviour changes go through it.
// What the tests of the examples' materials share: a quad covering a small image, its uv0 running over the image, drawn
// with a material on a real Vulkan device, and what to expect of the pixels read back.
#pragma once

#include "material_draw.h"

#include "../support/geometry.h"

#include <ngen/renderer/lighting.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/renderer.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace example::tests
{
    using ngen::rhi::vulkan::test_support::kExtent;
    using ngen::rhi::vulkan::test_support::Pixel;

    inline constexpr double kSteps = 3.0 / 255.0;

    // Draws the material MaterialStore makes for the description, with the camera far along +z. The description's
    // front face, depth and vertex layout are set for the quad. `uv1`, when given, is the second UV set of the quad's
    // corners, in the order of their uv0: (0, 0), (1, 0), (1, 1), (0, 1). Without it the quad has one set. `exposure`
    // is the view's.
    [[nodiscard]] inline std::vector<Pixel> drawQuad(
        ngen::rhi::vulkan::test_support::VulkanDeviceOffscreenTest &test,
        ngen::renderer::MaterialDescription description, const std::array<float, 3> &ambient,
        const std::vector<ngen::renderer::Light> &lights,
        const std::optional<std::array<std::array<float, 2>, 4>> &uv1 = std::nullopt, const float exposure = 1)
    {
        using ngen::renderer::Renderer;

        // The quad turns clockwise in the image.
        description.frontFace = ngen::rhi::FrontFace::Clockwise;
        description.depth = false;
        description.vertexLayout = uv1 ? ngen::renderer::VertexLayout::TwoUvSets : ngen::renderer::VertexLayout::OneUvSet;
        ngen::renderer::MaterialStore store(test.device(), Renderer::frameGroupLayout(), Renderer::passGroupLayout());
        const auto material = store.create(description);
        EXPECT_TRUE(material.has_value()) << (material.has_value() ? "" : material.error().message);
        if (!material)
        {
            return {};
        }

        const std::array<example::Vertex, 4> quad = {{
            {{-0.5f, -0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {0, 0}},
            {{0.5f, -0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {1, 0}},
            {{0.5f, 0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {1, 1}},
            {{-0.5f, 0.5f, 0}, {0, 0, 1}, {1, 0, 0, 1}, {0, 1}},
        }};
        const std::array<uint16_t, 6> indices = {0, 1, 2, 0, 2, 3};

        std::array<example::TwoUvVertex, 4> twoSets{};
        if (uv1)
        {
            for (size_t i = 0; i < twoSets.size(); ++i)
            {
                twoSets[i] = {quad[i], {(*uv1)[i][0], (*uv1)[i][1]}};
            }
        }

        const ngen::renderer::MaterialBinding &binding = *store.find(*material);
        ngen::renderer::tests::MaterialDraw draw;
        draw.pipeline = binding.pipeline;
        draw.materialGroup = binding.group;
        draw.vertices = uv1 ? std::span<const std::byte>(std::as_bytes(std::span(twoSets)))
                            : std::span<const std::byte>(std::as_bytes(std::span(quad)));
        draw.indices = indices;
        // The world doubles the unit quad to cover clip space, so pixel (x, y) is at uv0 ((x + 0.5) / width,
        // (y + 0.5) / height).
        draw.world[0] = draw.world[5] = 2;
        draw.ambient = ambient;
        draw.lights = lights;
        draw.exposure = exposure;
        return ngen::renderer::tests::drawMaterial(test, draw);
    }

    // The pixel's centre in uv0.
    [[nodiscard]] inline std::array<double, 2> uvOf(const size_t index)
    {
        return {(static_cast<double>(index % kExtent.width) + 0.5) / kExtent.width,
                (static_cast<double>(index / kExtent.width) + 0.5) / kExtent.height};
    }

    // The pixel is blue, green, red, alpha.
    inline void expectPixel(const Pixel &pixel, const std::array<double, 4> &rgba)
    {
        EXPECT_NEAR(pixel[2] / 255.0, rgba[0], kSteps);
        EXPECT_NEAR(pixel[1] / 255.0, rgba[1], kSteps);
        EXPECT_NEAR(pixel[0] / 255.0, rgba[2], kSteps);
        EXPECT_NEAR(pixel[3] / 255.0, rgba[3], kSteps);
    }

    // `drawLit` draws the material under the lights it is given, with no ambient light. A normal tilted towards +x, -x,
    // +y or -y would light one of each mirrored pair more than the other.
    template <typename DrawLit> void expectFlatNormal(const DrawLit &drawLit)
    {
        const auto lit = [&drawLit](const float x, const float y) {
            ngen::renderer::DirectionalLight light;
            light.direction = {-x, -y, -0.6f};
            light.intensity = 2;
            return drawLit(std::vector<ngen::renderer::Light>{light});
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
} // namespace example::tests
