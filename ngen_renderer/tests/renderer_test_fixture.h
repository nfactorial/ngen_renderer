// Spec: renderer. Behaviour changes go through it.
#pragma once

#include "forwarding_device.h"

#include <ngen/renderer/renderer.h>
#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// The fixture and helpers the renderer's FakeDevice tests share. A helper used by one area stays in that area's file.
namespace ngen::renderer::tests
{
    using namespace ngen::rhi;
    using ngen::platform::NativeWindow;
    using ngen::platform::PixelSize;
    using ngen::platform::Win32Handles;

    inline const std::array<std::byte, 4> kBytecode{};

    // A matrix whose 16 elements are first, first + 1, ..., in Matrix4 order.
    inline Matrix4 counting(const float first)
    {
        Matrix4 matrix{};
        for (size_t i = 0; i < matrix.size(); ++i)
        {
            matrix[i] = first + static_cast<float>(i);
        }
        return matrix;
    }

    class RendererTest : public ::testing::Test
    {
    protected:
        RendererTest()
            : device([this] {
                  DeviceDescription description;
                  description.messageSink = [this](const Severity severity, const std::string_view text) {
                      if (severity != Severity::Info)
                      {
                          problems.emplace_back(text);
                      }
                  };
                  return FakeDevice(std::move(description));
              }())
        {
            EXPECT_TRUE(device.attachWindow(NativeWindow{Win32Handles{}}, PixelSize{640, 480}).has_value());
            auto created = Renderer::create(device, RendererConfiguration{});
            EXPECT_TRUE(created.has_value());
            renderer = std::move(*created);
        }

        // Nothing the renderer does should make the device report a warning or error, unless the test provoked
        // one itself by misusing the device.
        void TearDown() override
        {
            EXPECT_EQ(problems.size(), expectedProblems) << (problems.empty() ? "" : problems.front());
        }

        // A pipeline a draw item can use: one vertex binding and the Frame group, with that depth state.
        GraphicsPipelineDescription drawItemPipeline(const DepthState depth = {})
        {
            GraphicsPipelineDescription description;
            description.vertex = {device.createShader(ShaderDescription{kBytecode}).value(), "main"};
            description.fragment = {device.createShader(ShaderDescription{kBytecode}).value(), "main"};
            description.bindings = {{0, 12}};
            description.attributes = {{0, 0, Format::R32G32B32Float, 0}};
            description.groups[static_cast<size_t>(BindingSlot::Frame)] = Renderer::frameGroupLayout();
            description.depth = depth;
            return description;
        }

        PipelineHandle makePipeline(const DepthState depth = {})
        {
            return device.createPipeline(drawItemPipeline(depth)).value();
        }

        // The default stages with Opaque given depth.
        static RendererConfiguration opaqueDepth()
        {
            RendererConfiguration configuration;
            configuration.stages[1].depth = true;
            return configuration;
        }

        // A material a mesh item can use, made through the renderer's store: a test material with `parameterBytes`
        // parameter bytes (so a group when above 0) and no resources, made with `depth` when asked.
        static MaterialHandle makeMaterial(Renderer &target, const bool depth = true, const size_t parameterBytes = 16)
        {
            MaterialDescription description;
            description.spirv = kBytecode;
            description.parameters.assign(parameterBytes, std::byte{0x2a});
            description.depth = depth;
            return target.materials().create(description).value();
        }

        BufferHandle makeIndexBuffer()
        {
            return device.createBuffer(BufferDescription{128, BufferUsage::Index}).value();
        }

        // An item of `indexCount` Uint16 indices from offset 0, with the world matrix counting from 33.
        MeshItem mesh(const char *const stageName, const MaterialHandle material, const BufferHandle vertices,
                      const BufferHandle indices, const uint32_t indexCount = 36)
        {
            MeshItem result;
            result.stage = renderer->stage(stageName).value();
            result.material = material;
            result.vertexBuffers = {{0, vertices}};
            result.indexBuffer = {indices, IndexType::Uint16, 0};
            result.indexCount = indexCount;
            result.world = counting(33);
            return result;
        }

        static Camera camera()
        {
            return {counting(1), counting(17)};
        }

        BufferHandle makeBuffer()
        {
            return device.createBuffer(BufferDescription{256, BufferUsage::Vertex}).value();
        }

        DrawItem item(const char *const stageName, const PipelineHandle pipeline, const BufferHandle buffer,
                      const uint32_t vertexCount)
        {
            DrawItem draw;
            draw.stage = renderer->stage(stageName).value();
            draw.pipeline = pipeline;
            draw.vertexBuffers = {{0, buffer}};
            draw.vertexCount = vertexCount;
            return draw;
        }

        Sprite sprite(const char *const stageName, const TextureHandle texture, const SamplerHandle sampler,
                      const int32_t layer = 0)
        {
            Sprite result;
            result.stage = renderer->stage(stageName).value();
            result.layer = layer;
            result.texture = texture;
            result.sampler = sampler;
            result.position = {10, 20};
            result.size = {30, 40};
            return result;
        }

        TextureHandle makeTexture()
        {
            return device.createTexture(TextureDescription{4, 4}).value();
        }

        SamplerHandle makeSampler()
        {
            return device.createSampler(SamplerDescription{}).value();
        }

        const std::vector<RecordedCommand> &onlyFrame() const
        {
            EXPECT_EQ(device.frames().size(), 1u);
            return device.frames().front();
        }

        std::vector<std::string> problems;
        size_t expectedProblems = 0;
        FakeDevice device;
        std::unique_ptr<Renderer> renderer;
    };

    inline constexpr Barrier kInitial{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment};
    inline constexpr Barrier kBetween{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment};
    inline const ColorTarget kClear{LoadOp::Clear, StoreOp::Store, {0, 0, 0, 1}};

    // The group the renderer bound at BindingSlot::Frame first in the frame; null when it bound none.
    inline BindGroupHandle frameGroupIn(const std::vector<RecordedCommand> &frame)
    {
        for (const RecordedCommand &command : frame)
        {
            if (const auto *bind = std::get_if<BindGroupCommand>(&command); bind != nullptr &&
                                                                          bind->slot == BindingSlot::Frame)
            {
                return bind->group;
            }
        }
        return {};
    }

    inline bool mentions(const ngen::Error &error, const std::string &text)
    {
        return error.message.find(text) != std::string::npos;
    }

    inline std::vector<std::byte> floatBytes(const std::array<float, 2> &values)
    {
        const auto bytes = std::as_bytes(std::span(values));
        return {bytes.begin(), bytes.end()};
    }

    inline std::vector<float> floatsOf(const std::vector<std::byte> &bytes)
    {
        std::vector<float> values(bytes.size() / sizeof(float));
        std::memcpy(values.data(), bytes.data(), bytes.size());
        return values;
    }

    // The groups bound at that slot, in order.
    inline std::vector<BindGroupHandle> groupsAt(const std::vector<RecordedCommand> &frame, const BindingSlot slot)
    {
        std::vector<BindGroupHandle> groups;
        for (const RecordedCommand &command : frame)
        {
            if (const auto *bind = std::get_if<BindGroupCommand>(&command); bind != nullptr && bind->slot == slot)
            {
                groups.push_back(bind->group);
            }
        }
        return groups;
    }

    // A mesh item's push constants: its world matrix then the 12 words of its packed light set.
    inline std::vector<std::byte> meshPushBytes(const Matrix4 &world, const std::array<uint32_t, 12> &lightSet)
    {
        std::vector<std::byte> bytes(sizeof(Matrix4) + sizeof(lightSet));
        std::memcpy(bytes.data(), world.data(), sizeof(Matrix4));
        std::memcpy(bytes.data() + sizeof(Matrix4), lightSet.data(), sizeof(lightSet));
        return bytes;
    }

    // Every recorded command of that type, in order.
    template <typename Command>
    std::vector<Command> commandsOf(const std::vector<RecordedCommand> &frame)
    {
        std::vector<Command> found;
        for (const RecordedCommand &command : frame)
        {
            if (const auto *match = std::get_if<Command>(&command))
            {
                found.push_back(*match);
            }
        }
        return found;
    }

    inline std::vector<PipelineHandle> pipelinesBoundIn(const std::vector<RecordedCommand> &frame)
    {
        std::vector<PipelineHandle> pipelines;
        for (const BindPipelineCommand &bind : commandsOf<BindPipelineCommand>(frame))
        {
            pipelines.push_back(bind.pipeline);
        }
        return pipelines;
    }
} // namespace ngen::renderer::tests
