// Spec: renderer. Behaviour changes go through it.
#pragma once

#include "device_resources.h"

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <expected>
#include <span>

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

    // Creates a host-visible uniform buffer holding each of `blocks`, and a group of `layout` (whose bindings are
    // UniformBuffers at 0 to blocks.size() - 1) over them, buffer i at binding i: a render list's frame group, or a
    // stage's camera group. Called after beginFrame. `owner`, made on `device`, owns whatever is created, also when a
    // step fails, so the caller decides when it is released: after endFrame.
    [[nodiscard]] std::expected<rhi::BindGroupHandle, ngen::Error> createUniformGroup(
        rhi::Device &device, const rhi::BindGroupLayout &layout, std::span<const std::span<const std::byte>> blocks,
        DeviceResources &owner);
} // namespace ngen::renderer
