// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

namespace example
{
    // The materials' vertex layout: position, normal, tangent (w = 1) and uv0, stride 48: the layout with one
    // UV set.
    struct Vertex
    {
        float position[3];
        float normal[3];
        float tangent[4];
        float uv0[2];
    };

    static_assert(sizeof(Vertex) == 48);

    // The materials' vertex layout with two UV sets: a Vertex, then uv1, stride 56.
    struct TwoUvVertex
    {
        Vertex shared;
        float uv1[2];
    };

    static_assert(sizeof(TwoUvVertex) == 56);

    constexpr uint32_t kCubeVertexCount = 24;
    constexpr uint32_t kCubeIndexCount = 36;

    // A cube centred on the origin with half-extent 0.5. Each face has its own 4 vertices, with its outward normal, a
    // tangent along its +u direction and uv0 (0, 0), (1, 0), (1, 1), (0, 1) around it.
    [[nodiscard]] std::array<Vertex, kCubeVertexCount> cubeVertices();

    // The cube's triangles, two per face, counter-clockwise seen from outside it.
    [[nodiscard]] std::array<uint32_t, kCubeIndexCount> cubeIndices();

    // A buffer of that usage holding `data`. On failure nothing is left on the device.
    [[nodiscard]] std::expected<ngen::rhi::BufferHandle, ngen::Error> createFilledBuffer(
        ngen::rhi::Device &device, ngen::rhi::BufferUsage usage, std::span<const std::byte> data);

    // The shared cube's vertex and index buffers. It owns neither: whoever is given them destroys both.
    struct CubeBuffers
    {
        ngen::rhi::BufferHandle vertices;
        ngen::rhi::BufferHandle indices;
    };

    // Buffers holding `vertices` and cubeIndices(), for a cube whose vertices carry more than a Vertex does. On failure
    // nothing is left on the device.
    [[nodiscard]] std::expected<CubeBuffers, ngen::Error> createCubeBuffersHolding(
        ngen::rhi::Device &device, std::span<const std::byte> vertices);

    // Buffers holding cubeVertices() and cubeIndices(). On failure nothing is left on the device.
    [[nodiscard]] std::expected<CubeBuffers, ngen::Error> createCubeBuffers(ngen::rhi::Device &device);
} // namespace example
