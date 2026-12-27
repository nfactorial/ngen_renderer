// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // An action and a main list that each draw a mesh item and a sprite, on a forwarding device. Drawing them makes, for
    // the action and then the main list: a rotation, a light pool, a camera and an instance buffer, each written, and a
    // frame, a camera and a sprite group.
    class RendererActionFailureTest : public RendererTest
    {
    protected:
        RendererActionFailureTest()
        {
            renderer = Renderer::create(forwarding, withView()).value();
            const TextureHandle t = makeViewColor();
            const SamplerHandle s = makeSampler();
            action = {kView, t, makeViewDepth(), {}};
            action.list.setCamera(kViewOpaque, camera());
            action.list.add(mesh(kViewOpaque, makeMaterial(*renderer, true, 16, {kView}), makeBuffer(),
                                 makeIndexBuffer()));
            action.list.add(sprite(kViewUi, makeTexture(), s));
            list.setCamera(StageId{1}, camera());
            list.add(mesh(StageId{1}, makeMaterial(*renderer, false), makeBuffer(), makeIndexBuffer()));
            list.add(sprite(StageId{4}, t, s));
            finishFrames();
            forwarding.forgetResourceCalls();
        }

        // The renderer uses the forwarding device, which goes before the base's members do.
        ~RendererActionFailureTest() override
        {
            renderer.reset();
        }

        ForwardingDevice forwarding{device};
        RenderToTextureAction action;
        RenderList list;
    };
} // namespace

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

    finishFrames();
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
        finishFrames();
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
        finishFrames();
        EXPECT_EQ(device.liveBuffers(), buffers);
        EXPECT_EQ(device.liveBindGroups(), groups);
    }
}

TEST_F(RendererActionFailureTest, RenderEndsTheFrameAndFreesWhatItMadeForAnActionWhenTheMainListsCameraGroupFails)
{
    const size_t framesBefore = device.frames().size();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    // The action's frame, camera and sprite groups and the main list's frame group are made; its camera group is not.
    forwarding.bindGroupsAllowed = 4;
    const auto result = renderer->render(list, {&action, 1});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(result.error().message, "createBindGroup failed for the test");
    EXPECT_EQ(forwarding.bindGroupsCreated, 4u);
    EXPECT_EQ(forwarding.bufferDescriptions.back().size, 144u); // the camera's buffer, made for the group that failed

    // The frame was ended, holding nothing.
    ASSERT_EQ(device.frames().size(), framesBefore + 1);
    EXPECT_TRUE(device.frames().back().empty());
    finishFrames();
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererActionFailureTest, RenderReleasesWhatItMadeAfterEndFrameWhetherOrNotAStepFails)
{
    struct Case
    {
        const char *name;
        size_t buffers;
        size_t writes;
        size_t groups;
        bool presented = false;
    };
    const std::vector<Case> cases{
        {"nothing fails", SIZE_MAX, SIZE_MAX, SIZE_MAX, true},
        {"the action's light pool is not written", SIZE_MAX, 1, SIZE_MAX},
        {"the action's frame group", SIZE_MAX, SIZE_MAX, 0},
        {"the action's sprite group", SIZE_MAX, SIZE_MAX, 2},
        {"the main list's camera is not written", SIZE_MAX, 6, SIZE_MAX},
        {"the main list's camera group", SIZE_MAX, SIZE_MAX, 4},
        {"the main list's instance buffer", 7, SIZE_MAX, SIZE_MAX},
        {"the main list's instances are not written", SIZE_MAX, 7, SIZE_MAX},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        forwarding.forgetResourceCalls();
        forwarding.destroyed.clear();
        forwarding.destroyedBeforeEndFrame.reset();
        forwarding.buffersAllowed = current.buffers;
        forwarding.writesAllowed = current.writes;
        forwarding.bindGroupsAllowed = current.groups;

        EXPECT_EQ(renderer->render(list, {&action, 1}).has_value(), current.presented);

        // Everything made was released by the time render returned, and nothing before endFrame.
        EXPECT_EQ(forwarding.destroyedBeforeEndFrame, std::optional<size_t>(0));
        EXPECT_GT(forwarding.destroyed.size(), 0u);
        EXPECT_EQ(forwarding.destroyed.size(), forwarding.bufferDescriptions.size() + forwarding.bindGroupsCreated);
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
