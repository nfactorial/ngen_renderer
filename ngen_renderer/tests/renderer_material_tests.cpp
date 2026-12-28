// Spec: renderer, material-store. Behaviour changes go through them.
#include "renderer_test_fixture.h"

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

TEST_F(RendererTest, RenderBindsNoMaterialGroupWhenTheMaterialHasNoParametersAndNoTextures)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer, true, 0);
    const MaterialBinding material = *renderer->materials().find(m);
    ASSERT_TRUE(material.group.isNull());

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<RecordedCommand> &frame = onlyFrame();
    EXPECT_TRUE(groupsAt(frame, BindingSlot::Material).empty());
    EXPECT_EQ(pipelinesBoundIn(frame), std::vector<PipelineHandle>{material.pipeline});
    EXPECT_EQ(commandsOf<DrawIndexedCommand>(frame).size(), 1u);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(RendererTest, RenderBindsOnlyTheMaterialGroupBetweenMeshItemsSharingAPipeline)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);
    MaterialInstanceDescription values;
    values.parameters.assign(16, std::byte{0x11});
    const MaterialHandle i = renderer->materials().createInstance(m, values).value();
    const MaterialBinding base = *renderer->materials().find(m);
    const MaterialBinding instance = *renderer->materials().find(i);
    ASSERT_NE(base.group, instance.group);
    const BufferHandle vertices = makeBuffer();
    const BufferHandle indices = makeIndexBuffer();

    struct Case
    {
        const char *name;
        std::array<MaterialHandle, 3> materials;
        std::vector<BindGroupHandle> groups;   // bound at BindingSlot::Material
        std::vector<size_t> drawsBeforeGroups; // the drawIndexed calls recorded before each of them
    };
    const std::array<Case, 2> cases{{
        {"m, i, i", {m, i, i}, {base.group, instance.group}, {0, 1}},
        {"m, i, m", {m, i, m}, {base.group, instance.group, base.group}, {0, 1, 2}},
    }};
    for (size_t c = 0; c < cases.size(); ++c)
    {
        SCOPED_TRACE(cases[c].name);
        RenderList list;
        list.setCamera(renderer->stage("Opaque").value(), camera());
        for (const MaterialHandle material : cases[c].materials)
        {
            list.add(mesh("Opaque", material, vertices, indices));
        }
        ASSERT_TRUE(renderer->render(list).has_value());
        ASSERT_EQ(device.frames().size(), c + 1);
        const std::vector<RecordedCommand> &frame = device.frames()[c];

        EXPECT_EQ(pipelinesBoundIn(frame), std::vector<PipelineHandle>{base.pipeline});
        EXPECT_EQ(groupsAt(frame, BindingSlot::Frame).size(), 1u);
        EXPECT_EQ(groupsAt(frame, BindingSlot::Pass).size(), 1u);
        EXPECT_EQ(groupsAt(frame, BindingSlot::Material), cases[c].groups);
        EXPECT_EQ(commandsOf<DrawIndexedCommand>(frame).size(), 3u);

        std::vector<size_t> drawsBeforeGroups;
        size_t draws = 0;
        for (const RecordedCommand &command : frame)
        {
            if (const auto *bind = std::get_if<BindGroupCommand>(&command);
                bind != nullptr && bind->slot == BindingSlot::Material)
            {
                drawsBeforeGroups.push_back(draws);
            }
            draws += std::holds_alternative<DrawIndexedCommand>(command) ? 1 : 0;
        }
        EXPECT_EQ(drawsBeforeGroups, cases[c].drawsBeforeGroups);
    }
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsMaterialWasDestroyed)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    renderer->materials().destroy(m);
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsMaterialIsNull)
{
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.add(mesh("Opaque", MaterialHandle{}, makeBuffer(), makeIndexBuffer()));
    list.add(mesh("Opaque", makeMaterial(*renderer, false), makeBuffer(), makeIndexBuffer()));

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, MaterialsAreMadeOnTheRenderersDeviceWithTheFrameAndPassLayouts)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    const MaterialHandle m = makeMaterial(**created, false);

    ASSERT_EQ(forwarding.pipelineDescriptions.size(), 2u); // the sprite pipeline, then the material's
    const GraphicsPipelineDescription &description = forwarding.pipelineDescriptions[1];
    EXPECT_EQ(description.groups[static_cast<size_t>(BindingSlot::Frame)], Renderer::frameGroupLayout());
    EXPECT_EQ(description.groups[static_cast<size_t>(BindingSlot::Pass)], Renderer::passGroupLayout());
    EXPECT_EQ(description.depth, DepthState{});
    EXPECT_EQ((*created)->materials().find(m)->pipeline, forwarding.createdPipelines[1]);
    const Renderer &constRenderer = **created;
    EXPECT_EQ(constRenderer.materials().size(), 1u);
}

TEST_F(RendererTest, RenderMakesNoPipelineForAMaterialBeyondTheOneCreateMade)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    Renderer &target = **created;
    MaterialDescription description;
    description.spirv = kBytecode;
    description.blend = MaterialBlend::Premultiplied;
    const MaterialHandle m = target.materials().create(description).value();
    const size_t made = forwarding.createdPipelines.size();

    RenderList list;
    list.setCamera(target.stage("Opaque").value(), camera());
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));
    ASSERT_TRUE(target.render(list).has_value());

    EXPECT_EQ(forwarding.createdPipelines.size(), made);
    EXPECT_EQ(pipelinesBoundIn(onlyFrame()), std::vector<PipelineHandle>{target.materials().find(m)->pipeline});
}

TEST_F(RendererTest, DestroyingTheRendererFreesItsLiveMaterialsOnceFramesHaveFinished)
{
    const size_t shaders = device.liveShaders();
    const size_t pipelines = device.livePipelines();
    const size_t buffers = device.liveBuffers();
    const size_t groups = device.liveBindGroups();
    {
        auto created = Renderer::create(device, opaqueDepth());
        ASSERT_TRUE(created.has_value());
        const size_t groupsBeforeMaterials = device.liveBindGroups();
        makeMaterial(**created);
        makeMaterial(**created, false);
        EXPECT_EQ((*created)->materials().size(), 2u);
        // The renderer's uniform buffer and two instance buffers, and the page both materials' parameters are in.
        EXPECT_EQ(device.liveBuffers(), buffers + 4);
        EXPECT_GT(device.liveBindGroups(), groupsBeforeMaterials);
    }
    finishFrames();
    EXPECT_EQ(device.liveShaders(), shaders);
    EXPECT_EQ(device.livePipelines(), pipelines);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}
