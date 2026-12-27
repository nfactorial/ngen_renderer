// Spec: renderer. Behaviour changes go through it.
#pragma once

#include "checked_fake_device.h"
#include "error_mentions.h"
#include "forwarding_device.h"

#include <ngen/renderer/renderer.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <utility>
#include <variant>
#include <vector>

// The fixture and helpers the renderer's FakeDevice tests share. A helper used by one area stays in that area's file.
namespace ngen::renderer::tests
{
    using namespace ngen::rhi;
    using ngen::platform::PixelSize;

    inline const std::array<std::byte, 4> kBytecode{};

    // A matrix whose 16 elements are first, first + 1, ..., in Matrix4 order.
    inline Matrix4 countingMatrix(const float first)
    {
        Matrix4 matrix{};
        for (size_t i = 0; i < matrix.size(); ++i)
        {
            matrix[i] = first + static_cast<float>(i);
        }
        return matrix;
    }

    // The stage list withView() gives a renderer beside the main one, its stages and its target.
    inline constexpr StageListId kView{1};
    inline constexpr StageId kViewOpaque{0, kView};
    inline constexpr StageId kViewUi{1, kView};
    inline constexpr TextureTarget kViewTarget{TextureFormat::R16G16B16A16Float, 1};

    class RendererTest : public ::testing::Test
    {
    protected:
        // The device has `sampleCount` samples per pixel.
        explicit RendererTest(const uint32_t sampleCount = 1) : checked(sampleCount)
        {
            auto created = Renderer::create(device, RendererConfiguration{});
            EXPECT_TRUE(created.has_value());
            renderer = std::move(*created);
        }

        // Nothing the renderer does should make the device report a warning or error, unless the test provoked
        // one itself by misusing the device.
        void TearDown() override
        {
            EXPECT_EQ(checked.problems.size(), expectedProblems)
                << (checked.problems.empty() ? "" : checked.problems.front());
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

        // The default main stages and a texture stage list "View", whose stages are Opaque, with depth, and UI.
        static RendererConfiguration withView()
        {
            RendererConfiguration configuration;
            configuration.textureLists = {{"View", kViewTarget, {{"Opaque", true}, {"UI"}}, {0, 0, 1, 1}}};
            return configuration;
        }

        // A colour texture an action of "View" can draw to, with the size given.
        TextureHandle makeViewColor(const uint32_t width = 64, const uint32_t height = 32)
        {
            TextureDescription description{width, height, kViewTarget.format};
            description.renderTarget = true;
            return device.createTexture(description).value();
        }

        TextureHandle makeViewDepth(const uint32_t width = 64, const uint32_t height = 32)
        {
            TextureDescription description{width, height, TextureFormat::Depth};
            description.renderTarget = true;
            return device.createTexture(description).value();
        }

        // A material a mesh item can use, made through the renderer's store: a test material with `parameterBytes`
        // parameter bytes (so a group when above 0) and no resources, made with `depth` when asked, for the main stage
        // list unless others are given.
        static MaterialHandle makeMaterial(Renderer &target, const bool depth = true, const size_t parameterBytes = 16,
                                           std::vector<StageListId> stageLists = {StageListId{}})
        {
            MaterialDescription description;
            description.spirv = kBytecode;
            description.parameters.assign(parameterBytes, std::byte{0x2a});
            description.depth = depth;
            description.stageLists = std::move(stageLists);
            return target.materials().create(description).value();
        }

        BufferHandle makeIndexBuffer()
        {
            return device.createBuffer(BufferDescription{128, BufferUsage::Index}).value();
        }

        // An item of `indexCount` Uint16 indices from offset 0, with the world matrix counting from 33.
        static MeshItem mesh(const StageId stage, const MaterialHandle material, const BufferHandle vertices,
                             const BufferHandle indices, const uint32_t indexCount = 36)
        {
            MeshItem result;
            result.stage = stage;
            result.material = material;
            result.vertexBuffers = {{0, vertices}};
            result.indexBuffer = {indices, IndexType::Uint16, 0};
            result.indexCount = indexCount;
            result.world = countingMatrix(33);
            return result;
        }

        MeshItem mesh(const char *const stageName, const MaterialHandle material, const BufferHandle vertices,
                      const BufferHandle indices, const uint32_t indexCount = 36)
        {
            return mesh(renderer->stage(stageName).value(), material, vertices, indices, indexCount);
        }

        static Camera camera()
        {
            return {countingMatrix(1), countingMatrix(17)};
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

        static Sprite sprite(const StageId stage, const TextureHandle texture, const SamplerHandle sampler,
                             const int32_t layer = 0)
        {
            Sprite result;
            result.stage = stage;
            result.layer = layer;
            result.texture = texture;
            result.sampler = sampler;
            result.position = {10, 20};
            result.size = {30, 40};
            return result;
        }

        Sprite sprite(const char *const stageName, const TextureHandle texture, const SamplerHandle sampler,
                      const int32_t layer = 0)
        {
            return sprite(renderer->stage(stageName).value(), texture, sampler, layer);
        }

        TextureHandle makeTexture()
        {
            return device.createTexture(TextureDescription{4, 4}).value();
        }

        SamplerHandle makeSampler()
        {
            return device.createSampler(SamplerDescription{}).value();
        }

        // Finishes every frame, then begins and ends one, which frees what the finished frames were keeping.
        void finishFrames()
        {
            checked.finishFrames();
        }

        const std::vector<RecordedCommand> &onlyFrame() const
        {
            EXPECT_EQ(device.frames().size(), 1u);
            return device.frames().front();
        }

        CheckedFakeDevice checked;
        size_t expectedProblems = 0;
        FakeDevice &device = checked.device;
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
