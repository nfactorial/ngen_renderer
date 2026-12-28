// Spec: example. Behaviour changes go through it.
#pragma once

#include "geometry.h"

#include <ngen/error.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <expected>

namespace example
{
    // The shared die: the shared cube as TwoUvVertex, its indices cubeIndices(). Its faces are numbered +X 1, -X 6,
    // +Y 2, -Y 5, +Z 3, -Z 4, and each one's uv1 covers its number's cell of the spots' texture. The caller destroys
    // both buffers. On failure nothing is left on the device.
    [[nodiscard]] std::expected<CubeBuffers, ngen::Error> createDieBuffers(ngen::rhi::Device &device);

    // The die's spots: a grid of 3 columns and 2 rows of cells, cell k having k white spots on black, opaque. The
    // caller destroys the texture. On failure nothing is left on the device.
    [[nodiscard]] std::expected<ngen::rhi::TextureHandle, ngen::Error> createDieSpots(ngen::rhi::Device &device);
} // namespace example
