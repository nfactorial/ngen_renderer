// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // An action and a main list that each draw a mesh item and a sprite, on a forwarding device. Drawing them writes, for
    // the action and then the main list: a rotation, a light pool, a camera and sprite instances. The first time, it
    // makes a sprite group for each before writing its instances.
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

TEST_F(RendererTest, CreateReturnsTheErrorAndLeavesNothingLiveWhicheverBufferOrGroupItCannotCreate)
{
    RendererConfiguration configuration = withView();
    configuration.budget.renderLists = 2;
    // An instance buffer for each of 2 frames, then the uniforms' one.
    constexpr size_t kBuffers = 2 + 1;
    // For 2 frames of 2 lists: a frame group, and a camera group for each of the main stage list's 5 stages.
    constexpr size_t kGroups = 2 * 2 * (1 + 5);
    struct Counts
    {
        size_t buffers;
        size_t groups;
        size_t pipelines;
        size_t shaders;

        bool operator==(const Counts &) const = default;
    };
    const auto live = [this] {
        return Counts{device.liveBuffers(), device.liveBindGroups(), device.livePipelines(), device.liveShaders()};
    };
    finishFrames();
    const Counts before = live();

    const auto expectFailure = [&](ForwardingDevice &forwarding, const char *const message, const size_t groupsMade) {
        const auto created = Renderer::create(forwarding, configuration);
        ASSERT_FALSE(created.has_value());
        EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
        EXPECT_EQ(created.error().message, message);
        EXPECT_EQ(forwarding.bindGroupsCreated, groupsMade);
        finishFrames();
        EXPECT_EQ(live(), before);
    };
    for (size_t allowed = 0; allowed < kBuffers; ++allowed)
    {
        SCOPED_TRACE(allowed);
        ForwardingDevice forwarding(device);
        forwarding.buffersAllowed = allowed;
        expectFailure(forwarding, "createBuffer failed for the test", 0);
    }
    for (size_t allowed = 0; allowed < kGroups; ++allowed)
    {
        SCOPED_TRACE(allowed);
        ForwardingDevice forwarding(device);
        forwarding.bindGroupsAllowed = allowed;
        expectFailure(forwarding, "createBindGroup failed for the test", allowed);
    }

    // That was every creation: with as many allowed it succeeds, and its end frees them all.
    ForwardingDevice forwarding(device);
    forwarding.buffersAllowed = kBuffers;
    forwarding.bindGroupsAllowed = kGroups;
    {
        const auto created = Renderer::create(forwarding, configuration);
        ASSERT_TRUE(created.has_value());
        EXPECT_EQ(device.liveBuffers(), before.buffers + kBuffers);
        EXPECT_EQ(device.liveBindGroups(), before.groups + kGroups);
    }
    finishFrames();
    EXPECT_EQ(live(), before);
}

// Frames of so many lists would need hundreds of gigabytes, so the device's refusal has to come before what they are
// worked out in is allocated.
TEST_F(RendererTest, CreateReturnsTheDevicesErrorForABudgetOfMoreListsThanFitInMemory)
{
    RendererConfiguration configuration;
    configuration.budget.renderLists = 200'000;
    ForwardingDevice forwarding(device);
    forwarding.buffersAllowed = 2; // the sprites' instance buffers: the uniforms' buffer is refused
    const auto created = Renderer::create(forwarding, configuration);
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(created.error().message, "createBuffer failed for the test");
}

TEST_F(RendererActionFailureTest, RenderReturnsTheErrorEndsTheFrameAndDrawsTheNextWhenAListsPlaceOrSpritesCannotBeWritten)
{
    struct Case
    {
        const char *name;
        size_t writes; // made before the one that fails
    };
    const std::vector<Case> cases{
        {"the action's rotation", 0},    {"the action's light pool", 1},    {"the action's camera", 2},
        {"the action's sprites", 3},     {"the main list's rotation", 4},   {"the main list's light pool", 5},
        {"the main list's camera", 6},   {"the main list's sprites", 7},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        const size_t framesBefore = device.frames().size();
        forwarding.forgetResourceCalls();
        forwarding.writesAllowed = current.writes;
        const auto result = renderer->render(list, {&action, 1});
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
        EXPECT_EQ(result.error().message, "writeBuffer failed for the test");
        // The frame was ended, holding nothing.
        ASSERT_EQ(device.frames().size(), framesBefore + 1);
        EXPECT_TRUE(device.frames().back().empty());

        forwarding.writesAllowed = SIZE_MAX;
        EXPECT_EQ(renderer->render(list, {&action, 1}).value_or(FrameResult::Skipped), FrameResult::Presented);
        ASSERT_EQ(device.frames().size(), framesBefore + 2);
        EXPECT_EQ(commandsOf<DrawIndexedCommand>(device.frames().back()).size(), 2u);
        EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 2u);
    }
}

TEST_F(RendererActionFailureTest, RenderKeepsTheSpriteGroupsItMadeAndDrawsTheNextFrameWhicheverStepFails)
{
    struct Case
    {
        const char *name;
        const char *message;
        size_t writes;
        size_t groups;
        size_t written; // the writes made by the time it fails
        size_t made;    // the sprite groups made by then
    };
    const char *const noWrite = "writeBuffer failed for the test";
    const char *const noGroup = "createBindGroup failed for the test";
    const std::vector<Case> cases{
        // The sprites come after the camera: when it is not written, none was attempted.
        {"the action's camera is not written", noWrite, 2, SIZE_MAX, 2, 0},
        {"the action's sprite group is not made", noGroup, SIZE_MAX, 0, 3, 0},
        {"the action's sprites are not written", noWrite, 3, SIZE_MAX, 3, 1},
        {"the main list's camera is not written", noWrite, 6, SIZE_MAX, 6, 1},
        {"the main list's sprite group is not made", noGroup, SIZE_MAX, 1, 7, 1},
        {"the main list's sprites are not written", noWrite, 7, SIZE_MAX, 7, 2},
    };
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        // New textures, so that no group of theirs is kept yet. The old ones' go with the next frame of sprites.
        const TextureHandle color = makeViewColor();
        const TextureHandle actionTexture = makeTexture();
        const SamplerHandle s = makeSampler();
        RenderToTextureAction drawing{kView, color, action.depth, {}};
        drawing.list.setCamera(kViewOpaque, camera());
        drawing.list.add(action.list.meshes()[0]);
        drawing.list.add(sprite(kViewUi, actionTexture, s));
        RenderList shown;
        shown.setCamera(StageId{1}, camera());
        shown.add(list.meshes()[0]);
        shown.add(sprite(StageId{4}, color, s));
        forwarding.forgetResourceCalls();
        forwarding.destroyed.clear();
        forwarding.writesAllowed = current.writes;
        forwarding.bindGroupsAllowed = current.groups;
        const size_t framesBefore = device.frames().size();

        const auto result = renderer->render(shown, {&drawing, 1});
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
        EXPECT_EQ(result.error().message, current.message);
        EXPECT_EQ(forwarding.bufferWrites.size(), current.written);
        EXPECT_EQ(forwarding.bindGroupsCreated, current.made);
        EXPECT_TRUE(forwarding.destroyed.empty());
        // The frame was ended, holding nothing.
        ASSERT_EQ(device.frames().size(), framesBefore + 1);
        EXPECT_TRUE(device.frames().back().empty());

        // The next frame makes the groups that are missing and no other.
        forwarding.writesAllowed = SIZE_MAX;
        forwarding.bindGroupsAllowed = SIZE_MAX;
        EXPECT_EQ(renderer->render(shown, {&drawing, 1}).value_or(FrameResult::Skipped), FrameResult::Presented);
        EXPECT_EQ(forwarding.bindGroupsCreated, 2u);
        EXPECT_TRUE(forwarding.bufferDescriptions.empty());
        EXPECT_TRUE(forwarding.destroyed.empty());
        EXPECT_EQ(commandsOf<DrawCommand>(device.frames().back()).size(), 2u);

        device.destroy(color);
        device.destroy(actionTexture);
        ASSERT_TRUE(renderer->render(list, {&action, 1}).has_value());
        EXPECT_EQ(forwarding.destroyed, (std::vector<Destroyed>(2, Destroyed::BindGroup)));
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
