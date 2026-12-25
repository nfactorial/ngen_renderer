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
        makeMaterial(**created);
        makeMaterial(**created, false);
        EXPECT_EQ((*created)->materials().size(), 2u);
        EXPECT_EQ(device.liveBuffers(), buffers + 1); // the page both materials' parameters are in
        EXPECT_GT(device.liveBindGroups(), groups);
    }
    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(device.liveShaders(), shaders);
    EXPECT_EQ(device.livePipelines(), pipelines);
    EXPECT_EQ(device.liveBuffers(), buffers);
    EXPECT_EQ(device.liveBindGroups(), groups);
}
