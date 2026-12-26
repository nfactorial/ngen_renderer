// Spec: material-store. Behaviour changes go through it.
#include "material_test_fixture.h"

#include <utility>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

TEST_F(MaterialStoreTest, DestroyFreesTheMaterialOnceItsFramesFinishAndIgnoresItsHandleAfterwards)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    runFrame();
    const LiveCounts before = live();

    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const MaterialHandle material = store.create(description).value();
    const LiveCounts created = live();
    EXPECT_EQ(created, (LiveCounts{before.shaders + 1, before.pipelines + 1, before.buffers + 1, before.groups + 1}));

    store.destroy(material);
    EXPECT_EQ(store.size(), 0u);
    EXPECT_EQ(store.find(material), nullptr);
    // A frame in flight may still use them, so the device keeps them until it finishes.
    EXPECT_EQ(live(), created);

    finishFrames();
    // The store keeps its page.
    const LiveCounts freed{before.shaders, before.pipelines, before.buffers + 1, before.groups};
    EXPECT_EQ(live(), freed);
    EXPECT_EQ(store.find(material), nullptr);

    store.destroy(material);
    store.destroy(MaterialHandle{});
    EXPECT_EQ(live(), freed);
    EXPECT_EQ(store.size(), 0u);
}

TEST_F(MaterialStoreTest, DestroyingAMaterialDestroysItsGroupThenPipelineThenShader)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    const MaterialHandle material = store.create(description).value();
    forwarding.destroyed.clear();

    store.destroy(material);

    EXPECT_EQ(forwarding.destroyed,
              (std::vector<Destroyed>{Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader}));
}

TEST_F(MaterialStoreTest, ADestroyedMaterialsPlaceIsTakenAgainOnceItsFramesHaveFinished)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    const MaterialHandle first = store.create(description).value();
    ASSERT_TRUE(device.beginFrame().has_value());
    store.destroy(first);

    // The frame being recorded may read the first material's parameters.
    ASSERT_TRUE(store.create(description).has_value());
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 256u);

    ASSERT_TRUE(device.endFrame().has_value());
    finishFrames();
    ASSERT_TRUE(store.create(description).has_value());
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 0u);
}

TEST_F(MaterialStoreTest, DestroyingTheStoreDestroysItsPagesAfterEveryMaterialsGroup)
{
    {
        MaterialStore store = makeStore();
        MaterialDescription description = plain();
        description.parameters = counting(16);
        ASSERT_TRUE(store.create(description).has_value());
        ASSERT_TRUE(store.create(description).has_value());
        forwarding.destroyed.clear();
    }
    EXPECT_EQ(forwarding.destroyed,
              (std::vector<Destroyed>{Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader,
                                      Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader,
                                      Destroyed::Buffer}));
}

TEST_F(MaterialStoreTest, DestroyingTheStoreDestroysEveryLiveMaterial)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    runFrame();
    const LiveCounts before = live();
    {
        MaterialStore store = makeStore();
        MaterialDescription description = plain();
        description.parameters = counting(16);
        description.resources = pair(t, s);
        ASSERT_TRUE(store.create(description).has_value());
        ASSERT_TRUE(store.create(plain()).has_value());
        EXPECT_EQ(store.size(), 2u);
        EXPECT_EQ(live(), (LiveCounts{before.shaders + 2, before.pipelines + 2, before.buffers + 1, before.groups + 1}));
    }
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(MaterialStoreTest, AMovedStoreOwnsTheMaterialsAndTheSourceIsEmpty)
{
    runFrame();
    const LiveCounts before = live();
    MaterialStore source = makeStore();
    const MaterialHandle material = source.create(plain()).value();
    {
        MaterialStore moved = std::move(source);
        EXPECT_EQ(source.size(), 0u);
        EXPECT_EQ(source.find(material), nullptr);
        EXPECT_EQ(moved.size(), 1u);
        EXPECT_NE(moved.find(material), nullptr);
    }
    finishFrames();
    EXPECT_EQ(live(), before);
}

TEST_F(MaterialStoreTest, MoveAssigningAStoreDestroysWhatItHeldAndEmptiesTheSource)
{
    runFrame();
    const LiveCounts before = live();
    {
        MaterialStore target = makeStore();
        ASSERT_TRUE(target.create(plain()).has_value());
        MaterialStore source = makeStore();
        const MaterialHandle material = source.create(plain()).value();

        target = std::move(source);
        EXPECT_EQ(source.size(), 0u);
        EXPECT_EQ(source.find(material), nullptr);
        EXPECT_EQ(target.size(), 1u);
        EXPECT_NE(target.find(material), nullptr);
        finishFrames();
        EXPECT_EQ(live(), (LiveCounts{before.shaders + 1, before.pipelines + 1, before.buffers, before.groups}));
    }
    finishFrames();
    EXPECT_EQ(live(), before);
}
