// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // The groups bound at BindingSlot::Material, in order.
    std::vector<BindGroupHandle> materialGroups(const std::vector<RecordedCommand> &frame)
    {
        std::vector<BindGroupHandle> groups;
        for (const RecordedCommand &command : frame)
        {
            if (const auto *bind = std::get_if<BindGroupCommand>(&command); bind != nullptr &&
                                                                          bind->slot == BindingSlot::Material)
            {
                groups.push_back(bind->group);
            }
        }
        return groups;
    }
} // namespace

TEST_F(RendererTest, RenderSortsSpritesByLayerAndBatchesNeighboursSharingATextureAndSampler)
{
    const TextureHandle t = makeTexture();
    const TextureHandle u = makeTexture();
    const SamplerHandle s = makeSampler();

    RenderList list;
    list.add(sprite("UI", t, s, 1)); // A
    list.add(sprite("UI", t, s, 0)); // B
    list.add(sprite("UI", u, s, 0)); // C
    list.add(sprite("UI", u, s, 0)); // D
    const auto result = renderer->render(list);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = frameGroupIn(frame);
    EXPECT_FALSE(f.isNull());
    const std::vector<BindGroupHandle> groups = materialGroups(frame);
    ASSERT_EQ(groups.size(), 3u);
    EXPECT_EQ(groups[0], groups[2]); // t+s is one group, reused
    EXPECT_NE(groups[0], groups[1]);

    // Frame: barrier, beginRendering, then the sprite pass.
    ASSERT_EQ(frame.size(), 13u);
    EXPECT_EQ(frame[12], RecordedCommand(EndRenderingCommand{}));
    const auto *const pipeline = std::get_if<BindPipelineCommand>(&frame[2]);
    const auto *const instances = std::get_if<BindVertexBufferCommand>(&frame[4]);
    ASSERT_NE(pipeline, nullptr);
    EXPECT_EQ(frame[3], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    ASSERT_NE(instances, nullptr);
    EXPECT_EQ(instances->binding, 0u);
    EXPECT_EQ(instances->offset, 0u);
    EXPECT_EQ(frame[5], RecordedCommand(PushConstantsCommand{floatBytes({640, 480})}));
    EXPECT_EQ(frame[6], RecordedCommand(BindGroupCommand{BindingSlot::Material, groups[0]}));
    EXPECT_EQ(frame[7], RecordedCommand(DrawCommand{4, 1, 0, 0}));
    EXPECT_EQ(frame[8], RecordedCommand(BindGroupCommand{BindingSlot::Material, groups[1]}));
    EXPECT_EQ(frame[9], RecordedCommand(DrawCommand{4, 2, 0, 1}));
    EXPECT_EQ(frame[10], RecordedCommand(BindGroupCommand{BindingSlot::Material, groups[2]}));
    EXPECT_EQ(frame[11], RecordedCommand(DrawCommand{4, 1, 0, 3}));
}

TEST_F(RendererTest, RenderDoesNotBatchSpritesThatDifferInTheSamplerOrAreNotNeighbours)
{
    const TextureHandle t = makeTexture();
    const TextureHandle u = makeTexture();
    const SamplerHandle s = makeSampler();
    const SamplerHandle r = makeSampler();

    RenderList list;
    list.add(sprite("UI", t, s));
    list.add(sprite("UI", t, r));
    list.add(sprite("UI", u, r));
    list.add(sprite("UI", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    size_t draws = 0;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *draw = std::get_if<DrawCommand>(&command))
        {
            EXPECT_EQ(draw->instanceCount, 1u);
            EXPECT_EQ(draw->firstInstance, draws);
            ++draws;
        }
    }
    EXPECT_EQ(draws, 4u);
}

TEST_F(RendererTest, RenderDrawsNeighboursSharingATextureAndSamplerAsOneBatch)
{
    // Same texture and sampler, all neighbours: one batch, one bindGroup.
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList list;
    list.add(sprite("UI", t, s));
    list.add(sprite("UI", t, s));
    list.add(sprite("UI", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_EQ(materialGroups(onlyFrame()).size(), 1u);
    EXPECT_EQ(onlyFrame().back(), RecordedCommand(EndRenderingCommand{}));
    EXPECT_EQ(onlyFrame()[onlyFrame().size() - 2], RecordedCommand(DrawCommand{4, 3, 0, 0}));
}

TEST_F(RendererTest, RenderDrawsTheItemsOfAStageBeforeItsSpritesInOnePass)
{
    const PipelineHandle p = makePipeline();
    const BufferHandle b = makeBuffer();
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    RenderList list;
    list.add(sprite("Opaque", t, s));
    list.add(item("Opaque", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = frameGroupIn(frame);
    EXPECT_FALSE(f.isNull());
    ASSERT_EQ(frame.size(), 13u);
    EXPECT_EQ(frame[0], RecordedCommand(kInitial));
    EXPECT_EQ(frame[1], RecordedCommand(BeginRenderingCommand{kClear}));
    EXPECT_EQ(frame[2], RecordedCommand(BindPipelineCommand{p}));
    EXPECT_EQ(frame[3], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_EQ(frame[4], RecordedCommand(BindVertexBufferCommand{0, b, 0}));
    EXPECT_EQ(frame[5], RecordedCommand(DrawCommand{3, 1, 0, 0}));
    EXPECT_TRUE(std::holds_alternative<BindPipelineCommand>(frame[6]));
    EXPECT_NE(std::get<BindPipelineCommand>(frame[6]).pipeline, p);
    EXPECT_EQ(frame[7], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_TRUE(std::holds_alternative<BindVertexBufferCommand>(frame[8]));
    EXPECT_TRUE(std::holds_alternative<PushConstantsCommand>(frame[9]));
    EXPECT_TRUE(std::holds_alternative<BindGroupCommand>(frame[10]));
    EXPECT_EQ(frame[11], RecordedCommand(DrawCommand{4, 1, 0, 0}));
    EXPECT_EQ(frame[12], RecordedCommand(EndRenderingCommand{}));
}

TEST_F(RendererTest, RenderAddsAPassForAStageWithSpritesAndNoItems)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList list;
    list.add(sprite("Transparent", t, s));
    list.add(sprite("Opaque", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    size_t begins = 0;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *begin = std::get_if<BeginRenderingCommand>(&command))
        {
            EXPECT_EQ(begin->target.load, begins == 0 ? LoadOp::Clear : LoadOp::Load);
            ++begins;
        }
    }
    EXPECT_EQ(begins, 2u);
}

TEST_F(RendererTest, RenderNumbersSpriteInstancesInDrawOrderAcrossStages)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList list;
    list.add(sprite("UI", t, s));
    list.add(sprite("Opaque", t, s));
    list.add(sprite("Opaque", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    std::vector<DrawCommand> draws;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *draw = std::get_if<DrawCommand>(&command))
        {
            draws.push_back(*draw);
        }
    }
    ASSERT_EQ(draws.size(), 2u);
    EXPECT_EQ(draws[0], (DrawCommand{4, 2, 0, 0})); // Opaque
    EXPECT_EQ(draws[1], (DrawCommand{4, 1, 0, 2})); // UI
}

TEST_F(RendererTest, RenderNamesTheSpriteAndBeginsNoFrameWhenItsWidthIsZero)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    RenderList list;
    Sprite flat = sprite("UI", t, s);
    flat.size = {0, 40};
    list.add(flat);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "sprite 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheSpriteAndBeginsNoFrameWhenItsHeightIsZeroOrItsStageIsUnknown)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    RenderList tall;
    tall.add(sprite("UI", t, s));
    Sprite flat = sprite("UI", t, s);
    flat.size = {10, 0};
    tall.add(flat);
    auto result = renderer->render(tall);
    ASSERT_FALSE(result.has_value());
    EXPECT_TRUE(mentions(result.error(), "sprite 1")) << result.error().message;

    RenderList stray;
    Sprite lost = sprite("UI", t, s);
    lost.stage = StageId{9};
    stray.add(lost);
    result = renderer->render(stray);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "sprite 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, RenderFreesTheFramesBufferAndBindGroupsOnceTheFrameHasFinished)
{
    const TextureHandle t = makeTexture();
    const TextureHandle u = makeTexture();
    const SamplerHandle s = makeSampler();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.add(sprite("UI", t, s));
    list.add(sprite("UI", u, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, RenderKeepsTheFramesBufferAndBindGroupsAliveWhileTheFrameIsInFlight)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.add(sprite("UI", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());
    // The instance buffer and the frame group's rotation and light pool buffers.
    EXPECT_EQ(device.liveBuffers(), buffers + 3);
    EXPECT_EQ(device.liveBindGroups(), groups + 2); // the (texture, sampler) group and the frame group
}

TEST_F(RendererTest, RenderCreatesNoSpriteResourcesWhenTheListHasNoSprites)
{
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();
    ASSERT_TRUE(renderer->render(RenderList{}).has_value());
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, DestroyingTheRendererFreesItsShaderAndPipelineOnceFramesHaveFinished)
{
    const size_t shaders = device.liveShaders();
    const size_t pipelines = device.livePipelines();
    {
        auto created = Renderer::create(device, RendererConfiguration{});
        ASSERT_TRUE(created.has_value());
        EXPECT_GT(device.liveShaders(), shaders);
        EXPECT_GT(device.livePipelines(), pipelines);
    }
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveShaders(), shaders);
    EXPECT_EQ(device.livePipelines(), pipelines);
}

TEST_F(RendererTest, RenderEndsTheFrameAndReturnsTheErrorWhenABindGroupCannotBeCreated)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    device.destroy(t); // a stale texture makes createBindGroup fail

    RenderList list;
    list.add(sprite("UI", t, s));
    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);

    // The frame was closed, so the device can begin another.
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, ClearRemovesSpritesAsWellAsItems)
{
    RenderList list;
    list.add(sprite("UI", makeTexture(), makeSampler()));
    list.add(item("UI", makePipeline(), makeBuffer(), 3));
    ASSERT_EQ(list.sprites().size(), 1u);
    list.clear();
    EXPECT_TRUE(list.sprites().empty());
    EXPECT_TRUE(list.items().empty());
}

TEST_F(RendererTest, RenderEndsTheFrameWhenSpritesAreDrawnAndEndFrameFails)
{
    ForwardingDevice failing(device);
    failing.failEndFrame = true;
    auto created = Renderer::create(failing, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(sprite("UI", makeTexture(), makeSampler()));
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::DeviceLost);
}

TEST_F(RendererTest, CreateReturnsTheCreateShaderErrorUnchangedAndCreatesNothing)
{
    ForwardingDevice failing(device);
    failing.failCreateShader = true;
    const size_t pipelines = device.livePipelines();
    const size_t shaders = device.liveShaders();

    const auto created = Renderer::create(failing, RendererConfiguration{});
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(created.error().message, "createShader failed for the test");
    EXPECT_EQ(device.livePipelines(), pipelines);
    EXPECT_EQ(device.liveShaders(), shaders);
}

TEST_F(RendererTest, CreateReturnsTheCreatePipelineErrorUnchangedAndDestroysTheShader)
{
    ForwardingDevice failing(device);
    failing.failCreatePipeline = true;
    const size_t shaders = device.liveShaders();

    const auto created = Renderer::create(failing, RendererConfiguration{});
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(created.error().message, "createPipeline failed for the test");

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveShaders(), shaders);
}

TEST_F(RendererTest, CreateMakesTheSpritePipelineTheSpecDescribes)
{
    ForwardingDevice forwarding(device);
    const auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    ASSERT_TRUE(forwarding.lastPipeline.has_value());
    const GraphicsPipelineDescription &d = *forwarding.lastPipeline;

    EXPECT_EQ(d.vertex.entryPoint, "vertexMain");
    EXPECT_EQ(d.fragment.entryPoint, "fragmentMain");
    EXPECT_FALSE(d.vertex.shader.isNull());
    EXPECT_EQ(d.vertex.shader, d.fragment.shader);
    EXPECT_EQ(d.topology, Topology::TriangleStrip);
    EXPECT_EQ(d.cull, CullMode::None);
    EXPECT_EQ(d.blend, BlendMode::Alpha);
    ASSERT_EQ(d.bindings.size(), 1u);
    EXPECT_EQ(d.bindings[0].binding, 0u);
    EXPECT_EQ(d.bindings[0].stride, 48u);
    EXPECT_TRUE(d.bindings[0].perInstance);
    ASSERT_EQ(d.attributes.size(), 3u);
    for (uint32_t i = 0; i < 3; ++i)
    {
        EXPECT_EQ(d.attributes[i].location, i);
        EXPECT_EQ(d.attributes[i].binding, 0u);
        EXPECT_EQ(d.attributes[i].format, Format::R32G32B32A32Float);
        EXPECT_EQ(d.attributes[i].offset, i * 16u);
    }
    EXPECT_EQ(d.groups[static_cast<size_t>(BindingSlot::Frame)], Renderer::frameGroupLayout());
    EXPECT_TRUE(d.groups[static_cast<size_t>(BindingSlot::Pass)].bindings.empty());
    const BindGroupLayout material{{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}};
    EXPECT_EQ(d.groups[static_cast<size_t>(BindingSlot::Material)], material);
    EXPECT_EQ(d.pushConstantSize, 8u);
}

TEST_F(RendererTest, RenderWritesEachSpritesInstanceDataInDrawOrderAcrossStages)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    Sprite ui = sprite("UI", t, s);
    ui.position = {1, 2};
    ui.size = {3, 4};
    ui.uv = {0.1f, 0.2f, 0.3f, 0.4f};
    ui.tint = {0.5f, 0.6f, 0.7f, 0.8f};
    Sprite high = sprite("Opaque", t, s, 5);
    high.position = {11, 12};
    Sprite low = sprite("Opaque", t, s, -5);
    low.position = {21, 22};

    RenderList list;
    list.add(ui);
    list.add(high);
    list.add(low);
    ASSERT_TRUE((*created)->render(list).has_value());

    // The frame group's rotation and light pool buffers are created and written first, then the instance buffer.
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 3u);
    EXPECT_EQ(forwarding.bufferDescriptions[2].size, 3u * 48u);
    EXPECT_EQ(forwarding.bufferDescriptions[2].usage, BufferUsage::Vertex);
    ASSERT_EQ(forwarding.bufferWrites.size(), 3u);
    const std::vector<float> data = floatsOf(forwarding.bufferWrites[2]);
    ASSERT_EQ(data.size(), 36u);
    const std::vector<float> lowFloats{21, 22, 30, 40, 0, 0, 1, 1, 1, 1, 1, 1};
    const std::vector<float> highFloats{11, 12, 30, 40, 0, 0, 1, 1, 1, 1, 1, 1};
    const std::vector<float> uiFloats{1, 2, 3, 4, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f};
    EXPECT_EQ(std::vector<float>(data.begin(), data.begin() + 12), lowFloats);
    EXPECT_EQ(std::vector<float>(data.begin() + 12, data.begin() + 24), highFloats);
    EXPECT_EQ(std::vector<float>(data.begin() + 24, data.end()), uiFloats);
}

TEST_F(RendererTest, RenderEndsTheFrameAndReturnsTheErrorWhenTheInstanceBufferCannotBeCreated)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    const size_t groups = device.liveBindGroups();
    const size_t buffers = device.liveBuffers();

    forwarding.buffersAllowed = 2; // the frame group's rotation and light pool buffers are made first
    RenderList list;
    list.add(sprite("UI", t, s));
    const auto result = (*created)->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().message, "createBuffer failed for the test");

    forwarding.buffersAllowed = SIZE_MAX;
    EXPECT_EQ((*created)->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveBindGroups(), groups);
    EXPECT_EQ(device.liveBuffers(), buffers);
}

TEST_F(RendererTest, RenderPushesTheSwapChainWindowSizeAtThatFrame)
{
    device.onResized(PixelSize{800, 600});
    RenderList list;
    list.add(sprite("UI", makeTexture(), makeSampler()));
    ASSERT_TRUE(renderer->render(list).has_value());

    bool found = false;
    for (const RecordedCommand &command : onlyFrame())
    {
        if (const auto *push = std::get_if<PushConstantsCommand>(&command))
        {
            EXPECT_EQ(push->data, floatBytes({800, 600}));
            found = true;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(RendererTest, RenderCreatesOneBindGroupForAPairUsedInTwoStages)
{
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.add(sprite("Opaque", t, s));
    list.add(sprite("UI", t, s));
    ASSERT_TRUE(renderer->render(list).has_value());

    EXPECT_EQ(device.liveBindGroups(), groups + 2); // the pair's group, and the frame group
    const std::vector<BindGroupHandle> bound = materialGroups(onlyFrame());
    ASSERT_EQ(bound.size(), 2u);
    EXPECT_EQ(bound[0], bound[1]);
}

TEST_F(RendererTest, CreateMakesOneSpritePipelineWithoutADepthStageAndTwoWithOne)
{
    const size_t pipelines = device.livePipelines();
    const size_t shaders = device.liveShaders();
    {
        auto plain = Renderer::create(device, RendererConfiguration{});
        ASSERT_TRUE(plain.has_value());
        EXPECT_EQ(device.livePipelines(), pipelines + 1);
    }
    {
        auto withDepth = Renderer::create(device, opaqueDepth());
        ASSERT_TRUE(withDepth.has_value());
        // The first renderer's pipeline is freed only by the next beginFrame, so it still counts.
        EXPECT_EQ(device.livePipelines(), pipelines + 3);
    }
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.livePipelines(), pipelines);
    EXPECT_EQ(device.liveShaders(), shaders);
}

TEST_F(RendererTest, CreateMakesADepthSpritePipelineIdenticalButForItsDepthState)
{
    ForwardingDevice forwarding(device);
    const auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 2u);
    const GraphicsPipelineDescription &plain = forwarding.pipelineDescriptions[0];
    const GraphicsPipelineDescription &depth = forwarding.pipelineDescriptions[1];

    EXPECT_EQ(plain.depth, DepthState{});
    EXPECT_EQ(depth.depth, (DepthState{true, false, CompareOp::Always}));

    EXPECT_EQ(depth.vertex.shader, plain.vertex.shader);
    EXPECT_EQ(depth.vertex.entryPoint, plain.vertex.entryPoint);
    EXPECT_EQ(depth.fragment.shader, plain.fragment.shader);
    EXPECT_EQ(depth.fragment.entryPoint, plain.fragment.entryPoint);
    ASSERT_EQ(depth.bindings.size(), plain.bindings.size());
    for (size_t i = 0; i < plain.bindings.size(); ++i)
    {
        EXPECT_EQ(depth.bindings[i].binding, plain.bindings[i].binding);
        EXPECT_EQ(depth.bindings[i].stride, plain.bindings[i].stride);
        EXPECT_EQ(depth.bindings[i].perInstance, plain.bindings[i].perInstance);
    }
    ASSERT_EQ(depth.attributes.size(), plain.attributes.size());
    for (size_t i = 0; i < plain.attributes.size(); ++i)
    {
        EXPECT_EQ(depth.attributes[i].location, plain.attributes[i].location);
        EXPECT_EQ(depth.attributes[i].binding, plain.attributes[i].binding);
        EXPECT_EQ(depth.attributes[i].format, plain.attributes[i].format);
        EXPECT_EQ(depth.attributes[i].offset, plain.attributes[i].offset);
    }
    EXPECT_EQ(depth.topology, plain.topology);
    EXPECT_EQ(depth.cull, plain.cull);
    EXPECT_EQ(depth.frontFace, plain.frontFace);
    EXPECT_EQ(depth.polygonMode, plain.polygonMode);
    EXPECT_EQ(depth.blend, plain.blend);
    EXPECT_EQ(depth.groups, plain.groups);
    EXPECT_EQ(depth.pushConstantSize, plain.pushConstantSize);
}
