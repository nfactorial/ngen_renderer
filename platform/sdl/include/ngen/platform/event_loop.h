// Spec: platform. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/platform/sdl_window.h>
#include <ngen/platform/window.h>

#include <expected>
#include <functional>
#include <span>

namespace ngen::platform
{
    // What the frame just drawn asks of the loop: Wait lets it block for the next event instead of spinning.
    enum class FramePace
    {
        Continue,
        Wait,
    };

    // Runs one window's event loop: pumps SDL's events into the window, hands its window events and then a
    // frame to the application, and keeps frames coming during a live resize (when SDL's pump does not return
    // until the drag ends) by drawing from an event watch on SDL_EVENT_WINDOW_EXPOSED.
    // onEvents returns false to stop the loop. An error from either callback ends the loop and is returned.
    // Both callbacks are called only on the calling thread, and never inside one another.
    [[nodiscard]] std::expected<void, ngen::Error>
    runEventLoop(SdlWindow &window,
                 const std::function<std::expected<bool, ngen::Error>(std::span<const WindowEvent>)> &onEvents,
                 const std::function<std::expected<FramePace, ngen::Error>()> &onFrame);
} // namespace ngen::platform
