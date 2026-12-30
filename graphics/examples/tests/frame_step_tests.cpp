// Spec: example. Behaviour changes go through it.
#include "frame_step.h"

#include <gtest/gtest.h>

using example::FrameStep;
using example::frameStep;
using ngen::ErrorCode;
using ngen::renderer::FrameResult;

TEST(FrameStep, PresentedContinues)
{
    EXPECT_EQ(frameStep(FrameResult::Presented), FrameStep::Continue);
}

TEST(FrameStep, SkippedWaits)
{
    EXPECT_EQ(frameStep(FrameResult::Skipped), FrameStep::Wait);
}

TEST(FrameStep, SurfaceLostErrorWaits)
{
    EXPECT_EQ(frameStep(std::unexpected(ngen::makeError(ErrorCode::SurfaceLost, "lost"))), FrameStep::Wait);
}

TEST(FrameStep, DeviceLostErrorFails)
{
    EXPECT_EQ(frameStep(std::unexpected(ngen::makeError(ErrorCode::DeviceLost, "lost"))), FrameStep::Fail);
}

TEST(FrameStep, InternalErrorFails)
{
    EXPECT_EQ(frameStep(std::unexpected(ngen::makeError(ErrorCode::Internal, "broken"))), FrameStep::Fail);
}
