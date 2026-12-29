// Spec: example. Behaviour changes go through it.
// Built only where ngen_material_reload is.
#pragma once

#include <ngen/renderer/material_reloader.h>
#include <ngen/rhi/device.h>

#include <span>

namespace example
{
    // Sends each reload to the sink: a failed one as an Error holding its message, and one that succeeded as an Info,
    // "reloaded <the material's path>".
    void reportReloads(std::span<const ngen::renderer::MaterialReload> reloads, const ngen::rhi::MessageSink &sink);
} // namespace example
