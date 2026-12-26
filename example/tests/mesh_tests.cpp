// Spec: example. Behaviour changes go through it.
// The mesh example without a GPU: its scene on the fake device.
#include "mesh.h"

#include "../support/geometry.h"
#include "../support/scene.h"
#include "../support/shader.h"
#include "checked_fake_device.h"
#include "forwarding_device.h"

#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::CheckedFakeDevice;
using ngen::renderer::tests::Destroyed;
using ngen::renderer::tests::ForwardingDevice;

namespace
{
    constexpr uint32_t kSpotsWidth = 192;
    constexpr uint32_t kSpotsHeight = 128;

    class MeshScene : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            ASSERT_NO_FATAL_FAILURE(createRenderer(example::opaqueDepthConfiguration()));
        }

        // Makes a renderer of that configuration and a scene, and notes what is live before the scene is created.
        void createRenderer(const RendererConfiguration &configuration)
        {
            scene.reset();
            renderer.reset();
            auto created = Renderer::create(forwarding, configuration);
            ASSERT_TRUE(created.has_value()) << created.error().message;
            renderer = std::move(*created);
            // Frees what an earlier renderer left for the frames to finish with.
            ASSERT_NO_FATAL_FAILURE(finishFrames());
            auto bytes = example::loadShader(NGEN_TEST_MESH_MATERIAL_PATH);
            ASSERT_TRUE(bytes.has_value()) << bytes.error().message;
            scene = std::make_unique<example::Mesh>(std::move(*bytes));
            buffersBefore = device.liveBuffers();
            shadersBefore = device.liveShaders();
            pipelinesBefore = device.livePipelines();
            texturesBefore = device.liveTextures();
            samplersBefore = device.liveSamplers();
            groupsBefore = device.liveBindGroups();
            forwarding.forgetResourceCalls();
        }

        void TearDown() override
        {
            EXPECT_TRUE(problems.empty()) << problems.front();
        }

        void createScene()
        {
            const auto created = scene->create(forwarding, *renderer);
            ASSERT_TRUE(created.has_value()) << created.error().message;
        }

        [[nodiscard]] RenderList drawn(const ngen::platform::PixelSize size = {640, 480})
        {
            RenderList list;
            scene->draw(list, size);
            return list;
        }

        // Finishes every frame, then begins and ends one, which frees what the finished frames were keeping.
        void finishFrames()
        {
            checked.finishFrames();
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

        CheckedFakeDevice checked;
        std::vector<std::string> &problems = checked.problems;
        FakeDevice &device = checked.device;
        ForwardingDevice forwarding{device};
        std::unique_ptr<Renderer> renderer;
        std::unique_ptr<example::Mesh> scene;
        size_t buffersBefore = 0;
        size_t shadersBefore = 0;
        size_t pipelinesBefore = 0;
        size_t texturesBefore = 0;
        size_t samplersBefore = 0;
        size_t groupsBefore = 0;
    };
} // namespace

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
    const RenderList list = drawn();
    ASSERT_EQ(list.meshes().size(), 1u);
    const MaterialBinding *const binding = renderer->materials().find(list.meshes()[0].material);
    ASSERT_NE(binding, nullptr);
    EXPECT_EQ(binding->vertexLayout, VertexLayout::TwoUvSets);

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
    const RenderList list = drawn();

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
    EXPECT_EQ(list.sprites().size(), 3u);

    EXPECT_EQ(renderer->render(list).value(), FrameResult::Presented);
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
    ASSERT_EQ(renderer->render(drawn()).value(), FrameResult::Presented);
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(finishFrames());
    EXPECT_EQ(renderer->materials().size(), 0u);
    EXPECT_EQ(device.liveTextures(), texturesBefore);
    EXPECT_EQ(device.liveSamplers(), samplersBefore);
    EXPECT_EQ(device.livePipelines(), pipelinesBefore);
    EXPECT_EQ(device.liveShaders(), shadersBefore);
}

TEST_F(MeshScene, DestroyTakesTheSpritesThenTheMaterialThenTheTextureAndSamplerThenTheBuffers)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    forwarding.destroyed.clear();
    scene->destroy();
    EXPECT_EQ(forwarding.destroyed,
              (std::vector{Destroyed::Sampler, Destroyed::Texture, Destroyed::Texture, // the sprites'
                           Destroyed::BindGroup, Destroyed::Pipeline, Destroyed::Shader,
                           Destroyed::Texture, Destroyed::Sampler, Destroyed::Buffer, Destroyed::Buffer}));
}

TEST_F(MeshScene, DestroyCleansUpAfterACreateThatFailedAtTheIndexBuffer)
{
    forwarding.buffersAllowed = 1;
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 0);
}

TEST_F(MeshScene, DestroyCleansUpAfterACreateThatFailedAtTheMaterial)
{
    // The vertex and index buffers, the texture and the sampler are made by then.
    forwarding.bindGroupsAllowed = 0;
    failToCreateAndDestroy(ngen::ErrorCode::DeviceLost, 1);
}

// Everything of the die is made before the sprites look up their stage.
TEST_F(MeshScene, DestroyCleansUpAfterACreateThatFailedAtTheSprites)
{
    RendererConfiguration configuration = example::opaqueDepthConfiguration();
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
    const RenderList list = drawn();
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
