// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // The rotation the renderer wrote into the frame's uniform buffer: the 16-byte write.
    std::vector<float> writtenRotation(const ForwardingDevice &forwarding)
    {
        for (const std::vector<std::byte> &write : forwarding.bufferWrites)
        {
            if (write.size() == 16)
            {
                return floatsOf(write);
            }
        }
        return {};
    }

    // Where a clip position (x, y) lands under the rotation (a, b, c, d), as the shaders compute it.
    std::array<float, 2> rotated(const std::vector<float> &r, const float x, const float y)
    {
        return {r[0] * x + r[1] * y, r[2] * x + r[3] * y};
    }
} // namespace

TEST_F(RendererTest, FrameGroupLayoutIsTwoUniformBuffersAtBindingsZeroAndOne)
{
    const BindGroupLayout expected{{{0, BindingKind::UniformBuffer}, {1, BindingKind::UniformBuffer}}};
    EXPECT_EQ(Renderer::frameGroupLayout(), expected);
}

TEST_F(RendererTest, RenderBindsTheSameFrameGroupAfterEachPipelineAndPushesWindowSizeWhenTheSurfaceIsRotated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    device.setSurfaceTransform(SurfaceTransform::Rotate90);

    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    RenderList list;
    list.add(item("Opaque", p, b, 3));
    list.add(sprite("Opaque", makeTexture(), makeSampler()));
    const auto result = (*created)->render(list);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = frameGroupIn(frame);
    EXPECT_FALSE(f.isNull());
    ASSERT_EQ(frame.size(), 13u);
    EXPECT_EQ(frame[2], RecordedCommand(BindPipelineCommand{p}));
    EXPECT_EQ(frame[3], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_TRUE(std::holds_alternative<BindPipelineCommand>(frame[6]));
    EXPECT_NE(std::get<BindPipelineCommand>(frame[6]).pipeline, p); // the sprite pipeline
    EXPECT_EQ(frame[7], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_EQ(frame[9], RecordedCommand(PushConstantsCommand{floatBytes({640, 480})}));

    ASSERT_GE(forwarding.bufferDescriptions.size(), 2u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].usage, BufferUsage::Uniform);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 16u);
    EXPECT_EQ(forwarding.bufferDescriptions[1].usage, BufferUsage::Uniform);
    EXPECT_EQ(forwarding.bufferDescriptions[1].size, kLightPoolBytes);
    EXPECT_EQ(writtenRotation(forwarding), (std::vector<float>{0, -1, 1, 0}));
}

TEST_F(RendererTest, RenderWritesTheIdentityRotationAndPushesTheSameSizeWhenTheSurfaceIsNotRotated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());

    RenderList list;
    list.add(sprite("UI", makeTexture(), makeSampler()));
    ASSERT_TRUE((*created)->render(list).has_value());

    EXPECT_EQ(writtenRotation(forwarding), (std::vector<float>{1, 0, 0, 1}));
    bool found = false;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *push = std::get_if<PushConstantsCommand>(&command))
        {
            EXPECT_EQ(push->data, floatBytes({640, 480}));
            found = true;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(RendererTest, RenderWritesTheRotationOfEachSurfaceTransform)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());

    struct Case
    {
        SurfaceTransform transform;
        std::vector<float> rotation;
    };
    const std::vector<Case> cases{
        {SurfaceTransform::Identity, {1, 0, 0, 1}},
        {SurfaceTransform::Rotate90, {0, -1, 1, 0}},
        {SurfaceTransform::Rotate180, {-1, 0, 0, -1}},
        {SurfaceTransform::Rotate270, {0, 1, -1, 0}},
    };
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    for (const Case &c : cases)
    {
        forwarding.bufferWrites.clear();
        device.setSurfaceTransform(c.transform);
        ASSERT_TRUE((*created)->render(list).has_value());
        EXPECT_EQ(writtenRotation(forwarding), c.rotation);
    }

    // Rotate90 takes clip (1, 0) to (0, 1).
    const std::array<float, 2> point = rotated(cases[1].rotation, 1, 0);
    EXPECT_EQ(point, (std::array<float, 2>{0, 1}));
}

TEST_F(RendererTest, RenderBindsTheFrameGroupForDrawItemsWhenThereAreNoSprites)
{
    const PipelineHandle p = makePipeline();
    RenderList list;
    list.add(item("Opaque", p, makeBuffer(), 3));
    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_FALSE(frameGroupIn(onlyFrame()).isNull());
}

TEST_F(RendererTest, RenderCreatesNoUniformBufferOrBindGroupWhenThereAreNoItemsAndNoSprites)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    ASSERT_TRUE((*created)->render(RenderList{}).has_value());

    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, RenderFreesTheFrameGroupOnceTheFrameHasFinished)
{
    const size_t groups = device.liveBindGroups();
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    const size_t buffersWithItem = device.liveBuffers();
    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_EQ(device.liveBuffers(), buffersWithItem + 2); // in flight: the rotation and the light pool
    EXPECT_EQ(device.liveBindGroups(), groups + 1);

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), buffersWithItem);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, RenderEndsTheFrameAndReturnsTheErrorWhenTheFrameBufferCannotBeCreated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));

    forwarding.failCreateBuffer = true;
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "createBuffer failed for the test");

    forwarding.failCreateBuffer = false;
    EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderEndsTheFrameFreesTheBufferAndReturnsTheErrorWhenTheFrameGroupCannotBeCreated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    forwarding.bindGroupsAllowed = 0;
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "createBindGroup failed for the test");

    // The frame was closed, and the uniform buffer made before the failure is freed once the frame finishes.
    forwarding.bindGroupsAllowed = SIZE_MAX;
    EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, RenderEndsTheFrameFreesTheBufferAndReturnsTheErrorWhenTheFrameBufferCannotBeWritten)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    forwarding.failWriteBuffer = true;
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "writeBuffer failed for the test");

    // The frame was closed, and the uniform buffer made before the failure is freed once the frame finishes.
    forwarding.failWriteBuffer = false;
    EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}
