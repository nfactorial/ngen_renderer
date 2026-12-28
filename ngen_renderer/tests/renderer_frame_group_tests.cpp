// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

#include <algorithm>
#include <iterator>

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

    std::vector<BufferDescription> uniformBuffersMade(const ForwardingDevice &forwarding)
    {
        std::vector<BufferDescription> made;
        std::ranges::copy_if(forwarding.bufferDescriptions, std::back_inserter(made),
                             [](const BufferDescription &buffer) { return buffer.usage == BufferUsage::Uniform; });
        return made;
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

    EXPECT_EQ(uniformBuffersMade(forwarding).size(), 1u);
    const auto rotation = forwarding.boundRange(f, 0);
    const auto lightPool = forwarding.boundRange(f, 1);
    ASSERT_TRUE(rotation.has_value());
    ASSERT_TRUE(lightPool.has_value());
    EXPECT_EQ(rotation->size, 16u);
    EXPECT_EQ(lightPool->size, 8224u);
    EXPECT_EQ(floatsOf(forwarding.boundBytes(f, 0)), (std::vector<float>{0, -1, 1, 0}));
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
    forwarding.forgetResourceCalls();

    ASSERT_TRUE((*created)->render(RenderList{}).has_value());

    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_TRUE(forwarding.bufferWrites.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, CreateMakesOneUniformBufferAndGroupsOverPartsOfItThatDoNotOverlap)
{
    RendererConfiguration viewLongest = withView();
    viewLongest.textureLists[0].stages = {{"A"}, {"B"}, {"C"}, {"D"}, {"E"}, {"F"}, {"G"}};
    struct Case
    {
        const char *name;
        RendererConfiguration configuration;
        size_t stages; // of the longest stage list
    };
    const std::vector<Case> cases{{"the main stage list is the longest", withView(), 5},
                                  {"a texture stage list is the longest", viewLongest, 7}};
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.name);
        RendererConfiguration configuration = current.configuration;
        configuration.budget.renderLists = 3;
        ForwardingDevice forwarding(device);
        const auto created = Renderer::create(forwarding, configuration);
        ASSERT_TRUE(created.has_value());

        const std::vector<BufferDescription> buffers = uniformBuffersMade(forwarding);
        ASSERT_EQ(buffers.size(), 1u);
        std::vector<BufferRange> ranges;
        size_t frameGroups = 0;
        size_t cameraGroups = 0;
        for (size_t i = 0; i < forwarding.createdBindGroups.size(); ++i)
        {
            const BindGroupLayout &layout = forwarding.bindGroupDescriptions[i].layout;
            const auto first = forwarding.boundRange(forwarding.createdBindGroups[i], 0);
            ASSERT_TRUE(first.has_value());
            ranges.push_back(*first);
            if (layout == Renderer::frameGroupLayout())
            {
                ++frameGroups;
                EXPECT_EQ(first->size, 16u);
                const auto lightPool = forwarding.boundRange(forwarding.createdBindGroups[i], 1);
                ASSERT_TRUE(lightPool.has_value());
                EXPECT_EQ(lightPool->size, 8224u);
                ranges.push_back(*lightPool);
            }
            else
            {
                ++cameraGroups;
                EXPECT_EQ(layout, Renderer::passGroupLayout());
                EXPECT_EQ(first->size, 144u);
            }
        }
        // A frame group for each of 3 lists in each of 2 frames, and a camera group for each of their stages.
        EXPECT_EQ(frameGroups, 6u);
        EXPECT_EQ(cameraGroups, 6 * current.stages);

        std::ranges::sort(ranges, {}, &BufferRange::offset);
        uint64_t end = 0;
        for (const BufferRange &range : ranges)
        {
            EXPECT_EQ(range.buffer, ranges.front().buffer);
            EXPECT_EQ(range.offset % device.bufferOffsetAlignment(), 0u);
            EXPECT_GE(range.offset, end);
            end = range.offset + range.size;
        }
        EXPECT_LE(end, buffers[0].size);
    }
}

TEST_F(RendererTest, RenderRewritesAFramesUniformsOnlyOnceTheLastFrameThatUsedThemHasFinished)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    const StageId opaque = (*created)->stage("Opaque").value();
    const MeshItem item = mesh(opaque, makeMaterial(**created), makeBuffer(), makeIndexBuffer());
    forwarding.forgetResourceCalls();

    const auto cameraOfFrame = [](const size_t frame) {
        const auto first = static_cast<float>(100 * (frame + 1));
        return Camera{countingMatrix(first), countingMatrix(first + 16)};
    };
    // What the frame's camera range holds of its view and projection.
    const auto matricesIn = [&forwarding](const BindGroupHandle group) {
        std::vector<float> block = floatsOf(forwarding.boundBytes(group, 0));
        block.resize(32);
        return block;
    };
    const auto matricesOf = [&cameraOfFrame](const size_t frame) {
        const Camera camera = cameraOfFrame(frame);
        std::vector<float> matrices(camera.view.begin(), camera.view.end());
        matrices.insert(matrices.end(), camera.projection.begin(), camera.projection.end());
        return matrices;
    };

    std::vector<BindGroupHandle> frameGroups;
    std::vector<BindGroupHandle> cameraGroups;
    for (size_t frame = 0; frame < 4; ++frame)
    {
        SCOPED_TRACE(frame);
        RenderList list;
        list.setCamera(opaque, cameraOfFrame(frame));
        list.add(item);
        const size_t written = forwarding.bufferWrites.size();
        ASSERT_TRUE((*created)->render(list).has_value());

        const std::vector<BindGroupHandle> boundFrame = groupsAt(device.frames().back(), BindingSlot::Frame);
        const std::vector<BindGroupHandle> boundCamera = groupsAt(device.frames().back(), BindingSlot::Pass);
        ASSERT_EQ(boundFrame.size(), 1u);
        ASSERT_EQ(boundCamera.size(), 1u);
        frameGroups.push_back(boundFrame[0]);
        cameraGroups.push_back(boundCamera[0]);

        EXPECT_EQ(matricesIn(cameraGroups[frame]), matricesOf(frame));
        if (frame > 0)
        {
            // The frame before is still in flight: what it reads is as it was.
            ASSERT_LT(device.framesFinished(), device.framesBegun() - 1);
            EXPECT_EQ(matricesIn(cameraGroups[frame - 1]), matricesOf(frame - 1));
        }
        // The rotation, the light pool and the camera, each written once the frame before last, the last to read the
        // same ranges, had finished.
        ASSERT_EQ(forwarding.bufferWrites.size(), written + 3);
        for (size_t i = written; frame >= 2 && i < forwarding.bufferWrites.size(); ++i)
        {
            EXPECT_GE(forwarding.bufferWriteFramesFinished[i], device.framesBegun() - 2);
        }
    }

    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_NE(frameGroups[0], frameGroups[1]);
    EXPECT_NE(cameraGroups[0], cameraGroups[1]);
    EXPECT_EQ(frameGroups[2], frameGroups[0]);
    EXPECT_EQ(cameraGroups[2], cameraGroups[0]);
    EXPECT_EQ(frameGroups[3], frameGroups[1]);
    EXPECT_EQ(cameraGroups[3], cameraGroups[1]);
}

// The test's own frame takes the other region's turn, so the renderer goes by the device's count of frames, not one of
// its own calls.
TEST_F(RendererTest, RenderUsesTheSameUniformsAgainAfterAFrameBegunOnTheDeviceItself)
{
    const StageId opaque = renderer->stage("Opaque").value();
    RenderList list;
    list.setCamera(opaque, camera());
    list.add(mesh(opaque, makeMaterial(*renderer, false), makeBuffer(), makeIndexBuffer()));

    ASSERT_TRUE(renderer->render(list).has_value());
    checked.runFrame();
    ASSERT_TRUE(renderer->render(list).has_value());

    ASSERT_EQ(device.frames().size(), 3u);
    for (const BindingSlot slot : {BindingSlot::Frame, BindingSlot::Pass})
    {
        const std::vector<BindGroupHandle> first = groupsAt(device.frames()[0], slot);
        ASSERT_EQ(first.size(), 1u);
        EXPECT_EQ(groupsAt(device.frames()[2], slot), first);
    }
}
