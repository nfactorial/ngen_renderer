// Spec: material-reload. Behaviour changes go through it.
#pragma once

#include <ngen/renderer/renderer.h>

#include <string>

// Has the renderer reload its materials where this is built with the library for it, and says whether it does:
// "reloading", "not reloading", or the error.
std::string startReloading(ngen::renderer::Renderer &renderer);
