// Spec: renderer. Behaviour changes go through it.
#include "packed_light_pool.h"
#include "renderer_test_fixture.h"

#include <limits>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // A point light at (1, 2, 3) with the default colour and range, which packLightPool accepts.
    PointLight somePointLight()
    {
        PointLight light;
        light.position = {1, 2, 3};
        return light;
    }

    // The elements of a view whose rotation is a quarter turn about z and whose translation is (1, 2, 3): R is
    // [[0, -1, 0], [1, 0, 0], [0, 0, 1]], so the camera's position -Rᵀ·t is (-2, 1, -3), where -R * t would be
    // (2, -1, -3).
    Matrix4 quarterTurnView()
    {
        return {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1};
    }
} // namespace

TEST_F(RendererTest, RenderListHoldsAmbientAndLightsInOrderAndClearResetsThem)
{
    RenderList list;
    EXPECT_EQ(list.ambient(), (std::array<float, 3>{0, 0, 0}));
    EXPECT_TRUE(list.lights().empty());

    list.setAmbient({0.1f, 0.2f, 0.3f});
    EXPECT_EQ(list.addLight(DirectionalLight{}), 0u);
    EXPECT_EQ(list.addLight(somePointLight()), 1u);
    EXPECT_EQ(list.ambient(), (std::array<float, 3>{0.1f, 0.2f, 0.3f}));
    ASSERT_EQ(list.lights().size(), 2u);
    EXPECT_TRUE(std::holds_alternative<DirectionalLight>(list.lights()[0]));
    EXPECT_TRUE(std::holds_alternative<PointLight>(list.lights()[1]));

    list.clear();
    EXPECT_EQ(list.ambient(), (std::array<float, 3>{0, 0, 0}));
    EXPECT_TRUE(list.lights().empty());
    EXPECT_EQ(list.addLight(DirectionalLight{}), 0u);
}

TEST_F(RendererTest, RenderListsExposureIsOneUntilItsEv100IsSetAndAfterClear)
{
    RenderList list;
    EXPECT_EQ(list.exposure(), 1.0f);

    list.setEv100(15);
    EXPECT_EQ(list.exposure(), exposureOf(15));

    list.clear();
    EXPECT_EQ(list.exposure(), 1.0f);
}

TEST_F(RendererTest, RenderPacksTheListsExposureIntoItsFrameGroupsLightPool)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    const MaterialHandle m = makeMaterial(**created);
    forwarding.forgetResourceCalls();

    RenderList list;
    list.setEv100(15);
    list.setAmbient({100, 200, 300});
    list.setCamera((*created)->stage("Opaque").value(), camera());
    MeshItem lit = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    lit.lights.count = 1;
    lit.lights.indices[0] = list.addLight(somePointLight());
    list.add(lit);
    ASSERT_TRUE((*created)->render(list).has_value());

    const auto expectedPool = packedLightPool({100, 200, 300}, list.lights(), exposureOf(15));
    ASSERT_TRUE(expectedPool.has_value());
    EXPECT_EQ(forwarding.boundBytes(frameGroupIn(onlyFrame()), 1), *expectedPool);
}

TEST_F(RendererTest, RenderNamesTheExposureAndBeginsNoFrameWhenTheListsEv100IsNaN)
{
    RenderList list;
    list.setEv100(std::numeric_limits<float>::quiet_NaN());

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "exposure")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, RenderUploadsThePackedLightPoolAndPushesTheMeshItemsPackedLightSet)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    const MaterialHandle m = makeMaterial(**created);
    forwarding.forgetResourceCalls();

    RenderList list;
    list.setAmbient({0.1f, 0.2f, 0.3f});
    list.setCamera((*created)->stage("Opaque").value(), camera());
    const uint32_t point = list.addLight(somePointLight());
    MeshItem lit = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    lit.lights.count = 1;
    lit.lights.indices[0] = point;
    list.add(lit);
    ASSERT_TRUE((*created)->render(list).has_value());

    const auto expectedPool = packedLightPool({0.1f, 0.2f, 0.3f}, list.lights());
    ASSERT_TRUE(expectedPool.has_value());
    const BindGroupHandle f = frameGroupIn(onlyFrame());
    ASSERT_TRUE(forwarding.boundRange(f, 1).has_value());
    EXPECT_EQ(forwarding.boundRange(f, 1)->size, 8224u);
    EXPECT_EQ(forwarding.boundBytes(f, 1), *expectedPool);

    // Uints (1, 0, 0, 0), (0, 0, 0, 0), (0, 0, 0, 0) follow the world matrix.
    const std::vector<PushConstantsCommand> pushes = commandsOf<PushConstantsCommand>(onlyFrame());
    ASSERT_EQ(pushes.size(), 1u);
    EXPECT_EQ(pushes[0].data, meshPushBytes(countingMatrix(33), {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
}

TEST_F(RendererTest, RenderPushesEachMeshItemsOwnLightSet)
{
    auto created = Renderer::create(device, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    renderer = std::move(*created);
    const MaterialHandle m = makeMaterial(*renderer);

    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.addLight(DirectionalLight{});
    list.addLight(somePointLight());
    MeshItem first = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    first.lights.count = 2;
    first.lights.indices = {1, 0};
    MeshItem second = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    second.world = countingMatrix(100);
    second.lights.count = 1;
    second.lights.indices = {1};
    list.add(first);
    list.add(second);
    ASSERT_TRUE(renderer->render(list).has_value());

    const std::vector<PushConstantsCommand> pushes = commandsOf<PushConstantsCommand>(onlyFrame());
    ASSERT_EQ(pushes.size(), 2u);
    EXPECT_EQ(pushes[0].data, meshPushBytes(countingMatrix(33), {2, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0}));
    EXPECT_EQ(pushes[1].data, meshPushBytes(countingMatrix(100), {1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0}));
}

TEST_F(RendererTest, RenderUploadsAnEmptyPoolOfCountZeroWhenTheListHasNoLights)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, RendererConfiguration{});
    ASSERT_TRUE(created.has_value());
    RenderList list;
    list.add(item("Opaque", makePipeline(), makeBuffer(), 3));
    forwarding.forgetResourceCalls();
    ASSERT_TRUE((*created)->render(list).has_value());

    const auto emptyPool = packedLightPool({0, 0, 0}, {});
    // The rotation, then the pool.
    ASSERT_EQ(forwarding.bufferWrites.size(), 2u);
    EXPECT_EQ(forwarding.bufferWrites[1], *emptyPool);
    EXPECT_EQ(forwarding.bufferWrites[1].size(), kLightPoolBytes);
    // The frame group has both bindings, the rotation's range at 0 and the pool's at 1.
    const BindGroupHandle f = frameGroupIn(onlyFrame());
    ASSERT_TRUE(forwarding.boundRange(f, 0).has_value());
    ASSERT_TRUE(forwarding.boundRange(f, 1).has_value());
    EXPECT_NE(forwarding.boundRange(f, 0), forwarding.boundRange(f, 1));
    EXPECT_EQ(forwarding.boundBytes(f, 1), *emptyPool);
}

TEST_F(RendererTest, RenderNamesTheMeshItemAndBeginsNoFrameWhenItsLightsNameALightPastThePool)
{
    const MaterialHandle m = makeMaterial(*renderer, false);
    RenderList list;
    list.setCamera(renderer->stage("Opaque").value(), camera());
    list.addLight(somePointLight());
    MeshItem item = mesh("Opaque", m, makeBuffer(), makeIndexBuffer());
    item.lights.count = 1;
    item.lights.indices[0] = 1;
    list.add(item);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "mesh item 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
    EXPECT_EQ(renderer->render(RenderList{}).value_or(FrameResult::Skipped), FrameResult::Presented);
}

TEST_F(RendererTest, RenderNamesTheLightAndBeginsNoFrameWhenAPointLightHasNoRange)
{
    RenderList list;
    PointLight light = somePointLight();
    light.range = 0;
    list.addLight(light);

    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "light 0")) << result.error().message;
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, RenderReturnsPackLightPoolsErrorAndBeginsNoFrameWhenTheListHas257Lights)
{
    RenderList list;
    for (size_t i = 0; i < kMaxLights + 1; ++i)
    {
        list.addLight(somePointLight());
    }

    const auto expected = packedLightPool(list.ambient(), list.lights());
    ASSERT_FALSE(expected.has_value());
    const auto result = renderer->render(list);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message, expected.error().message);
    EXPECT_TRUE(device.frames().empty());
}

TEST_F(RendererTest, RenderWritesTheCamerasWorldPositionFromItsViewsInverseRigidTransform)
{
    ForwardingDevice forwarding(device);
    auto created = Renderer::create(forwarding, opaqueDepth());
    ASSERT_TRUE(created.has_value());
    const MaterialHandle m = makeMaterial(**created);
    forwarding.forgetResourceCalls();

    RenderList list;
    list.setCamera((*created)->stage("Opaque").value(), {quarterTurnView(), countingMatrix(17)});
    list.add(mesh("Opaque", m, makeBuffer(), makeIndexBuffer()));
    ASSERT_TRUE((*created)->render(list).has_value());

    const std::vector<BindGroupHandle> passGroups = groupsAt(onlyFrame(), BindingSlot::Pass);
    ASSERT_EQ(passGroups.size(), 1u);
    const std::vector<float> block = floatsOf(forwarding.boundBytes(passGroups[0], 0));
    ASSERT_EQ(block.size(), 36u);
    EXPECT_EQ(std::vector<float>(block.begin() + 32, block.end()), (std::vector<float>{-2, 1, -3, 1}));
}
