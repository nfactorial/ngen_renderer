// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

#include "frame_resources.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // Creates two buffers and a bind group over them on the device, recording each in `resources`.
    void recordTwoBuffersAndAGroup(Device &device, FrameResources &resources)
    {
        BindGroupDescription group;
        group.layout = Renderer::frameGroupLayout();
        for (uint32_t i = 0; i < 2; ++i)
        {
            const BufferHandle buffer = device.createBuffer(BufferDescription{16, BufferUsage::Uniform}).value();
            resources.add(buffer);
            group.entries.push_back({i, buffer});
        }
        resources.add(device.createBindGroup(group).value());
    }

    // Lets the device free what was destroyed while a frame was in flight.
    void finishFrames(FakeDevice &device)
    {
        device.completeFrames();
        ASSERT_TRUE(device.beginFrame().has_value());
        ASSERT_TRUE(device.endFrame().has_value());
    }
}

TEST_F(RendererTest, FrameResourcesDestroysTheBuffersAndBindGroupItRecordedWhenItIsDestroyed)
{
    finishFrames(device);
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();
    ASSERT_TRUE(device.beginFrame().has_value());
    {
        FrameResources resources(device);
        recordTwoBuffersAndAGroup(device, resources);
        EXPECT_EQ(device.liveBuffers(), buffers + 2);
        EXPECT_EQ(device.liveBindGroups(), groups + 1);
    }
    ASSERT_TRUE(device.endFrame().has_value());

    finishFrames(device);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, FrameResourcesMovedFromDestroysNothingAndTheOneMovedToDestroysAll)
{
    finishFrames(device);
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();
    ASSERT_TRUE(device.beginFrame().has_value());
    auto moved = std::make_unique<FrameResources>();
    {
        FrameResources resources(device);
        recordTwoBuffersAndAGroup(device, resources);
        *moved = std::move(resources);
    } // the moved-from one is destroyed here
    ASSERT_TRUE(device.endFrame().has_value());

    finishFrames(device);
    EXPECT_EQ(device.liveBuffers(), buffers + 2);
    EXPECT_EQ(device.liveBindGroups(), groups + 1);

    ASSERT_TRUE(device.beginFrame().has_value());
    moved.reset();
    ASSERT_TRUE(device.endFrame().has_value());

    finishFrames(device);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}
