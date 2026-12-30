// Spec: material-reload. Behaviour changes go through it.
#include "reloading.h"

#if defined(NGEN_MATERIAL_RELOAD)
#include <ngen/renderer/material_reloader.h>
#elif __has_include(<ngen/renderer/material_reloader.h>)
// The header is found only through the library's own include folder, which linking it gives.
#error "ngen::material_reload is linked, and NGEN_MATERIAL_RELOAD is not defined"
#endif

std::string startReloading([[maybe_unused]] ngen::renderer::Renderer &renderer)
{
#if defined(NGEN_MATERIAL_RELOAD)
    const auto enabled = ngen::renderer::enableMaterialReload(renderer);
    return enabled ? "reloading" : enabled.error().message;
#else
    return "not reloading";
#endif
}
