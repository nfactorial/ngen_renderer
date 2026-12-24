// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <expected>
#include <span>

namespace example
{
    // The materials' vertex layout: position, normal, tangent (w = 1) and uv, stride 48.
    struct Vertex
    {
        float position[3];
        float normal[3];
        float tangent[4];
        float uv[2];
    };

    static_assert(sizeof(Vertex) == 48);

    // A buffer of that usage holding `data`. On failure nothing is left on the device.
    [[nodiscard]] std::expected<ngen::rhi::BufferHandle, ngen::Error> createFilledBuffer(
        ngen::rhi::Device &device, ngen::rhi::BufferUsage usage, std::span<const std::byte> data);
} // namespace example
