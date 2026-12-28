// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/descriptions.h>

#include <array>

namespace ngen::renderer
{
    // The Frame group's layout: {0: UniformBuffer, 1: UniformBuffer}: binding 0 is the 16-byte block holding the frame's
    // rotation, binding 1 the light pool (`kLightPoolBytes`, in `LightPoolData`'s layout).
    [[nodiscard]] rhi::BindGroupLayout frameGroupLayout();

    // The Pass (camera) group's layout: {0: UniformBuffer}, the 144-byte block holding a camera's view,
    // projection, then world position.
    [[nodiscard]] rhi::BindGroupLayout passGroupLayout();

    // The clip-space rotation (a, b, c, d) for a swap chain transform: a vertex's clip position (x, y) is drawn at
    // (a*x + b*y, c*x + d*y).
    [[nodiscard]] std::array<float, 4> frameRotation(rhi::SurfaceTransform transform);
} // namespace ngen::renderer
