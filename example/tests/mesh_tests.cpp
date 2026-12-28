// Spec: example-mesh. Behaviour changes go through it.
// The mesh example without a GPU: its scene on the fake device.
#include "mesh.h"

#include "../support/geometry.h"
#include "../support/projection.h"
#include "../support/scene.h"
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
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::Destroyed;

namespace
{
    constexpr uint32_t kSpotsWidth = 192;
    constexpr uint32_t kSpotsHeight = 128;

    class MeshScene : public example::tests::SceneFixture<example::Mesh>
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(createRenderer(example::meshConfiguration()));
        }

        // Makes a renderer of that configuration and a scene, and notes what is live before the scene is created.
        void createRenderer(const RendererConfiguration &configuration)
        {
            scene.reset();
            renderer.reset();
            ASSERT_NO_FATAL_FAILURE(makeRenderer(configuration));
            // Frees what an earlier renderer left for the frames to finish with.
            ASSERT_NO_FATAL_FAILURE(finishFrames());
            makeScene(NGEN_TEST_MESH_MATERIAL_PATH);
        }

        // Renders what the scene draws, actions and all.
        void renderFrame()
        {
            const example::SceneFrame frame = drawnFrame();
            const auto rendered = renderer->render(frame.list, frame.actions());
            ASSERT_TRUE(rendered.has_value()) << rendered.error().message;
            EXPECT_EQ(*rendered, FrameResult::Presented);
        }

        // Nothing the scene made is live. `pages` is the pages of parameter storage the material store keeps.
        void expectNothingLive(const size_t pages)
        {
            EXPECT_EQ(renderer->materials().size(), 0u);
            EXPECT_EQ(device.liveBindGroups(), groupsBefore);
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

        // The die's vertices as written to its buffer, 14 floats each: position, normal, tangent, uv0, uv1.
        [[nodiscard]] std::array<std::array<float, 14>, 24> writtenVertices()
        {
            std::array<std::array<float, 14>, 24> vertices{};
            EXPECT_FALSE(forwarding.bufferWrites.empty());
            if (!forwarding.bufferWrites.empty())
            {
                EXPECT_EQ(forwarding.bufferWrites[0].size(), sizeof(vertices));
                std::memcpy(vertices.data(), forwarding.bufferWrites[0].data(),
                            std::min(forwarding.bufferWrites[0].size(), sizeof(vertices)));
            }
            return vertices;
        }
    };
} // namespace

TEST(MeshConfiguration, IsTheOpaqueDepthConfigurationWithTheDieViewList)
{
    const RendererConfiguration configuration = example::meshConfiguration();
    const RendererConfiguration base = example::opaqueDepthConfiguration();
    ASSERT_EQ(configuration.stages.size(), base.stages.size());
    for (size_t i = 0; i < base.stages.size(); ++i)
    {
        EXPECT_EQ(configuration.stages[i].name, base.stages[i].name);
        EXPECT_EQ(configuration.stages[i].depth, base.stages[i].depth);
    }
    EXPECT_EQ(configuration.clearColor, base.clearColor);
    ASSERT_EQ(configuration.textureLists.size(), 1u);
    const TextureStageList &view = configuration.textureLists[0];
    EXPECT_EQ(view.name, "Die view");
    EXPECT_EQ(view.target, (TextureTarget{TextureFormat::R8G8B8A8Unorm, 4}));
    ASSERT_EQ(view.stages.size(), 1u);
    EXPECT_EQ(view.stages[0].name, "Opaque");
    EXPECT_TRUE(view.stages[0].depth);
    EXPECT_EQ(view.clearColor, (std::array{0.15f, 0.15f, 0.2f, 1.0f}));
}

TEST_F(MeshScene, TheVertexBufferIsTheSharedCubeWithASecondUvSetOfStride56)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_GE(forwarding.bufferWrites.size(), 2u);
    ASSERT_EQ(forwarding.bufferWrites[0].size(), 24 * 56u);
    const auto vertices = writtenVertices();
    const auto cube = example::cubeVertices();
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(std::memcmp(vertices[i].data(), &cube[i], sizeof(cube[i])), 0);
    }
    const auto indices = example::cubeIndices();
    ASSERT_EQ(forwarding.bufferWrites[1].size(), sizeof(indices));
    EXPECT_EQ(std::memcmp(forwarding.bufferWrites[1].data(), indices.data(), sizeof(indices)), 0);
}

TEST_F(MeshScene, EachFacesUv1IsTheCellOfItsNumber)
{
    // A face's outward normal, and the cell of its number: opposite faces add up to 7.
    struct Face
    {
        std::array<float, 3> normal;
        float column;
        float row;
    };
    const std::array<Face, 6> faces = {{
        {{1, 0, 0}, 0, 0},  // 1
        {{-1, 0, 0}, 2, 1}, // 6
        {{0, 1, 0}, 1, 0},  // 2
        {{0, -1, 0}, 1, 1}, // 5
        {{0, 0, 1}, 2, 0},  // 3
        {{0, 0, -1}, 0, 1}, // 4
    }};
    ASSERT_NO_FATAL_FAILURE(createScene());
    const auto vertices = writtenVertices();
    for (const Face &face : faces)
    {
        SCOPED_TRACE(::testing::Message() << face.normal[0] << ", " << face.normal[1] << ", " << face.normal[2]);
        size_t corners = 0;
        for (const auto &vertex : vertices)
        {
            if (std::array{vertex[3], vertex[4], vertex[5]} != face.normal)
            {
                continue;
            }
            ++corners;
            EXPECT_FLOAT_EQ(vertex[12], (face.column + vertex[10]) / 3);
            EXPECT_FLOAT_EQ(vertex[13], (face.row + vertex[11]) / 2);
        }
        EXPECT_EQ(corners, 4u);
    }
}

TEST_F(MeshScene, TheSpotsTextureHasEachNumbersSpotsInItsCell)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_FALSE(forwarding.textureDescriptions.empty());
    ASSERT_FALSE(forwarding.textureWrites.empty());
    // The spots' texture is made before the sprites'.
    const TextureDescription &description = forwarding.textureDescriptions[0];
    EXPECT_EQ(description.width, kSpotsWidth);
    EXPECT_EQ(description.height, kSpotsHeight);
    EXPECT_EQ(description.format, TextureFormat::R8G8B8A8Unorm);
    const auto &pixels = forwarding.textureWrites[0];
    ASSERT_EQ(pixels.size(), kSpotsWidth * kSpotsHeight * 4u);

    // The spots' centres in each cell, from 16, 32 and 48 texels across and down it.
    const std::array<std::vector<std::pair<int, int>>, 6> cells = {{
        {{32, 32}},
        {{16, 16}, {48, 48}},
        {{16, 16}, {32, 32}, {48, 48}},
        {{16, 16}, {48, 16}, {16, 48}, {48, 48}},
        {{16, 16}, {48, 16}, {32, 32}, {16, 48}, {48, 48}},
        {{16, 16}, {16, 32}, {16, 48}, {48, 16}, {48, 32}, {48, 48}},
    }};
    for (uint32_t y = 0; y < kSpotsHeight; ++y)
    {
        for (uint32_t x = 0; x < kSpotsWidth; ++x)
        {
            const float centreX = static_cast<float>(x % 64) + 0.5f;
            const float centreY = static_cast<float>(y % 64) + 0.5f;
            const bool white = std::ranges::any_of(cells[y / 64 * 3 + x / 64], [&](const auto &spot) {
                return std::hypot(centreX - spot.first, centreY - spot.second) <= 7;
            });
            const std::byte value{static_cast<unsigned char>(white ? 255 : 0)};
            const size_t texel = (size_t{y} * kSpotsWidth + x) * 4;
            ASSERT_EQ(pixels[texel], value) << x << ", " << y;
            ASSERT_EQ(pixels[texel + 1], value) << x << ", " << y;
            ASSERT_EQ(pixels[texel + 2], value) << x << ", " << y;
            ASSERT_EQ(pixels[texel + 3], std::byte{255}) << x << ", " << y;
        }
    }
}

TEST_F(MeshScene, TheDiesMaterialHasItsValuesTextureSamplerAndTwoUvSets)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const RenderList list = drawnFrame().list;
    ASSERT_EQ(list.meshes().size(), 1u);
    // It is drawn in the main stage list and in "Die view".
    for (const StageListId stageList : {StageListId{}, renderer->stageList("Die view").value()})
    {
        SCOPED_TRACE(stageList.index);
        const MaterialBinding *const binding = renderer->materials().find(list.meshes()[0].material, stageList);
        ASSERT_NE(binding, nullptr);
        EXPECT_EQ(binding->vertexLayout, VertexLayout::TwoUvSets);
    }

    // The die's two buffers are written first, then its material's parameters.
    ASSERT_GE(forwarding.bufferWrites.size(), 3u);
    std::array<float, 16> parameters{};
    ASSERT_EQ(forwarding.bufferWrites[2].size(), sizeof(parameters));
    std::memcpy(parameters.data(), forwarding.bufferWrites[2].data(), sizeof(parameters));
    EXPECT_EQ(parameters, (std::array<float, 16>{0.06f, 0.08f, 0.2f, 1, 0.4f, 0, 2.4f, 1, //
                                                 0.4f, 0.8f, 1, 0, 0.25f, 0.2f, 0.1f, 4}));

    ASSERT_EQ(forwarding.bindGroupDescriptions.size(), 1u);
    const auto &entries = forwarding.bindGroupDescriptions[0].entries;
    ASSERT_EQ(entries.size(), 3u);
    ASSERT_FALSE(forwarding.createdTextures.empty());
    EXPECT_EQ(std::get<TextureHandle>(entries[1].resource), forwarding.createdTextures[0]);
    EXPECT_TRUE(std::holds_alternative<SamplerHandle>(entries[2].resource));
    // The spots' sampler is made before the sprites'.
    ASSERT_EQ(forwarding.samplerDescriptions.size(), 2u);
    const SamplerDescription &sampler = forwarding.samplerDescriptions[0];
    EXPECT_EQ(sampler.minFilter, Filter::Linear);
    EXPECT_EQ(sampler.magFilter, Filter::Linear);
    EXPECT_EQ(sampler.addressU, AddressMode::ClampToEdge);
    EXPECT_EQ(sampler.addressV, AddressMode::ClampToEdge);

    ASSERT_TRUE(forwarding.lastPipeline.has_value());
    EXPECT_EQ(forwarding.lastPipeline->cull, CullMode::Back);
    EXPECT_EQ(forwarding.lastPipeline->frontFace, FrontFace::CounterClockwise);
}

TEST_F(MeshScene, AFrameDrawsTheTurningDieAsBeforeWithTheSpritesOverIt)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    const RenderList &list = frame.list;

    ASSERT_EQ(list.cameras().size(), 1u);
    EXPECT_EQ(list.cameras()[0].stage, renderer->stage("Opaque").value());
    EXPECT_EQ(list.cameras()[0].camera.view, (Matrix4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -3, 1}));
    EXPECT_EQ(list.ambient(), (std::array{0.05f, 0.05f, 0.05f}));
    ASSERT_EQ(list.lights().size(), 1u);
    const auto *const light = std::get_if<DirectionalLight>(&list.lights()[0]);
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->direction, (std::array{-0.4f, -1.0f, -0.6f}));
    EXPECT_EQ(light->color, (std::array{1.0f, 1.0f, 1.0f}));
    EXPECT_EQ(light->intensity, 3.0f);
    ASSERT_EQ(list.meshes().size(), 1u);
    const MeshItem &item = list.meshes()[0];
    EXPECT_EQ(item.vertexLayout, VertexLayout::TwoUvSets);
    EXPECT_EQ(item.indexCount, 36u);
    EXPECT_EQ(item.indexBuffer.type, IndexType::Uint32);
    EXPECT_EQ(item.lights.count, 1u);

    // The sprites example's three sprites, then the view's.
    ASSERT_EQ(list.sprites().size(), 4u);
    EXPECT_EQ(list.sprites()[0].position, (std::array{64.0f, 64.0f}));
    EXPECT_EQ(list.sprites()[1].position, (std::array{32.0f, 32.0f}));
    EXPECT_EQ(list.sprites()[2].position, (std::array{480.0f, 32.0f}));
    const Sprite &view = list.sprites()[3];
    EXPECT_EQ(view.stage, renderer->stage("UI").value());
    EXPECT_EQ(view.layer, 2);
    EXPECT_EQ(view.position, (std::array{416.0f, 256.0f}));
    EXPECT_EQ(view.size, (std::array{192.0f, 192.0f}));
    EXPECT_EQ(view.uv, (std::array{0.0f, 0.0f, 1.0f, 1.0f}));
    EXPECT_EQ(view.tint, (std::array{1.0f, 1.0f, 1.0f, 1.0f}));
    ASSERT_EQ(frame.actions().size(), 1u);
    EXPECT_EQ(view.texture, frame.actions()[0].color);
    // The spots' sampler, which the die's material holds.
    const auto &entries = forwarding.bindGroupDescriptions.at(0).entries;
    EXPECT_EQ(view.sampler, std::get<SamplerHandle>(entries.at(2).resource));

    ASSERT_NO_FATAL_FAILURE(renderFrame());
}

TEST_F(MeshScene, AFramesActionDrawsTheSameDieFromTheSideIntoTheViewsTextures)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();

    ASSERT_EQ(frame.actions().size(), 1u);
    const RenderToTextureAction &action = frame.actions()[0];
    const StageListId viewList = renderer->stageList("Die view").value();
    const StageId viewOpaque = renderer->stage("Opaque", viewList).value();
    EXPECT_EQ(action.stageList, viewList);
    for (const auto &[texture, format] : {std::pair{action.color, TextureFormat::R8G8B8A8Unorm},
                                          std::pair{action.depth, TextureFormat::Depth}})
    {
        const auto description = device.textureDescription(texture);
        ASSERT_TRUE(description.has_value());
        EXPECT_EQ(description->width, 256u);
        EXPECT_EQ(description->height, 256u);
        EXPECT_EQ(description->format, format);
        EXPECT_EQ(description->sampleCount, 4u);
        EXPECT_TRUE(description->renderTarget);
    }

    ASSERT_EQ(action.list.cameras().size(), 1u);
    EXPECT_EQ(action.list.cameras()[0].stage, viewOpaque);
    // translation(0, 0, -3) * Rx(0.6) * Ry(-0.8), column by column.
    const float cx = std::cos(0.6f);
    const float sx = std::sin(0.6f);
    const float cy = std::cos(-0.8f);
    const float sy = std::sin(-0.8f);
    const Matrix4 expectedView = {cy, sx * sy, -cx * sy, 0, 0, cx, sx, 0, sy, -sx * cy, cx * cy, 0, 0, 0, -3, 1};
    for (size_t i = 0; i < expectedView.size(); ++i)
    {
        EXPECT_NEAR(action.list.cameras()[0].camera.view[i], expectedView[i], 1e-6f) << i;
    }
    EXPECT_EQ(action.list.cameras()[0].camera.projection, example::makeProjection({256, 256}));

    EXPECT_EQ(action.list.ambient(), (std::array{0.05f, 0.05f, 0.05f}));
    ASSERT_EQ(action.list.lights().size(), 1u);
    const auto *const light = std::get_if<DirectionalLight>(&action.list.lights()[0]);
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->direction, (std::array{-0.4f, -1.0f, -0.6f}));
    EXPECT_EQ(light->color, (std::array{1.0f, 1.0f, 1.0f}));
    EXPECT_EQ(light->intensity, 3.0f);

    ASSERT_EQ(action.list.meshes().size(), 1u);
    ASSERT_EQ(frame.list.meshes().size(), 1u);
    const MeshItem &item = action.list.meshes()[0];
    const MeshItem &inWindow = frame.list.meshes()[0];
    EXPECT_EQ(item.stage, viewOpaque);
    EXPECT_EQ(item.world, inWindow.world);
    EXPECT_EQ(item.material, inWindow.material);
    EXPECT_FALSE(item.vertexBuffer.buffer.isNull());
    EXPECT_EQ(item.vertexBuffer.buffer, inWindow.vertexBuffer.buffer);
    EXPECT_EQ(item.indexBuffer.buffer, inWindow.indexBuffer.buffer);
    EXPECT_EQ(item.indexCount, 36u);
    EXPECT_EQ(item.vertexLayout, VertexLayout::TwoUvSets);
    EXPECT_EQ(item.lights.count, 1u);
    EXPECT_EQ(item.lights.indices[0], 0u);
    EXPECT_TRUE(action.list.sprites().empty());
}

TEST_F(MeshScene, AFrameHasThePassOfTheViewWithDepthThenTheMainPasses)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const example::SceneFrame frame = drawnFrame();
    ASSERT_EQ(frame.actions().size(), 1u);
    // The fixture ran frames of its own before the scene's.
    const size_t before = device.frames().size();
    ASSERT_EQ(renderer->render(frame.list, frame.actions()).value(), FrameResult::Presented);
    ASSERT_EQ(device.frames().size(), before + 1);

    // Each pass: what it draws to, and what it draws.
    struct Pass
    {
        BeginRenderingCommand begin;
        std::vector<uint32_t> indexCounts;
        uint32_t sprites = 0;
    };
    std::vector<Pass> passes;
    for (const RecordedCommand &command : device.frames().back())
    {
        if (const auto *const begin = std::get_if<BeginRenderingCommand>(&command))
        {
            passes.push_back({*begin, {}, 0});
        }
        else if (const auto *const indexed = std::get_if<DrawIndexedCommand>(&command))
        {
            ASSERT_FALSE(passes.empty());
            passes.back().indexCounts.push_back(indexed->indexCount);
        }
        else if (const auto *const draw = std::get_if<DrawCommand>(&command))
        {
            ASSERT_FALSE(passes.empty());
            passes.back().sprites += draw->instanceCount;
        }
    }
    ASSERT_EQ(passes.size(), 3u);

    EXPECT_EQ(passes[0].begin.target.texture, frame.actions()[0].color);
    EXPECT_EQ(passes[0].begin.target.load, LoadOp::Clear);
    EXPECT_EQ(passes[0].begin.target.store, StoreOp::Store);
    EXPECT_EQ(passes[0].begin.target.clearColor, (std::array{0.15f, 0.15f, 0.2f, 1.0f}));
    ASSERT_TRUE(passes[0].begin.depth.has_value());
    EXPECT_EQ(passes[0].begin.depth->texture, frame.actions()[0].depth);
    EXPECT_EQ(passes[0].indexCounts, std::vector<uint32_t>{36});
    EXPECT_EQ(passes[0].sprites, 0u);

    EXPECT_EQ(passes[1].begin.target.texture, TextureHandle{});
    EXPECT_TRUE(passes[1].begin.depth.has_value());
    EXPECT_EQ(passes[1].indexCounts, std::vector<uint32_t>{36});
    EXPECT_EQ(passes[1].sprites, 0u);

    EXPECT_EQ(passes[2].begin.target.texture, TextureHandle{});
    EXPECT_TRUE(passes[2].indexCounts.empty());
    EXPECT_EQ(passes[2].sprites, 4u);
    // TearDown checks that no warning or error reached the sink.
}

TEST_F(MeshScene, CreateFailsWithoutTheDieViewStageList)
{
    ASSERT_NO_FATAL_FAILURE(createRenderer(example::opaqueDepthConfiguration()));
    failToCreateAndDestroy(ngen::ErrorCode::Internal, 0);
}

TEST_F(MeshScene, DestroyLeavesNothingOfTheSceneAndCanBeRepeated)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    scene->destroy();
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    // The material store keeps the one page its material's parameters were in.
    expectNothingLive(1);
}

TEST_F(MeshScene, DestroyAfterAFrameLeavesNoMaterialTextureSamplerOrPipelineOfTheScene)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_NO_FATAL_FAILURE(renderFrame());
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    EXPECT_EQ(renderer->materials().size(), 0u);
    EXPECT_EQ(device.liveTextures(), texturesBefore);
    EXPECT_EQ(device.liveSamplers(), samplersBefore);
    EXPECT_EQ(device.livePipelines(), pipelinesBefore);
    EXPECT_EQ(device.liveShaders(), shadersBefore);
}

TEST_F(MeshScene, DestroyTakesTheSpritesThenTheMaterialThenTheTexturesAndSamplerThenTheBuffers)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    forwarding.destroyed.clear();
    scene->destroy();
    EXPECT_EQ(forwarding.destroyed,
              (std::vector{Destroyed::Sampler, Destroyed::Texture, Destroyed::Texture, // the sprites'
                           Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader,
                           Destroyed::Texture, Destroyed::Texture, Destroyed::Texture, // the spots' and the view's
                           Destroyed::Sampler, Destroyed::Buffer, Destroyed::Buffer}));
}

TEST_F(MeshScene, DestroyCleansUpAfterACreateThatFailedAtTheIndexBuffer)
{
    forwarding.buffersAllowed = 1;
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 0);
}

TEST_F(MeshScene, DestroyCleansUpAfterACreateThatFailedAtTheMaterial)
{
    // The vertex and index buffers, the textures, the view's two among them, and the sampler are made by then.
    forwarding.bindGroupsAllowed = 0;
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 1);
}

// Everything of the die is made before the sprites look up their stage.
TEST_F(MeshScene, DestroyCleansUpAfterACreateThatFailedAtTheSprites)
{
    RendererConfiguration configuration = example::meshConfiguration();
    std::erase_if(configuration.stages, [](const StageDescription &stage) { return stage.name == "UI"; });
    ASSERT_NO_FATAL_FAILURE(createRenderer(configuration));
    failToCreateAndDestroy(ngen::ErrorCode::Internal, 1);
}

// The scene's clock starts somewhere inside create and is read somewhere inside draw, which bounds the elapsed time.
TEST_F(MeshScene, DrawTurnsTheDieByTheSecondsSinceCreate)
{
    // Starts SDL's clock well before the scene's, so a draw that counted from SDL's start would be out of bounds.
    SDL_GetTicksNS();
    SDL_Delay(50);
    const uint64_t beforeCreate = SDL_GetTicksNS();
    ASSERT_NO_FATAL_FAILURE(createScene());
    const uint64_t afterCreate = SDL_GetTicksNS();
    SDL_Delay(50);
    const uint64_t beforeDraw = SDL_GetTicksNS();
    const RenderList list = drawnFrame().list;
    const uint64_t afterDraw = SDL_GetTicksNS();
    ASSERT_EQ(list.meshes().size(), 1u);

    const float shortest = static_cast<float>(beforeDraw - afterCreate) * 1e-9f;
    const float longest = static_cast<float>(afterDraw - beforeCreate) * 1e-9f;
    const Matrix4 &world = list.meshes()[0].world;
    const float angle = std::atan2(world[8], world[0]);
    EXPECT_GE(angle, 0.6f * shortest - 1e-5f);
    EXPECT_LE(angle, 0.6f * longest + 1e-5f);
    // Tilted 0.5 rad about X.
    EXPECT_NEAR(world[5], std::cos(0.5f), 1e-5f);
    EXPECT_NEAR(world[6], std::sin(0.5f), 1e-5f);
}
