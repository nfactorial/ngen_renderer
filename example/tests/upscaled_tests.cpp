// Spec: example-upscaled. Behaviour changes go through it.
// The upscaled example without a GPU: its arguments, its render size and its scene on the fake device.
#include "upscaled.h"

#include "../support/die.h"
#include "../support/matrix.h"
#include "../support/projection.h"
#include "recorded_frame.h"
#include "scene_fixture.h"

#include <die_material_layout.h>

#include <ngen/renderer/renderer.h>

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using example::UpscaledOptions;
using example::tests::Pass;
using example::tests::sortedSlots;
using ngen::platform::PixelSize;
using ngen::renderer::tests::Destroyed;

namespace
{
    [[nodiscard]] std::expected<UpscaledOptions, ngen::Error> parse(const std::vector<const char *> &arguments)
    {
        return example::parseUpscaledOptions(arguments);
    }

    void expectOptions(const std::vector<const char *> &arguments, const PixelSize maximum, const uint32_t samples)
    {
        const auto options = parse(arguments);
        ASSERT_TRUE(options.has_value()) << options.error().message;
        EXPECT_EQ(options->maximum, maximum);
        EXPECT_EQ(options->sampleCount, samples);
    }

    // InvalidArgument, the message holding each of `parts`.
    void expectRefused(const std::vector<const char *> &arguments, const std::vector<std::string> &parts)
    {
        const auto options = parse(arguments);
        ASSERT_FALSE(options.has_value());
        EXPECT_EQ(options.error().code, ngen::ErrorCode::InvalidArgument);
        for (const std::string &part : parts)
        {
            EXPECT_NE(options.error().message.find(part), std::string::npos)
                << "'" << options.error().message << "' lacks '" << part << "'";
        }
    }

    constexpr PixelSize kMaximum{320, 240};

    class UpscaledScene : public example::tests::SceneFixture<example::Upscaled>
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(createRenderer(example::upscaledConfiguration(1)));
        }

        // Makes a renderer of that configuration and a scene, and notes what is live before the scene is created.
        void createRenderer(const RendererConfiguration &configuration, const uint32_t samples = 1)
        {
            ASSERT_NO_FATAL_FAILURE(remakeRenderer(configuration));
            auto bytes = example::loadShader(NGEN_TEST_DIE_MATERIAL_PATH);
            ASSERT_TRUE(bytes.has_value()) << bytes.error().message;
            takeScene(std::make_unique<example::Upscaled>(std::move(*bytes), UpscaledOptions{kMaximum, samples}));
        }

        void expectSceneTextures(const example::SceneFrame &frame, const PixelSize size, const uint32_t samples)
        {
            ASSERT_EQ(frame.actions().size(), 1u);
            const RenderToTextureAction &action = frame.actions()[0];
            for (const auto &[texture, format] : {std::pair{action.color, TextureFormat::R8G8B8A8Unorm},
                                                  std::pair{action.depth, TextureFormat::Depth}})
            {
                const TextureDescription description = descriptionOf(texture);
                EXPECT_EQ(description.width, size.width);
                EXPECT_EQ(description.height, size.height);
                EXPECT_EQ(description.format, format);
                EXPECT_EQ(description.sampleCount, samples);
                EXPECT_TRUE(description.renderTarget);
            }
        }

        // The sprite that shows the scene covers the window of `size`.
        static void expectUpscaledOver(const example::SceneFrame &frame, const std::array<float, 2> &size)
        {
            ASSERT_EQ(frame.list.sprites().size(), 4u);
            ASSERT_EQ(frame.actions().size(), 1u);
            const Sprite &sprite = frame.list.sprites()[0];
            EXPECT_EQ(sprite.texture, frame.actions()[0].color);
            EXPECT_EQ(sprite.position, (std::array{0.0f, 0.0f}));
            EXPECT_EQ(sprite.size, size);
        }
    };
} // namespace

TEST(UpscaledArguments, NoneGiveTheLargestMaximumAndOneSample)
{
    expectOptions({}, {4096, 4096}, 1);
}

TEST(UpscaledArguments, BothInEitherOrderGiveWhatTheyName)
{
    expectOptions({"--samples", "4", "--max-size", "1920x1080"}, {1920, 1080}, 4);
    expectOptions({"--max-size", "1920x1080", "--samples", "4"}, {1920, 1080}, 4);
}

TEST(UpscaledArguments, OneNotGivenKeepsItsDefault)
{
    expectOptions({"--max-size", "320x240"}, {320, 240}, 1);
    expectOptions({"--samples", "8"}, {4096, 4096}, 8);
}

TEST(UpscaledArguments, TheLastOfOneGivenTwiceCounts)
{
    expectOptions({"--samples", "2", "--max-size", "8x8", "--samples", "4", "--max-size", "16x9"}, {16, 9}, 4);
}

TEST(UpscaledArguments, TheEndsOfTheRangesAreTaken)
{
    expectOptions({"--max-size", "1x1", "--samples", "1"}, {1, 1}, 1);
    expectOptions({"--max-size", "4096x4096", "--samples", "2"}, {4096, 4096}, 2);
}

TEST(UpscaledArguments, AWrongOrMissingMaximumSizeIsRefusedNamingTheArgumentAndWhatItTakes)
{
    for (const char *const value : {"1920", "0x1080", "1080x0", "4097x1080", "1080x4097", "1920x1080x1", "-1x1080",
                                    "+1x1080", " 1x1080", "1920X1080", "x1080", "1920x", "", "4294967297x1080"})
    {
        SCOPED_TRACE(value);
        expectRefused({"--max-size", value}, {"--max-size", "<width>x<height>", "1 to 4096"});
    }
    expectRefused({"--max-size"}, {"--max-size", "<width>x<height>"});
}

TEST(UpscaledArguments, AWrongOrMissingSampleCountIsRefusedNamingTheArgumentAndWhatItTakes)
{
    for (const char *const value : {"3", "0", "four", "16", "4x", ""})
    {
        SCOPED_TRACE(value);
        expectRefused({"--samples", value}, {"--samples", "1, 2, 4 or 8"});
    }
    expectRefused({"--samples"}, {"--samples", "1, 2, 4 or 8"});
}

TEST(UpscaledArguments, AnythingElseIsRefusedNamingIt)
{
    expectRefused({"--scale"}, {"--scale"});
    expectRefused({"--samples", "4", "1920x1080"}, {"1920x1080"});
}

TEST(UpscaledRenderSize, IsTheWindowsWithinTheMaximumElseTheLargestOfItsShapeWithinIt)
{
    struct Case
    {
        PixelSize window;
        PixelSize maximum;
        PixelSize expected;
    };
    for (const Case &c : {Case{{640, 480}, {1920, 1080}, {640, 480}}, Case{{2000, 1080}, {1920, 1080}, {1920, 1037}},
                          Case{{1920, 2000}, {1920, 1080}, {1037, 1080}},
                          Case{{3840, 2160}, {1920, 1080}, {1920, 1080}}, Case{{640, 480}, {320, 240}, {320, 240}},
                          Case{{5000, 1}, {100, 100}, {100, 1}}, Case{{641, 0}, {4096, 4096}, {641, 1}},
                          Case{{1, 5000}, {100, 100}, {1, 100}}, Case{{0, 0}, {100, 100}, {1, 1}},
                          // Rounded to the nearest, down here: 3 x 5 / 7 is 2.14.
                          Case{{7, 3}, {5, 5}, {5, 2}},
                          // Products that 32 bits do not hold.
                          Case{{4000000000u, 3000000000u}, {1920, 1080}, {1440, 1080}},
                          Case{{3000000000u, 4000000000u}, {1080, 1920}, {1080, 1440}}})
    {
        SCOPED_TRACE(testing::Message() << c.window.width << "x" << c.window.height << " in " << c.maximum.width << "x"
                                        << c.maximum.height);
        EXPECT_EQ(example::renderSize(c.window, c.maximum), c.expected);
    }
}

TEST(UpscaledConfiguration, IsTheDefaultStagesWithTheSceneList)
{
    const RendererConfiguration configuration = example::upscaledConfiguration(4);
    const std::vector<StageDescription> defaults = defaultStages();
    ASSERT_EQ(configuration.stages.size(), defaults.size());
    for (size_t i = 0; i < defaults.size(); ++i)
    {
        EXPECT_EQ(configuration.stages[i].name, defaults[i].name);
        EXPECT_FALSE(configuration.stages[i].depth);
    }
    EXPECT_EQ(configuration.clearColor, RendererConfiguration{}.clearColor);
    ASSERT_EQ(configuration.textureLists.size(), 1u);
    const TextureStageList &scene = configuration.textureLists[0];
    EXPECT_EQ(scene.name, "Scene");
    EXPECT_EQ(scene.target, (TextureTarget{TextureFormat::R8G8B8A8Unorm, 4}));
    ASSERT_EQ(scene.stages.size(), 1u);
    EXPECT_EQ(scene.stages[0].name, "Opaque");
    EXPECT_TRUE(scene.stages[0].depth);
    EXPECT_EQ(scene.clearColor, (std::array{0.02f, 0.02f, 0.03f, 1.0f}));
}

TEST_F(UpscaledScene, AFrameDrawsTheDieToSceneThenSceneOverTheWindowThenTheSprites)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_NO_FATAL_FAILURE(expectSceneTextures(frame, {320, 240}, 1));
    ASSERT_NO_FATAL_FAILURE(expectUpscaledOver(frame, {640, 480}));
    const Sprite &upscaled = frame.list.sprites()[0];
    EXPECT_EQ(upscaled.stage, renderer->stage("PostProcess").value());
    EXPECT_EQ(upscaled.layer, 0);
    EXPECT_EQ(upscaled.uv, (std::array{0.0f, 0.0f, 1.0f, 1.0f}));
    EXPECT_EQ(upscaled.tint, (std::array{1.0f, 1.0f, 1.0f, 1.0f}));
    // The sprites example's three, in the UI stage.
    EXPECT_EQ(frame.list.sprites()[1].position, (std::array{64.0f, 64.0f}));
    EXPECT_EQ(frame.list.sprites()[2].position, (std::array{32.0f, 32.0f}));
    EXPECT_EQ(frame.list.sprites()[3].position, (std::array{480.0f, 32.0f}));
    for (size_t i = 1; i < 4; ++i)
    {
        EXPECT_EQ(frame.list.sprites()[i].stage, renderer->stage("UI").value());
    }

    const std::vector<Pass> passes = render(frame);
    ASSERT_EQ(passes.size(), 3u);
    EXPECT_EQ(passes[0].begin.target.texture, frame.actions()[0].color);
    ASSERT_TRUE(passes[0].begin.depth.has_value());
    EXPECT_EQ(passes[0].begin.depth->texture, frame.actions()[0].depth);
    EXPECT_EQ(passes[0].indexCounts, std::vector<uint32_t>{36});
    EXPECT_TRUE(passes[0].draws.empty());

    for (size_t i = 1; i < 3; ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(passes[i].begin.target.texture, TextureHandle{});
        EXPECT_TRUE(passes[i].indexCounts.empty());
    }
    // One sprite, naming Scene, then the sprites example's three.
    ASSERT_EQ(passes[1].draws.size(), 1u);
    EXPECT_EQ(passes[1].draws[0].instanceCount, 1u);
    ASSERT_EQ(passes[1].materialGroups.size(), 1u);
    const BindGroupDescription group = groupDescription(passes[1].materialGroups[0]);
    ASSERT_EQ(group.entries.size(), 2u);
    EXPECT_EQ(std::get<TextureHandle>(group.entries[0].resource), frame.actions()[0].color);
    uint32_t sprites = 0;
    for (const DrawCommand &draw : passes[2].draws)
    {
        sprites += draw.instanceCount;
    }
    EXPECT_EQ(sprites, 3u);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(UpscaledScene, TheSamplesAskedForAreTheScenesTextures)
{
    ASSERT_NO_FATAL_FAILURE(createRenderer(example::upscaledConfiguration(4), 4));
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_NO_FATAL_FAILURE(expectSceneTextures(frame, {320, 240}, 4));
    EXPECT_EQ(render(frame).size(), 3u);
}

// A window whose render size is not quite its shape, so the projection tells the two apart.
TEST_F(UpscaledScene, TheDieIsSeenByItsCameraUnderItsLightsInTheWindowsShape)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame({1000, 301});
    ASSERT_EQ(frame.actions().size(), 1u);
    const RenderToTextureAction &action = frame.actions()[0];
    const StageListId sceneList = renderer->stageList("Scene").value();
    const StageId opaque = renderer->stage("Opaque", sceneList).value();
    EXPECT_EQ(action.stageList, sceneList);
    EXPECT_EQ(descriptionOf(action.color).height, 96u);

    ASSERT_EQ(action.list.cameras().size(), 1u);
    EXPECT_EQ(action.list.cameras()[0].stage, opaque);
    EXPECT_EQ(action.list.cameras()[0].camera.view, (Matrix4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -3, 1}));
    EXPECT_EQ(action.list.cameras()[0].camera.projection, example::makeProjection({1000, 301}));
    EXPECT_EQ(action.list.ambient(), (std::array{0.05f, 0.05f, 0.05f}));
    ASSERT_EQ(action.list.lights().size(), 1u);
    const auto *const light = std::get_if<DirectionalLight>(&action.list.lights()[0]);
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->direction, (std::array{-0.4f, -1.0f, -0.6f}));
    EXPECT_EQ(light->color, (std::array{1.0f, 1.0f, 1.0f}));
    EXPECT_EQ(light->intensity, 3.0f);

    ASSERT_EQ(action.list.meshes().size(), 1u);
    const MeshItem &item = action.list.meshes()[0];
    EXPECT_EQ(item.stage, opaque);
    EXPECT_EQ(item.indexCount, 36u);
    EXPECT_EQ(item.indexBuffer.type, IndexType::Uint32);
    EXPECT_EQ(item.vertexLayout, VertexLayout::TwoUvSets);
    EXPECT_EQ(item.lights.count, 1u);
    EXPECT_EQ(item.lights.indices[0], 0u);
    EXPECT_TRUE(frame.list.meshes().empty());
    EXPECT_TRUE(action.list.sprites().empty());
}

// The scene's clock starts somewhere inside create and is read somewhere inside draw, which bounds the elapsed time.
TEST_F(UpscaledScene, DrawTurnsTheDieByTheSecondsSinceCreate)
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
    ASSERT_EQ(frame.actions().size(), 1u);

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

TEST_F(UpscaledScene, ItDrawsTheSharedDiesBuffersAndSpots)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_EQ(frame.actions().size(), 1u);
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

TEST_F(UpscaledScene, TheDiesMaterialIsNamedForSceneAloneAndItsSamplerAlsoShowsScene)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_EQ(frame.actions().size(), 1u);
    const MaterialHandle material = frame.actions()[0].list.meshes()[0].material;
    const MaterialBinding *const binding =
        renderer->materials().find(material, renderer->stageList("Scene").value());
    ASSERT_NE(binding, nullptr);
    EXPECT_EQ(binding->vertexLayout, VertexLayout::TwoUvSets);
    EXPECT_EQ(renderer->materials().find(material), nullptr);

    // The die's two buffers are written first, then its material's parameters.
    ASSERT_GE(forwarding.bufferWrites.size(), 3u);
    std::array<float, 8> parameters{};
    ASSERT_EQ(forwarding.bufferWrites[2].size(), sizeof(parameters));
    std::memcpy(parameters.data(), forwarding.bufferWrites[2].data(), sizeof(parameters));
    EXPECT_EQ(parameters, (std::array<float, 8>{0.6f, 0.05f, 0.05f, 0.4f, 0.9f, 0.9f, 0.9f, 0}));

    const BindGroupDescription group = groupDescription(binding->group);
    ASSERT_EQ(group.entries.size(), 3u);
    ASSERT_FALSE(forwarding.createdTextures.empty());
    EXPECT_EQ(std::get<TextureHandle>(group.entries[1].resource), forwarding.createdTextures[0]);
    const SamplerHandle spotsSampler = std::get<SamplerHandle>(group.entries[2].resource);
    ASSERT_FALSE(frame.list.sprites().empty());
    EXPECT_EQ(frame.list.sprites()[0].sampler, spotsSampler);
    // The die's sampler is made before the sprites'.
    ASSERT_EQ(forwarding.samplerDescriptions.size(), 2u);
    const SamplerDescription &sampler = forwarding.samplerDescriptions[0];
    EXPECT_EQ(sampler.minFilter, Filter::Linear);
    EXPECT_EQ(sampler.magFilter, Filter::Linear);
    EXPECT_EQ(sampler.addressU, AddressMode::ClampToEdge);
    EXPECT_EQ(sampler.addressV, AddressMode::ClampToEdge);
}

TEST_F(UpscaledScene, TheTexturesAreRemadeOnlyWhenTheRenderSizeChanges)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    // The die's spots and the sprites' two: none of the scene's.
    EXPECT_EQ(forwarding.createdTextures.size(), 3u);

    const example::SceneFrame first = drawnFrame({640, 480});
    EXPECT_EQ(forwarding.createdTextures.size(), 5u);
    const std::vector<uint32_t> slots =
        sortedSlots(std::span<const TextureHandle>(forwarding.createdTextures).last(2));
    static_cast<void>(render(first));
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    const size_t texturesDrawing = device.liveTextures();

    const example::SceneFrame larger = drawnFrame({1280, 960});
    EXPECT_EQ(forwarding.createdTextures.size(), 5u);
    ASSERT_NO_FATAL_FAILURE(expectUpscaledOver(larger, {1280, 960}));
    EXPECT_EQ(larger.actions()[0].color, first.actions()[0].color);
    ASSERT_NO_FATAL_FAILURE(expectSceneTextures(larger, {320, 240}, 1));

    const example::SceneFrame wide = drawnFrame({640, 240});
    EXPECT_EQ(forwarding.createdTextures.size(), 7u);
    // The old textures were destroyed before the new ones were made.
    EXPECT_EQ(sortedSlots(std::span<const TextureHandle>(forwarding.createdTextures).last(2)), slots);
    ASSERT_NO_FATAL_FAILURE(expectSceneTextures(wide, {320, 120}, 1));
    ASSERT_NO_FATAL_FAILURE(expectUpscaledOver(wide, {640, 240}));
    static_cast<void>(render(wide));
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    EXPECT_EQ(device.liveTextures(), texturesDrawing);

    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    // The material store keeps the one page its material's parameters were in, and the renderer a group for each
    // texture its last frame drew as a sprite: the scene's and the sprites' two. It releases them only when it renders.
    expectNothingLive(1, 3);
}

TEST_F(UpscaledScene, AWindowWithNoSizeIsTakenAsOneByOne)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame({0, 0});
    ASSERT_NO_FATAL_FAILURE(expectSceneTextures(frame, {1, 1}, 1));
    ASSERT_NO_FATAL_FAILURE(expectUpscaledOver(frame, {1, 1}));
    EXPECT_EQ(frame.actions()[0].list.cameras()[0].camera.projection, example::makeProjection({1, 1}));
}

TEST_F(UpscaledScene, ADrawThatFailsAtATextureReturnsItsErrorAndLeavesNothingBehind)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    // The scene's colour texture is made and its depth fails.
    forwarding.texturesAllowed = forwarding.createdTextures.size() + 1;
    example::SceneFrame failed;
    const auto drawn = scene->draw(failed, {640, 480});
    ASSERT_FALSE(drawn.has_value());
    EXPECT_EQ(drawn.error().code, ngen::ErrorCode::DeviceLost);

    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1);
}

TEST_F(UpscaledScene, TheDrawAfterAFailedOneMakesEverything)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    forwarding.texturesAllowed = forwarding.createdTextures.size() + 1;
    example::SceneFrame failed;
    ASSERT_FALSE(scene->draw(failed, {640, 480}).has_value());

    forwarding.texturesAllowed = SIZE_MAX;
    const example::SceneFrame frame = drawnFrame();
    ASSERT_NO_FATAL_FAILURE(expectSceneTextures(frame, {320, 240}, 1));
    EXPECT_EQ(render(frame).size(), 3u);
}

TEST_F(UpscaledScene, DestroyTakesTheSpritesFirstLeavesNothingAndCanBeRepeated)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    static_cast<void>(drawnFrame());
    forwarding.destroyed.clear();
    scene->destroy();
    // The sprites' sampler and two textures.
    ASSERT_GE(forwarding.destroyed.size(), 3u);
    EXPECT_EQ((std::vector(forwarding.destroyed.begin(), forwarding.destroyed.begin() + 3)),
              (std::vector{Destroyed::Sampler, Destroyed::Texture, Destroyed::Texture}));
    const size_t calls = forwarding.destroyed.size();
    scene->destroy();
    EXPECT_EQ(forwarding.destroyed.size(), calls);
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1);
}

TEST_F(UpscaledScene, CreateFailsWithoutTheSceneStageList)
{
    ASSERT_NO_FATAL_FAILURE(createRenderer(RendererConfiguration{}));
    failToCreateAndDestroy(ngen::ErrorCode::Internal, 0);
}

TEST_F(UpscaledScene, CreateFailsWithoutAStageItDrawsIn)
{
    for (const char *const missing : {"PostProcess", "UI"})
    {
        SCOPED_TRACE(missing);
        RendererConfiguration configuration = example::upscaledConfiguration(1);
        std::erase_if(configuration.stages,
                      [missing](const StageDescription &stage) { return stage.name == missing; });
        ASSERT_NO_FATAL_FAILURE(createRenderer(configuration));
        const auto created = scene->create(forwarding, *renderer);
        ASSERT_FALSE(created.has_value());
        EXPECT_EQ(created.error().code, ngen::ErrorCode::Internal);
    }

    RendererConfiguration withoutOpaque = example::upscaledConfiguration(1);
    withoutOpaque.textureLists.at(0).stages = {{"Other", true}};
    ASSERT_NO_FATAL_FAILURE(createRenderer(withoutOpaque));
    failToCreateAndDestroy(ngen::ErrorCode::Internal, 0);
}

// With the device refusing the pipeline, create returns its error and leaves nothing behind.
TEST_F(UpscaledScene, CreateReturnsTheDevicesErrorForTheMaterialsPipeline)
{
    forwarding.pipelinesAllowed = forwarding.createdPipelines.size();
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 0);
}

TEST_F(UpscaledScene, EveryMaterialItHasCanBeReloaded)
{
    expectMaterialsToBeReloadable(NGEN_TEST_DIE_MATERIAL_PATH, 1, "die_material.slang", die_material_layout::kLayout);
}
