// Spec: example. Behaviour changes go through it.
#pragma once

#include "frame_step.h"
#include "scene.h"

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/renderer/renderer.h>

#include <expected>

namespace example
{
    // One frame of the frame loop: clears `frame`, has the scene draw into it for a window of `size`, and renders its
    // list and actions. Returns Continue or Wait, as frameStep says of the render; Fail is returned as the error
    // instead, the render's, or the scene's when its draw failed, in which case nothing is rendered.
    [[nodiscard]] std::expected<FrameStep, ngen::Error> drawFrame(Scene &scene, ngen::renderer::Renderer &renderer,
                                                                  SceneFrame &frame, ngen::platform::PixelSize size);
} // namespace example
