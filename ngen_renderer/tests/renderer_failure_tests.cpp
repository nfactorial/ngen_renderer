// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

TEST_F(RendererTest, CreateReturnsTheDepthSpritePipelineErrorAndLeavesNothingItCreatedLive)
{
    ForwardingDevice forwarding(device);
    forwarding.pipelinesAllowed = 1;
    const size_t pipelines = device.livePipelines();
    const size_t shaders = device.liveShaders();

    const auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(created.error().message, "createPipeline failed for the test");
    EXPECT_EQ(forwarding.createdPipelines.size(), 1u); // the first sprite pipeline was made before the failure

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.livePipelines(), pipelines);
    EXPECT_EQ(device.liveShaders(), shaders);
}

TEST_F(RendererTest, RenderEndsTheFrameFreesWhatItMadeAndReturnsTheErrorWhenTheCameraGroupOrASpriteResourceFails)
{
    enum class Failure
    {
        CreateBuffer,
        WriteBuffer,
        CreateBindGroup,
        SpriteInstanceBuffer,
    };
    for (const Failure failure :
         {Failure::CreateBuffer, Failure::WriteBuffer, Failure::CreateBindGroup, Failure::SpriteInstanceBuffer})
    {
        SCOPED_TRACE(static_cast<int>(failure));
        // Frees what the previous round's renderer and materials left waiting, so the counts below are this round's.
        device.completeFrames();
        ASSERT_TRUE(device.beginFrame().has_value());
        ASSERT_TRUE(device.endFrame().has_value());
        ForwardingDevice forwarding(device);
        auto created = Renderer::create(forwarding, opaqueDepth());
        ASSERT_TRUE(created.has_value());
        const MaterialHandle m = makeMaterial(**created);
        forwarding.forgetResourceCalls();
        const BufferHandle v = makeBuffer();
        const BufferHandle i = makeIndexBuffer();
        const TextureHandle t = makeTexture();
        const SamplerHandle s = makeSampler();
        const size_t buffers = device.liveBuffers();
        const size_t groups = device.liveBindGroups();

        // The frame group (two buffers, two writes, one group) is made first and succeeds; then the camera group's
        // call fails, or, once the camera group exists, the sprites' instance buffer does.
        switch (failure)
        {
        case Failure::CreateBuffer:
            forwarding.buffersAllowed = 2;
            break;
        case Failure::WriteBuffer:
            forwarding.writesAllowed = 2;
            break;
        case Failure::CreateBindGroup:
            forwarding.bindGroupsAllowed = 1;
            break;
        case Failure::SpriteInstanceBuffer:
            forwarding.buffersAllowed = 3;
            break;
        }
        RenderList list;
        list.setCamera((*created)->stage("Opaque").value(), camera());
        list.add(mesh("Opaque", m, v, i));
        list.add(sprite("UI", t, s));
        const auto result = (*created)->render(list);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
        // The sprites' resources come after the camera group: when the camera group fails, no instance buffer was
        // attempted; when the instance buffer fails, the frame and camera groups and the sprite's group were made.
        EXPECT_EQ(forwarding.bufferDescriptions.size(), failure == Failure::CreateBuffer ? 2u : 3u);
        if (failure == Failure::SpriteInstanceBuffer)
        {
            EXPECT_EQ(forwarding.bindGroupsCreated, 3u);
            EXPECT_EQ(result.error().message, "createBuffer failed for the test");
        }

        // The frame was ended, so the device can begin another, and what was made for it is freed once it finishes.
        forwarding.buffersAllowed = SIZE_MAX;
        forwarding.writesAllowed = SIZE_MAX;
        forwarding.bindGroupsAllowed = SIZE_MAX;
        EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
        device.completeFrames();
        ASSERT_TRUE(device.beginFrame().has_value());
        ASSERT_TRUE(device.endFrame().has_value());
        EXPECT_EQ(device.liveBuffers(), buffers);
        EXPECT_EQ(device.liveBindGroups(), groups);
    }
}

TEST_F(RendererTest, ForwardingDeviceRecordsAndCountsOnlyWhatTheInnerDeviceCreated)
{
    ForwardingDevice forwarding(device);

    // The inner device refuses a zero-size buffer: it is not recorded, and does not use up the limit.
    forwarding.buffersAllowed = 1;
    EXPECT_FALSE(forwarding.createBuffer(BufferDescription{.size = 0, .usage = BufferUsage::Uniform}).has_value());
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    const auto buffer = forwarding.createBuffer(BufferDescription{.size = 16, .usage = BufferUsage::Uniform});
    ASSERT_TRUE(buffer.has_value());
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 16u);
    EXPECT_FALSE(forwarding.createBuffer(BufferDescription{.size = 16, .usage = BufferUsage::Uniform}).has_value());
    EXPECT_EQ(forwarding.bufferDescriptions.size(), 1u);

    // A bind group the inner device refuses (binding 0 is not in the empty layout) is not counted; one the limit
    // refuses is not counted either.
    forwarding.bindGroupsAllowed = 1;
    const BindGroupDescription refused{.layout = {}, .entries = {BindGroupEntry{.binding = 0, .resource = *buffer}}};
    EXPECT_FALSE(forwarding.createBindGroup(refused).has_value());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_TRUE(forwarding.bindGroupDescriptions.empty());
    const auto group = forwarding.createBindGroup(BindGroupDescription{});
    ASSERT_TRUE(group.has_value());
    EXPECT_EQ(forwarding.bindGroupsCreated, 1u);
    EXPECT_FALSE(forwarding.createBindGroup(BindGroupDescription{}).has_value());
    EXPECT_EQ(forwarding.bindGroupsCreated, 1u);

    forwarding.destroy(*group);
    forwarding.destroy(*buffer);
}
