// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    constexpr Barrier kDepthInitial{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment};
    const DepthTarget kDepthClear{LoadOp::Clear, StoreOp::DontCare, 0};
} // namespace

TEST_F(RendererTest, PassGroupLayoutIsOneUniformBufferAtBindingZero)
{
    const BindGroupLayout expected{{{0, BindingKind::UniformBuffer}}};
    EXPECT_EQ(Renderer::passGroupLayout(), expected);
}

TEST_F(RendererTest, RenderDrawsAMeshItemThroughItsStagesCameraInAPassWithDepth)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());

    const MaterialHandle m = makeMaterial(**created);
    const MaterialBinding material = *(*created)->materials().find(m);
    forwarding.forgetResourceCalls();
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    RenderList list;
    list.setCamera((*created)->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i, 36));
    const auto result = (*created)->render(list);
    ASSERT_TRUE(result.has_value()) << result.error().message;
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const std::vector<BindGroupHandle> frameGroups = groupsAt(frame, BindingSlot::Frame);
    const std::vector<BindGroupHandle> passGroups = groupsAt(frame, BindingSlot::Pass);
    ASSERT_FALSE(frameGroups.empty());
    ASSERT_FALSE(passGroups.empty());
    const BindGroupHandle f = frameGroups.front();
    const BindGroupHandle c = passGroups.front();
    EXPECT_FALSE(f.isNull());
    EXPECT_FALSE(c.isNull());
    EXPECT_NE(f, c);
    EXPECT_FALSE(material.group.isNull());
    const std::vector<RecordedCommand> expected{
        kInitial,
        kDepthInitial,
        BeginRenderingCommand{kClear, kDepthClear},
        BindPipelineCommand{material.pipeline},
        BindGroupCommand{BindingSlot::Frame, f},
        BindGroupCommand{BindingSlot::Pass, c},
        BindGroupCommand{BindingSlot::Material, material.group},
        BindVertexBufferCommand{0, v, 0},
        BindIndexBufferCommand{i, IndexType::Uint16, 0},
        PushConstantsCommand{meshPushBytes(countingMatrix(33), {})},
        DrawIndexedCommand{36, 1, 0, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(frame, expected);

    // The frame group's rotation and light pool buffers are made first, then the camera's: view, projection, then the
    // camera's world position, -Rᵀ·t of the view's 1 to 16 (rotation columns (1, 2, 3), (5, 6, 7), (9, 10, 11) and
    // translation (13, 14, 15)).
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 3u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 16u);
    EXPECT_EQ(forwarding.bufferDescriptions[1].size, kLightPoolBytes);
    EXPECT_EQ(forwarding.bufferDescriptions[2].usage, BufferUsage::Uniform);
    EXPECT_EQ(forwarding.bufferDescriptions[2].size, 144u);
    ASSERT_EQ(forwarding.bufferWrites.size(), 3u);
    std::vector<float> oneTo32AndPosition(36);
    for (size_t index = 0; index < 32; ++index)
    {
        oneTo32AndPosition[index] = static_cast<float>(index + 1);
    }
    oneTo32AndPosition[32] = -86;
    oneTo32AndPosition[33] = -254;
    oneTo32AndPosition[34] = -422;
    oneTo32AndPosition[35] = 1;
    EXPECT_EQ(floatsOf(forwarding.bufferWrites[2]), oneTo32AndPosition);
}

TEST_F(RendererTest, RenderPassesMeshBufferOffsetsAndIndexRangesThrough)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);

    const MaterialHandle m = makeMaterial(*renderer);
    const BufferHandle v = makeBuffer();
    const BufferHandle w = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    MeshItem item = mesh("Opaque", m, v, i, 12);
    item.vertexBuffers = {{0, v, 16}, {1, w, 8}};
    item.indexBuffer = {i, IndexType::Uint32, 8};
    item.firstIndex = 3;
    item.vertexOffset = -2;
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(item);
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    ASSERT_EQ(frame.size(), 13u);
    EXPECT_EQ(frame[7], RecordedCommand(BindVertexBufferCommand{0, v, 16}));
    EXPECT_EQ(frame[8], RecordedCommand(BindVertexBufferCommand{1, w, 8}));
    EXPECT_EQ(frame[9], RecordedCommand(BindIndexBufferCommand{i, IndexType::Uint32, 8}));
    EXPECT_EQ(frame[11], RecordedCommand(DrawIndexedCommand{12, 1, 3, -2, 0}));
}

TEST_F(RendererTest, RenderCreatesAndBindsTheFrameAndCameraGroupsForAListHoldingOnlyAMeshItem)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i));
    ASSERT_TRUE(renderer->render(list).has_value());

    EXPECT_EQ(device.liveBuffers(), buffers + 3);   // the frame's rotation and light pool, and the camera's
    EXPECT_EQ(device.liveBindGroups(), groups + 2); // the frame group and the camera group
    const std::vector<BindGroupHandle> frameGroups = groupsAt(onlyFrame(), BindingSlot::Frame);
    const std::vector<BindGroupHandle> passGroups = groupsAt(onlyFrame(), BindingSlot::Pass);
    ASSERT_FALSE(frameGroups.empty());
    ASSERT_FALSE(passGroups.empty());
    EXPECT_FALSE(frameGroups.front().isNull());
    EXPECT_FALSE(passGroups.front().isNull());
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(onlyFrame()).size(), 1u);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTest, RenderDrawsADepthTestingDrawItemInAStageWithDepth)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const PipelineHandle p = makePipeline(DepthState{true, true});
    const BufferHandle b = makeBuffer();

    RenderList list;
    list.add(item("Opaque", p, b, 3));
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const BindGroupHandle f = frameGroupIn(frame);
    const std::vector<RecordedCommand> expected{
        kInitial,
        kDepthInitial,
        BeginRenderingCommand{kClear, kDepthClear},
        BindPipelineCommand{p},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, b, 0},
        DrawCommand{3, 1, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(frame, expected);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTest, RenderBindsOnceForConsecutiveMeshItemsSharingAMaterial)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i, 36));
    MeshItem second = mesh("Opaque", m, v, i, 6);
    second.world = countingMatrix(100);
    list.add(second);
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    EXPECT_EQ(commandsOf<BindPipelineCommand>(frame).size(), 1u);
    EXPECT_EQ(groupsAt(frame, BindingSlot::Frame).size(), 1u);
    EXPECT_EQ(groupsAt(frame, BindingSlot::Pass).size(), 1u);
    EXPECT_EQ(groupsAt(frame, BindingSlot::Material).size(), 1u);
    const std::vector<PushConstantsCommand> pushes = commandsOf<PushConstantsCommand>(frame);
    ASSERT_EQ(pushes.size(), 2u);
    EXPECT_EQ(pushes[0].data, meshPushBytes(countingMatrix(33), {}));
    EXPECT_EQ(pushes[1].data, meshPushBytes(countingMatrix(100), {}));
    const std::vector<DrawIndexedCommand> draws = commandsOf<DrawIndexedCommand>(frame);
    ASSERT_EQ(draws.size(), 2u);
    EXPECT_EQ(draws[0], (DrawIndexedCommand{36, 1, 0, 0, 0}));
    EXPECT_EQ(draws[1], (DrawIndexedCommand{6, 1, 0, 0, 0}));
}

TEST_F(RendererTest, RenderBindsThePipelineAndAllThreeGroupsAgainWhenTheMeshMaterialChanges)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const MaterialHandle n = makeMaterial(*renderer);
    const MaterialBinding first = *renderer->materials().find(m);
    const MaterialBinding second = *renderer->materials().find(n);
    ASSERT_NE(second.group, first.group);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i));
    list.add(mesh("Opaque", n, v, i));
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const std::vector<BindGroupHandle> frameGroups = groupsAt(frame, BindingSlot::Frame);
    const std::vector<BindGroupHandle> passGroups = groupsAt(frame, BindingSlot::Pass);
    ASSERT_FALSE(frameGroups.empty());
    ASSERT_FALSE(passGroups.empty());
    const BindGroupHandle f = frameGroups.front();
    const BindGroupHandle c = passGroups.front();
    ASSERT_EQ(frame.size(), 20u);
    EXPECT_EQ(frame[3], RecordedCommand(BindPipelineCommand{first.pipeline}));
    EXPECT_EQ(frame[4], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_EQ(frame[5], RecordedCommand(BindGroupCommand{BindingSlot::Pass, c}));
    EXPECT_EQ(frame[6], RecordedCommand(BindGroupCommand{BindingSlot::Material, first.group}));
    EXPECT_EQ(frame[11], RecordedCommand(BindPipelineCommand{second.pipeline}));
    EXPECT_EQ(frame[12], RecordedCommand(BindGroupCommand{BindingSlot::Frame, f}));
    EXPECT_EQ(frame[13], RecordedCommand(BindGroupCommand{BindingSlot::Pass, c}));
    EXPECT_EQ(frame[14], RecordedCommand(BindGroupCommand{BindingSlot::Material, second.group}));
    EXPECT_EQ(commandsOf<BindPipelineCommand>(frame).size(), 2u);
}

TEST_F(RendererTest, RenderBindsAMeshItemsMaterialAgainAfterADrawItemBoundItsPipeline)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const MaterialBinding material = *renderer->materials().find(m);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(item("Opaque", material.pipeline, v, 3));
    list.add(mesh("Opaque", m, v, i));
    // The draw item's draw is refused, because the material's pipeline needs a camera group, a material group and
    // push constants that a draw item does not provide. That misuse is the test's own.
    expectedProblems = 1;
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const std::vector<BindGroupHandle> frameGroups = groupsAt(frame, BindingSlot::Frame);
    const std::vector<BindGroupHandle> passGroups = groupsAt(frame, BindingSlot::Pass);
    ASSERT_FALSE(frameGroups.empty());
    ASSERT_FALSE(passGroups.empty());
    const BindGroupHandle f = frameGroups.front();
    const BindGroupHandle c = passGroups.front();
    const std::vector<RecordedCommand> expected{
        kInitial,
        kDepthInitial,
        BeginRenderingCommand{kClear, kDepthClear},
        BindPipelineCommand{material.pipeline},
        BindGroupCommand{BindingSlot::Frame, f},
        BindVertexBufferCommand{0, v, 0},
        BindPipelineCommand{material.pipeline},
        BindGroupCommand{BindingSlot::Frame, f},
        BindGroupCommand{BindingSlot::Pass, c},
        BindGroupCommand{BindingSlot::Material, material.group},
        BindVertexBufferCommand{0, v, 0},
        BindIndexBufferCommand{i, IndexType::Uint16, 0},
        PushConstantsCommand{meshPushBytes(countingMatrix(33), {})},
        DrawIndexedCommand{36, 1, 0, 0, 0},
        EndRenderingCommand{},
    };
    EXPECT_EQ(frame, expected);
}

TEST_F(RendererTest, RenderDrawsDrawItemsThenMeshItemsThenSpritesInAStagesPass)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    ASSERT_EQ(forwarding.createdPipelines.size(), 2u);
    const PipelineHandle p = makePipeline(DepthState{true, true});
    const MaterialHandle m = makeMaterial(**created);
    const PipelineHandle mp = (*created)->materials().find(m)->pipeline;
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();

    // Added in the reverse of the order they are drawn in.
    RenderList list;
    list.add(sprite("Opaque", makeTexture(), makeSampler()));
    list.add(mesh("Opaque", m, v, i));
    list.add(item("Opaque", p, v, 3));
    list.setCamera((*created)->stage("Opaque").value(), camera());
    ASSERT_TRUE((*created)->render(list).has_value());

    EXPECT_EQ(commandsOf<BeginRenderingCommand>(onlyFrame()).size(), 1u);
    EXPECT_EQ(pipelinesBoundIn(onlyFrame()), (std::vector<PipelineHandle>{p, mp, forwarding.createdPipelines[1]}));
}

TEST_F(RendererTest, RenderDrawsSpritesWithTheDepthSpritePipelineOnlyInPassesWithDepth)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    ASSERT_EQ(forwarding.createdPipelines.size(), 2u);
    const PipelineHandle spritePipeline = forwarding.createdPipelines[0];
    const PipelineHandle depthSpritePipeline = forwarding.createdPipelines[1];

    const MaterialHandle m = makeMaterial(**created);
    const PipelineHandle mp = (*created)->materials().find(m)->pipeline;
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    const TextureHandle t = makeTexture();
    const SamplerHandle s = makeSampler();

    RenderList list;
    list.setCamera((*created)->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i));
    list.add(sprite("UI", t, s));
    list.add(sprite("Opaque", t, s));
    ASSERT_TRUE((*created)->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    size_t depthBarriers = 0;
    for (const Barrier &barrier : commandsOf<Barrier>(frame))
    {
        depthBarriers += std::holds_alternative<SwapChainDepth>(barrier.target) ? 1 : 0;
    }
    EXPECT_EQ(depthBarriers, 1u);

    const std::vector<BeginRenderingCommand> begins = commandsOf<BeginRenderingCommand>(frame);
    ASSERT_EQ(begins.size(), 2u);
    EXPECT_TRUE(begins[0].depth.has_value());  // Opaque
    EXPECT_FALSE(begins[1].depth.has_value()); // UI

    EXPECT_NE(spritePipeline, depthSpritePipeline);
    EXPECT_EQ(pipelinesBoundIn(frame), (std::vector<PipelineHandle>{mp, depthSpritePipeline, spritePipeline}));
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTest, RenderImportsDepthOnceAndMakesOneCameraGroupPerStageWithMeshItems)
{
    ForwardingDevice forwarding(device);
    RendererConfiguration configuration = opaqueDepth();
    configuration.stages[2].depth = true; // Transparent
    auto created = Renderer::create(forwarding, configuration);
    ASSERT_TRUE(created.has_value());

    const MaterialHandle m = makeMaterial(**created);
    forwarding.forgetResourceCalls();
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    const StageId opaque = (*created)->stage("Opaque").value();
    const StageId transparent = (*created)->stage("Transparent").value();
    const StageId ui = (*created)->stage("UI").value();

    RenderList list;
    list.setCamera(transparent, {countingMatrix(201), countingMatrix(217)});
    list.setCamera(opaque, camera());
    list.setCamera(ui, {countingMatrix(301), countingMatrix(317)}); // a camera alone adds no pass and no group
    MeshItem behind = mesh("Opaque", m, v, i);
    behind.stage = transparent;
    list.add(behind);
    list.add(mesh("Opaque", m, v, i));
    ASSERT_TRUE((*created)->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    const std::vector<BeginRenderingCommand> begins = commandsOf<BeginRenderingCommand>(frame);
    ASSERT_EQ(begins.size(), 2u);
    ASSERT_TRUE(begins[0].depth.has_value());
    ASSERT_TRUE(begins[1].depth.has_value());
    EXPECT_EQ(begins[0].depth->load, LoadOp::Clear);
    EXPECT_EQ(begins[1].depth->load, LoadOp::Load);
    const Barrier depthBetween{SwapChainDepth{}, ResourceState::DepthAttachment, ResourceState::DepthAttachment};
    const std::vector<Barrier> barriers = commandsOf<Barrier>(frame);
    EXPECT_EQ(barriers, (std::vector<Barrier>{kInitial, kDepthInitial, kBetween, depthBetween}));

    // Uniform buffers: the frame's two, then Opaque's camera, then Transparent's, each holding its stage's camera.
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 4u);
    ASSERT_EQ(forwarding.bufferWrites.size(), 4u);
    EXPECT_EQ(floatsOf(forwarding.bufferWrites[2]).front(), 1.0f);
    EXPECT_EQ(floatsOf(forwarding.bufferWrites[3]).front(), 201.0f);
    const std::vector<BindGroupHandle> passGroups = groupsAt(frame, BindingSlot::Pass);
    ASSERT_EQ(passGroups.size(), 2u);
    EXPECT_NE(passGroups[0], passGroups[1]);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsStageHasNoCamera)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    RenderList list;
    list.setCamera(renderer->stage("UI").value(), camera());
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsIndexCountIsZero)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer(), 0));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndVertexLayoutAndBeginsNoFrameWhenItsMaterialsLayoutDiffers)
{
    struct Case
    {
        VertexLayout material;
        VertexLayout item;
    };
    const std::array<Case, 2> cases{{
        {VertexLayout::OneUvSet, VertexLayout::TwoUvSets},
        {VertexLayout::TwoUvSets, VertexLayout::OneUvSet},
    }};
    for (const Case &current : cases)
    {
        SCOPED_TRACE(current.item == VertexLayout::TwoUvSets ? "a TwoUvSets item" : "a OneUvSet item");
        MaterialDescription description;
        description.spirv = kBytecode;
        description.depth = false;
        description.vertexLayout = current.material;
        const MaterialHandle m = renderer->materials().create(description).value();
        RenderList list;
        list.setCamera(renderer->stage("Opaque").value(), camera());
        MeshItem item = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
        item.vertexLayout = current.item;
        list.add(item);

        const auto result = renderer->render(list);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
        EXPECT_TRUE(mentions(result.error(), "vertexLayout")) << result.error().message;
        EXPECT_TRUE(device.frames().empty());
    }
}

// The item's material is an instance, so its layout is the one it takes from its base.
TEST_F(RendererTest, RenderDrawsATwoUvSetsMeshItemWithOneVertexBuffer)
{
    MaterialDescription description;
    description.spirv = kBytecode;
    description.depth = false;
    description.vertexLayout = VertexLayout::TwoUvSets;
    const MaterialHandle base = renderer->materials().create(description).value();
    const MaterialHandle instance = renderer->materials().createInstance(base, {}).value();
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    MeshItem item = mesh("Opaque", instance, makeBuffer(), makeIndexBuffer());
    item.vertexLayout = VertexLayout::TwoUvSets;
    list.add(item);

    const auto result = renderer->render(list);
    ASSERT_TRUE(result.has_value()) << result.error().message;
    EXPECT_EQ(commandsOf<BindVertexBufferCommand>(onlyFrame()).size(), 1u);
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(onlyFrame()).size(), 1u);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsStageIsUnknown)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    MeshItem stray = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    stray.stage = StageId{9};
    list.add(stray);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheStageAndBeginsNoFrameWhenACameraIsSetForAnUnknownStage)
{
    RenderList list;
    list.setCamera(StageId{9}, camera());

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "stage 9")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderRecordsOnlyTheClearPassAndCreatesNothingForAListHoldingOnlyACamera)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.setCamera((*created)->stage("Opaque").value(), camera());
    const auto result = (*created)->render(list);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, FrameResult::Presented);

    const std::vector<RecordedCommand> expected{kInitial, BeginRenderingCommand{kClear}, EndRenderingCommand{}};
    EXPECT_EQ(onlyFrame(), expected);
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}

TEST_F(RendererTest, SetCameraReplacesAStagesCameraAndClearRemovesMeshItemsAndCameras)
{
    const StageId opaque = renderer->stage("Opaque").value();
    const StageId ui = renderer->stage("UI").value();
    RenderList list;
    list.setCamera(ui, {countingMatrix(100), countingMatrix(116)});
    list.setCamera(opaque, {countingMatrix(200), countingMatrix(216)});
    list.setCamera(ui, camera());

    // One entry per stage, in the order each stage's camera was first set, holding the last one set.
    ASSERT_EQ(list.cameras().size(), 2u);
    EXPECT_EQ(list.cameras()[0].stage, ui);
    EXPECT_EQ(list.cameras()[0].camera.view, countingMatrix(1));
    EXPECT_EQ(list.cameras()[0].camera.projection, countingMatrix(17));
    EXPECT_EQ(list.cameras()[1].stage, opaque);
    EXPECT_EQ(list.cameras()[1].camera.view, countingMatrix(200));

    const MaterialHandle m = makeMaterial(*renderer, false);
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));
    list.add(mesh("UI", m, makeBuffer(), makeIndexBuffer()));
    ASSERT_EQ(list.meshes().size(), 2u);
    EXPECT_EQ(list.meshes()[0].stage, opaque);
    EXPECT_EQ(list.meshes()[1].stage, ui);

    list.clear();
    EXPECT_TRUE(list.meshes().empty());
    EXPECT_TRUE(list.cameras().empty());
}

TEST_F(RendererTest, RenderFreesTheFrameAndCameraGroupsOnceAFrameWithMeshItemsHasFinished)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    const BufferHandle v = makeBuffer();
    const BufferHandle i = makeIndexBuffer();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, v, i));
    ASSERT_TRUE(renderer->render(list).has_value());
    EXPECT_EQ(device.liveBuffers(), buffers + 3); // in flight

    finishFrames();
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}
