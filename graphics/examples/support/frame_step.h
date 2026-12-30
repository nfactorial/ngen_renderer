// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/renderer.h>

#include <expected>

namespace example
{
    // What the frame loop does after a render.
    enum class FrameStep
    {
        Continue, // draw the next frame at once
        Wait,     // wait for events first: nothing was drawn, and drawing again would only spin
        Fail,     // stop and report the error
    };

    // Presented continues. Skipped and a lost surface wait: the device has dropped the surface and draws nothing until
    // onResumed, which is not a failure. Any other error fails.
    [[nodiscard]] FrameStep frameStep(const std::expected<ngen::renderer::FrameResult, ngen::Error> &frame);
} // namespace example
