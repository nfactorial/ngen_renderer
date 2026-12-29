// Spec: example-triangle. Behaviour changes go through it.
#include "triangle.h"

#include <ngen/rhi/descriptions.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace
{
    // Interleaved in binding 0: position at offset 0 (location 0), colour at offset 8 (location 1).
    struct Vertex
    {
        float position[2];
        float color[3];
    };

    static_assert(sizeof(Vertex) == 20);

    constexpr std::array<Vertex, 3> kVertices = {{
        {{0.0f, -0.5f}, {1.0f, 0.0f, 0.0f}},
        {{0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}},
        {{-0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}},
    }};
} // namespace

namespace example
{
    Triangle::Triangle(std::vector<std::byte> shaderBytes) : shaderBytes_(std::move(shaderBytes))
    {
    }

    Triangle::~Triangle()
    {
        destroy();
    }

    std::expected<void, ngen::Error> Triangle::create(ngen::rhi::Device &device, ngen::renderer::Renderer &renderer)
    {
        using namespace ngen::rhi;

        device_ = &device;

        const auto opaque = renderer.stage("Opaque");
        if (!opaque)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::Internal, "the renderer has no Opaque stage"));
        }
        opaque_ = *opaque;

        auto buffer = device.createBuffer({sizeof(kVertices), BufferUsage::Vertex});
        if (!buffer)
        {
            return std::unexpected(std::move(buffer.error()));
        }
        vertexBuffer_ = *buffer;

        if (auto written = device.writeBuffer(vertexBuffer_, 0, std::as_bytes(std::span(kVertices))); !written)
        {
            return std::unexpected(std::move(written.error()));
        }

        auto shader = device.createShader({shaderBytes_});
        if (!shader)
        {
            return std::unexpected(std::move(shader.error()));
        }
        shader_ = *shader;

        GraphicsPipelineDescription description;
        description.vertex = {shader_, "vertexMain"};
        description.fragment = {shader_, "fragmentMain"};
        description.bindings = {{0, sizeof(Vertex)}};
        description.attributes = {
            {0, 0, Format::R32G32Float, offsetof(Vertex, position)},
            {1, 0, Format::R32G32B32Float, offsetof(Vertex, color)},
        };
        description.cull = CullMode::None;
        description.groups[static_cast<size_t>(BindingSlot::Frame)] = renderer.frameGroupLayout();

        auto pipeline = device.createPipeline(description);
        if (!pipeline)
        {
            return std::unexpected(std::move(pipeline.error()));
        }
        pipeline_ = *pipeline;
        return {};
    }

    std::expected<void, ngen::Error> Triangle::draw(SceneFrame &frame, ngen::platform::PixelSize)
    {
        ngen::renderer::DrawItem item;
        item.stage = opaque_;
        item.pipeline = pipeline_;
        item.vertexBuffers[0] = {vertexBuffer_};
        item.vertexCount = static_cast<uint32_t>(kVertices.size());
        frame.list.add(item);
        return {};
    }

    std::vector<SceneMaterial> Triangle::materials() const
    {
        return {};
    }

    void Triangle::destroy() noexcept
    {
        if (device_ == nullptr)
        {
            return;
        }
        // Destroying a null handle is ignored, so this also cleans up after a failed create.
        device_->destroy(pipeline_);
        device_->destroy(shader_);
        device_->destroy(vertexBuffer_);
        pipeline_ = {};
        shader_ = {};
        vertexBuffer_ = {};
        device_ = nullptr;
    }
} // namespace example
