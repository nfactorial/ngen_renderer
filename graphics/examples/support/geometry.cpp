// Spec: example. Behaviour changes go through it.
#include "geometry.h"

#include <utility>

namespace
{
    constexpr float kHalfExtent = 0.5f;

    std::array<float, 3> cross(const std::array<float, 3> &a, const std::array<float, 3> &b)
    {
        return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    }

    // A face's outward normal and its tangent, the direction of +u.
    struct Face
    {
        std::array<float, 3> normal;
        std::array<float, 3> tangent;
    };

    constexpr std::array<Face, 6> kFaces = {{
        {{1, 0, 0}, {0, 0, -1}},
        {{-1, 0, 0}, {0, 0, 1}},
        {{0, 1, 0}, {1, 0, 0}},
        {{0, -1, 0}, {1, 0, 0}},
        {{0, 0, 1}, {1, 0, 0}},
        {{0, 0, -1}, {-1, 0, 0}},
    }};

    constexpr std::array<std::array<float, 2>, 4> kCorners = {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
} // namespace

namespace example
{
    // Four vertices per face, at uv0 (0, 0), (1, 0), (1, 1), (0, 1). The v direction is normal x tangent, so the first
    // triangle (0, 1, 2) runs counter-clockwise seen from outside the cube.
    std::array<Vertex, kCubeVertexCount> cubeVertices()
    {
        std::array<Vertex, kCubeVertexCount> vertices{};
        size_t next = 0;
        for (const auto &face : kFaces)
        {
            const auto bitangent = cross(face.normal, face.tangent);
            for (const auto &corner : kCorners)
            {
                Vertex &vertex = vertices[next++];
                for (size_t axis = 0; axis < 3; ++axis)
                {
                    vertex.position[axis] = kHalfExtent * face.normal[axis] +
                                            2 * kHalfExtent * ((corner[0] - 0.5f) * face.tangent[axis] +
                                                               (corner[1] - 0.5f) * bitangent[axis]);
                    vertex.normal[axis] = face.normal[axis];
                    vertex.tangent[axis] = face.tangent[axis];
                }
                vertex.tangent[3] = 1.0f;
                vertex.uv0[0] = corner[0];
                vertex.uv0[1] = corner[1];
            }
        }
        return vertices;
    }

    std::array<uint32_t, kCubeIndexCount> cubeIndices()
    {
        constexpr std::array<uint32_t, 6> kFaceIndices = {0, 1, 2, 0, 2, 3};
        std::array<uint32_t, kCubeIndexCount> indices{};
        for (uint32_t face = 0; face < 6; ++face)
        {
            for (uint32_t i = 0; i < 6; ++i)
            {
                indices[face * 6 + i] = face * 4 + kFaceIndices[i];
            }
        }
        return indices;
    }

    std::expected<ngen::rhi::BufferHandle, ngen::Error> createFilledBuffer(ngen::rhi::Device &device,
                                                                           const ngen::rhi::BufferUsage usage,
                                                                           const std::span<const std::byte> data)
    {
        auto buffer = device.createBuffer({data.size(), usage});
        if (!buffer)
        {
            return buffer;
        }
        if (auto written = device.writeBuffer(*buffer, 0, data); !written)
        {
            device.destroy(*buffer);
            return std::unexpected(std::move(written.error()));
        }
        return buffer;
    }

    std::expected<CubeBuffers, ngen::Error> createCubeBuffersHolding(ngen::rhi::Device &device,
                                                                     const std::span<const std::byte> vertices)
    {
        using ngen::rhi::BufferUsage;

        auto vertexBuffer = createFilledBuffer(device, BufferUsage::Vertex, vertices);
        if (!vertexBuffer)
        {
            return std::unexpected(std::move(vertexBuffer.error()));
        }

        const auto indices = cubeIndices();
        auto indexBuffer = createFilledBuffer(device, BufferUsage::Index, std::as_bytes(std::span(indices)));
        if (!indexBuffer)
        {
            device.destroy(*vertexBuffer);
            return std::unexpected(std::move(indexBuffer.error()));
        }
        return CubeBuffers{*vertexBuffer, *indexBuffer};
    }

    std::expected<CubeBuffers, ngen::Error> createCubeBuffers(ngen::rhi::Device &device)
    {
        const auto vertices = cubeVertices();
        return createCubeBuffersHolding(device, std::as_bytes(std::span(vertices)));
    }
} // namespace example
