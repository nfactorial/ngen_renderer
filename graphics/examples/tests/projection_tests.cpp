// Spec: example. Behaviour changes go through it.
#include "projection.h"

#include <gtest/gtest.h>

#include <cmath>

namespace
{
    const float kF = 1.0f / std::tan(30.0f * 3.14159265358979f / 180.0f);
}

TEST(MeshProjection, WideWindowDividesFocalLengthByAspect)
{
    const auto projection = example::makeProjection({1280, 720});
    EXPECT_NEAR(projection[0], kF / (16.0f / 9.0f), 1e-5f);
    EXPECT_NEAR(projection[5], -kF, 1e-5f);
}

TEST(MeshProjection, ZeroWidthUsesAspectOne)
{
    const auto projection = example::makeProjection({0, 480});
    EXPECT_NEAR(projection[0], kF, 1e-5f);
    EXPECT_NEAR(projection[5], -kF, 1e-5f);
}

TEST(MeshProjection, ZeroHeightUsesAspectOne)
{
    EXPECT_NEAR(example::makeProjection({640, 0})[0], kF, 1e-5f);
}
