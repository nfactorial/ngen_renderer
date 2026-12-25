// Spec: example. Behaviour changes go through it.
// The materials example without a GPU: its scene on the fake device, and what it asks example::run for (its options,
// the message sink and the pipeline cache file).
#include "materials.h"

#include "../support/message_sink.h"
#include "../support/pipeline_cache_file.h"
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
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::ForwardingDevice;

namespace
{
    const float kF = 1.0f / std::tan(30.0f * 3.14159265358979f / 180.0f);

    [[nodiscard]] const char *const *plainArguments()
    {
        static const char *const arguments[] = {"example_materials"};
        return arguments;
    }

    void expectMatrix(const Matrix4 &actual, const Matrix4 &expected)
    {
        for (size_t i = 0; i < actual.size(); ++i)
        {
            EXPECT_NEAR(actual[i], expected[i], 1e-5f) << "element " << i;
        }
    }

    // A matrix that scales uniformly by 1.1 and then moves to (x, y, 0).
    [[nodiscard]] Matrix4 placed(const float x, const float y)
    {
        return {1.1f, 0, 0, 0, 0, 1.1f, 0, 0, 0, 0, 1.1f, 0, x, y, 0, 1};
    }

    class MaterialsScene : public ::testing::Test
    {
    protected:
        MaterialsScene()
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
            auto created = Renderer::create(device, example::materialsRunOptions(1, plainArguments()).renderer);
            ASSERT_TRUE(created.has_value()) << created.error().message;
            renderer = std::move(*created);
            auto bytes = example::loadShader(NGEN_TEST_TILE_MATERIAL_PATH);
            ASSERT_TRUE(bytes.has_value()) << bytes.error().message;
            scene = std::make_unique<example::Materials>(std::move(*bytes));
            buffersBefore = fake.liveBuffers();
            pipelinesBefore = fake.livePipelines();
            device.forgetResourceCalls();
            firstPipeline = device.pipelineDescriptions.size();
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

        // What the material of a mesh item was made with: its pipeline and the 12 floats of its parameter block.
        struct Made
        {
            GraphicsPipelineDescription pipeline;
            std::array<float, 12> parameters{};
        };

        [[nodiscard]] Made madeFor(const MeshItem &item)
        {
            Made made;
            const MaterialBinding *const binding = renderer->materials().find(item.material);
            EXPECT_NE(binding, nullptr);
            if (binding == nullptr)
            {
                return made;
            }
            const auto &pipelines = device.createdPipelines;
            const auto found = std::ranges::find(pipelines, binding->pipeline);
            EXPECT_NE(found, pipelines.end());
            const auto index = static_cast<size_t>(found - pipelines.begin());
            made.pipeline = device.pipelineDescriptions.at(index);
            // The quad's two buffers are written first, then each material's block as its pipeline is made.
            const std::vector<std::byte> &block = device.bufferWrites.at(2 + index - firstPipeline);
            EXPECT_EQ(block.size(), sizeof(made.parameters));
            std::memcpy(made.parameters.data(), block.data(), std::min(block.size(), sizeof(made.parameters)));
            return made;
        }

        std::vector<std::string> problems;
        FakeDevice fake;
        ForwardingDevice device;
        std::unique_ptr<Renderer> renderer;
        std::unique_ptr<example::Materials> scene;
        size_t buffersBefore = 0;
        size_t pipelinesBefore = 0;
        size_t firstPipeline = 0;
    };

    // A folder of the test's own, removed afterwards.
    class PipelineCacheFile : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            folder = std::filesystem::temp_directory_path() /
                     (std::string("ngen_example_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
            std::filesystem::remove_all(folder);
            std::filesystem::create_directories(folder);
        }

        void TearDown() override
        {
            std::filesystem::remove_all(folder);
        }

        std::filesystem::path folder;
    };
} // namespace

TEST(MaterialsOptions, AsksForFourSamplesACacheFileAndDepthInOpaqueAndTransparent)
{
    const example::RunOptions options = example::materialsRunOptions(1, plainArguments());
    EXPECT_EQ(options.sampleCount, 4u);
    EXPECT_EQ(options.pipelineCacheFile, "materials_pipelines.bin");
    EXPECT_FALSE(options.verbose);
    const std::vector<StageDescription> defaults = defaultStages();
    ASSERT_EQ(options.renderer.stages.size(), defaults.size());
    for (size_t i = 0; i < defaults.size(); ++i)
    {
        const std::string &name = options.renderer.stages[i].name;
        EXPECT_EQ(name, defaults[i].name);
        EXPECT_EQ(options.renderer.stages[i].depth, name == "Opaque" || name == "Transparent") << name;
    }
}

TEST(MaterialsOptions, IsVerboseOnlyWhenTheOneArgumentIsVerbose)
{
    const char *const verbose[] = {"example_materials", "--verbose"};
    const char *const other[] = {"example_materials", "--loud"};
    const char *const two[] = {"example_materials", "--verbose", "--verbose"};
    EXPECT_TRUE(example::materialsRunOptions(2, verbose).verbose);
    EXPECT_FALSE(example::materialsRunOptions(2, other).verbose);
    EXPECT_FALSE(example::materialsRunOptions(3, two).verbose);
}

TEST_F(MaterialsScene, DrawsTheWallThenEightTilesInTheirStagesAndPlaces)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const RenderList list = drawn();
    const auto meshes = list.meshes();
    ASSERT_EQ(meshes.size(), 9u);
    const StageId opaque = renderer->stage("Opaque").value();
    const StageId transparent = renderer->stage("Transparent").value();

    EXPECT_EQ(meshes[0].stage, opaque);
    expectMatrix(meshes[0].world, {7.2f, 0, 0, 0, 0, 5.4f, 0, 0, 0, 0, 1, 0, 0, 0, -0.5f, 1});
    const std::array<bool, 8> inTransparent = {false, false, false, true, true, true, false, false};
    const std::array<float, 4> columns = {-2.1f, -0.7f, 0.7f, 2.1f};
    for (size_t i = 0; i < 8; ++i)
    {
        SCOPED_TRACE(i);
        const MeshItem &item = meshes[i + 1];
        EXPECT_EQ(item.stage, inTransparent[i] ? transparent : opaque);
        EXPECT_NEAR(item.world[12], columns[i % 4], 1e-5f);
        EXPECT_NEAR(item.world[13], i < 4 ? 0.75f : -0.75f, 1e-5f);
        EXPECT_NEAR(item.world[14], 0.0f, 1e-5f);
    }
    for (const MeshItem &item : meshes)
    {
        EXPECT_EQ(item.indexCount, 6u);
        EXPECT_EQ(item.indexBuffer.type, IndexType::Uint16);
        EXPECT_EQ(item.indexBuffer.buffer, meshes[0].indexBuffer.buffer);
        ASSERT_EQ(item.vertexBuffers.size(), 1u);
        EXPECT_EQ(item.vertexBuffers[0].buffer, meshes[0].vertexBuffers[0].buffer);
    }
    EXPECT_EQ(renderer->render(list).value(), FrameResult::Presented);
}

TEST_F(MaterialsScene, TheQuadIsAUnitSquareFacingPlusZ)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    ASSERT_GE(device.bufferWrites.size(), 2u);
    ASSERT_EQ(device.bufferWrites[0].size(), 4 * 48u);
    ASSERT_EQ(device.bufferWrites[1].size(), 6 * sizeof(uint16_t));
    std::array<std::array<float, 12>, 4> vertices{};
    std::memcpy(vertices.data(), device.bufferWrites[0].data(), sizeof(vertices));
    std::array<uint16_t, 6> indices{};
    std::memcpy(indices.data(), device.bufferWrites[1].data(), sizeof(indices));

    for (const auto &vertex : vertices)
    {
        EXPECT_EQ(std::abs(vertex[0]), 0.5f);
        EXPECT_EQ(std::abs(vertex[1]), 0.5f);
        EXPECT_EQ(vertex[2], 0.0f);
        EXPECT_EQ((std::array{vertex[3], vertex[4], vertex[5]}), (std::array{0.0f, 0.0f, 1.0f}));
        EXPECT_EQ((std::array{vertex[6], vertex[7], vertex[8], vertex[9]}), (std::array{1.0f, 0.0f, 0.0f, 1.0f}));
        // u runs along +x, the tangent.
        EXPECT_EQ(vertex[10], vertex[0] + 0.5f);
        EXPECT_EQ(vertex[11], vertex[1] + 0.5f);
    }
    // Both triangles are counter-clockwise seen from +z.
    for (const size_t first : {0u, 3u})
    {
        const auto &a = vertices.at(indices[first]);
        const auto &b = vertices.at(indices[first + 1]);
        const auto &c = vertices.at(indices[first + 2]);
        EXPECT_GT((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]), 0.0f);
    }
}

TEST_F(MaterialsScene, TheWallAndEachTileHaveTheMaterialOfTheTable)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const RenderList list = drawn();
    ASSERT_EQ(list.meshes().size(), 9u);

    struct Expected
    {
        BlendMode blend;
        uint32_t alphaTest;
        uint32_t alphaFades;
        bool alphaToCoverage;
        CullMode cull;
        bool depthWrite;
        std::array<float, 12> parameters;
    };
    const auto parameters = [](const float r, const float g, const float b, const float a, const float roughness,
                               const float rings, const float squares) {
        return std::array<float, 12>{r, g, b, a, roughness, 0, 0, 0, rings, squares, 0, 0};
    };
    const std::array<Expected, 9> expected = {{
        {BlendMode::Opaque, 0, 0, false, CullMode::Back, true, parameters(0.7f, 0.7f, 0.7f, 1, 1, 0, 18)},
        {BlendMode::Opaque, 1, 0, false, CullMode::Back, true, parameters(0.2f, 0.7f, 0.3f, 1, 0.3f, 6, 0)},
        {BlendMode::Opaque, 2, 0, true, CullMode::Back, true, parameters(0.2f, 0.7f, 0.3f, 1, 0.3f, 6, 0)},
        {BlendMode::Opaque, 0, 0, false, CullMode::Back, true, parameters(0.2f, 0.4f, 0.9f, 0.4f, 0.3f, 0, 0)},
        {BlendMode::Premultiplied, 0, 1, false, CullMode::Back, false,
         parameters(0.2f, 0.4f, 0.9f, 0.4f, 0.3f, 0, 0)},
        {BlendMode::Additive, 0, 1, false, CullMode::Back, false, parameters(0.5f, 0.2f, 0.1f, 1, 0.3f, 0, 0)},
        {BlendMode::Multiply, 0, 0, false, CullMode::Back, false, parameters(1, 0.5f, 0.2f, 1, 0.3f, 0, 0)},
        {BlendMode::Opaque, 0, 0, false, CullMode::None, true, parameters(0.9f, 0.6f, 0.1f, 1, 0.3f, 0, 0)},
        {BlendMode::Opaque, 0, 0, false, CullMode::Back, true, parameters(0.9f, 0.6f, 0.1f, 1, 0.3f, 0, 0)},
    }};
    for (size_t i = 0; i < expected.size(); ++i)
    {
        SCOPED_TRACE(i == 0 ? std::string("wall") : "tile " + std::to_string(i));
        const Made made = madeFor(list.meshes()[i]);
        const Expected &want = expected[i];
        EXPECT_EQ(made.pipeline.blend, want.blend);
        ASSERT_EQ(made.pipeline.fragment.constants.size(), 3u);
        EXPECT_EQ(made.pipeline.fragment.constants[0], (ShaderConstant{0, want.alphaTest}));
        EXPECT_EQ(made.pipeline.fragment.constants[2], (ShaderConstant{2, want.alphaFades}));
        EXPECT_EQ(made.pipeline.alphaToCoverage, want.alphaToCoverage);
        EXPECT_EQ(made.pipeline.cull, want.cull);
        EXPECT_TRUE(made.pipeline.depth.test);
        EXPECT_EQ(made.pipeline.depth.write, want.depthWrite);
        EXPECT_EQ(made.parameters, want.parameters);
    }
}

TEST_F(MaterialsScene, BothStagesShareOneCameraAndOneDirectionalLightLightsEverything)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    const RenderList list = drawn({1280, 720});

    ASSERT_EQ(list.cameras().size(), 2u);
    EXPECT_EQ(list.cameras()[0].stage, renderer->stage("Opaque").value());
    EXPECT_EQ(list.cameras()[1].stage, renderer->stage("Transparent").value());
    for (const StageCamera &entry : list.cameras())
    {
        expectMatrix(entry.camera.view, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -4, 1});
        EXPECT_NEAR(entry.camera.projection[0], kF / (16.0f / 9.0f), 1e-5f);
        EXPECT_NEAR(entry.camera.projection[5], -kF, 1e-5f);
    }
    EXPECT_EQ(list.ambient(), (std::array{0.3f, 0.3f, 0.3f}));
    ASSERT_EQ(list.lights().size(), 1u);
    const auto *const light = std::get_if<DirectionalLight>(&list.lights()[0]);
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->direction, (std::array{-0.3f, -0.5f, -1.0f}));
    EXPECT_EQ(light->intensity, 2.5f);
    for (const MeshItem &item : list.meshes())
    {
        EXPECT_EQ(item.lights.count, 1u);
        EXPECT_EQ(item.lights.indices[0], 0u);
    }
}

// The scene's clock starts somewhere inside create and is read somewhere inside draw, which bounds the elapsed time.
TEST_F(MaterialsScene, DrawTurnsTheTilesByTheSecondsSinceCreate)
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
    ASSERT_EQ(list.meshes().size(), 9u);

    const float shortest = static_cast<float>(beforeDraw - afterCreate) * 1e-9f;
    const float longest = static_cast<float>(afterDraw - beforeCreate) * 1e-9f;
    // The wall is the first mesh, so mesh i is tile i.
    const Matrix4 &first = list.meshes()[1].world;
    const float aboutZ = std::atan2(first[1], first[0]);
    EXPECT_GE(aboutZ, 0.1f * shortest - 1e-5f);
    EXPECT_LE(aboutZ, 0.1f * longest + 1e-5f);
    const Matrix4 &last = list.meshes()[8].world;
    const float aboutY = std::atan2(-last[2], last[0]);
    EXPECT_GE(aboutY, 0.8f * shortest - 1e-5f);
    EXPECT_LE(aboutY, 0.8f * longest + 1e-5f);
}

TEST(MaterialsTiles, OneAndTwoTurnAboutZAtATenthOfARadianASecond)
{
    const float c = 1.1f * std::cos(1.0f);
    const float s = 1.1f * std::sin(1.0f);
    expectMatrix(example::tileWorld(0, 10), {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1.1f, 0, -2.1f, 0.75f, 0, 1});
    expectMatrix(example::tileWorld(1, 10), {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1.1f, 0, -0.7f, 0.75f, 0, 1});
}

TEST(MaterialsTiles, SevenAndEightTurnAboutYAtEightTenthsOfARadianASecond)
{
    const float c = 1.1f * std::cos(1.0f);
    const float s = 1.1f * std::sin(1.0f);
    expectMatrix(example::tileWorld(6, 1.25f), {c, 0, -s, 0, 0, 1.1f, 0, 0, s, 0, c, 0, 0.7f, -0.75f, 0, 1});
    expectMatrix(example::tileWorld(7, 1.25f), {c, 0, -s, 0, 0, 1.1f, 0, 0, s, 0, c, 0, 2.1f, -0.75f, 0, 1});
}

TEST(MaterialsTiles, ThreeToSixDoNotTurn)
{
    expectMatrix(example::tileWorld(2, 10), placed(0.7f, 0.75f));
    expectMatrix(example::tileWorld(3, 10), placed(2.1f, 0.75f));
    expectMatrix(example::tileWorld(4, 10), placed(-2.1f, -0.75f));
    expectMatrix(example::tileWorld(5, 10), placed(-0.7f, -0.75f));
}

TEST_F(MaterialsScene, DestroyLeavesNothingOfTheSceneAndCanBeRepeated)
{
    ASSERT_NO_FATAL_FAILURE(createScene());
    scene->destroy();
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(freeDestroyed());
    EXPECT_EQ(renderer->materials().size(), 0u);
    // The material store keeps the one page its materials' parameters were in.
    EXPECT_EQ(fake.liveBuffers(), buffersBefore + 1);
    EXPECT_EQ(fake.livePipelines(), pipelinesBefore);
}

TEST_F(MaterialsScene, DestroyCleansUpAfterAFailedCreate)
{
    device.pipelinesAllowed = device.createdPipelines.size() + 4;
    const auto created = scene->create(device, *renderer);
    ASSERT_FALSE(created.has_value());
    EXPECT_EQ(created.error().code, ngen::ErrorCode::DeviceLost);
    scene->destroy();
    ASSERT_NO_FATAL_FAILURE(freeDestroyed());
    EXPECT_EQ(renderer->materials().size(), 0u);
    // The material store keeps the one page its materials' parameters were in.
    EXPECT_EQ(fake.liveBuffers(), buffersBefore + 1);
    EXPECT_EQ(fake.livePipelines(), pipelinesBefore);
}

TEST(MaterialsMessages, VerboseWritesInfoMessagesAndTheRestAsTheDefaultSinkDoes)
{
    const MessageSink sink = example::makeMessageSink(true);
    ::testing::internal::CaptureStderr();
    sink(Severity::Info, "pipeline cache: starting from 12 bytes");
    sink(Severity::Warning, "careful");
    EXPECT_EQ(::testing::internal::GetCapturedStderr(),
              "info: pipeline cache: starting from 12 bytes\nngen [warning] careful\n");
}

TEST(MaterialsMessages, WithoutVerboseInfoMessagesAreDroppedAndErrorsStillWritten)
{
    const MessageSink sink = example::makeMessageSink(false);
    ::testing::internal::CaptureStderr();
    sink(Severity::Info, "hello");
    sink(Severity::Error, "broken");
    EXPECT_EQ(::testing::internal::GetCapturedStderr(), "ngen [error] broken\n");
}

TEST_F(PipelineCacheFile, AFileThatDoesNotExistReadsAsNoBytes)
{
    const auto read = example::readPipelineCacheFile((folder / "none.bin").string());
    ASSERT_TRUE(read.has_value()) << read.error().message;
    EXPECT_TRUE(read->empty());
}

TEST_F(PipelineCacheFile, ReadsWhatWasLastWritten)
{
    const std::string path = (folder / "cache.bin").string();
    const std::vector<std::byte> first(64, std::byte{1});
    const std::vector<std::byte> second = {std::byte{0}, std::byte{255}, std::byte{7}};
    ASSERT_TRUE(example::writePipelineCacheFile(path, first).has_value());
    ASSERT_TRUE(example::writePipelineCacheFile(path, second).has_value());
    EXPECT_EQ(example::readPipelineCacheFile(path).value(), second);
}

TEST_F(PipelineCacheFile, AFileThatCannotBeReadFails)
{
    // A folder is there and cannot be read as a file.
    const auto read = example::readPipelineCacheFile(folder.string());
    ASSERT_FALSE(read.has_value());
    EXPECT_NE(read.error().message.find(folder.string()), std::string::npos);
}

TEST_F(PipelineCacheFile, AFileThatCannotBeWrittenFails)
{
    const std::string path = (folder / "no_such_folder" / "cache.bin").string();
    const auto written = example::writePipelineCacheFile(path, std::vector<std::byte>(4));
    ASSERT_FALSE(written.has_value());
    EXPECT_NE(written.error().message.find(path), std::string::npos);
}
