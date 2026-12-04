// Spec: renderer. Behaviour changes go through it.
// The renderer on a real Vulkan device with validation on, presenting to a real SDL window: proves the embedded
// sprite SPIR-V, its entry points and the sprite pipeline are accepted by Vulkan, and that a draw item's pipeline
// declaring the frame group, with a shader that reads it, is accepted too. Labelled gpu.
#include <ngen/platform/sdl_window.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/vulkan/vulkan_device.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using ngen::platform::SdlWindow;

TEST(VulkanRendererTest, RenderPresentsASpriteWithoutAWarningOrErrorFromVulkan)
{
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
    {
        auto window = SdlWindow::create({"ngen_renderer vulkan test", 640, 480});
        ASSERT_TRUE(window.has_value()) << window.error().message;

        auto problems = std::make_shared<std::vector<std::string>>();
        DeviceDescription description{"ngen_renderer_tests", true,
                                      [problems](const Severity severity, const std::string_view text) {
                                          if (severity != Severity::Info)
                                          {
                                              problems->emplace_back(text);
                                          }
                                      }};
        auto device = VulkanDevice::create(std::move(description), WindowSupport::Expected);
        ASSERT_TRUE(device.has_value()) << device.error().message;
        const auto handles = (*window)->nativeWindow();
        ASSERT_TRUE(handles.has_value()) << handles.error().message;
        ASSERT_TRUE((*device)->attachWindow(*handles, (*window)->pixelSize()).has_value());

        // A 2 x 2 texture of opaque red, green, blue and white pixels.
        const auto texture = (*device)->createTexture(TextureDescription{2, 2});
        ASSERT_TRUE(texture.has_value()) << texture.error().message;
        const std::array<std::byte, 16> pixels{
            std::byte{255}, std::byte{0},   std::byte{0},   std::byte{255}, std::byte{0},   std::byte{255},
            std::byte{0},   std::byte{255}, std::byte{0},   std::byte{0},   std::byte{255}, std::byte{255},
            std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        ASSERT_TRUE((*device)->writeTexture(*texture, pixels).has_value());
        const auto sampler = (*device)->createSampler(SamplerDescription{});
        ASSERT_TRUE(sampler.has_value()) << sampler.error().message;

        auto renderer = Renderer::create(**device, RendererConfiguration{});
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

        EXPECT_TRUE(problems->empty()) << problems->front();
        // The renderer is destroyed before the device it uses.
        renderer->reset();
    }
    SDL_Quit();
}

TEST(VulkanRendererTest, RenderPresentsADrawItemWhoseShaderReadsTheFrameGroupWithoutAWarningOrError)
{
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
    {
        auto window = SdlWindow::create({"ngen_renderer vulkan test", 640, 480});
        ASSERT_TRUE(window.has_value()) << window.error().message;

        auto problems = std::make_shared<std::vector<std::string>>();
        DeviceDescription description{"ngen_renderer_tests", true,
                                      [problems](const Severity severity, const std::string_view text) {
                                          if (severity != Severity::Info)
                                          {
                                              problems->emplace_back(text);
                                          }
                                      }};
        auto device = VulkanDevice::create(std::move(description), WindowSupport::Expected);
        ASSERT_TRUE(device.has_value()) << device.error().message;
        const auto handles = (*window)->nativeWindow();
        ASSERT_TRUE(handles.has_value()) << handles.error().message;
        ASSERT_TRUE((*device)->attachWindow(*handles, (*window)->pixelSize()).has_value());

        std::ifstream file(NGEN_TEST_FRAME_SHADER_PATH, std::ios::binary);
        const std::vector<char> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        ASSERT_FALSE(raw.empty()) << "the compiled frame shader is missing: " << NGEN_TEST_FRAME_SHADER_PATH;
        const std::span<const std::byte> code = std::as_bytes(std::span(raw));
        const auto shader = (*device)->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;

        GraphicsPipelineDescription pipelineDescription;
        pipelineDescription.vertex = {*shader, "vertexMain"};
        pipelineDescription.fragment = {*shader, "fragmentMain"};
        pipelineDescription.bindings = {{0, 2 * sizeof(float)}};
        pipelineDescription.attributes = {{0, 0, Format::R32G32Float, 0}};
        pipelineDescription.cull = CullMode::None;
        pipelineDescription.groups[static_cast<size_t>(BindingSlot::Frame)] = Renderer::frameGroupLayout();
        const auto pipeline = (*device)->createPipeline(pipelineDescription);
        ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;

        const std::array<float, 6> vertices{0.0f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f};
        const auto buffer = (*device)->createBuffer({sizeof(vertices), BufferUsage::Vertex});
        ASSERT_TRUE(buffer.has_value()) << buffer.error().message;
        ASSERT_TRUE((*device)->writeBuffer(*buffer, 0, std::as_bytes(std::span(vertices))).has_value());

        auto renderer = Renderer::create(**device, RendererConfiguration{});
        ASSERT_TRUE(renderer.has_value()) << renderer.error().message;

        RenderList list;
        DrawItem item;
        item.stage = (*renderer)->stage("Opaque").value();
        item.pipeline = *pipeline;
        item.vertexBuffers = {{0, *buffer}};
        item.vertexCount = 3;
        list.add(item);

        for (int frame = 0; frame < 3; ++frame)
        {
            const auto result = (*renderer)->render(list);
            ASSERT_TRUE(result.has_value()) << result.error().message;
            EXPECT_EQ(*result, FrameResult::Presented);
        }

        // Everything is destroyed before the device: the renderer first, as it uses the pipeline's device.
        renderer->reset();
        (*device)->waitIdle();
        (*device)->destroy(*pipeline);
        (*device)->destroy(*shader);
        (*device)->destroy(*buffer);
        EXPECT_TRUE(problems->empty()) << problems->front();
    }
    SDL_Quit();
}
