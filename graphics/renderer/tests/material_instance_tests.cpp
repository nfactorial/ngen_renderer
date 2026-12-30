// Spec: material-store. Behaviour changes go through it.
#include "material_test_fixture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::renderer::tests;
using namespace ngen::rhi;

namespace
{
    // The build is that one, by the source it names and the entries it views.
    void expectBuild(const MaterialBuild &build, const MaterialBuild &expected)
    {
        EXPECT_EQ(build.source.material, expected.source.material);
        EXPECT_EQ(build.source.model, expected.source.model);
        EXPECT_EQ(build.layout.parameterSize, expected.layout.parameterSize);
        EXPECT_EQ(build.layout.fields.data(), expected.layout.fields.data());
        EXPECT_EQ(build.layout.fields.size(), expected.layout.fields.size());
        EXPECT_EQ(build.layout.resources.data(), expected.layout.resources.data());
        EXPECT_EQ(build.layout.resources.size(), expected.layout.resources.size());
    }

    constexpr std::array<NamedMaterialField, 1> kFields{{{"tint", {0, 16}}}};
    constexpr std::array<NamedMaterialResource, 1> kResources{{{"base", {1, BindingKind::Sampler}}}};
    constexpr MaterialBuild kBuild{{"materials/brick.slang", "models/toon.slang"}, {16, kFields, kResources}};
} // namespace

TEST_F(MaterialStoreTest, InstancesShareTheBasesShaderAndPipelineAndHaveTheirOwnValuesAndResources)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const TextureHandle u = device.createTexture(TextureDescription{4, 4}).value();
    const TextureHandle v = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();

    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const MaterialHandle base = store.create(description).value();
    const LiveCounts before = live();

    const std::vector<std::byte> firstBytes(16, std::byte{1});
    const std::vector<std::byte> secondBytes(16, std::byte{2});
    const auto first = store.createInstance(base, {firstBytes, pair(u, s)});
    ASSERT_TRUE(first.has_value()) << first.error().message;
    const auto second = store.createInstance(base, {secondBytes, pair(v, s)});
    ASSERT_TRUE(second.has_value()) << second.error().message;

    EXPECT_EQ(live(), (LiveCounts{before.shaders, before.pipelines, before.buffers, before.groups + 2}));
    EXPECT_EQ(store.size(), 3u);
    EXPECT_EQ(forwarding.pipelineDescriptions.size(), 1u);

    const std::array<MaterialHandle, 3> materials{base, *first, *second};
    const std::array<TextureHandle, 3> textures{t, u, v};
    const std::array<std::vector<std::byte>, 3> bytes{description.parameters, firstBytes, secondBytes};
    ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 3u);
    ASSERT_EQ(forwarding.createdBindGroups.size(), 3u);
    ASSERT_EQ(forwarding.bufferWrites.size(), 3u);
    for (size_t i = 0; i < materials.size(); ++i)
    {
        SCOPED_TRACE(i);
        const MaterialBinding *const binding = store.find(materials[i]);
        ASSERT_NE(binding, nullptr);
        EXPECT_EQ(binding->pipeline, forwarding.createdPipelines[0]);
        EXPECT_EQ(binding->group, forwarding.createdBindGroups[i]);
        const BindGroupDescription &group = forwarding.bindGroupDescriptions[i];
        EXPECT_EQ(group.layout, MaterialStore::groupLayout(description));
        EXPECT_EQ(parameterRange(group).offset, i * 256);
        EXPECT_EQ(parameterRange(group).size, 16u);
        EXPECT_EQ(forwarding.bufferWriteOffsets[i], i * 256);
        EXPECT_EQ(forwarding.bufferWrites[i], bytes[i]);
        ASSERT_EQ(group.entries.size(), 3u);
        EXPECT_EQ(std::get<TextureHandle>(group.entries[1].resource), textures[i]);
        EXPECT_EQ(std::get<SamplerHandle>(group.entries[2].resource), s);
    }
    EXPECT_NE(store.find(base)->group, store.find(*first)->group);
    EXPECT_NE(store.find(base)->group, store.find(*second)->group);
    EXPECT_NE(store.find(*first)->group, store.find(*second)->group);
}

TEST_F(MaterialStoreTest, TheSharedShaderAndPipelineLiveUntilTheLastMaterialSharingThemIsDestroyed)
{
    for (const bool baseFirst : {true, false})
    {
        SCOPED_TRACE(baseFirst ? "base first" : "base last");
        MaterialStore store = makeStore();
        finishFrames();
        const LiveCounts before = live();
        MaterialDescription description = plain();
        description.parameters = counting(16);
        const MaterialHandle base = store.create(description).value();
        const MaterialHandle first = store.createInstance(base, {counting(16), {}}).value();
        const MaterialHandle second = store.createInstance(base, {counting(16), {}}).value();
        const std::array<MaterialHandle, 3> order =
            baseFirst ? std::array{base, first, second} : std::array{first, second, base};

        forwarding.destroyed.clear();
        store.destroy(order[0]);
        finishFrames();
        EXPECT_EQ(store.find(order[0]), nullptr);
        EXPECT_NE(store.find(order[1]), nullptr);
        EXPECT_NE(store.find(order[2]), nullptr);
        EXPECT_EQ(device.livePipelines(), before.pipelines + 1);
        EXPECT_EQ(device.liveShaders(), before.shaders + 1);
        EXPECT_EQ(forwarding.destroyed, std::vector<Destroyed>{Destroyed::BindGroup});

        store.destroy(order[1]);
        forwarding.destroyed.clear();
        store.destroy(order[2]);
        EXPECT_EQ(forwarding.destroyed,
                  (std::vector<Destroyed>{Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader}));
        finishFrames();
        EXPECT_EQ(store.size(), 0u);
        EXPECT_EQ(device.liveShaders(), before.shaders);
        EXPECT_EQ(device.livePipelines(), before.pipelines);
        EXPECT_EQ(device.liveBindGroups(), before.groups);
    }
}

TEST_F(MaterialStoreTest, DestroyingAMaterialReleasesItsPlaceWhileOthersStillShareItsPipeline)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    const MaterialHandle base = store.create(description).value();
    const MaterialHandle instance = store.createInstance(base, {counting(16), {}}).value();
    ASSERT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 256u);

    store.destroy(instance);
    finishFrames();
    const MaterialHandle survivor = store.createInstance(base, {counting(16), {}}).value();
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 256u);

    store.destroy(base);
    finishFrames();
    ASSERT_TRUE(store.createInstance(survivor, {counting(16), {}}).has_value());
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 0u);
}

TEST_F(MaterialStoreTest, AnInstanceOfAnInstanceWhoseBaseWasDestroyedHasTheSamePipeline)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    const MaterialHandle base = store.create(description).value();
    const PipelineHandle pipeline = store.find(base)->pipeline;
    const MaterialHandle instance = store.createInstance(base, {counting(16), {}}).value();
    store.destroy(base);
    finishFrames();

    const auto second = store.createInstance(instance, {counting(16), {}});
    ASSERT_TRUE(second.has_value()) << second.error().message;
    EXPECT_EQ(store.find(*second)->pipeline, pipeline);
    EXPECT_EQ(forwarding.createdPipelines.size(), 1u);
}

TEST_F(MaterialStoreTest, CreateInstanceRejectsABadBaseOrDescriptionNamingItAndCreatesNothing)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const MaterialHandle base = store.create(description).value();
    const MaterialHandle destroyed = store.create(plain()).value();
    store.destroy(destroyed);
    finishFrames();

    struct Case
    {
        const char *what;
        MaterialHandle base;
        MaterialInstanceDescription description;
        const char *named;
    };
    const std::array<Case, 4> cases{{
        {"null base", MaterialHandle{}, {counting(16), pair(t, s)}, "base"},
        {"destroyed base", destroyed, {counting(16), pair(t, s)}, "base"},
        {"32 bytes", base, {counting(32), pair(t, s)}, "parameters"},
        {"no resources", base, {counting(16), {}}, "resources"},
    }};
    const LiveCounts before = live();
    forwarding.forgetResourceCalls();
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.what);
        const auto created = store.createInstance(c.base, c.description);
        ASSERT_FALSE(created.has_value());
        EXPECT_EQ(created.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(created.error().message.starts_with("createInstance:")) << created.error().message;
        EXPECT_TRUE(mentions(created.error(), c.named)) << created.error().message;
    }
    EXPECT_EQ(live(), before);
    EXPECT_EQ(store.size(), 1u);
    EXPECT_TRUE(forwarding.bufferWrites.empty());
    EXPECT_EQ(forwarding.bindGroupsCreated, 0u);
    EXPECT_EQ(forwarding.createdPipelines.size(), 2u);
}

TEST_F(MaterialStoreTest, AFailingStepOfCreateInstanceFreesWhatItTookAndLeavesTheBase)
{
    const TextureHandle t = device.createTexture(TextureDescription{4, 4}).value();
    const SamplerHandle s = device.createSampler(SamplerDescription{}).value();
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.parameters = counting(16);
    description.resources = pair(t, s);
    const MaterialHandle base = store.create(description).value();
    const MaterialBinding binding = *store.find(base);
    const MaterialInstanceDescription values{counting(16), pair(t, s)};

    struct Case
    {
        const char *message;
        void (*arrange)(ForwardingDevice &);
    };
    const std::array<Case, 2> cases{{
        {"writeBuffer failed for the test", [](ForwardingDevice &d) { d.failWriteBuffer = true; }},
        {"createBindGroup failed for the test", [](ForwardingDevice &d) { d.bindGroupsAllowed = 0; }},
    }};
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.message);
        const LiveCounts before = live();
        c.arrange(forwarding);
        const auto failed = store.createInstance(base, values);
        ASSERT_FALSE(failed.has_value());
        EXPECT_EQ(failed.error().message, c.message);
        forwarding.failWriteBuffer = false;
        forwarding.bindGroupsAllowed = SIZE_MAX;
        finishFrames();
        EXPECT_EQ(live(), before);
        EXPECT_EQ(store.size(), 1u);
        ASSERT_NE(store.find(base), nullptr);
        EXPECT_EQ(store.find(base)->pipeline, binding.pipeline);
        EXPECT_EQ(store.find(base)->group, binding.group);
    }

    // The failed instances' place is the one after the base's, and the next one takes it.
    ASSERT_TRUE(store.createInstance(base, values).has_value());
    EXPECT_EQ(parameterRange(forwarding.bindGroupDescriptions.back()).offset, 256u);
}

TEST_F(MaterialStoreTest, AnInstanceOfAMaterialWithNoParametersOrResourcesHasANullGroup)
{
    MaterialStore store = makeStore();
    const MaterialHandle base = store.create(plain()).value();
    const auto instance = store.createInstance(base, {});
    ASSERT_TRUE(instance.has_value()) << instance.error().message;

    const MaterialBinding *const binding = store.find(*instance);
    ASSERT_NE(binding, nullptr);
    EXPECT_TRUE(binding->group.isNull());
    EXPECT_EQ(binding->pipeline, store.find(base)->pipeline);
    EXPECT_TRUE(forwarding.bufferDescriptions.empty());
    EXPECT_TRUE(forwarding.bindGroupDescriptions.empty());
}

TEST_F(MaterialStoreTest, BuiltMaterialsNamesTheBaseThenTheOldestInstanceLeftOfEachShaderMadeWithABuild)
{
    MaterialStore store = makeStore();
    EXPECT_TRUE(store.builtMaterials().empty());
    MaterialDescription description = plain();
    ASSERT_TRUE(store.create(description).has_value()); // without a build
    description.build = {{}, kBuild.layout};
    ASSERT_TRUE(store.create(description).has_value()); // a layout, but no source to build from
    description.build = kBuild;
    const MaterialHandle base = store.create(description).value();
    const MaterialHandle first = store.createInstance(base, {}).value();
    // An instance's instance shares the shader too.
    const MaterialHandle second = store.createInstance(first, {}).value();

    const auto expectOnly = [&store](const MaterialHandle material) {
        const std::vector<BuiltMaterial> built = store.builtMaterials();
        ASSERT_EQ(built.size(), 1u);
        EXPECT_EQ(built[0].material, material);
        expectBuild(built[0].build, kBuild);
    };
    expectOnly(base);
    ASSERT_TRUE(store.replaceShader(second, kSpirv).has_value());
    expectOnly(base);
    store.destroy(base);
    expectOnly(first);
    // One made since is younger, though it takes the base's slot.
    const MaterialHandle third = store.createInstance(second, {}).value();
    ASSERT_EQ(third.index, base.index);
    expectOnly(first);
    store.destroy(third);
    store.destroy(first);
    expectOnly(second);
    store.destroy(second);
    EXPECT_TRUE(store.builtMaterials().empty());
}

TEST_F(MaterialStoreTest, BuiltMaterialsAreInTheOrderTheirShadersWereCreatedAndLeaveOutAFailedOne)
{
    MaterialStore store = makeStore();
    MaterialDescription description = plain();
    description.build = kBuild;
    const MaterialHandle gone = store.create(description).value();
    const MaterialHandle first = store.create(description).value();
    store.destroy(gone);
    description.build = {{"materials/slate.slang", {}}, {}};
    const MaterialHandle second = store.create(description).value();
    ASSERT_EQ(second.index, gone.index);

    // The bind group is the last thing a creation makes.
    description.parameters = counting(16);
    forwarding.bindGroupsAllowed = 0;
    ASSERT_FALSE(store.create(description).has_value());

    const MaterialStore moved = std::move(store);
    const std::vector<BuiltMaterial> built = moved.builtMaterials();
    ASSERT_EQ(built.size(), 2u);
    EXPECT_EQ(built[0].material, first);
    expectBuild(built[0].build, kBuild);
    EXPECT_EQ(built[1].material, second);
    expectBuild(built[1].build, description.build);
    EXPECT_TRUE(store.builtMaterials().empty());
}
