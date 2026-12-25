// Spec: renderer. Behaviour changes go through it.
#include "renderer_test_fixture.h"

#include "frame_steps.h"

#include <algorithm>
#include <array>
#include <numeric>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // The steps run with no frame begun, so the device must see nothing of them.
    struct DeviceCounts
    {
        size_t buffers = 0;
        size_t groups = 0;
    };

    // Takes the device's counts after the test has made what it needs, before the step runs.
    DeviceCounts snapshot(const FakeDevice &device)
    {
        return {device.liveBuffers(), device.liveBindGroups()};
    }

    void expectDeviceUntouched(const FakeDevice &device, const DeviceCounts &before)
    {
        EXPECT_TRUE(device.frames().empty());
        EXPECT_EQ(device.liveBuffers(), before.buffers);
        EXPECT_EQ(device.liveBindGroups(), before.groups);
    }

    // Builds the graph of a list's draws as `render` does, with no device frame, and compiles it.
    CompiledGraph compiled(const Renderer &renderer, const RenderList &list, const RendererConfiguration &config,
                           const SpriteFrame &sprites)
    {
        const std::vector<StageDraws> stages = stageDraws(list, config.stages.size());
        const RenderGraph graph = buildFrameGraph(config, stages, sprites, BindGroupHandle{}, renderer.materials(),
                                                  list.lights().size());
        auto result = graph.compile();
        return std::move(result).value();
    }
}

TEST_F(RendererTest, CheckListNamesDrawItemZeroForAnItemOfAStageThatIsNotConfigured)
{
    RenderList list;
    DrawItem draw = item("Opaque", makePipeline(), makeBuffer(), 3);
    draw.stage = StageId{9};
    list.add(draw);
    const DeviceCounts before = snapshot(device);

    const auto result = checkList(list, renderer->configuration(), renderer->materials());

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "draw item 0"));
    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, CheckListNamesMeshItemZeroForAMeshItemWhoseStageHasNoCamera)
{
    RenderList list;
    list.add(mesh("Opaque", makeMaterial(*renderer), makeBuffer(), makeIndexBuffer()));
    const DeviceCounts before = snapshot(device);

    const auto result = checkList(list, renderer->configuration(), renderer->materials());

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0"));
    EXPECT_TRUE(mentions(result.error(), "no camera"));
    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, CheckListNamesSpriteZeroForASpriteOfWidthZero)
{
    RenderList list;
    Sprite flat = sprite("UI", makeTexture(), makeSampler());
    flat.size = {0, 40};
    list.add(flat);
    const DeviceCounts before = snapshot(device);

    const auto result = checkList(list, renderer->configuration(), renderer->materials());

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "sprite 0"));
    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, CheckListSucceedsOnAListWithOneValidDrawItem)
{
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    const DeviceCounts before = snapshot(device);

    EXPECT_TRUE(checkList(list, renderer->configuration(), renderer->materials()).has_value());

    expectDeviceUntouched(device, before);
}

TEST_F(RendererTest, BuildFrameGraphGivesOneClearingPassForOpaqueThenALoadingOneForUi)
{
    RenderList list;
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();
    list.add(item("UI", pipeline, buffer, 3));
    list.add(item("Opaque", pipeline, buffer, 6));

    const CompiledGraph graph = compiled(*renderer, list, renderer->configuration(), SpriteFrame{});

    ASSERT_EQ(graph.passes.size(), 2u);
    EXPECT_EQ(graph.passes[0].name, "Opaque");
    EXPECT_EQ(graph.passes[0].colorTarget, (ColorTarget{LoadOp::Clear, StoreOp::Store, {0, 0, 0, 1}}));
    EXPECT_EQ(graph.passes[1].name, "UI");
    EXPECT_EQ(graph.passes[1].colorTarget.load, LoadOp::Load);
}

TEST_F(RendererTest, BuildFrameGraphWithNothingToDrawGivesOneClearPassOfTheConfiguredColourAndNoDepth)
{
    RendererConfiguration config = opaqueDepth();
    config.clearColor = {0.25f, 0.5f, 0.75f, 1};

    const CompiledGraph graph = compiled(*renderer, RenderList{}, config, SpriteFrame{});

    ASSERT_EQ(graph.passes.size(), 1u);
    EXPECT_EQ(graph.passes[0].name, "Clear");
    EXPECT_EQ(graph.passes[0].colorTarget.load, LoadOp::Clear);
    EXPECT_EQ(graph.passes[0].colorTarget.clearColor, config.clearColor);
    EXPECT_FALSE(graph.passes[0].depthTarget.has_value());
}

TEST_F(RendererTest, BuildFrameGraphClearsTheDepthOfAnOpaqueMeshPassFromUndefined)
{
    RenderList list;
    list.setCamera(StageId{1}, camera());
    list.add(mesh("Opaque", makeMaterial(*renderer), makeBuffer(), makeIndexBuffer()));

    const CompiledGraph graph = compiled(*renderer, list, opaqueDepth(), SpriteFrame{});

    ASSERT_EQ(graph.passes.size(), 1u);
    EXPECT_EQ(graph.passes[0].name, "Opaque");
    ASSERT_TRUE(graph.passes[0].depthTarget.has_value());
    EXPECT_EQ(graph.passes[0].depthTarget->load, LoadOp::Clear);
    EXPECT_EQ(graph.passes[0].depthTarget->clearDepth, 0.0f);
    const Barrier depthBarrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment};
    EXPECT_NE(std::ranges::find(graph.passes[0].barriers, depthBarrier), graph.passes[0].barriers.end());
}

TEST_F(RendererTest, StageDrawsHoldsEachStagesItemsInListOrderAndLeavesTheOthersEmpty)
{
    RenderList list;
    const PipelineHandle pipeline = makePipeline();
    const BufferHandle buffer = makeBuffer();
    list.add(item("Opaque", pipeline, buffer, 3));
    list.add(item("Opaque", pipeline, buffer, 6));
    list.add(item("UI", pipeline, buffer, 9));

    const std::vector<StageDraws> stages = stageDraws(list, renderer->configuration().stages.size());

    ASSERT_EQ(stages.size(), 5u);
    ASSERT_EQ(stages[1].items.size(), 2u);
    EXPECT_EQ(stages[1].items[0], &list.items()[0]);
    EXPECT_EQ(stages[1].items[1], &list.items()[1]);
    ASSERT_EQ(stages[4].items.size(), 1u);
    EXPECT_EQ(stages[4].items[0], &list.items()[2]);
    for (const size_t empty : {0u, 2u, 3u})
    {
        EXPECT_TRUE(stages[empty].items.empty());
        EXPECT_TRUE(stages[empty].meshes.empty());
    }
    for (const StageDraws &stage : stages)
    {
        EXPECT_TRUE(stage.cameraGroup.isNull());
    }
}

TEST_F(RendererTest, CameraBlockHoldsTheViewThenTheProjectionThenTheWorldPosition)
{
    Camera camera;
    std::iota(camera.view.begin(), camera.view.end(), 1.0f);
    std::iota(camera.projection.begin(), camera.projection.end(), 17.0f);

    const std::array<float, 36> block = cameraBlock(camera);

    std::array<float, 36> expected{};
    std::iota(expected.begin(), expected.begin() + 32, 1.0f);
    expected[32] = -86.0f;
    expected[33] = -254.0f;
    expected[34] = -422.0f;
    expected[35] = 1.0f;
    EXPECT_EQ(block, expected);
}
