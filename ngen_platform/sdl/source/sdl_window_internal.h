// Spec: platform. Behaviour changes go through it.
#pragma once

#include <ngen/platform/sdl_window.h>

#include <expected>
#include <memory>

namespace ngen::platform
{
    // The type of SDL_AddEventWatch.
    using AddEventWatch = bool(SDLCALL *)(SDL_EventFilter, void *);

    // SdlWindow::create with the given function in place of SDL_AddEventWatch, so a test can make
    // the registration fail. A failure destroys the SDL window (and Metal view) and returns Internal.
    [[nodiscard]] std::expected<std::unique_ptr<SdlWindow>, ngen::Error>
    createWith(const WindowDescription &description, AddEventWatch addEventWatch);
} // namespace ngen::platform
