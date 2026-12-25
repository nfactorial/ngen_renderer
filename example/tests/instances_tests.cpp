// Spec: example. Behaviour changes go through it.
// The instances example without a GPU: its scene on the fake device, and what it asks example::run for.
#include "instances.h"

#include "../support/shader.h"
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
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::ForwardingDevice;

namespace
{
    constexpr float kPi = 3.14159265358979f;
    const float kF = 1.0f / std::tan(30.0f * kPi / 180.0f);

    void expectMatrix(const Matrix4 &actual, const Matrix4 &expected)
    {
        for (size_t i = 0; i < actual.size(); ++i)
        {
            EXPECT_NEAR(actual[i], expected[i], 1e-5f) << "element " << i;
        }
    }

    // A scale by 0.6, then a turn by `angle` about Y, then 0.5 rad about X, then a move to (x, y, 0).
    [[nodiscard]] Matrix4 turned(const float x, const float y, const float angle)
    {
        const float s = 0.6f;
        const float c = std::cos(angle);
        const float n = std::sin(angle);
        const float ct = std::cos(0.5f);
        const float st = std::sin(0.5f);
        return {s * c, s * n * st, -s * n * ct, 0,
                0,     s * ct,     s * st,      0,
                s * n, -s * c * st, s * c * ct, 0,
                x,     y,          0,           1};
    }

    class InstancesScene : public ::testing::Test
    {
    protected:
        InstancesScene()
            : fake([this] {
                  DeviceDescription description;
                  description.sampleCount = 4;
                  description.messageSink = [this](const Severity severity, const std::string_view text) {
                      if (severity != Severity::Info)
                      {
                          problems.emplace_back(text);
                      }
                  };
                  return FakeDevice(std::move(description));
              }()),
              device(fake)
        {
        }

        void SetUp() override
        {
            ASSERT_TRUE(device.attachWindow(ngen::platform::NativeWindow{ngen::platform::Win32Handles{}}, {640, 480}));
            auto created = Renderer::create(device, example::instancesRunOptions().renderer);
            ASSERT_TRUE(created.has_value()) << created.error().message;
            renderer = std::move(*created);
            auto bytes = example::loadShader(NGEN_TEST_CUBE_MATERIAL_PATH);
            ASSERT_TRUE(bytes.has_value()) << bytes.error().message;
            scene = std::make_unique<example::Instances>(std::move(*bytes));
            buffersBefore = fake.liveBuffers();
            shadersBefore = fake.liveShaders();
            pipelinesBefore = fake.livePipelines();
            texturesBefore = fake.liveTextures();
            samplersBefore = fake.liveSamplers();
            groupsBefore = fake.liveBindGroups();
            device.forgetResourceCalls();
        }

        void TearDown() override
        {
            EXPECT_TRUE(problems.empty()) << problems.front();
        }

        void createScene()
        {
            const auto created = scene->create(device, *renderer);
            ASSERT_TRUE(created.has_value()) << created.error().message;
        }

        [[nodiscard]] RenderList drawn(const ngen::platform::PixelSize size = {640, 480})
        {
            RenderList list;
            scene->draw(list, size);
            return list;
        }

        // Frees on the fake device what was destroyed, as its next frame does.
        void freeDestroyed()
        {
            fake.completeFrames();
            ASSERT_TRUE(fake.beginFrame().has_value());
            ASSERT_TRUE(fake.endFrame().has_value());
        }

        // What a cube's material binds: the 8 floats of its parameter block, its texture and its sampler.
        struct Bound
        {
            std::array<float, 8> parameters{};
            TextureHandle pattern;
            SamplerHandle sampler;
        };

        [[nodiscard]] Bound boundBy(const MaterialHandle material)
        {
            Bound bound;
            const MaterialBinding *const binding = renderer->materials().find(material);
            EXPECT_NE(binding, nullptr);
            if (binding == nullptr)
            {
                return bound;
            }
            const auto group = std::ranges::find(device.createdBindGroups, binding->group);
            EXPECT_NE(group, device.createdBindGroups.end());
            const auto &entries =
                device.bindGroupDescriptions.at(static_cast<size_t>(group - device.createdBindGroups.begin())).entries;
            EXPECT_EQ(entries.size(), 3u);
            const auto range = std::get<BufferRange>(entries.at(0).resource);
            EXPECT_EQ(range.size, sizeof(bound.parameters));
            bound.pattern = std::get<TextureHandle>(entries.at(1).resource);
            bound.sampler = std::get<SamplerHandle>(entries.at(2).resource);
            // The cube's two buffers are written first, then each material's parameters, each at its own offset.
            for (size_t i = 2; i < device.bufferWrites.size(); ++i)
            {
                if (device.bufferWriteOffsets[i] == range.offset)
                {
                    EXPECT_EQ(device.bufferWrites[i].size(), sizeof(bound.parameters));
                    std::memcpy(bound.parameters.data(), device.bufferWrites[i].data(), sizeof(bound.parameters));
                    return bound;
                }
            }
            ADD_FAILURE() << "nothing was written at offset " << range.offset;
            return bound;
        }

        std::vector<std::string> problems;
        FakeDevice fake;
        ForwardingDevice device;
        std::unique_ptr<Renderer> renderer;
        std::unique_ptr<example::Instances> scene;
        size_t buffersBefore = 0;
        size_t shadersBefore = 0;
        size_t pipelinesBefore = 0;
        size_t texturesBefore = 0;
        size_t samplersBefore = 0;
        size_t groupsBefore = 0;
    };
} // namespace

TEST(InstancesOptions, AsksForFourSamplesAndDepthInOpaqueAndOtherwiseTheDefaults)
{
    const example::RunOptions options = example::instancesRunOptions();
    EXPECT_EQ(options.sampleCount, 4u);
    EXPECT_TRUE(options.pipelineCacheFile.empty());
    EXPECT_FALSE(options.verbose);
    EXPECT_EQ(options.renderer.clearColor, (std::array{0.0f, 0.0f, 0.0f, 1.0f}));
    const std::vector<StageDescription> defaults = defaultStages();
    ASSERT_EQ(options.renderer.stages.size(), defaults.size());
    for (size_t i = 0; i < defaults.size(); ++i)
    {
        const std::string &name = options.renderer.stages[i].name;
        EXPECT_EQ(name, defaults[i].name);
        EXPECT_EQ(options.renderer.stages[i].depth, name == "Opaque") << name;
    }
}

TEST_F(InstancesScene, CreateLeavesOnePipelineOneShaderOnePageAndNinetySixMaterials)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_NO_FATAL_FAILURE(freeDestroyed());
    EXPECT_EQ(fake.livePipelines(), pipelinesBefore + 1);
    EXPECT_EQ(fake.liveShaders(), shadersBefore + 1);
    EXPECT_EQ(renderer->materials().size(), 96u);
    // The cube's two buffers and one page of parameters.
    EXPECT_EQ(fake.liveBuffers(), buffersBefore + 3);
    const auto pages = std::ranges::count_if(device.bufferDescriptions, [](const BufferDescription &buffer) {
        return buffer.usage == BufferUsage::Uniform && buffer.size == 65536;
    });
    EXPECT_EQ(pages, 1);
    EXPECT_EQ(device.bufferDescriptions.size(), 3u);
}

TEST_F(InstancesScene, AFrameBindsOnePipelineAndADifferentGroupForEveryCube)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_EQ(renderer->render(drawn()).value(), FrameResult::Presented);

    size_t pipelines = 0;
    size_t materialBinds = 0;
    size_t draws = 0;
    std::set<std::pair<uint32_t, uint32_t>> groups;
    ASSERT_FALSE(fake.frames().empty());
    for (const RecordedCommand &command : fake.frames().back())
    {
        pipelines += std::holds_alternative<BindPipelineCommand>(command) ? 1 : 0;
        if (const auto *const bind = std::get_if<BindGroupCommand>(&command);
            bind != nullptr && bind->slot == BindingSlot::Material)
        {
            ++materialBinds;
            groups.emplace(bind->group.index, bind->group.generation);
        }
        if (const auto *const draw = std::get_if<DrawIndexedCommand>(&command))
        {
            EXPECT_EQ(draw->indexCount, 36u);
            ++draws;
        }
    }
    EXPECT_EQ(pipelines, 1u);
    EXPECT_EQ(materialBinds, 96u);
    EXPECT_EQ(groups.size(), 96u);
    EXPECT_EQ(draws, 96u);
}

TEST_F(InstancesScene, EveryCubesValuesAndPatternFollowFromItsColumnAndRow)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const RenderList list = drawn();
    ASSERT_EQ(list.meshes().size(), 96u);
    ASSERT_EQ(device.createdTextures.size(), 4u);
    for (size_t row = 0; row < 8; ++row)
    {
        for (size_t column = 0; column < 12; ++column)
        {
            SCOPED_TRACE(std::to_string(column) + ", " + std::to_string(row));
            const Bound bound = boundBy(list.meshes()[row * 12 + column].material);
            for (size_t k = 0; k < 3; ++k)
            {
                const float expected =
                    0.5f + 0.4f * std::cos(2 * kPi * (static_cast<float>(column) / 12 - static_cast<float>(k) / 3));
                EXPECT_NEAR(bound.parameters[k], expected, 1e-5f) << "albedo " << k;
            }
            EXPECT_NEAR(bound.parameters[4], 0.1f + 0.1f * static_cast<float>(row), 1e-6f);
            EXPECT_EQ(bound.parameters[5], 0.0f);
            EXPECT_EQ(bound.pattern, device.createdTextures[(column + row) % 4]);
            EXPECT_EQ(bound.sampler, boundBy(list.meshes()[0].material).sampler);
        }
    }
}

TEST_F(InstancesScene, TheMaterialTheCubesComeFromHasTheFirstCubesValuesAndIsDestroyed)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    // Its group is made first, and it is not one a cube draws with.
    ASSERT_EQ(device.createdBindGroups.size(), 97u);
    const RenderList list = drawn();
    for (const MeshItem &item : list.meshes())
    {
        EXPECT_NE(renderer->materials().find(item.material)->group, device.createdBindGroups[0]);
    }
    EXPECT_EQ(renderer->materials().size(), 96u);
    ASSERT_GE(device.bufferWrites.size(), 4u);
    // The base's parameters and the first cube's, written after the cube's two buffers.
    EXPECT_EQ(device.bufferWrites[2], device.bufferWrites[3]);
    const auto &base = device.bindGroupDescriptions[0].entries;
    ASSERT_EQ(base.size(), 3u);
    EXPECT_EQ(std::get<TextureHandle>(base[1].resource), device.createdTextures.at(0));
}

TEST_F(InstancesScene, ThePatternsAreFourGreyTexturesSharingOneRepeatingNearestSampler)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_EQ(device.textureDescriptions.size(), 4u);
    ASSERT_EQ(device.textureWrites.size(), 4u);
    for (size_t pattern = 0; pattern < 4; ++pattern)
    {
        SCOPED_TRACE(pattern);
        const TextureDescription &description = device.textureDescriptions[pattern];
        EXPECT_EQ(description.width, 8u);
        EXPECT_EQ(description.height, 8u);
        EXPECT_EQ(description.format, TextureFormat::R8G8B8A8Unorm);
        const auto &pixels = device.textureWrites[pattern];
        ASSERT_EQ(pixels.size(), 8 * 8 * 4u);
        for (uint32_t y = 0; y < 8; ++y)
        {
            for (uint32_t x = 0; x < 8; ++x)
            {
                const bool border = x == 0 || x == 7 || y == 0 || y == 7;
                const std::array<bool, 4> white = {true, (x + y) % 2 == 0, x % 4 < 2, !border};
                const std::byte value{static_cast<unsigned char>(white[pattern] ? 255 : 64)};
                const size_t texel = (y * 8 + x) * 4;
                EXPECT_EQ(pixels[texel], value) << x << ", " << y;
                EXPECT_EQ(pixels[texel + 1], value) << x << ", " << y;
                EXPECT_EQ(pixels[texel + 2], value) << x << ", " << y;
                EXPECT_EQ(pixels[texel + 3], std::byte{255}) << x << ", " << y;
            }
        }
    }
    ASSERT_EQ(device.samplerDescriptions.size(), 1u);
    const SamplerDescription &sampler = device.samplerDescriptions[0];
    EXPECT_EQ(sampler.minFilter, Filter::Nearest);
    EXPECT_EQ(sampler.magFilter, Filter::Nearest);
    EXPECT_EQ(sampler.addressU, AddressMode::Repeat);
    EXPECT_EQ(sampler.addressV, AddressMode::Repeat);
}

TEST_F(InstancesScene, EveryCubeIsTheSharedUnitCube)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_GE(device.bufferWrites.size(), 2u);
    ASSERT_EQ(device.bufferWrites[0].size(), 24 * 48u);
    ASSERT_EQ(device.bufferWrites[1].size(), 36 * sizeof(uint32_t));
    std::array<std::array<float, 12>, 24> vertices{};
    std::memcpy(vertices.data(), device.bufferWrites[0].data(), sizeof(vertices));
    std::array<uint32_t, 36> indices{};
    std::memcpy(indices.data(), device.bufferWrites[1].data(), sizeof(indices));

    const std::array<std::array<float, 2>, 4> uvs = {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
    std::set<std::array<float, 3>> normals;
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        SCOPED_TRACE(i);
        const auto &v = vertices[i];
        const std::array<float, 3> normal = {v[3], v[4], v[5]};
        normals.insert(normal);
        EXPECT_EQ(normal, (std::array{vertices[i / 4 * 4][3], vertices[i / 4 * 4][4], vertices[i / 4 * 4][5]}));
        float along = 0;
        float tangentAcross = 0;
        float length = 0;
        float tangentLength = 0;
        for (size_t axis = 0; axis < 3; ++axis)
        {
            EXPECT_EQ(std::abs(v[axis]), 0.5f);
            along += v[axis] * v[3 + axis];
            tangentAcross += v[6 + axis] * v[3 + axis];
            length += v[3 + axis] * v[3 + axis];
            tangentLength += v[6 + axis] * v[6 + axis];
            // u runs along the tangent.
            EXPECT_EQ((vertices[i / 4 * 4 + 1][axis] - vertices[i / 4 * 4][axis]), v[6 + axis]);
        }
        EXPECT_EQ(along, 0.5f); // the normal points outwards
        EXPECT_EQ(tangentAcross, 0.0f);
        EXPECT_EQ(length, 1.0f);
        EXPECT_EQ(tangentLength, 1.0f);
        EXPECT_EQ(v[9], 1.0f);
        EXPECT_EQ((std::array{v[10], v[11]}), uvs[i % 4]);
    }
    EXPECT_EQ(normals.size(), 6u);
    // Every triangle is counter-clockwise seen from outside: its winding normal is along its face's.
    for (size_t first = 0; first < indices.size(); first += 3)
    {
        SCOPED_TRACE(first);
        const auto &a = vertices.at(indices[first]);
        const auto &b = vertices.at(indices[first + 1]);
        const auto &c = vertices.at(indices[first + 2]);
        const std::array<float, 3> e = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const std::array<float, 3> f = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float outward = (e[1] * f[2] - e[2] * f[1]) * a[3] + (e[2] * f[0] - e[0] * f[2]) * a[4] +
                              (e[0] * f[1] - e[1] * f[0]) * a[5];
        EXPECT_GT(outward, 0.0f);
    }
}

TEST_F(InstancesScene, TheListHasTheCubesInOneStageWithOneCameraAndOneLight)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const RenderList list = drawn({1280, 720});

    const StageId opaque = renderer->stage("Opaque").value();
    ASSERT_EQ(list.cameras().size(), 1u);
    EXPECT_EQ(list.cameras()[0].stage, opaque);
    expectMatrix(list.cameras()[0].camera.view, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -8.5f, 1});
    EXPECT_NEAR(list.cameras()[0].camera.projection[0], kF / (16.0f / 9.0f), 1e-5f);
    EXPECT_NEAR(list.cameras()[0].camera.projection[5], -kF, 1e-5f);
    EXPECT_EQ(list.ambient(), (std::array{0.1f, 0.1f, 0.1f}));
    ASSERT_EQ(list.lights().size(), 1u);
    const auto *const light = std::get_if<DirectionalLight>(&list.lights()[0]);
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->direction, (std::array{-0.4f, -1.0f, -0.6f}));
    EXPECT_EQ(light->color, (std::array{1.0f, 1.0f, 1.0f}));
    EXPECT_EQ(light->intensity, 3.0f);

    ASSERT_EQ(list.meshes().size(), 96u);
    for (size_t i = 0; i < 96; ++i)
    {
        SCOPED_TRACE(i);
        const MeshItem &item = list.meshes()[i];
        EXPECT_EQ(item.stage, opaque);
        EXPECT_EQ(item.indexCount, 36u);
        EXPECT_EQ(item.indexBuffer.type, IndexType::Uint32);
        EXPECT_EQ(item.lights.count, 1u);
        EXPECT_EQ(item.lights.indices[0], 0u);
        // Row order, left to right, top row first.
        EXPECT_NEAR(item.world[12], static_cast<float>(i % 12) - 5.5f, 1e-5f);
        EXPECT_NEAR(item.world[13], 3.5f - static_cast<float>(i / 12), 1e-5f);
    }
}

TEST(InstancesCubes, AreScaledTurnedTiltedAndPlacedByTheirColumnAndRow)
{
    expectMatrix(example::instanceWorld(0, 0), turned(-5.5f, 3.5f, 0));
    // Cube 27 is column 3 of row 2: 0.6 rad/s for 2.5 s, and 0.2 rad for each cube before it.
    expectMatrix(example::instanceWorld(27, 2.5f), turned(-2.5f, 1.5f, 1.5f + 5.4f));
    expectMatrix(example::instanceWorld(95, 1), turned(5.5f, -3.5f, 0.6f + 19.0f));
}

// The scene's clock starts somewhere inside create and is read somewhere inside draw, which bounds the elapsed time.
TEST_F(InstancesScene, DrawTurnsTheCubesByTheSecondsSinceCreate)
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
    ASSERT_EQ(list.meshes().size(), 96u);

    const float shortest = static_cast<float>(beforeDraw - afterCreate) * 1e-9f;
    const float longest = static_cast<float>(afterDraw - beforeCreate) * 1e-9f;
    const Matrix4 &first = list.meshes()[0].world;
    const float angle = std::atan2(first[8], first[0]);
    EXPECT_GE(angle, 0.6f * shortest - 1e-5f);
    EXPECT_LE(angle, 0.6f * longest + 1e-5f);
}

TEST_F(InstancesScene, DestroyLeavesNothingOfTheSceneAndCanBeRepeated)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_EQ(renderer->render(drawn()).value(), FrameResult::Presented);
    scene->destroy();
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(freeDestroyed());
    EXPECT_EQ(renderer->materials().size(), 0u);
    EXPECT_EQ(fake.liveTextures(), texturesBefore);
    EXPECT_EQ(fake.liveSamplers(), samplersBefore);
    EXPECT_EQ(fake.livePipelines(), pipelinesBefore);
    EXPECT_EQ(fake.liveShaders(), shadersBefore);
}

TEST_F(InstancesScene, DestroyCleansUpAfterACreateThatFailedPartWayThroughTheInstances)
{
    // The base's group and 39 instances'.
    device.bindGroupsAllowed = 40;
    const auto created = scene->create(device, *renderer);
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
    // The base has gone already, leaving the instances made.
    EXPECT_EQ(renderer->materials().size(), 39u);
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(freeDestroyed());
    EXPECT_EQ(renderer->materials().size(), 0u);
    EXPECT_EQ(fake.liveBindGroups(), groupsBefore);
    EXPECT_EQ(fake.liveTextures(), texturesBefore);
    EXPECT_EQ(fake.liveSamplers(), samplersBefore);
    EXPECT_EQ(fake.livePipelines(), pipelinesBefore);
    EXPECT_EQ(fake.liveShaders(), shadersBefore);
    // The material store keeps the one page its materials' parameters were in.
    EXPECT_EQ(fake.liveBuffers(), buffersBefore + 1);
}
