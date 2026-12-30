// Spec: example. Behaviour changes go through it.
// What the tests of the shared geometry's creating functions share.
#pragma once

#include "checked_fake_device.h"
#include "forwarding_device.h"

#include <ngen/error.h>

#include <gtest/gtest.h>

#include <cstddef>

namespace example::tests
{
    // A forwarding device over a fake one, which must have complained of nothing when the test ends.
    class BuffersFixture : public ::testing::Test
    {
    protected:
        void TearDown() override
        {
            EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
        }

        // `create`, which makes buffers on `forwarding`, returns the error `message` and leaves them as they were.
        template <typename Create> void expectFailureOf(const Create &create, const char *const message)
        {
            // A buffer of the test's own, so that destroying more than `create` made would show.
            ASSERT_TRUE(device.createBuffer({4, ngen::rhi::BufferUsage::Uniform}).has_value());
            const size_t before = device.liveBuffers();

            const auto made = create();

            ASSERT_FALSE(made.has_value());
            EXPECT_EQ(made.error().code, ngen::ErrorCode::DeviceLost);
            EXPECT_EQ(made.error().message, message);
            ASSERT_NO_FATAL_FAILURE(finishFrames());
            EXPECT_EQ(device.liveBuffers(), before);
        }

        // Finishes every frame, then begins and ends one, which frees what the finished frames were keeping.
        void finishFrames()
        {
            checked.finishFrames();
        }

        ngen::renderer::tests::CheckedFakeDevice checked;
        ngen::rhi::FakeDevice &device = checked.device;
        ngen::renderer::tests::ForwardingDevice forwarding{device};
    };
} // namespace example::tests
