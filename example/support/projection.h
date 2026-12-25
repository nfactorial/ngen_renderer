// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/platform/window.h>
#include <ngen/renderer/render_list.h>

namespace example
{
    // The mesh, materials and instances examples' perspective projection for a window of `size`: vertical field of view
    // 60 degrees, near 0.1, far 100, in Vulkan's clip space with reversed-Z and +Y up. The aspect is 1 when either
    // dimension is 0.
    ngen::renderer::Matrix4 makeProjection(ngen::platform::PixelSize size);
} // namespace example
