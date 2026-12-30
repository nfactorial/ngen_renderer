// Spec: example. Behaviour changes go through it.
#include "frame_step.h"

namespace example
{
    FrameStep frameStep(const std::expected<ngen::renderer::FrameResult, ngen::Error> &frame)
    {
        if (!frame)
        {
            return frame.error().code == ngen::ErrorCode::SurfaceLost ? FrameStep::Wait : FrameStep::Fail;
        }
        return *frame == ngen::renderer::FrameResult::Skipped ? FrameStep::Wait : FrameStep::Continue;
    }
} // namespace example
