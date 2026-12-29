// Spec: example-photometric. Behaviour changes go through it.
// The photometric example without a GPU: its scene on the fake device.
#include "photometric.h"

#include "../support/die.h"
#include "../support/matrix.h"
#include "../support/projection.h"
#include "recorded_frame.h"
#include "scene_fixture.h"

#include <ivory_material_layout.h>

#include <ngen/renderer/renderer.h>

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using example::tests::floatsOf;
using example::tests::Pass;
using example::tests::sortedSlots;

namespace
{
    constexpr std::array<float, 3> kSky = {3000, 4500, 6500};
    constexpr std::array<float, 3> kRoomAmbient = {1.0f, 0.9f, 0.8f};

    class PhotometricScene : public example::tests::SceneFixture<example::Photometric>
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(createRenderer(example::photometricConfiguration()));
        }

        // Makes a renderer of that configuration and a scene, and notes what is live before the scene is created.
        void createRenderer(const RendererConfiguration &configuration)
        {
            ASSERT_NO_FATAL_FAILURE(remakeRenderer(configuration));
            makeScene(NGEN_TEST_IVORY_MATERIAL_PATH);
        }

        // The floats of the light pool the frame group of a pass of the last frame was bound with.
        [[nodiscard]] std::vector<float> lightPoolOfPass(const size_t pass)
        {
            std::vector<BindGroupHandle> frameGroups;
            for (const RecordedCommand &command : device.frames().back())
            {
                if (std::holds_alternative<BeginRenderingCommand>(command))
                {
                    frameGroups.emplace_back();
                }
                else if (const auto *const group = std::get_if<BindGroupCommand>(&command);
                         group != nullptr && group->slot == BindingSlot::Frame && !frameGroups.empty())
                {
                    frameGroups.back() = group->group;
                }
            }
            EXPECT_LT(pass, frameGroups.size());
            if (pass >= frameGroups.size())
            {
                return {};
            }
            const std::vector<std::byte> bytes = forwarding.boundBytes(frameGroups[pass], 1);
            EXPECT_EQ(bytes.size(), kLightPoolBytes);
            std::vector<float> floats(bytes.size() / sizeof(float));
            std::memcpy(floats.data(), bytes.data(), floats.size() * sizeof(float));
            return floats;
        }
    };

    // Within 0.1% of the value.
    void expectClose(const float actual, const float expected)
    {
        EXPECT_NEAR(actual, expected, std::abs(expected) * 0.001f);
    }
} // namespace

TEST(PhotometricConfiguration, IsTheDefaultStagesWithTheViewList)
{
    const RendererConfiguration configuration = example::photometricConfiguration();
    const std::vector<StageDescription> defaults = defaultStages();
    ASSERT_EQ(configuration.stages.size(), defaults.size());
    for (size_t i = 0; i < defaults.size(); ++i)
    {
        EXPECT_EQ(configuration.stages[i].name, defaults[i].name);
        EXPECT_FALSE(configuration.stages[i].depth);
    }
    EXPECT_EQ(configuration.clearColor, RendererConfiguration{}.clearColor);
    ASSERT_EQ(configuration.textureLists.size(), 1u);
    const TextureStageList &view = configuration.textureLists[0];
    EXPECT_EQ(view.name, "View");
    EXPECT_EQ(view.target, (TextureTarget{TextureFormat::R16G16B16A16Float, 4}));
    ASSERT_EQ(view.stages.size(), 1u);
    EXPECT_EQ(view.stages[0].name, "Opaque");
    EXPECT_TRUE(view.stages[0].depth);
    EXPECT_EQ(view.clearColor, (std::array{0.0f, 0.0f, 0.0f, 1.0f}));
}

TEST_F(PhotometricScene, AFrameDrawsTheSunThenTheRoomThenBothOntoTheWindow)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    const std::vector<Pass> passes = render(frame);
    ASSERT_EQ(passes.size(), 3u);
    ASSERT_EQ(frame.actions().size(), 2u);

    const TextureHandle sun = passes[0].begin.target.texture;
    const TextureHandle room = passes[1].begin.target.texture;
    EXPECT_EQ(sun, frame.actions()[0].color);
    EXPECT_EQ(room, frame.actions()[1].color);
    EXPECT_NE(sun, room);
    ASSERT_TRUE(passes[0].begin.depth.has_value());
    ASSERT_TRUE(passes[1].begin.depth.has_value());
    const TextureHandle depth = passes[0].begin.depth->texture;
    EXPECT_EQ(passes[1].begin.depth->texture, depth);
    for (const auto &[texture, format] : {std::pair{sun, TextureFormat::R16G16B16A16Float},
                                          std::pair{room, TextureFormat::R16G16B16A16Float},
                                          std::pair{depth, TextureFormat::Depth}})
    {
        const TextureDescription description = descriptionOf(texture);
        EXPECT_EQ(description.width, 320u);
        EXPECT_EQ(description.height, 480u);
        EXPECT_EQ(description.format, format);
        EXPECT_EQ(description.sampleCount, 4u);
        EXPECT_TRUE(description.renderTarget);
    }
    for (size_t i = 0; i < 2; ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(passes[i].indexCounts, std::vector<uint32_t>{36});
        EXPECT_TRUE(passes[i].draws.empty());
    }

    const Pass &window = passes[2];
    EXPECT_EQ(window.begin.target.texture, TextureHandle{});
    EXPECT_TRUE(window.indexCounts.empty());
    ASSERT_EQ(window.draws.size(), 2u);
    EXPECT_EQ(window.draws[0].vertexCount, 4u);
    EXPECT_EQ(window.draws[1].vertexCount, 4u);
    // Sun over the left half, Room over the right, each with its own group.
    ASSERT_EQ(window.materialGroups.size(), 2u);
    ASSERT_EQ(window.pushConstants.size(), 2u);
    EXPECT_EQ(floatsOf(window.pushConstants[0]), (std::array{0.0f, 0.0f, 0.5f, 1.0f}));
    EXPECT_EQ(floatsOf(window.pushConstants[1]), (std::array{0.5f, 0.0f, 0.5f, 1.0f}));
    EXPECT_EQ(std::get<TextureHandle>(groupDescription(window.materialGroups[0]).entries.at(1).resource), sun);
    EXPECT_EQ(std::get<TextureHandle>(groupDescription(window.materialGroups[1]).entries.at(1).resource), room);
    // The tone mapper is made for the swap chain's target.
    ASSERT_TRUE(forwarding.lastPipeline.has_value());
    EXPECT_EQ(forwarding.lastPipeline->targets, std::vector<PipelineTarget>{SwapChainTarget{}});
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(PhotometricScene, EachViewDrawsTheDieFromTheSameCameraUnderItsOwnLightsAndExposure)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_EQ(frame.actions().size(), 2u);
    const StageListId viewList = renderer->stageList("View").value();
    const StageId opaque = renderer->stage("Opaque", viewList).value();
    for (const RenderToTextureAction &action : frame.actions())
    {
        EXPECT_EQ(action.stageList, viewList);
        ASSERT_EQ(action.list.cameras().size(), 1u);
        EXPECT_EQ(action.list.cameras()[0].stage, opaque);
        EXPECT_EQ(action.list.cameras()[0].camera.view, (Matrix4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -3, 1}));
        EXPECT_EQ(action.list.cameras()[0].camera.projection, example::makeProjection({320, 480}));
        ASSERT_EQ(action.list.lights().size(), 1u);
        ASSERT_EQ(action.list.meshes().size(), 1u);
        const MeshItem &item = action.list.meshes()[0];
        EXPECT_EQ(item.stage, opaque);
        EXPECT_EQ(item.indexCount, 36u);
        EXPECT_EQ(item.indexBuffer.type, IndexType::Uint32);
        EXPECT_EQ(item.vertexLayout, VertexLayout::TwoUvSets);
        EXPECT_EQ(item.lights.count, 1u);
        EXPECT_EQ(item.lights.indices[0], 0u);
    }
    const RenderList &sun = frame.actions()[0].list;
    const RenderList &room = frame.actions()[1].list;
    EXPECT_EQ(sun.meshes()[0].world, room.meshes()[0].world);
    EXPECT_EQ(sun.meshes()[0].material, room.meshes()[0].material);
    EXPECT_EQ(sun.meshes()[0].vertexBuffer.buffer, room.meshes()[0].vertexBuffer.buffer);

    EXPECT_EQ(sun.ambient(), kSky);
    EXPECT_EQ(sun.exposure(), exposureOf(15));
    const auto *const sunlight = std::get_if<DirectionalLight>(&sun.lights()[0]);
    ASSERT_NE(sunlight, nullptr);
    EXPECT_EQ(sunlight->direction, (std::array{-0.4f, -1.0f, -0.6f}));
    EXPECT_EQ(sunlight->color, (std::array{1.0f, 1.0f, 1.0f}));
    EXPECT_EQ(sunlight->intensity, 100000.0f);

    EXPECT_EQ(room.ambient(), kRoomAmbient);
    EXPECT_EQ(room.exposure(), exposureOf(5));
    const auto *const bulb = std::get_if<PointLight>(&room.lights()[0]);
    ASSERT_NE(bulb, nullptr);
    EXPECT_EQ(bulb->position, (std::array{0.8f, 1.0f, 1.3f}));
    EXPECT_EQ(bulb->color, (std::array{1.0f, 0.8f, 0.55f}));
    EXPECT_EQ(bulb->intensity, candelaOf(800));
    EXPECT_EQ(bulb->range, 10.0f);
}

TEST_F(PhotometricScene, TheLightPoolsHoldTheExposedValuesOfTheDefaults)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_EQ(render(drawnFrame()).size(), 3u);

    // The pool's floats: ambient rgb and the exposure, the count, then the first light's position or direction and its
    // radiance and range.
    const std::vector<float> sun = lightPoolOfPass(0);
    ASSERT_GE(sun.size(), 16u);
    expectClose(sun[3], 2.543e-5f);
    for (size_t i = 0; i < 3; ++i)
    {
        expectClose(sun[12 + i], 2.543f);
        expectClose(sun[i], kSky[i] * 2.543e-5f);
    }
    const std::vector<float> room = lightPoolOfPass(1);
    ASSERT_GE(room.size(), 16u);
    expectClose(room[3], 0.02604f);
    expectClose(room[12], 1.658f);
}

// The scene's clock starts somewhere inside create and is read somewhere inside draw, which bounds the elapsed time.
TEST_F(PhotometricScene, DrawTurnsTheDieByTheSecondsSinceCreate)
{
    // Starts SDL's clock well before the scene's, so a draw that counted from SDL's start would be out of bounds.
    SDL_GetTicksNS();
    SDL_Delay(50);
    const uint64_t beforeCreate = SDL_GetTicksNS();
    ASSERT_NO_FATAL_FAILURE(createScene());
    const uint64_t afterCreate = SDL_GetTicksNS();
    SDL_Delay(50);
    const uint64_t beforeDraw = SDL_GetTicksNS();
    const example::SceneFrame frame = drawnFrame();
    const uint64_t afterDraw = SDL_GetTicksNS();
    ASSERT_EQ(frame.actions().size(), 2u);

    const float shortest = static_cast<float>(beforeDraw - afterCreate) * 1e-9f;
    const float longest = static_cast<float>(afterDraw - beforeCreate) * 1e-9f;
    const Matrix4 &world = frame.actions()[0].list.meshes()[0].world;
    const float angle = std::atan2(world[8], world[0]);
    EXPECT_GE(angle, 0.6f * shortest - 1e-5f);
    EXPECT_LE(angle, 0.6f * longest + 1e-5f);
    const Matrix4 expected = example::multiply(example::rotationX(0.5f), example::rotationY(angle));
    for (size_t i = 0; i < expected.size(); ++i)
    {
        EXPECT_NEAR(world[i], expected[i], 1e-5f) << i;
    }
}

TEST_F(PhotometricScene, ItDrawsTheSharedDiesBuffersAndSpots)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_EQ(frame.actions().size(), 2u);
    const MeshItem &item = frame.actions()[0].list.meshes()[0];

    // What the die's functions write, on a device of their own.
    ngen::renderer::tests::CheckedFakeDevice other;
    ngen::renderer::tests::ForwardingDevice die{other.device};
    ASSERT_TRUE(example::createDieBuffers(die).has_value());
    ASSERT_TRUE(example::createDieSpots(die).has_value());

    EXPECT_EQ(forwarding.bytesIn({item.vertexBuffer.buffer, 0, die.bufferWrites.at(0).size()}), die.bufferWrites.at(0));
    EXPECT_EQ(forwarding.bytesIn({item.indexBuffer.buffer, 0, die.bufferWrites.at(1).size()}), die.bufferWrites.at(1));
    ASSERT_FALSE(forwarding.textureWrites.empty());
    EXPECT_EQ(forwarding.textureWrites[0], die.textureWrites.at(0));
    EXPECT_TRUE(other.problems.empty()) << other.problems.front();
}

TEST_F(PhotometricScene, TheDiesMaterialHasItsValuesTextureAndSamplerAndIsNamedForTheViewAlone)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_EQ(frame.actions().size(), 2u);
    const MaterialHandle material = frame.actions()[0].list.meshes()[0].material;
    const MaterialBinding *const binding =
        renderer->materials().find(material, renderer->stageList("View").value());
    ASSERT_NE(binding, nullptr);
    EXPECT_EQ(binding->vertexLayout, VertexLayout::TwoUvSets);
    EXPECT_EQ(renderer->materials().find(material), nullptr);

    // The die's two buffers are written first, then its material's parameters.
    ASSERT_GE(forwarding.bufferWrites.size(), 3u);
    std::array<float, 12> parameters{};
    ASSERT_EQ(forwarding.bufferWrites[2].size(), sizeof(parameters));
    std::memcpy(parameters.data(), forwarding.bufferWrites[2].data(), sizeof(parameters));
    EXPECT_EQ(parameters,
              (std::array<float, 12>{0.7f, 0.66f, 0.58f, 0.4f, 0.03f, 0.03f, 0.03f, 0, 1, 0.35f, 0.05f, 20}));

    const BindGroupDescription group = groupDescription(binding->group);
    ASSERT_EQ(group.entries.size(), 3u);
    ASSERT_FALSE(forwarding.createdTextures.empty());
    EXPECT_EQ(std::get<TextureHandle>(group.entries[1].resource), forwarding.createdTextures[0]);
    EXPECT_TRUE(std::holds_alternative<SamplerHandle>(group.entries[2].resource));
    // The spots' sampler is made before the tone mapper's.
    ASSERT_EQ(forwarding.samplerDescriptions.size(), 2u);
    const SamplerDescription &sampler = forwarding.samplerDescriptions[0];
    EXPECT_EQ(sampler.minFilter, Filter::Linear);
    EXPECT_EQ(sampler.magFilter, Filter::Linear);
    EXPECT_EQ(sampler.addressU, AddressMode::ClampToEdge);
    EXPECT_EQ(sampler.addressV, AddressMode::ClampToEdge);
}

TEST_F(PhotometricScene, TheSizedTexturesAreRemadeOnlyWhenTheViewsSizeChanges)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    // The spots alone, and the material's group: none of the sized ones.
    EXPECT_EQ(forwarding.createdTextures.size(), 1u);
    EXPECT_EQ(forwarding.bindGroupsCreated, 1u);

    const example::SceneFrame first = drawnFrame();
    EXPECT_EQ(forwarding.createdTextures.size(), 4u);
    EXPECT_EQ(forwarding.bindGroupsCreated, 3u);
    // Noted before rendering, which may make groups of the renderer's own.
    const std::vector<uint32_t> textureSlots =
            sortedSlots(std::span<const TextureHandle>(forwarding.createdTextures).last(3));
    const std::vector<uint32_t> groupSlots =
            sortedSlots(std::span<const BindGroupHandle>(forwarding.createdBindGroups).last(2));
    (void)render(first);
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    const size_t texturesDrawing = device.liveTextures();

    const example::SceneFrame small = drawnFrame({641, 0});
    ASSERT_EQ(small.actions().size(), 2u);
    EXPECT_EQ(forwarding.createdTextures.size(), 7u);
    EXPECT_EQ(forwarding.bindGroupsCreated, 5u);
    // The old textures and groups were destroyed before the new ones were made.
    EXPECT_EQ(sortedSlots(std::span<const TextureHandle>(forwarding.createdTextures).last(3)), textureSlots);
    EXPECT_EQ(sortedSlots(std::span<const BindGroupHandle>(forwarding.createdBindGroups).last(2)), groupSlots);
    for (const TextureHandle texture :
         {small.actions()[0].color, small.actions()[1].color, small.actions()[0].depth})
    {
        EXPECT_EQ(descriptionOf(texture).width, 321u);
        EXPECT_EQ(descriptionOf(texture).height, 1u);
    }
    EXPECT_EQ(small.actions()[0].list.cameras()[0].camera.projection, example::makeProjection({321, 1}));
    (void)render(small);
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    EXPECT_EQ(device.liveTextures(), texturesDrawing);

    const example::SceneFrame again = drawnFrame({641, 0});
    EXPECT_EQ(forwarding.createdTextures.size(), 7u);
    EXPECT_EQ(forwarding.bindGroupsCreated, 5u);
    ASSERT_EQ(again.actions().size(), 2u);
    EXPECT_EQ(again.actions()[0].color, small.actions()[0].color);

    // 642 wide has views of 321 too.
    (void)drawnFrame({642, 1});
    EXPECT_EQ(forwarding.createdTextures.size(), 7u);

    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    // The material store keeps the one page its material's parameters were in.
    expectNothingLive(1);
}

TEST_F(PhotometricScene, ASideAboveTheLargestTextureIsTakenAsTheLargest)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame({8192, 5000});
    ASSERT_EQ(frame.actions().size(), 2u);
    EXPECT_EQ(descriptionOf(frame.actions()[0].color).width, 2048u);
    EXPECT_EQ(descriptionOf(frame.actions()[0].color).height, 4096u);
}

TEST_F(PhotometricScene, ADrawThatFailsAtAGroupReturnsItsErrorAndLeavesNothingBehind)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    // The second of the two groups fails.
    forwarding.bindGroupsAllowed = forwarding.bindGroupsCreated + 1;
    example::SceneFrame failed;
    const auto drawn = scene->draw(failed, {640, 480});
    ASSERT_FALSE(drawn.has_value());
    EXPECT_EQ(drawn.error().code, ngen::ErrorCode::DeviceLost);

    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1);
}

TEST_F(PhotometricScene, TheDrawAfterAFailedOneMakesEverything)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    forwarding.bindGroupsAllowed = forwarding.bindGroupsCreated;
    example::SceneFrame failed;
    ASSERT_FALSE(scene->draw(failed, {640, 480}).has_value());

    forwarding.bindGroupsAllowed = SIZE_MAX;
    EXPECT_EQ(render(drawnFrame()).size(), 3u);
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1);
}

// The Sun's item takes 16 bytes of push constants, so the Room's does not fit in 16.
TEST_F(PhotometricScene, ADrawReturnsTheErrorOfPushConstantsThatDoNotFitTheBudget)
{
    RendererConfiguration configuration = example::photometricConfiguration();
    configuration.budget.pushConstantBytes = 16;
    ASSERT_NO_FATAL_FAILURE(createRenderer(configuration));
    ASSERT_NO_FATAL_FAILURE(createScene());

    example::SceneFrame frame;
    const auto drawn = scene->draw(frame, {640, 480});

    ASSERT_FALSE(drawn.has_value());
    EXPECT_EQ(drawn.error().code, ngen::ErrorCode::InvalidArgument);
}

TEST_F(PhotometricScene, DestroyLeavesNothingOfTheSceneAndCanBeRepeated)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    (void)render(drawnFrame());
    scene->destroy();
    const size_t calls = forwarding.destroyed.size();
    scene->destroy();
    EXPECT_EQ(forwarding.destroyed.size(), calls);
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1);
}

TEST_F(PhotometricScene, CreateFailsWithoutTheViewStageList)
{
    ASSERT_NO_FATAL_FAILURE(createRenderer(RendererConfiguration{}));
    failToCreateAndDestroy(ngen::ErrorCode::Internal, 0);
}

TEST_F(PhotometricScene, CreateFailsWithoutAStageItDrawsIn)
{
    RendererConfiguration withoutPostProcess = example::photometricConfiguration();
    std::erase_if(withoutPostProcess.stages,
                  [](const StageDescription &stage) { return stage.name == "PostProcess"; });
    ASSERT_NO_FATAL_FAILURE(createRenderer(withoutPostProcess));
    failToCreateAndDestroy(ngen::ErrorCode::Internal, 0);

    RendererConfiguration withoutOpaque = example::photometricConfiguration();
    withoutOpaque.textureLists.at(0).stages = {{"Other", true}};
    ASSERT_NO_FATAL_FAILURE(createRenderer(withoutOpaque));
    failToCreateAndDestroy(ngen::ErrorCode::Internal, 0);
}

TEST_F(PhotometricScene, DestroyCleansUpAfterACreateThatFailedAtTheMaterial)
{
    forwarding.bindGroupsAllowed = 0;
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 1);
}

TEST_F(PhotometricScene, DestroyCleansUpAfterACreateThatFailedAtTheToneMapper)
{
    // The spots' sampler is made; the tone mapper's pipeline fails after the material's.
    forwarding.pipelinesAllowed = forwarding.createdPipelines.size() + 1;
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 1);
}

TEST_F(PhotometricScene, EveryMaterialItHasCanBeReloaded)
{
    expectMaterialsToBeReloadable(NGEN_TEST_IVORY_MATERIAL_PATH, 1, "ivory_material.slang",
                                  ivory_material_layout::kLayout);
}
