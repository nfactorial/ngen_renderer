// Spec: device-resources. Behaviour changes go through it.
#include "renderer_test_fixture.h"

#include "device_resources.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // Creates two buffers and a bind group over them on the device, recording each in `resources`.
    void recordTwoBuffersAndAGroup(Device &device, DeviceResources &resources)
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

    // Creates a shader and a pipeline on the device, recording each in `resources`.
    void recordAShaderAndAPipeline(Device &device, DeviceResources &resources)
    {
        const ShaderHandle shader = device.createShader(ShaderDescription{std::as_bytes(std::span(kBytecode))}).value();
        resources.add(shader);
        GraphicsPipelineDescription pipeline;
        pipeline.vertex = {shader, "vertexMain"};
        pipeline.fragment = {shader, "fragmentMain"};
        resources.add(device.createPipeline(pipeline).value());
    }

    // Lets the device free what was destroyed while a frame was in flight.
    void finishFrames(FakeDevice &device)
    {
        device.completeFrames();
        ASSERT_TRUE(device.beginFrame().has_value());
        ASSERT_TRUE(device.endFrame().has_value());
    }
}

TEST_F(RendererTest, DeviceResourcesDestroysEverythingItRecordedWhenItIsDestroyed)
{
    finishFrames(device);
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();
    const size_t shaders = device.liveShaders();
    const size_t pipelines = device.livePipelines();
    ASSERT_TRUE(device.beginFrame().has_value());
    {
        DeviceResources resources(device);
        recordTwoBuffersAndAGroup(device, resources);
        recordAShaderAndAPipeline(device, resources);
        EXPECT_EQ(device.liveBuffers(), buffers + 2);
        EXPECT_EQ(device.liveBindGroups(), groups + 1);
        EXPECT_EQ(device.liveShaders(), shaders + 1);
        EXPECT_EQ(device.livePipelines(), pipelines + 1);
    }
    ASSERT_TRUE(device.endFrame().has_value());

    finishFrames(device);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
    EXPECT_EQ(device.liveShaders(), shaders);
    EXPECT_EQ(device.livePipelines(), pipelines);
}

TEST_F(RendererTest, DeviceResourcesDestroysTheBindGroupThenThePipelineThenTheBuffersThenTheShader)
{
    ForwardingDevice forwarding(device);
    ASSERT_TRUE(device.beginFrame().has_value());
    {
        DeviceResources resources(forwarding);
        // Recorded in the opposite order to the one they must be destroyed in.
        recordAShaderAndAPipeline(forwarding, resources);
        recordTwoBuffersAndAGroup(forwarding, resources);
    }
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(forwarding.destroyed, (std::vector<Destroyed>{Destroyed::BindGroup, Destroyed::Pipeline,
                                                            Destroyed::Buffer, Destroyed::Buffer,
                                                            Destroyed::Shader}));
}

TEST_F(RendererTest, DeviceResourcesMovedFromDestroysNothingAndTheOneMovedToDestroysAll)
{
    finishFrames(device);
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();
    const size_t shaders = device.liveShaders();
    const size_t pipelines = device.livePipelines();
    ASSERT_TRUE(device.beginFrame().has_value());
    auto moved = std::make_unique<DeviceResources>();
    {
        DeviceResources resources(device);
        recordTwoBuffersAndAGroup(device, resources);
        recordAShaderAndAPipeline(device, resources);
        *moved = std::move(resources);
    } // the moved-from one is destroyed here
    ASSERT_TRUE(device.endFrame().has_value());

    finishFrames(device);
    EXPECT_EQ(device.liveBuffers(), buffers + 2);
    EXPECT_EQ(device.liveBindGroups(), groups + 1);
    EXPECT_EQ(device.liveShaders(), shaders + 1);
    EXPECT_EQ(device.livePipelines(), pipelines + 1);

    ASSERT_TRUE(device.beginFrame().has_value());
    moved.reset();
    ASSERT_TRUE(device.endFrame().has_value());

    finishFrames(device);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
    EXPECT_EQ(device.liveShaders(), shaders);
    EXPECT_EQ(device.livePipelines(), pipelines);
}
