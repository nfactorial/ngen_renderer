// Spec: device-resources. Behaviour changes go through it.
#include "allocation_counter.h"
#include "renderer_test_fixture.h"

#include "device_resources.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // The device's live resources of each kind a DeviceResources owns.
    struct Live
    {
        size_t buffers;
        size_t groups;
        size_t pipelines;
        size_t shaders;
        size_t samplers;

        bool operator==(const Live &) const = default;
    };

    [[nodiscard]] Live liveOn(const FakeDevice &device)
    {
        return {device.liveBuffers(), device.liveBindGroups(), device.livePipelines(), device.liveShaders(),
                device.liveSamplers()};
    }

    // `before` with what recordOneOfEach creates: two buffers and one of each other kind.
    [[nodiscard]] Live withOneRecording(const Live &before)
    {
        return {before.buffers + 2, before.groups + 1, before.pipelines + 1, before.shaders + 1, before.samplers + 1};
    }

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

    // Two buffers, a bind group, a sampler, a shader and a pipeline.
    void recordOneOfEach(Device &device, DeviceResources &resources)
    {
        recordAShaderAndAPipeline(device, resources);
        resources.add(device.createSampler(SamplerDescription{}).value());
        recordTwoBuffersAndAGroup(device, resources);
    }
}

TEST_F(RendererTest, DeviceResourcesDestroysEverythingItRecordedWhenItIsDestroyed)
{
    finishFrames();
    const Live before = liveOn(device);
    ASSERT_TRUE(device.beginFrame().has_value());
    {
        DeviceResources resources(device);
        recordOneOfEach(device, resources);
        EXPECT_EQ(liveOn(device), withOneRecording(before));
    }
    ASSERT_TRUE(device.endFrame().has_value());

    finishFrames();
    EXPECT_EQ(liveOn(device), before);
}

TEST_F(RendererTest, DeviceResourcesDestroysByKindEndingWithTheBuffersThenTheSamplerThenTheShader)
{
    ForwardingDevice forwarding(device);
    ASSERT_TRUE(device.beginFrame().has_value());
    {
        DeviceResources resources(forwarding);
        // Recorded with the shader and pipeline ahead of the group, which must go first.
        recordOneOfEach(forwarding, resources);
    }
    ASSERT_TRUE(device.endFrame().has_value());

    EXPECT_EQ(forwarding.destroyed, (std::vector<Destroyed>{Destroyed::BindGroup, Destroyed::Pipeline,
                                                            Destroyed::Buffer, Destroyed::Buffer,
                                                            Destroyed::Sampler, Destroyed::Shader}));
}

TEST_F(RendererTest, DeviceResourcesMovedFromDestroysNothingAndTheOneMovedToDestroysAll)
{
    finishFrames();
    const Live before = liveOn(device);
    ASSERT_TRUE(device.beginFrame().has_value());
    auto moved = std::make_unique<DeviceResources>();
    {
        DeviceResources resources(device);
        recordOneOfEach(device, resources);
        *moved = std::move(resources);
    } // the moved-from one is destroyed here
    ASSERT_TRUE(device.endFrame().has_value());

    finishFrames();
    EXPECT_EQ(liveOn(device), withOneRecording(before));

    ASSERT_TRUE(device.beginFrame().has_value());
    moved.reset();
    ASSERT_TRUE(device.endFrame().has_value());

    finishFrames();
    EXPECT_EQ(liveOn(device), before);
}

TEST_F(RendererTest, DeviceResourcesMoveConstructedDestroysEverythingMovedIntoIt)
{
    finishFrames();
    const Live before = liveOn(device);
    auto source = std::make_unique<DeviceResources>(device);
    recordOneOfEach(device, *source);
    auto constructed = std::make_unique<DeviceResources>(std::move(*source));
    source.reset();
    finishFrames();
    EXPECT_EQ(liveOn(device), withOneRecording(before));

    constructed.reset();
    finishFrames();
    EXPECT_EQ(liveOn(device), before);
}

TEST_F(RendererTest, DeviceResourcesAssignedOverAnotherDestroysWhatItHeldAndKeepsWhatWasMovedIn)
{
    finishFrames();
    const Live before = liveOn(device);
    {
        DeviceResources source(device);
        recordOneOfEach(device, source);
        auto constructed = std::make_unique<DeviceResources>(std::move(source));

        DeviceResources assigned(device);
        recordOneOfEach(device, assigned);
        assigned = std::move(*constructed);
        finishFrames();
        EXPECT_EQ(liveOn(device), withOneRecording(before)); // the assignment destroyed what `assigned` held
        constructed.reset();
        finishFrames();
        EXPECT_EQ(liveOn(device), withOneRecording(before));
    }
    finishFrames();
    EXPECT_EQ(liveOn(device), before);
}

TEST_F(RendererTest, DeviceResourcesRecordingIntoReservedRoomAllocatesNothing)
{
    // Null handles: they are recorded as given, and destroying them is ignored.
    DeviceResources resources(device);
    const auto recordOfEachKind = [&resources] {
        resources.add(BufferHandle{});
        resources.add(BindGroupHandle{});
        resources.add(PipelineHandle{});
        resources.add(ShaderHandle{});
        resources.add(SamplerHandle{});
    };
    recordOfEachKind();
    resources.reserve({.buffers = 2, .groups = 2, .pipelines = 2, .shaders = 2, .samplers = 2});

    ASSERT_EQ(allocationsDuring([] { ::operator delete(::operator new(1)); }), 1u);
    EXPECT_EQ(allocationsDuring([&] {
                  recordOfEachKind();
                  recordOfEachKind();
              }),
              0u);
}
