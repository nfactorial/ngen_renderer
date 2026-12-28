// Spec: example-post-effects. Behaviour changes go through it.
// The post effects example without a GPU: its scene on the fake device.
#include "post_effects.h"

#include "../support/geometry.h"
#include "../support/matrix.h"
#include "../support/projection.h"
#include "../support/shader.h"
#include "scene_fixture.h"

#include <ngen/renderer/renderer.h>

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::Destroyed;

namespace
{
    // What one pass of a recorded frame drew to and drew.
    struct Pass
    {
        BeginRenderingCommand begin;
        std::vector<PipelineHandle> pipelines;
        std::vector<BindGroupHandle> materialGroups;
        std::vector<std::vector<std::byte>> pushConstants;
        std::vector<DrawCommand> draws;
        std::vector<uint32_t> indexCounts;
    };

    [[nodiscard]] std::vector<Pass> passesOf(const std::vector<RecordedCommand> &commands)
    {
        std::vector<Pass> passes;
        for (const RecordedCommand &command : commands)
        {
            if (const auto *const begin = std::get_if<BeginRenderingCommand>(&command))
            {
                passes.push_back({*begin, {}, {}, {}, {}, {}});
                continue;
            }
            if (passes.empty())
            {
                continue;
            }
            Pass &pass = passes.back();
            if (const auto *const pipeline = std::get_if<BindPipelineCommand>(&command))
            {
                pass.pipelines.push_back(pipeline->pipeline);
            }
            else if (const auto *const group = std::get_if<BindGroupCommand>(&command))
            {
                if (group->slot == BindingSlot::Material)
                {
                    pass.materialGroups.push_back(group->group);
                }
            }
            else if (const auto *const pushed = std::get_if<PushConstantsCommand>(&command))
            {
                pass.pushConstants.push_back(pushed->data);
            }
            else if (const auto *const draw = std::get_if<DrawCommand>(&command))
            {
                pass.draws.push_back(*draw);
            }
            else if (const auto *const indexed = std::get_if<DrawIndexedCommand>(&command))
            {
                pass.indexCounts.push_back(indexed->indexCount);
            }
        }
        return passes;
    }

    [[nodiscard]] std::array<float, 4> floatsOf(const std::vector<std::byte> &bytes)
    {
        std::array<float, 4> values{};
        EXPECT_EQ(bytes.size(), sizeof(values));
        std::memcpy(values.data(), bytes.data(), std::min(bytes.size(), sizeof(values)));
        return values;
    }

    // The handles' slots, in order. The fake device gives a destroyed handle's slot to the next one created, so a set
    // takes the slots of the set it replaces only when that one was destroyed before it was made.
    template <typename Handle> [[nodiscard]] std::vector<uint32_t> sortedSlots(const std::span<const Handle> handles)
    {
        std::vector<uint32_t> slots;
        for (const Handle &handle : handles)
        {
            slots.push_back(handle.index);
        }
        std::ranges::sort(slots);
        return slots;
    }

    // The slots of the last four created, which are a sized set's textures or groups.
    template <typename Handle> [[nodiscard]] std::vector<uint32_t> lastFourSlots(const std::vector<Handle> &created)
    {
        EXPECT_GE(created.size(), 4u);
        return sortedSlots(std::span<const Handle>(created).last(std::min<size_t>(created.size(), 4)));
    }

    class PostEffectsScene : public example::tests::SceneFixture<example::PostEffects>
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(createRenderer(example::postEffectsConfiguration()));
        }

        // Makes a renderer of that configuration and a scene, and notes what is live before the scene is created.
        void createRenderer(const RendererConfiguration &configuration)
        {
            scene.reset();
            renderer.reset();
            ASSERT_NO_FATAL_FAILURE(makeRenderer(configuration));
            // Frees what an earlier renderer left for the frames to finish with.
            ASSERT_NO_FATAL_FAILURE(finishFrames());
            auto material = example::loadShader(NGEN_TEST_GLOW_MATERIAL_PATH);
            ASSERT_TRUE(material.has_value()) << material.error().message;
            auto effects = example::loadShader(NGEN_TEST_POST_EFFECTS_SHADER_PATH);
            ASSERT_TRUE(effects.has_value()) << effects.error().message;
            takeScene(std::make_unique<example::PostEffects>(std::move(*material), std::move(*effects)));
        }

        // The push constants of an item of a frame that has not been rendered.
        [[nodiscard]] std::vector<std::byte> pushedBytes(const DrawItem &item) const
        {
            const auto bytes = renderer->frameConstants().bytes(item.pushConstants);
            EXPECT_TRUE(bytes.has_value());
            const std::span<const std::byte> pushed = bytes.value_or(std::span<const std::byte>{});
            return {pushed.begin(), pushed.end()};
        }

        // Renders the frame, and gives its passes.
        [[nodiscard]] std::vector<Pass> render(const example::SceneFrame &frame)
        {
            const size_t before = device.frames().size();
            const auto rendered = renderer->render(frame.list, frame.actions());
            EXPECT_TRUE(rendered.has_value()) << rendered.error().message;
            EXPECT_EQ(device.frames().size(), before + 1);
            return device.frames().size() > before ? passesOf(device.frames().back()) : std::vector<Pass>{};
        }

        [[nodiscard]] TextureDescription descriptionOf(const TextureHandle texture)
        {
            const auto description = device.textureDescription(texture);
            EXPECT_TRUE(description.has_value());
            return description.value_or(TextureDescription{0, 0});
        }

        // What the group was made from.
        [[nodiscard]] BindGroupDescription groupDescription(const BindGroupHandle group)
        {
            const auto found = std::ranges::find(forwarding.createdBindGroups, group);
            EXPECT_NE(found, forwarding.createdBindGroups.end());
            if (found == forwarding.createdBindGroups.end())
            {
                return {};
            }
            return forwarding.bindGroupDescriptions.at(
                static_cast<size_t>(found - forwarding.createdBindGroups.begin()));
        }

        // The textures a group names, in binding order from 1, its binding 0 being a sampler.
        [[nodiscard]] std::vector<TextureHandle> texturesOf(const BindGroupHandle group)
        {
            const BindGroupDescription description = groupDescription(group);
            std::vector<TextureHandle> textures;
            for (size_t i = 0; i < description.entries.size(); ++i)
            {
                EXPECT_EQ(description.entries[i].binding, i);
                if (i == 0)
                {
                    EXPECT_TRUE(std::holds_alternative<SamplerHandle>(description.entries[i].resource));
                }
                else
                {
                    textures.push_back(std::get<TextureHandle>(description.entries[i].resource));
                }
            }
            return textures;
        }

        [[nodiscard]] GraphicsPipelineDescription pipelineDescription(const PipelineHandle pipeline)
        {
            const auto found = std::ranges::find(forwarding.createdPipelines, pipeline);
            EXPECT_NE(found, forwarding.createdPipelines.end());
            if (found == forwarding.createdPipelines.end())
            {
                return {};
            }
            return forwarding.pipelineDescriptions.at(
                static_cast<size_t>(found - forwarding.createdPipelines.begin()));
        }

        // The 12 floats of the material's parameter block, as they were last written to its place in the storage.
        [[nodiscard]] std::array<float, 12> parametersOf(const MaterialHandle material)
        {
            std::array<float, 12> parameters{};
            const MaterialBinding *const binding =
                renderer->materials().find(material, renderer->stageList("Scene").value());
            EXPECT_NE(binding, nullptr);
            if (binding == nullptr)
            {
                return parameters;
            }
            const auto range = std::get<BufferRange>(groupDescription(binding->group).entries.at(0).resource);
            bool found = false;
            for (size_t i = 0; i < forwarding.bufferWrites.size(); ++i)
            {
                if (forwarding.bufferWriteOffsets[i] == range.offset &&
                    forwarding.bufferWrites[i].size() == sizeof(parameters))
                {
                    std::memcpy(parameters.data(), forwarding.bufferWrites[i].data(), sizeof(parameters));
                    found = true;
                }
            }
            EXPECT_TRUE(found);
            return parameters;
        }

        // Nothing the scene made is live. `pages` is the pages of parameter storage the material store keeps, and
        // `spriteGroups` the groups the renderer keeps for the textures it has drawn the scene's sprites with.
        void expectNothingLive(const size_t pages, const size_t spriteGroups = 0)
        {
            EXPECT_EQ(renderer->materials().size(), 0u);
            EXPECT_EQ(device.liveBindGroups(), groupsBefore + spriteGroups);
            EXPECT_EQ(device.liveTextures(), texturesBefore);
            EXPECT_EQ(device.liveSamplers(), samplersBefore);
            EXPECT_EQ(device.livePipelines(), pipelinesBefore);
            EXPECT_EQ(device.liveShaders(), shadersBefore);
            EXPECT_EQ(device.liveBuffers(), buffersBefore + pages);
        }

        // Creates the scene expecting it to fail, then destroys it.
        void failToCreateAndDestroy(const ngen::ErrorCode code, const size_t pages)
        {
            const auto created = scene->create(forwarding, *renderer);
            ASSERT_FALSE(created.has_value());
            EXPECT_EQ(created.error().code, code);
            scene->destroy();
            ASSERT_NO_FATAL_FAILURE(finishFrames());
            expectNothingLive(pages);
        }
    };
} // namespace

TEST(PostEffectsConfiguration, IsTheDefaultStagesWithTheSceneAndEffectLists)
{
    const RendererConfiguration configuration = example::postEffectsConfiguration();
    const std::vector<StageDescription> defaults = defaultStages();
    ASSERT_EQ(configuration.stages.size(), defaults.size());
    for (size_t i = 0; i < defaults.size(); ++i)
    {
        EXPECT_EQ(configuration.stages[i].name, defaults[i].name);
        EXPECT_FALSE(configuration.stages[i].depth);
    }
    EXPECT_EQ(configuration.clearColor, RendererConfiguration{}.clearColor);
    ASSERT_EQ(configuration.textureLists.size(), 2u);

    const TextureStageList &sceneList = configuration.textureLists[0];
    EXPECT_EQ(sceneList.name, "Scene");
    EXPECT_EQ(sceneList.target, (TextureTarget{TextureFormat::R16G16B16A16Float, 4}));
    ASSERT_EQ(sceneList.stages.size(), 1u);
    EXPECT_EQ(sceneList.stages[0].name, "Opaque");
    EXPECT_TRUE(sceneList.stages[0].depth);
    EXPECT_EQ(sceneList.clearColor, (std::array{0.01f, 0.01f, 0.02f, 1.0f}));

    const TextureStageList &effectList = configuration.textureLists[1];
    EXPECT_EQ(effectList.name, "Effect");
    EXPECT_EQ(effectList.target, (TextureTarget{TextureFormat::R16G16B16A16Float, 1}));
    ASSERT_EQ(effectList.stages.size(), 1u);
    EXPECT_EQ(effectList.stages[0].name, "Effect");
    EXPECT_FALSE(effectList.stages[0].depth);
}

TEST_F(PostEffectsScene, AFrameDrawsTheSceneTheBrightPassTheTwoBlursThenTheWindow)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const std::vector<Pass> passes = render(drawnFrame());
    ASSERT_EQ(passes.size(), 6u);

    const TextureHandle sceneTexture = passes[0].begin.target.texture;
    ASSERT_TRUE(passes[0].begin.depth.has_value());
    const TextureHandle sceneDepth = passes[0].begin.depth->texture;
    const TextureHandle bloomA = passes[1].begin.target.texture;
    const TextureHandle bloomB = passes[2].begin.target.texture;

    const auto expectTexture = [this](const TextureHandle texture, const uint32_t width, const uint32_t height,
                                      const TextureFormat format, const uint32_t samples) {
        const TextureDescription description = descriptionOf(texture);
        EXPECT_EQ(description.width, width);
        EXPECT_EQ(description.height, height);
        EXPECT_EQ(description.format, format);
        EXPECT_EQ(description.sampleCount, samples);
        EXPECT_TRUE(description.renderTarget);
    };
    expectTexture(sceneTexture, 640, 480, TextureFormat::R16G16B16A16Float, 4);
    expectTexture(sceneDepth, 640, 480, TextureFormat::Depth, 4);
    expectTexture(bloomA, 320, 240, TextureFormat::R16G16B16A16Float, 1);
    expectTexture(bloomB, 320, 240, TextureFormat::R16G16B16A16Float, 1);
    EXPECT_NE(bloomA, bloomB);
    EXPECT_EQ(passes[0].indexCounts, (std::vector<uint32_t>{36, 36, 36, 36, 36}));
    EXPECT_TRUE(passes[0].draws.empty());

    EXPECT_EQ(passes[3].begin.target.texture, bloomA);
    EXPECT_EQ(passes[4].begin.target.texture, TextureHandle{});
    EXPECT_EQ(passes[5].begin.target.texture, TextureHandle{});
    for (size_t i = 1; i < 5; ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_FALSE(passes[i].begin.depth.has_value());
        EXPECT_TRUE(passes[i].indexCounts.empty());
        ASSERT_EQ(passes[i].draws.size(), 1u);
        EXPECT_EQ(passes[i].draws[0], (DrawCommand{3, 1, 0, 0}));
        ASSERT_EQ(passes[i].materialGroups.size(), 1u);
        ASSERT_EQ(passes[i].pushConstants.size(), 1u);
    }
    // The three sprites, in as many batches as they need.
    uint32_t sprites = 0;
    for (const DrawCommand &draw : passes[5].draws)
    {
        EXPECT_EQ(draw.vertexCount, 4u);
        sprites += draw.instanceCount;
    }
    EXPECT_EQ(sprites, 3u);

    // What each effect reads, none of them its own target.
    EXPECT_EQ(texturesOf(passes[1].materialGroups[0]), std::vector{sceneTexture});
    EXPECT_EQ(texturesOf(passes[2].materialGroups[0]), std::vector{bloomA});
    EXPECT_EQ(texturesOf(passes[3].materialGroups[0]), std::vector{bloomB});
    EXPECT_EQ(texturesOf(passes[4].materialGroups[0]), (std::vector{sceneTexture, bloomA}));

    // The threshold; the steps of 1.5 texels across and down; the exposure and the bloom's strength.
    EXPECT_EQ(floatsOf(passes[1].pushConstants[0]), (std::array{1.0f, 0.0f, 0.0f, 0.0f}));
    EXPECT_EQ(floatsOf(passes[2].pushConstants[0]), (std::array{1.5f / 320, 0.0f, 0.0f, 0.0f}));
    EXPECT_EQ(floatsOf(passes[3].pushConstants[0]), (std::array{0.0f, 1.5f / 240, 0.0f, 0.0f}));
    EXPECT_EQ(floatsOf(passes[4].pushConstants[0]), (std::array{1.0f, 0.6f, 0.0f, 0.0f}));

    const std::array<const char *, 4> entries = {"brightMain", "blurMain", "blurMain", "toneMapMain"};
    for (size_t i = 1; i < 5; ++i)
    {
        SCOPED_TRACE(i);
        ASSERT_EQ(passes[i].pipelines.size(), 1u);
        const GraphicsPipelineDescription pipeline = pipelineDescription(passes[i].pipelines[0]);
        EXPECT_EQ(pipeline.vertex.entryPoint, "vertexMain");
        EXPECT_EQ(pipeline.fragment.entryPoint, entries[i - 1]);
        const PipelineTarget target = i == 4 ? PipelineTarget{SwapChainTarget{}}
                                             : PipelineTarget{TextureTarget{TextureFormat::R16G16B16A16Float, 1}};
        EXPECT_EQ(pipeline.targets, std::vector{target});
        EXPECT_EQ(pipeline.blend, BlendMode::Opaque);
        EXPECT_EQ(pipeline.cull, CullMode::None);
        EXPECT_EQ(pipeline.depth, DepthState{});
        EXPECT_TRUE(pipeline.bindings.empty());
        EXPECT_EQ(pipeline.pushConstantSize, 16u);

        const BindGroupDescription group = groupDescription(passes[i].materialGroups[0]);
        const auto sampler = std::get<SamplerHandle>(group.entries.at(0).resource);
        EXPECT_EQ(sampler, std::get<SamplerHandle>(
                               groupDescription(passes[1].materialGroups[0]).entries.at(0).resource));
    }
    // The effects' sampler is made before the sprites'.
    ASSERT_EQ(forwarding.samplerDescriptions.size(), 2u);
    const SamplerDescription &sampler = forwarding.samplerDescriptions[0];
    EXPECT_EQ(sampler.minFilter, Filter::Linear);
    EXPECT_EQ(sampler.magFilter, Filter::Linear);
    EXPECT_EQ(sampler.addressU, AddressMode::ClampToEdge);
    EXPECT_EQ(sampler.addressV, AddressMode::ClampToEdge);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(PostEffectsScene, TheSceneActionHasFiveCubesInARowUnderOneWhiteLight)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_EQ(frame.actions().size(), 4u);
    const RenderToTextureAction &action = frame.actions()[0];
    const StageListId sceneList = renderer->stageList("Scene").value();
    const StageId opaque = renderer->stage("Opaque", sceneList).value();
    EXPECT_EQ(action.stageList, sceneList);

    ASSERT_EQ(action.list.cameras().size(), 1u);
    EXPECT_EQ(action.list.cameras()[0].stage, opaque);
    EXPECT_EQ(action.list.cameras()[0].camera.view, (Matrix4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -5, 1}));
    EXPECT_EQ(action.list.cameras()[0].camera.projection, example::makeProjection({640, 480}));
    EXPECT_EQ(action.list.ambient(), (std::array{0.05f, 0.05f, 0.05f}));
    ASSERT_EQ(action.list.lights().size(), 1u);
    const auto *const light = std::get_if<DirectionalLight>(&action.list.lights()[0]);
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->direction, (std::array{-0.4f, -1.0f, -0.6f}));
    EXPECT_EQ(light->color, (std::array{1.0f, 1.0f, 1.0f}));
    EXPECT_EQ(light->intensity, 3.0f);

    ASSERT_EQ(action.list.meshes().size(), 5u);
    EXPECT_TRUE(action.list.sprites().empty());
    EXPECT_TRUE(action.list.items().empty());
    for (const MeshItem &item : action.list.meshes())
    {
        EXPECT_EQ(item.stage, opaque);
        EXPECT_EQ(item.indexCount, 36u);
        EXPECT_EQ(item.indexBuffer.type, IndexType::Uint32);
        EXPECT_EQ(item.lights.count, 1u);
        EXPECT_EQ(item.lights.indices[0], 0u);
        EXPECT_FALSE(item.vertexBuffer.buffer.isNull());
        EXPECT_EQ(item.vertexBuffer.buffer, action.list.meshes()[0].vertexBuffer.buffer);
        EXPECT_EQ(item.indexBuffer.buffer, action.list.meshes()[0].indexBuffer.buffer);
    }
    // The shared cube.
    const auto vertices = example::cubeVertices();
    const auto indices = example::cubeIndices();
    ASSERT_GE(forwarding.bufferWrites.size(), 2u);
    ASSERT_EQ(forwarding.bufferWrites[0].size(), sizeof(vertices));
    EXPECT_EQ(std::memcmp(forwarding.bufferWrites[0].data(), vertices.data(), sizeof(vertices)), 0);
    ASSERT_EQ(forwarding.bufferWrites[1].size(), sizeof(indices));
    EXPECT_EQ(std::memcmp(forwarding.bufferWrites[1].data(), indices.data(), sizeof(indices)), 0);

    // The main list draws the tone mapping in PostProcess and the sprites in UI, and no mesh.
    EXPECT_TRUE(frame.list.meshes().empty());
    ASSERT_EQ(frame.list.items().size(), 1u);
    EXPECT_EQ(frame.list.items()[0].stage, renderer->stage("PostProcess").value());
    ASSERT_EQ(frame.list.sprites().size(), 3u);
    for (const Sprite &sprite : frame.list.sprites())
    {
        EXPECT_EQ(sprite.stage, renderer->stage("UI").value());
    }
    const StageListId effectList = renderer->stageList("Effect").value();
    for (size_t i = 1; i < frame.actions().size(); ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(frame.actions()[i].stageList, effectList);
        EXPECT_TRUE(frame.actions()[i].depth.isNull());
        ASSERT_EQ(frame.actions()[i].list.items().size(), 1u);
        EXPECT_EQ(frame.actions()[i].list.items()[0].stage, renderer->stage("Effect", effectList).value());
    }
}

// The scene's clock starts somewhere inside create and is read somewhere inside draw, which bounds the elapsed time.
TEST_F(PostEffectsScene, EachCubeIsPlacedTiltedTurnedByTimeAndItsPlaceAndScaled)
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
    ASSERT_EQ(frame.actions().size(), 4u);
    ASSERT_EQ(frame.actions()[0].list.meshes().size(), 5u);

    const float shortest = static_cast<float>(beforeDraw - afterCreate) * 1e-9f;
    const float longest = static_cast<float>(afterDraw - beforeCreate) * 1e-9f;
    for (size_t i = 0; i < 5; ++i)
    {
        SCOPED_TRACE(i);
        const Matrix4 &world = frame.actions()[0].list.meshes()[i].world;
        // The first column is 0.6 * (cos a, sin 0.5 sin a, -cos 0.5 sin a) for a turn of a about Y.
        const float angle = std::atan2(world[1] / std::sin(0.5f), world[0]);
        const float turned = angle - 0.4f * static_cast<float>(i);
        EXPECT_GE(turned, 0.6f * shortest - 1e-5f);
        EXPECT_LE(turned, 0.6f * longest + 1e-5f);
        const Matrix4 expected = example::multiply(
            example::translation({(static_cast<float>(i) - 2.0f) * 1.1f, 0, 0}),
            example::multiply(example::rotationX(0.5f),
                              example::multiply(example::rotationY(angle), example::scaling({0.6f, 0.6f, 0.6f}))));
        for (size_t element = 0; element < expected.size(); ++element)
        {
            EXPECT_NEAR(world[element], expected[element], 1e-5f) << element;
        }
    }
}

TEST_F(PostEffectsScene, TheCubesMaterialsAreOneStandardMaterialAndFourInstancesDrawnInSceneAlone)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_EQ(frame.actions().size(), 4u);
    const auto meshes = frame.actions()[0].list.meshes();
    ASSERT_EQ(meshes.size(), 5u);
    EXPECT_EQ(renderer->materials().size(), 5u);

    const StageListId sceneList = renderer->stageList("Scene").value();
    const std::array<float, 12> grey = {0.5f, 0.5f, 0.5f, 1, 0.4f, 0, 0, 0, 0, 0, 0, 0};
    const std::array<std::array<float, 12>, 5> expected = {{
        grey,
        {0.05f, 0.05f, 0.05f, 1, 0.6f, 0, 0, 0, 1, 0.35f, 0.05f, 6},
        grey,
        {0.05f, 0.05f, 0.05f, 1, 0.6f, 0, 0, 0, 0.1f, 0.4f, 1, 6},
        grey,
    }};
    PipelineHandle pipeline;
    for (size_t i = 0; i < meshes.size(); ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(parametersOf(meshes[i].material), expected[i]);
        EXPECT_EQ(renderer->materials().find(meshes[i].material), nullptr);
        EXPECT_EQ(renderer->materials().find(meshes[i].material, renderer->stageList("Effect").value()), nullptr);
        const MaterialBinding *const binding = renderer->materials().find(meshes[i].material, sceneList);
        ASSERT_NE(binding, nullptr);
        // An instance shares its base's pipeline, so all five sharing one says they are one material and instances.
        if (i == 0)
        {
            pipeline = binding->pipeline;
        }
        EXPECT_EQ(binding->pipeline, pipeline);
        for (size_t other = 0; other < i; ++other)
        {
            EXPECT_NE(meshes[i].material, meshes[other].material);
        }
    }
    const GraphicsPipelineDescription description = pipelineDescription(pipeline);
    EXPECT_EQ(description.targets,
              (std::vector<PipelineTarget>{TextureTarget{TextureFormat::R16G16B16A16Float, 4}}));
    EXPECT_EQ(description.cull, CullMode::Back);
    EXPECT_TRUE(description.depth.test);
}

TEST_F(PostEffectsScene, TheSizedTexturesAreRemadeOnlyWhenTheSizeChanges)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    // The sprites' two, and none of the sized ones or their groups.
    EXPECT_EQ(forwarding.createdTextures.size(), 2u);
    EXPECT_EQ(forwarding.bindGroupsCreated, 5u);

    const example::SceneFrame first = drawnFrame();
    EXPECT_EQ(forwarding.createdTextures.size(), 6u);
    EXPECT_EQ(forwarding.bindGroupsCreated, 9u); // the materials' five and the effects' four
    // Noted before rendering, which makes groups of the renderer's own.
    const std::vector<uint32_t> textureSlots = lastFourSlots(forwarding.createdTextures);
    const std::vector<uint32_t> groupSlots = lastFourSlots(forwarding.createdBindGroups);
    (void)render(first);
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    const size_t texturesDrawing = device.liveTextures();

    const example::SceneFrame small = drawnFrame({641, 0});
    ASSERT_EQ(small.actions().size(), 4u);
    EXPECT_EQ(forwarding.createdTextures.size(), 10u);
    // The old textures and groups were destroyed before the new ones were made.
    EXPECT_EQ(lastFourSlots(forwarding.createdTextures), textureSlots);
    EXPECT_EQ(lastFourSlots(forwarding.createdBindGroups), groupSlots);
    EXPECT_EQ(descriptionOf(small.actions()[0].color).width, 641u);
    EXPECT_EQ(descriptionOf(small.actions()[0].color).height, 1u);
    EXPECT_EQ(descriptionOf(small.actions()[0].depth).width, 641u);
    EXPECT_EQ(descriptionOf(small.actions()[0].depth).height, 1u);
    for (size_t i = 1; i < 4; ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(descriptionOf(small.actions()[i].color).width, 321u);
        EXPECT_EQ(descriptionOf(small.actions()[i].color).height, 1u);
    }
    EXPECT_EQ(floatsOf(pushedBytes(small.actions()[2].list.items()[0])), (std::array{1.5f / 321, 0.0f, 0.0f, 0.0f}));
    EXPECT_EQ(floatsOf(pushedBytes(small.actions()[3].list.items()[0])), (std::array{0.0f, 1.5f, 0.0f, 0.0f}));
    EXPECT_EQ(small.actions()[0].list.cameras()[0].camera.projection, example::makeProjection({641, 1}));
    (void)render(small);
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    EXPECT_EQ(device.liveTextures(), texturesDrawing);

    const size_t textures = forwarding.createdTextures.size();
    const size_t groups = forwarding.bindGroupsCreated;
    const example::SceneFrame again = drawnFrame({641, 0});
    EXPECT_EQ(forwarding.createdTextures.size(), textures);
    EXPECT_EQ(forwarding.bindGroupsCreated, groups);
    ASSERT_EQ(again.actions().size(), 4u);
    EXPECT_EQ(again.actions()[0].color, small.actions()[0].color);

    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1, 2);
}

TEST_F(PostEffectsScene, ASideAboveTheLargestTextureIsTakenAsTheLargest)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame({5000, 4097});
    ASSERT_EQ(frame.actions().size(), 4u);
    EXPECT_EQ(descriptionOf(frame.actions()[0].color).width, 4096u);
    EXPECT_EQ(descriptionOf(frame.actions()[0].color).height, 4096u);
    EXPECT_EQ(descriptionOf(frame.actions()[1].color).width, 2048u);
    EXPECT_EQ(descriptionOf(frame.actions()[1].color).height, 2048u);
}

TEST_F(PostEffectsScene, ADrawThatFailsReturnsItsErrorAndTheNextMakesEverything)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    // The third of the four groups fails.
    forwarding.bindGroupsAllowed = forwarding.bindGroupsCreated + 2;
    example::SceneFrame failed;
    const auto drawn = scene->draw(failed, {640, 480});
    ASSERT_FALSE(drawn.has_value());
    EXPECT_EQ(drawn.error().code, ngen::ErrorCode::DeviceLost);

    forwarding.bindGroupsAllowed = SIZE_MAX;
    const std::vector<Pass> passes = render(drawnFrame());
    EXPECT_EQ(passes.size(), 6u);
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1, 2);
}

// Each of the four effects takes 16 bytes of push constants: the third bloom draw does not fit in 32, the tone
// mapping's in 48.
TEST_F(PostEffectsScene, ADrawReturnsTheErrorOfPushConstantsThatDoNotFitTheBudget)
{
    for (const uint32_t bytes : {32u, 48u})
    {
        SCOPED_TRACE(bytes);
        RendererConfiguration configuration = example::postEffectsConfiguration();
        configuration.budget.pushConstantBytes = bytes;
        ASSERT_NO_FATAL_FAILURE(createRenderer(configuration));
        ASSERT_NO_FATAL_FAILURE(createScene());

        example::SceneFrame frame;
        const auto drawn = scene->draw(frame, {640, 480});

        ASSERT_FALSE(drawn.has_value());
        EXPECT_EQ(drawn.error().code, ngen::ErrorCode::InvalidArgument);
    }
}

TEST_F(PostEffectsScene, DestroyAfterAFailedDrawLeavesNothing)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    forwarding.bindGroupsAllowed = forwarding.bindGroupsCreated + 2;
    example::SceneFrame failed;
    ASSERT_FALSE(scene->draw(failed, {640, 480}).has_value());
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1);
}

// The new set's textures are made, then its first group fails, with the old set there to be replaced.
TEST_F(PostEffectsScene, AResizeDestroysWhatItReplacesBeforeMakingTheNewSetEvenWhenThatFails)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_EQ(frame.actions().size(), 4u);
    // Scene, its depth, Bloom A and Bloom B.
    const std::array<TextureHandle, 4> replaced = {frame.actions()[0].color, frame.actions()[0].depth,
                                                   frame.actions()[1].color, frame.actions()[2].color};
    (void)render(frame);

    forwarding.bindGroupsAllowed = forwarding.bindGroupsCreated;
    example::SceneFrame failed;
    const auto drawn = scene->draw(failed, {641, 480});
    ASSERT_FALSE(drawn.has_value());
    EXPECT_EQ(drawn.error().code, ngen::ErrorCode::DeviceLost);
    for (const TextureHandle texture : replaced)
    {
        EXPECT_FALSE(device.textureDescription(texture).has_value());
    }
    // And destroyed before the new set's textures were made, not merely before the draw returned.
    EXPECT_EQ(lastFourSlots(forwarding.createdTextures), sortedSlots(std::span<const TextureHandle>(replaced)));

    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1, 2);
}

TEST_F(PostEffectsScene, DestroyTakesTheSpritesFirstAndCanBeRepeated)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    (void)render(drawnFrame());
    forwarding.destroyed.clear();
    scene->destroy();
    ASSERT_GE(forwarding.destroyed.size(), 3u);
    EXPECT_EQ((std::vector(forwarding.destroyed.begin(), forwarding.destroyed.begin() + 3)),
              (std::vector{Destroyed::Sampler, Destroyed::Texture, Destroyed::Texture}));
    const size_t calls = forwarding.destroyed.size();
    scene->destroy();
    EXPECT_EQ(forwarding.destroyed.size(), calls);
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    expectNothingLive(1, 2);
}

TEST_F(PostEffectsScene, CreateFailsWithoutTheTextureStageLists)
{
    ASSERT_NO_FATAL_FAILURE(createRenderer(RendererConfiguration{}));
    failToCreateAndDestroy(ngen::ErrorCode::Internal, 0);
}

TEST_F(PostEffectsScene, DestroyCleansUpAfterACreateThatFailedAtTheIndexBuffer)
{
    forwarding.buffersAllowed = 1;
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 0);
}

TEST_F(PostEffectsScene, DestroyCleansUpAfterACreateThatFailedAtTheToneMappingPipeline)
{
    forwarding.pipelinesAllowed = forwarding.createdPipelines.size() + 2;
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 0);
}

TEST_F(PostEffectsScene, DestroyCleansUpAfterACreateThatFailedAtAnInstance)
{
    forwarding.bindGroupsAllowed = 2;
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 1);
}

// Everything of the scene's own is made before the sprites look up their stage.
TEST_F(PostEffectsScene, DestroyCleansUpAfterACreateThatFailedAtTheSprites)
{
    RendererConfiguration configuration = example::postEffectsConfiguration();
    std::erase_if(configuration.stages, [](const StageDescription &stage) { return stage.name == "UI"; });
    ASSERT_NO_FATAL_FAILURE(createRenderer(configuration));
    failToCreateAndDestroy(ngen::ErrorCode::Internal, 1);
}
