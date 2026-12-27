// Spec: example. Behaviour changes go through it.
#include "../support/geometry.h"
#include "checked_fake_device.h"
#include "forwarding_device.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstring>
#include <span>

namespace
{
    using ngen::rhi::BufferUsage;

    class CubeBuffersOnAFakeDevice : public ::testing::Test
    {
    protected:
        void TearDown() override
        {
            EXPECT_TRUE(checked.problems.empty()) << checked.problems.front();
        }

        // createCubeBuffers returns the error `message` and leaves the buffers as they were.
        void expectFailure(const char *const message)
        {
            // A buffer of the test's own, so that destroying more than createCubeBuffers made would show.
            ASSERT_TRUE(device.createBuffer({4, BufferUsage::Uniform}).has_value());
            const size_t before = device.liveBuffers();

            const auto cube = example::createCubeBuffers(forwarding);

            ASSERT_FALSE(cube.has_value());
            EXPECT_EQ(cube.error().code, ngen::ErrorCode::DeviceLost);
            EXPECT_EQ(cube.error().message, message);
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
} // namespace

TEST_F(CubeBuffersOnAFakeDevice, HoldTheCubesVerticesAndIndicesAndNothingElseIsMade)
{
    const auto cube = example::createCubeBuffers(forwarding);

    ASSERT_TRUE(cube.has_value()) << cube.error().message;
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 2u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].usage, BufferUsage::Vertex);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 1152u);
    EXPECT_EQ(forwarding.bufferDescriptions[1].usage, BufferUsage::Index);
    EXPECT_EQ(forwarding.bufferDescriptions[1].size, 144u);

    const auto vertices = example::cubeVertices();
    const auto indices = example::cubeIndices();
    ASSERT_EQ(forwarding.bufferWrites.size(), 2u);
    ASSERT_EQ(forwarding.bufferWrites[0].size(), sizeof(vertices));
    EXPECT_EQ(std::memcmp(forwarding.bufferWrites[0].data(), vertices.data(), sizeof(vertices)), 0);
    ASSERT_EQ(forwarding.bufferWrites[1].size(), sizeof(indices));
    EXPECT_EQ(std::memcmp(forwarding.bufferWrites[1].data(), indices.data(), sizeof(indices)), 0);

    EXPECT_EQ(device.liveBuffers(), 2u);
    EXPECT_EQ(device.liveShaders(), 0u);
    EXPECT_EQ(device.livePipelines(), 0u);
    EXPECT_EQ(device.liveTextures(), 0u);
    EXPECT_EQ(device.liveSamplers(), 0u);
    EXPECT_EQ(device.liveBindGroups(), 0u);

    // The handles name the two buffers, each once.
    forwarding.destroy(cube->vertices);
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    EXPECT_EQ(device.liveBuffers(), 1u);
    forwarding.destroy(cube->indices);
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    EXPECT_EQ(device.liveBuffers(), 0u);
}

TEST_F(CubeBuffersOnAFakeDevice, LeaveNothingWhenTheVertexBufferCannotBeCreated)
{
    forwarding.buffersAllowed = 0;
    expectFailure("createBuffer failed for the test");
}

TEST_F(CubeBuffersOnAFakeDevice, LeaveNothingWhenTheVertexBufferCannotBeWritten)
{
    forwarding.writesAllowed = 0;
    expectFailure("writeBuffer failed for the test");
}

TEST_F(CubeBuffersOnAFakeDevice, LeaveNothingWhenTheIndexBufferCannotBeCreated)
{
    forwarding.buffersAllowed = 1;
    expectFailure("createBuffer failed for the test");
}

TEST_F(CubeBuffersOnAFakeDevice, LeaveNothingWhenTheIndexBufferCannotBeWritten)
{
    forwarding.writesAllowed = 1;
    expectFailure("writeBuffer failed for the test");
}
