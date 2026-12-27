// Spec: example. Behaviour changes go through it.
#include "draw_frame.h"

#include <utility>

namespace example
{
    std::expected<FrameStep, ngen::Error> drawFrame(Scene &scene, ngen::renderer::Renderer &renderer, SceneFrame &frame,
                                                    const ngen::platform::PixelSize size)
    {
        frame.list.clear();
        frame.actions.clear();
        if (auto drawn = scene.draw(frame, size); !drawn)
        {
            return std::unexpected(std::move(drawn.error()));
        }
        const auto rendered = renderer.render(frame.list, frame.actions);
        const FrameStep step = frameStep(rendered);
        if (step == FrameStep::Fail)
        {
            return std::unexpected(rendered.error());
        }
        return step;
    }
} // namespace example
