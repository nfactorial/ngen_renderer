// Spec: renderer, material-store. Behaviour changes go through them.
// The renderer on a real Vulkan device with validation on, presenting to a real SDL window: proves the embedded
// sprite SPIR-V, its entry points and the sprite pipelines are accepted by Vulkan, that the groups kept for sprites
// outlive the textures the game destroys safely, that a draw item's pipeline
// declaring the frame group, with a shader that reads it, is accepted too, with or without a group and push
// constants of its own, and that a mesh item drawn through a
// Standard test material draws with depth, into the window and into a texture, and that a material's pipeline from each
// test material, and of each blend on a multisampled device, is accepted.
// Labelled gpu.
#include "spirv_file.h"

#include <ngen/platform/sdl_window.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/vulkan/vulkan_device.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using ngen::platform::SdlWindow;
using ngen::rhi::vulkan::test_support::loadSpirv;

namespace
{
    // Column-major, as every Matrix4 is.
    constexpr Matrix4 kIdentityMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    // A real SDL window and a Vulkan device with validation on, attached to it. Every message above Info the device
    // sends is kept in `problems`. A test hands each handle it creates to `own`; TearDown destroys them, newest first,
    // before the device, so a failed assertion leaks nothing. A renderer or store a test makes is a local of the test
    // body, so it is gone before TearDown too.
    class VulkanRendererTest : public ::testing::Test
    {
    protected:
        explicit VulkanRendererTest(const uint32_t sampleCount = 1) : sampleCount_(sampleCount) {}

        void SetUp() override
        {
            ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
            sdlStarted_ = true;
            auto createdWindow = SdlWindow::create({"ngen_renderer vulkan test", 640, 480});
            ASSERT_TRUE(createdWindow.has_value()) << createdWindow.error().message;
            window = std::move(*createdWindow);

            DeviceDescription description{"ngen_renderer_tests", true,
                                          [this](const Severity severity, const std::string_view text) {
                                              if (severity != Severity::Info)
                                              {
                                                  problems.emplace_back(text);
                                              }
                                          },
                                          sampleCount_};
            auto createdDevice = VulkanDevice::create(std::move(description), WindowSupport::Expected);
            ASSERT_TRUE(createdDevice.has_value()) << createdDevice.error().message;
            device = std::move(*createdDevice);
            const auto handles = window->nativeWindow();
            ASSERT_TRUE(handles.has_value()) << handles.error().message;
            ASSERT_TRUE(device->attachWindow(*handles, window->pixelSize()).has_value());
        }

        // The handles go first, then the device before the window it presents to, and all before SDL_Quit. The check
        // for messages comes last, so a leak or an error while releasing fails the test that caused it.
        void TearDown() override
        {
            if (device)
            {
                device->waitIdle();
                for (auto owned = owned_.rbegin(); owned != owned_.rend(); ++owned)
                {
                    std::visit([this](const auto handle) { device->destroy(handle); }, *owned);
                }
                owned_.clear();
            }
            device.reset();
            window.reset();
            if (sdlStarted_)
            {
                SDL_Quit();
            }
            EXPECT_TRUE(problems.empty()) << problems.front();
        }

        // Makes TearDown destroy the handle, and returns it.
        template <typename HandleType> HandleType own(const HandleType handle)
        {
            owned_.emplace_back(handle);
            return handle;
        }

        // A buffer holding the data.
        BufferHandle makeBuffer(const std::span<const std::byte> data, const BufferUsage usage)
        {
            const auto buffer = device->createBuffer({data.size(), usage});
            EXPECT_TRUE(buffer.has_value()) << (buffer.has_value() ? "" : buffer.error().message);
            const BufferHandle handle = own(buffer.value_or(BufferHandle{}));
            EXPECT_TRUE(device->writeBuffer(handle, 0, data).has_value());
            return handle;
        }

        // A mesh item of a cube of side 1 about the origin, with no lights.
        MeshItem cubeItem(const StageId stage, const MaterialHandle material)
        {
            // A cube of side 2 about the origin: 8 corners, 12 triangles. Each vertex is the material's 48 bytes:
            // position, normal, tangent (with its sign) and uv0.
            const std::array<float, 24> corners{-1, -1, -1, 1, -1, -1, -1, 1, -1, 1, 1, -1,
                                                -1, -1, 1,  1, -1, 1,  -1, 1, 1,  1, 1, 1};
            std::array<float, 8 * 12> vertices{};
            for (size_t corner = 0; corner < 8; ++corner)
            {
                const std::array<float, 12> vertex{corners[corner * 3], corners[corner * 3 + 1], corners[corner * 3 + 2],
                                                   0, 0, 1, 1, 0, 0, 1, 0, 0};
                std::ranges::copy(vertex, vertices.begin() + static_cast<std::ptrdiff_t>(corner * 12));
            }
            const std::array<uint16_t, 36> indices{0, 1, 2, 2, 1, 3, 4, 6, 5, 5, 6, 7, 0, 2, 4, 4, 2, 6,
                                                   1, 5, 3, 3, 5, 7, 0, 4, 1, 1, 4, 5, 2, 3, 6, 6, 3, 7};
            MeshItem cube;
            cube.stage = stage;
            cube.material = material;
            cube.vertexBuffer = {makeBuffer(std::as_bytes(std::span(vertices)), BufferUsage::Vertex)};
            cube.indexBuffer = {makeBuffer(std::as_bytes(std::span(indices)), BufferUsage::Index), IndexType::Uint16};
            cube.indexCount = static_cast<uint32_t>(indices.size());
            cube.world = kIdentityMatrix;
            cube.world[0] = cube.world[5] = cube.world[10] = 0.5f; // scales the cube by a half
            return cube;
        }

        // An identity view, and a projection keeping x and y and mapping z from -1..1 to the reversed-Z range 1..0.
        static Camera cubeCamera()
        {
            Camera camera{kIdentityMatrix, kIdentityMatrix};
            camera.projection[10] = -0.5f;
            camera.projection[14] = 0.5f;
            return camera;
        }

        // A texture of one white pixel.
        TextureHandle makeWhiteTexture()
        {
            const auto texture = device->createTexture(TextureDescription{1, 1});
            EXPECT_TRUE(texture.has_value()) << (texture.has_value() ? "" : texture.error().message);
            const TextureHandle handle = own(texture.value_or(TextureHandle{}));
            const std::array<std::byte, 4> white{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
            EXPECT_TRUE(device->writeTexture(handle, white).has_value());
            return handle;
        }

        SamplerHandle makeSampler()
        {
            const auto sampler = device->createSampler(SamplerDescription{});
            EXPECT_TRUE(sampler.has_value()) << (sampler.has_value() ? "" : sampler.error().message);
            return own(sampler.value_or(SamplerHandle{}));
        }

        std::vector<std::string> problems;
        std::unique_ptr<SdlWindow> window;
        std::unique_ptr<Device> device;

    private:
        using OwnedHandle =
            std::variant<BufferHandle, ShaderHandle, PipelineHandle, TextureHandle, SamplerHandle, BindGroupHandle>;

        uint32_t sampleCount_;
        bool sdlStarted_ = false;
        std::vector<OwnedHandle> owned_;
    };

    class VulkanRendererMultisampledTest : public VulkanRendererTest
    {
    protected:
        VulkanRendererMultisampledTest() : VulkanRendererTest(4) {}
    };
} // namespace

TEST_F(VulkanRendererTest, RenderPresentsASpriteWithoutAWarningOrErrorFromVulkan)
{
    // A 2 x 2 texture of opaque red, green, blue and white pixels.
    const auto texture = device->createTexture(TextureDescription{2, 2});
    ASSERT_TRUE(texture.has_value()) << texture.error().message;
    own(*texture);
    const std::array<std::byte, 16> pixels{
        std::byte{255}, std::byte{0},   std::byte{0},   std::byte{255}, std::byte{0},   std::byte{255},
        std::byte{0},   std::byte{255}, std::byte{0},   std::byte{0},   std::byte{255}, std::byte{255},
        std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    ASSERT_TRUE(device->writeTexture(*texture, pixels).has_value());
    const auto sampler = device->createSampler(SamplerDescription{});
    ASSERT_TRUE(sampler.has_value()) << sampler.error().message;
    own(*sampler);

    auto renderer = Renderer::create(*device, RendererConfiguration{});
    ASSERT_TRUE(renderer.has_value()) << renderer.error().message;

    RenderList list;
    Sprite sprite;
    sprite.stage = (*renderer)->stage("UI").value();
    sprite.texture = *texture;
    sprite.sampler = *sampler;
    sprite.position = {100, 80};
    sprite.size = {200, 150};
    sprite.tint = {1, 1, 1, 0.75f};
    list.add(sprite);

    for (int frame = 0; frame < 3; ++frame)
    {
        const auto result = (*renderer)->render(list);
        ASSERT_TRUE(result.has_value()) << result.error().message;
        EXPECT_EQ(*result, FrameResult::Presented);
    }
}

// The renderer keeps the groups of the textures drawn. Each frame here destroys the texture the last one drew, while
// that frame may still be executing, and draws a new one that may take its slot, beside one that stays.
TEST_F(VulkanRendererTest, RenderPresentsSpritesWhoseTexturesAreReplacedEveryFrameWithoutAWarningOrError)
{
    auto renderer = Renderer::create(*device, RendererConfiguration{});
    ASSERT_TRUE(renderer.has_value()) << renderer.error().message;
    Sprite kept;
    kept.stage = (*renderer)->stage("UI").value();
    kept.texture = makeWhiteTexture();
    kept.sampler = makeSampler();
    kept.position = {20, 20};
    kept.size = {100, 60};
    Sprite replaced = kept;
    replaced.position = {200, 20};

    for (int frame = 0; frame < 8; ++frame)
    {
        // Not written, because writing a texture waits for the GPU.
        const auto texture = device->createTexture(TextureDescription{4, 4});
        ASSERT_TRUE(texture.has_value()) << texture.error().message;
        replaced.texture = own(*texture);
        RenderList list;
        list.add(replaced);
        list.add(kept);
        const auto result = (*renderer)->render(list);
        ASSERT_TRUE(result.has_value()) << result.error().message;
        EXPECT_EQ(*result, FrameResult::Presented);
        device->destroy(*texture);
    }
}

TEST_F(VulkanRendererTest, RenderPresentsADrawItemWhoseShaderReadsTheFrameGroupWithoutAWarningOrError)
{
    const std::vector<std::byte> code = loadSpirv(NGEN_TEST_FRAME_SHADER_PATH);
    ASSERT_FALSE(code.empty()) << "the compiled frame shader is missing: " << NGEN_TEST_FRAME_SHADER_PATH;
    const auto shader = device->createShader({code});
    ASSERT_TRUE(shader.has_value()) << shader.error().message;
    own(*shader);

    GraphicsPipelineDescription pipelineDescription;
    pipelineDescription.vertex = {*shader, "vertexMain"};
    pipelineDescription.fragment = {*shader, "fragmentMain"};
    pipelineDescription.bindings = {{0, 2 * sizeof(float)}};
    pipelineDescription.attributes = {{0, 0, Format::R32G32Float, 0}};
    pipelineDescription.cull = CullMode::None;
    pipelineDescription.groups[static_cast<size_t>(BindingSlot::Frame)] = Renderer::frameGroupLayout();
    const auto pipeline = device->createPipeline(pipelineDescription);
    ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
    own(*pipeline);

    const std::array<float, 6> vertices{0.0f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f};
    const auto buffer = device->createBuffer({sizeof(vertices), BufferUsage::Vertex});
    ASSERT_TRUE(buffer.has_value()) << buffer.error().message;
    own(*buffer);
    ASSERT_TRUE(device->writeBuffer(*buffer, 0, std::as_bytes(std::span(vertices))).has_value());

    auto renderer = Renderer::create(*device, RendererConfiguration{});
    ASSERT_TRUE(renderer.has_value()) << renderer.error().message;

    RenderList list;
    DrawItem item;
    item.stage = (*renderer)->stage("Opaque").value();
    item.pipeline = *pipeline;
    item.vertexBuffers[0] = {*buffer};
    item.vertexCount = 3;
    list.add(item);

    for (int frame = 0; frame < 3; ++frame)
    {
        const auto result = (*renderer)->render(list);
        ASSERT_TRUE(result.has_value()) << result.error().message;
        EXPECT_EQ(*result, FrameResult::Presented);
    }
}

TEST_F(VulkanRendererTest, RenderPresentsADrawItemWithAGroupAndPushConstantsWithoutAWarningOrError)
{
    const std::vector<std::byte> code = loadSpirv(NGEN_TEST_DRAW_RESOURCES_SHADER_PATH);
    ASSERT_FALSE(code.empty()) << "the compiled draw resources shader is missing: "
                               << NGEN_TEST_DRAW_RESOURCES_SHADER_PATH;
    const auto shader = device->createShader({code});
    ASSERT_TRUE(shader.has_value()) << shader.error().message;
    own(*shader);

    const BindGroupLayout layout{{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}};
    const std::array<float, 4> tint{1.0f, 0.5f, 0.25f, 1.0f};
    GraphicsPipelineDescription pipelineDescription;
    pipelineDescription.vertex = {*shader, "vertexMain"};
    pipelineDescription.fragment = {*shader, "fragmentMain"};
    pipelineDescription.cull = CullMode::None;
    pipelineDescription.groups[static_cast<size_t>(BindingSlot::Frame)] = Renderer::frameGroupLayout();
    pipelineDescription.groups[static_cast<size_t>(BindingSlot::Material)] = layout;
    pipelineDescription.pushConstantSize = sizeof(tint);
    const auto pipeline = device->createPipeline(pipelineDescription);
    ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
    own(*pipeline);

    const auto texture = device->createTexture(TextureDescription{1, 1});
    ASSERT_TRUE(texture.has_value()) << texture.error().message;
    own(*texture);
    const std::array<std::byte, 4> white{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    ASSERT_TRUE(device->writeTexture(*texture, white).has_value());
    const auto sampler = device->createSampler(SamplerDescription{});
    ASSERT_TRUE(sampler.has_value()) << sampler.error().message;
    own(*sampler);
    const auto group = device->createBindGroup({layout, {{0, *texture}, {1, *sampler}}});
    ASSERT_TRUE(group.has_value()) << group.error().message;
    own(*group);

    auto renderer = Renderer::create(*device, RendererConfiguration{});
    ASSERT_TRUE(renderer.has_value()) << renderer.error().message;

    RenderList list;
    DrawItem item;
    item.stage = (*renderer)->stage("UI").value();
    item.pipeline = *pipeline;
    item.vertexCount = 3;
    item.group = *group;

    for (int frame = 0; frame < 3; ++frame)
    {
        // The constants last one render, so each frame adds them again.
        const auto pushed = (*renderer)->frameConstants().add(std::as_bytes(std::span(tint)));
        ASSERT_TRUE(pushed.has_value()) << pushed.error().message;
        item.pushConstants = *pushed;
        list.clear();
        list.add(item);

        const auto result = (*renderer)->render(list);
        ASSERT_TRUE(result.has_value()) << result.error().message;
        EXPECT_EQ(*result, FrameResult::Presented);
    }
}

TEST_F(VulkanRendererTest, RenderPresentsAMeshItemAndASpriteInAStageWithDepthWithoutAWarningOrError)
{
    RendererConfiguration configuration;
    const auto opaqueStage = std::ranges::find_if(
        configuration.stages, [](const StageDescription &stage) { return stage.name == "Opaque"; });
    ASSERT_NE(opaqueStage, configuration.stages.end());
    opaqueStage->depth = true;
    auto renderer = Renderer::create(*device, configuration);
    ASSERT_TRUE(renderer.has_value()) << renderer.error().message;
    const StageId opaque = (*renderer)->stage("Opaque").value();

    // A Standard test material made with depth, as the Opaque stage has it.
    const std::vector<std::byte> code = loadSpirv(NGEN_TEST_STANDARD_MATERIAL_PATH);
    ASSERT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_STANDARD_MATERIAL_PATH;
    MaterialDescription materialDescription;
    materialDescription.spirv = code;
    materialDescription.depth = true;
    const auto material = (*renderer)->materials().create(materialDescription);
    ASSERT_TRUE(material.has_value()) << material.error().message;

    RenderList list;
    list.setCamera(opaque, cubeCamera());
    list.setAmbient({0.1f, 0.1f, 0.1f});
    const uint32_t directional = list.addLight(DirectionalLight{});
    const uint32_t point = list.addLight(PointLight{});
    MeshItem cube = cubeItem(opaque, *material);
    cube.lights.count = 2;
    cube.lights.indices = {directional, point};
    list.add(cube);
    Sprite sprite;
    sprite.stage = opaque;
    sprite.texture = makeWhiteTexture();
    sprite.sampler = makeSampler();
    sprite.position = {20, 20};
    sprite.size = {100, 60};
    list.add(sprite);

    for (int frame = 0; frame < 3; ++frame)
    {
        const auto result = (*renderer)->render(list);
        ASSERT_TRUE(result.has_value()) << result.error().message;
        EXPECT_EQ(*result, FrameResult::Presented);
    }
}

TEST_F(VulkanRendererTest, MaterialStoreCreatesEachTestMaterialWithAndWithoutDepthWithoutAWarningOrError)
{
    const std::array<std::byte, 4> white{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    // Two texture and sampler pairs, each texture ahead of its sampler.
    std::vector<MaterialResource> resources;
    for (int i = 0; i < 2; ++i)
    {
        const auto texture = device->createTexture(TextureDescription{1, 1});
        ASSERT_TRUE(texture.has_value()) << texture.error().message;
        own(*texture);
        ASSERT_TRUE(device->writeTexture(*texture, white).has_value());
        const auto sampler = device->createSampler(SamplerDescription{});
        ASSERT_TRUE(sampler.has_value()) << sampler.error().message;
        own(*sampler);
        resources.push_back({{*texture}});
        resources.push_back({{*sampler}});
    }

    // Each test material's parameter block and texture pairs, as its module declares them: unlit_textured's block has
    // values and two textures, at bindings 0 to 4 of set 2, and unlit_texture_only's has one texture and no values, at
    // bindings 0 and 1.
    struct TestMaterial
    {
        const char *path;
        size_t parameterBytes;
        size_t textureCount;
    };
    const std::array<TestMaterial, 4> materials{{
        {NGEN_TEST_UNLIT_MATERIAL_PATH, 16, 2},
        {NGEN_TEST_STANDARD_MATERIAL_PATH, 0, 0},
        {NGEN_TEST_MODEL_MATERIAL_PATH, 16, 0},
        {NGEN_TEST_TEXTURE_ONLY_MATERIAL_PATH, 0, 1},
    }};

    {
        MaterialStore store(*device, Renderer::frameGroupLayout(), Renderer::passGroupLayout());
        for (const TestMaterial &material : materials)
        {
            const std::vector<std::byte> code = loadSpirv(material.path);
            ASSERT_FALSE(code.empty()) << "the compiled material is missing: " << material.path;
            for (const bool depth : {true, false})
            {
                MaterialDescription description;
                description.spirv = code;
                description.parameters.assign(material.parameterBytes, std::byte{0x3f});
                description.resources.assign(
                    resources.begin(), resources.begin() + static_cast<std::ptrdiff_t>(2 * material.textureCount));
                description.depth = depth;
                const auto created = store.create(description);
                ASSERT_TRUE(created.has_value()) << material.path << ": " << created.error().message;
            }
        }
        EXPECT_EQ(store.size(), 2 * materials.size());
    }
}

TEST_F(VulkanRendererMultisampledTest, MaterialStoreCreatesAMaterialOfEachBlendWithoutAWarningOrError)
{
    ASSERT_EQ(device->sampleCount(), 4u);
    const std::vector<std::byte> code = loadSpirv(NGEN_TEST_STANDARD_MATERIAL_PATH);
    ASSERT_FALSE(code.empty()) << "the compiled material is missing: " << NGEN_TEST_STANDARD_MATERIAL_PATH;

    struct Case
    {
        const char *name;
        MaterialBlend blend;
        bool alphaToCoverage;
    };
    const std::array<Case, 6> cases{{
        {"Opaque", MaterialBlend::Opaque, false},
        {"Masked", MaterialBlend::Masked, false},
        {"Masked with alphaToCoverage", MaterialBlend::Masked, true},
        {"Premultiplied", MaterialBlend::Premultiplied, false},
        {"Additive", MaterialBlend::Additive, false},
        {"Multiply", MaterialBlend::Multiply, false},
    }};

    MaterialStore store(*device, Renderer::frameGroupLayout(), Renderer::passGroupLayout());
    for (const Case &current : cases)
    {
        for (const bool depth : {true, false})
        {
            MaterialDescription description;
            description.spirv = code;
            description.blend = current.blend;
            description.alphaToCoverage = current.alphaToCoverage;
            description.depth = depth;
            const auto created = store.create(description);
            ASSERT_TRUE(created.has_value()) << current.name << ": " << created.error().message;
        }
    }
    EXPECT_EQ(store.size(), 2 * cases.size());
}

TEST_F(VulkanRendererMultisampledTest, RenderDrawsAnActionIntoATextureTheMainListShowsWithoutAWarningOrError)
{
    ASSERT_EQ(device->sampleCount(), 4u);
    const std::vector<std::byte> materialCode = loadSpirv(NGEN_TEST_STANDARD_MATERIAL_PATH);
    ASSERT_FALSE(materialCode.empty()) << "the compiled material is missing: " << NGEN_TEST_STANDARD_MATERIAL_PATH;
    const std::vector<std::byte> shaderCode = loadSpirv(NGEN_TEST_FRAME_SHADER_PATH);
    ASSERT_FALSE(shaderCode.empty()) << "the compiled frame shader is missing: " << NGEN_TEST_FRAME_SHADER_PATH;
    const auto shader = device->createShader({shaderCode});
    ASSERT_TRUE(shader.has_value()) << shader.error().message;
    own(*shader);
    const std::array<float, 6> triangle{0.0f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f};
    const BufferHandle triangleVertices = makeBuffer(std::as_bytes(std::span(triangle)), BufferUsage::Vertex);
    const SamplerHandle sampler = makeSampler();

    for (const uint32_t samples : {1u, 4u})
    {
        SCOPED_TRACE(samples);
        const TextureTarget target{TextureFormat::R16G16B16A16Float, samples};
        RendererConfiguration configuration;
        configuration.textureLists = {{"View", target, {{"Opaque", true}}, {0, 0, 1, 1}}};
        auto renderer = Renderer::create(*device, configuration);
        ASSERT_TRUE(renderer.has_value()) << renderer.error().message;
        const StageListId view = (*renderer)->stageList("View").value();
        const StageId opaque = (*renderer)->stage("Opaque", view).value();

        TextureDescription textureDescription{64, 32, target.format};
        textureDescription.renderTarget = true;
        textureDescription.sampleCount = samples;
        const auto color = device->createTexture(textureDescription);
        ASSERT_TRUE(color.has_value()) << color.error().message;
        own(*color);
        textureDescription.format = TextureFormat::Depth;
        const auto depth = device->createTexture(textureDescription);
        ASSERT_TRUE(depth.has_value()) << depth.error().message;
        own(*depth);

        MaterialDescription materialDescription;
        materialDescription.spirv = materialCode;
        materialDescription.stageLists = {view};
        const auto material = (*renderer)->materials().create(materialDescription);
        ASSERT_TRUE(material.has_value()) << material.error().message;

        GraphicsPipelineDescription pipelineDescription;
        pipelineDescription.vertex = {*shader, "vertexMain"};
        pipelineDescription.fragment = {*shader, "fragmentMain"};
        pipelineDescription.bindings = {{0, 2 * sizeof(float)}};
        pipelineDescription.attributes = {{0, 0, Format::R32G32Float, 0}};
        pipelineDescription.cull = CullMode::None;
        pipelineDescription.groups[static_cast<size_t>(BindingSlot::Frame)] = Renderer::frameGroupLayout();
        pipelineDescription.depth = {true, true, CompareOp::GreaterOrEqual};
        pipelineDescription.targets = {target};
        const auto pipeline = device->createPipeline(pipelineDescription);
        ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
        own(*pipeline);

        RenderToTextureAction action{view, *color, *depth, {}};
        action.list.setCamera(opaque, cubeCamera());
        action.list.add(cubeItem(opaque, *material));
        DrawItem item;
        item.stage = opaque;
        item.pipeline = *pipeline;
        item.vertexBuffers[0] = {triangleVertices};
        item.vertexCount = 3;
        action.list.add(item);
        Sprite sprite;
        sprite.stage = opaque;
        sprite.texture = makeWhiteTexture();
        sprite.sampler = sampler;
        sprite.position = {4, 4};
        sprite.size = {10, 6};
        action.list.add(sprite);

        RenderList list;
        Sprite shown = sprite;
        shown.stage = (*renderer)->stage("UI").value();
        shown.texture = *color;
        shown.position = {100, 80};
        shown.size = {256, 128};
        list.add(shown);

        for (int frame = 0; frame < 3; ++frame)
        {
            const auto result = (*renderer)->render(list, {&action, 1});
            ASSERT_TRUE(result.has_value()) << result.error().message;
            EXPECT_EQ(*result, FrameResult::Presented);
        }
    }
}
