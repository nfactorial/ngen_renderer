// Spec: example. Behaviour changes go through it.
#include "../support/die.h"
#include "buffers_fixture.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

using namespace ngen::rhi;

namespace
{
    constexpr uint32_t kSpotsWidth = 192;
    constexpr uint32_t kSpotsHeight = 128;

    class DieOnAFakeDevice : public example::tests::BuffersFixture
    {
    protected:
        void createBuffers()
        {
            const auto die = example::createDieBuffers(forwarding);
            ASSERT_TRUE(die.has_value()) << die.error().message;
        }

        // createDieBuffers returns the error `message` and leaves the buffers as they were.
        void expectFailure(const char *const message)
        {
            expectFailureOf([this] { return example::createDieBuffers(forwarding); }, message);
        }

        // The die's vertices as written to its buffer, 14 floats each: position, normal, tangent, uv0, uv1.
        [[nodiscard]] std::array<std::array<float, 14>, 24> writtenVertices()
        {
            std::array<std::array<float, 14>, 24> vertices{};
            EXPECT_FALSE(forwarding.bufferWrites.empty());
            if (!forwarding.bufferWrites.empty())
            {
                EXPECT_EQ(forwarding.bufferWrites[0].size(), sizeof(vertices));
                std::memcpy(vertices.data(), forwarding.bufferWrites[0].data(),
                            std::min(forwarding.bufferWrites[0].size(), sizeof(vertices)));
            }
            return vertices;
        }
    };
} // namespace

TEST_F(DieOnAFakeDevice, TheVertexBufferIsTheSharedCubeWithASecondUvSetOfStride56)
{
    ASSERT_NO_FATAL_FAILURE(createBuffers());
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 2u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].usage, BufferUsage::Vertex);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 24 * 56u);
    EXPECT_EQ(forwarding.bufferDescriptions[1].usage, BufferUsage::Index);
    EXPECT_EQ(device.liveBuffers(), 2u);
    ASSERT_EQ(forwarding.bufferWrites.size(), 2u);
    ASSERT_EQ(forwarding.bufferWrites[0].size(), 24 * 56u);
    const auto vertices = writtenVertices();
    const auto cube = example::cubeVertices();
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(std::memcmp(vertices[i].data(), &cube[i], sizeof(cube[i])), 0);
    }
    const auto indices = example::cubeIndices();
    ASSERT_EQ(forwarding.bufferWrites[1].size(), sizeof(indices));
    EXPECT_EQ(std::memcmp(forwarding.bufferWrites[1].data(), indices.data(), sizeof(indices)), 0);
}

TEST_F(DieOnAFakeDevice, EachFacesUv1IsTheCellOfItsNumber)
{
    // A face's outward normal, and the cell of its number: opposite faces add up to 7.
    struct Face
    {
        std::array<float, 3> normal;
        float column;
        float row;
    };
    const std::array<Face, 6> faces = {{
        {{1, 0, 0}, 0, 0},  // 1
        {{-1, 0, 0}, 2, 1}, // 6
        {{0, 1, 0}, 1, 0},  // 2
        {{0, -1, 0}, 1, 1}, // 5
        {{0, 0, 1}, 2, 0},  // 3
        {{0, 0, -1}, 0, 1}, // 4
    }};
    ASSERT_NO_FATAL_FAILURE(createBuffers());
    const auto vertices = writtenVertices();
    for (const Face &face : faces)
    {
        SCOPED_TRACE(::testing::Message() << face.normal[0] << ", " << face.normal[1] << ", " << face.normal[2]);
        size_t corners = 0;
        for (const auto &vertex : vertices)
        {
            if (std::array{vertex[3], vertex[4], vertex[5]} != face.normal)
            {
                continue;
            }
            ++corners;
            EXPECT_FLOAT_EQ(vertex[12], (face.column + vertex[10]) / 3);
            EXPECT_FLOAT_EQ(vertex[13], (face.row + vertex[11]) / 2);
        }
        EXPECT_EQ(corners, 4u);
    }
}

TEST_F(DieOnAFakeDevice, TheSpotsTextureHasEachNumbersSpotsInItsCell)
{
    const auto spots = example::createDieSpots(forwarding);
    ASSERT_TRUE(spots.has_value()) << spots.error().message;
    ASSERT_EQ(forwarding.createdTextures, std::vector{*spots});
    ASSERT_EQ(forwarding.textureDescriptions.size(), 1u);
    ASSERT_EQ(forwarding.textureWrites.size(), 1u);
    const TextureDescription &description = forwarding.textureDescriptions[0];
    EXPECT_EQ(description.width, kSpotsWidth);
    EXPECT_EQ(description.height, kSpotsHeight);
    EXPECT_EQ(description.format, TextureFormat::R8G8B8A8Unorm);
    const auto &pixels = forwarding.textureWrites[0];
    ASSERT_EQ(pixels.size(), kSpotsWidth * kSpotsHeight * 4u);

    // The spots' centres in each cell, from 16, 32 and 48 texels across and down it.
    const std::array<std::vector<std::pair<int, int>>, 6> cells = {{
        {{32, 32}},
        {{16, 16}, {48, 48}},
        {{16, 16}, {32, 32}, {48, 48}},
        {{16, 16}, {48, 16}, {16, 48}, {48, 48}},
        {{16, 16}, {48, 16}, {32, 32}, {16, 48}, {48, 48}},
        {{16, 16}, {16, 32}, {16, 48}, {48, 16}, {48, 32}, {48, 48}},
    }};
    for (uint32_t y = 0; y < kSpotsHeight; ++y)
    {
        for (uint32_t x = 0; x < kSpotsWidth; ++x)
        {
            const float centreX = static_cast<float>(x % 64) + 0.5f;
            const float centreY = static_cast<float>(y % 64) + 0.5f;
            const bool white = std::ranges::any_of(cells[y / 64 * 3 + x / 64], [&](const auto &spot) {
                return std::hypot(centreX - spot.first, centreY - spot.second) <= 7;
            });
            const std::byte value{static_cast<unsigned char>(white ? 255 : 0)};
            const size_t texel = (size_t{y} * kSpotsWidth + x) * 4;
            ASSERT_EQ(pixels[texel], value) << x << ", " << y;
            ASSERT_EQ(pixels[texel + 1], value) << x << ", " << y;
            ASSERT_EQ(pixels[texel + 2], value) << x << ", " << y;
            ASSERT_EQ(pixels[texel + 3], std::byte{255}) << x << ", " << y;
        }
    }
}

TEST_F(DieOnAFakeDevice, ThePositiveAndNegativeXFacesSpanTheFirstAndLastCells)
{
    ASSERT_NO_FATAL_FAILURE(createBuffers());
    const auto vertices = writtenVertices();
    // The lowest and highest uv1 of the face whose normal is (x, 0, 0).
    const auto span = [&](const float x) {
        std::array<float, 4> bounds = {2, 2, -1, -1};
        for (const auto &vertex : vertices)
        {
            if (vertex[3] == x)
            {
                bounds = {std::min(bounds[0], vertex[12]), std::min(bounds[1], vertex[13]),
                          std::max(bounds[2], vertex[12]), std::max(bounds[3], vertex[13])};
            }
        }
        return bounds;
    };
    const auto positive = span(1);
    const auto negative = span(-1);
    const std::array<float, 4> first = {0, 0, 1.0f / 3, 0.5f};
    const std::array<float, 4> last = {2.0f / 3, 0.5f, 1, 1};
    for (size_t i = 0; i < 4; ++i)
    {
        EXPECT_FLOAT_EQ(positive[i], first[i]) << i;
        EXPECT_FLOAT_EQ(negative[i], last[i]) << i;
    }
}

TEST_F(DieOnAFakeDevice, LeavesNothingWhenTheVertexBufferCannotBeCreated)
{
    forwarding.buffersAllowed = 0;
    expectFailure("createBuffer failed for the test");
}

TEST_F(DieOnAFakeDevice, LeavesNothingWhenTheVertexBufferCannotBeWritten)
{
    forwarding.writesAllowed = 0;
    expectFailure("writeBuffer failed for the test");
}

TEST_F(DieOnAFakeDevice, LeavesNothingWhenTheIndexBufferCannotBeCreated)
{
    forwarding.buffersAllowed = 1;
    expectFailure("createBuffer failed for the test");
}

TEST_F(DieOnAFakeDevice, LeavesNothingWhenTheIndexBufferCannotBeWritten)
{
    forwarding.writesAllowed = 1;
    expectFailure("writeBuffer failed for the test");
}
