// Spec: example. Behaviour changes go through it.
#include "die.h"

#include "texture.h"

#include <ngen/rhi/descriptions.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace
{
    // The spots' texture is a grid of cells, one for each number: 1 to 3 across the top row, 4 to 6 below.
    constexpr uint32_t kColumns = 3;
    constexpr uint32_t kRows = 2;
    constexpr uint32_t kCellSize = 64;
    constexpr uint32_t kSpotsWidth = kColumns * kCellSize;
    constexpr uint32_t kSpotsHeight = kRows * kCellSize;
    constexpr float kSpotRadius = 7.0f;

    // The number on the face with that outward normal. Opposite faces add up to 7.
    uint32_t faceNumber(const float (&normal)[3])
    {
        if (normal[0] != 0)
        {
            return normal[0] > 0 ? 1 : 6;
        }
        if (normal[1] != 0)
        {
            return normal[1] > 0 ? 2 : 5;
        }
        return normal[2] > 0 ? 3 : 4;
    }

    // The shared cube, each face's uv1 covering the cell of its number.
    std::array<example::TwoUvVertex, example::kCubeVertexCount> dieVertices()
    {
        const auto cube = example::cubeVertices();
        std::array<example::TwoUvVertex, example::kCubeVertexCount> vertices{};
        for (size_t i = 0; i < vertices.size(); ++i)
        {
            const uint32_t cell = faceNumber(cube[i].normal) - 1;
            vertices[i].shared = cube[i];
            vertices[i].uv1[0] = (static_cast<float>(cell % kColumns) + cube[i].uv0[0]) / kColumns;
            vertices[i].uv1[1] = (static_cast<float>(cell / kColumns) + cube[i].uv0[1]) / kRows;
        }
        return vertices;
    }

    // Where a spot's centre is in its cell, in texels.
    struct Spot
    {
        float x;
        float y;
    };

    // The spots of a number, laid out as on a die.
    std::vector<Spot> spotsOf(const uint32_t number)
    {
        constexpr float kNear = 16;
        constexpr float kMiddle = 32;
        constexpr float kFar = 48;
        std::vector<Spot> spots;
        if (number % 2 == 1)
        {
            spots.push_back({kMiddle, kMiddle});
        }
        if (number >= 2)
        {
            spots.insert(spots.end(), {{kNear, kNear}, {kFar, kFar}});
        }
        if (number >= 4)
        {
            spots.insert(spots.end(), {{kFar, kNear}, {kNear, kFar}});
        }
        if (number == 6)
        {
            spots.insert(spots.end(), {{kNear, kMiddle}, {kFar, kMiddle}});
        }
        return spots;
    }

    // Opaque white where a texel's centre is within a spot, else opaque black.
    std::vector<uint8_t> spotsPixels()
    {
        std::vector<uint8_t> pixels(size_t{kSpotsWidth} * kSpotsHeight * 4);
        for (uint32_t y = 0; y < kSpotsHeight; ++y)
        {
            for (uint32_t x = 0; x < kSpotsWidth; ++x)
            {
                const uint32_t number = y / kCellSize * kColumns + x / kCellSize + 1;
                const float centreX = static_cast<float>(x % kCellSize) + 0.5f;
                const float centreY = static_cast<float>(y % kCellSize) + 0.5f;
                const bool white = std::ranges::any_of(spotsOf(number), [&](const Spot &spot) {
                    const float dx = centreX - spot.x;
                    const float dy = centreY - spot.y;
                    return dx * dx + dy * dy <= kSpotRadius * kSpotRadius;
                });
                const uint8_t value = white ? 255 : 0;
                const size_t texel = (size_t{y} * kSpotsWidth + x) * 4;
                pixels[texel] = value;
                pixels[texel + 1] = value;
                pixels[texel + 2] = value;
                pixels[texel + 3] = 255;
            }
        }
        return pixels;
    }
} // namespace

namespace example
{
    std::expected<CubeBuffers, ngen::Error> createDieBuffers(ngen::rhi::Device &device)
    {
        const auto vertices = dieVertices();
        return createCubeBuffersHolding(device, std::as_bytes(std::span(vertices)));
    }

    std::expected<ngen::rhi::TextureHandle, ngen::Error> createDieSpots(ngen::rhi::Device &device)
    {
        const auto pixels = spotsPixels();
        return createFilledTexture(device, {kSpotsWidth, kSpotsHeight, ngen::rhi::TextureFormat::R8G8B8A8Unorm},
                                   std::as_bytes(std::span(pixels)));
    }
} // namespace example
