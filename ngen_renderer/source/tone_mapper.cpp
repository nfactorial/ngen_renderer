// Spec: tone-mapper. Behaviour changes go through it.
#include "device_resources.h"
#include "frame_group.h"

#include <ngen/renderer/tone_mapper.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace ngen::renderer
{
    // The tone mapping shader's SPIR-V, generated from shaders/tone_mapper.slang by the build.
    extern const unsigned char kToneMapperShaderSpirv[];
    extern const size_t kToneMapperShaderSpirvSize;

    namespace
    {
        // The Material group: the sampler and the texture tone mapped.
        rhi::BindGroupLayout materialLayout()
        {
            return {{{0, rhi::BindingKind::Sampler}, {1, rhi::BindingKind::SampledTexture}}};
        }

        rhi::GraphicsPipelineDescription pipelineDescription(const rhi::ShaderHandle shader,
                                                             std::vector<rhi::PipelineTarget> targets)
        {
            rhi::GraphicsPipelineDescription description;
            description.vertex = {shader, "vertexMain"};
            description.fragment = {shader, "fragmentMain"};
            description.topology = rhi::Topology::TriangleStrip;
            description.cull = rhi::CullMode::None;
            description.groups[static_cast<size_t>(rhi::BindingSlot::Frame)] = frameGroupLayout();
            description.groups[static_cast<size_t>(rhi::BindingSlot::Material)] = materialLayout();
            description.pushConstantSize = sizeof(std::array<float, 4>); // the area
            description.targets = std::move(targets);
            return description;
        }
    } // namespace

    // `resources` owns whatever has been created, so it also cleans up after a create that fails part way.
    struct ToneMapper::Impl
    {
        explicit Impl(rhi::Device &owner) : device(owner), resources(owner)
        {
        }

        rhi::Device &device;
        DeviceResources resources; // owns the shader, pipeline and sampler
        rhi::PipelineHandle pipeline; // named by each item
        rhi::SamplerHandle sampler; // named by each group
    };

    ToneMapper::ToneMapper(std::unique_ptr<Impl> impl) : impl_(std::move(impl))
    {
    }

    ToneMapper::~ToneMapper() = default;
    ToneMapper::ToneMapper(ToneMapper &&) noexcept = default;
    ToneMapper &ToneMapper::operator=(ToneMapper &&) noexcept = default;

    std::expected<ToneMapper, ngen::Error> ToneMapper::create(rhi::Device &device,
                                                              std::vector<rhi::PipelineTarget> targets)
    {
        for (const rhi::PipelineTarget &target : targets)
        {
            if (const auto *const texture = std::get_if<rhi::TextureTarget>(&target);
                texture != nullptr && texture->format == rhi::TextureFormat::R8G8B8A8Srgb)
            {
                return std::unexpected(ngen::makeError(
                    ngen::ErrorCode::InvalidArgument,
                    "ToneMapper::create: targets holds a TextureTarget of R8G8B8A8Srgb, which would encode the sRGB "
                    "output twice"));
            }
        }

        // Made before anything is created, so that each handle has an owner as soon as it exists.
        auto impl = std::make_unique<Impl>(device);
        impl->resources.reserve({.pipelines = 1, .shaders = 1, .samplers = 1});

        const std::span<const unsigned char> spirv(kToneMapperShaderSpirv, kToneMapperShaderSpirvSize);
        auto shader = device.createShader(rhi::ShaderDescription{std::as_bytes(spirv)});
        if (!shader)
        {
            return std::unexpected(std::move(shader.error()));
        }
        impl->resources.add(*shader);

        auto pipeline = device.createPipeline(pipelineDescription(*shader, std::move(targets)));
        if (!pipeline)
        {
            return std::unexpected(std::move(pipeline.error()));
        }
        impl->resources.add(*pipeline);
        impl->pipeline = *pipeline;

        auto sampler = device.createSampler({rhi::Filter::Linear, rhi::Filter::Linear, rhi::AddressMode::ClampToEdge,
                                             rhi::AddressMode::ClampToEdge});
        if (!sampler)
        {
            return std::unexpected(std::move(sampler.error()));
        }
        impl->resources.add(*sampler);
        impl->sampler = *sampler;

        return ToneMapper(std::move(impl));
    }

    std::expected<rhi::BindGroupHandle, ngen::Error> ToneMapper::createGroup(const rhi::TextureHandle source) const
    {
        return impl_->device.createBindGroup({materialLayout(), {{0, impl_->sampler}, {1, source}}});
    }

    std::expected<DrawItem, ngen::Error> ToneMapper::item(const StageId stage, const rhi::BindGroupHandle source,
                                                          FrameConstants &constants,
                                                          const std::array<float, 4> &area) const
    {
        auto pushed = constants.add(std::as_bytes(std::span(area)));
        if (!pushed)
        {
            return std::unexpected(std::move(pushed.error()));
        }
        DrawItem draw;
        draw.stage = stage;
        draw.pipeline = impl_->pipeline;
        draw.vertexCount = 4;
        draw.group = source;
        draw.pushConstants = *pushed;
        return draw;
    }
} // namespace ngen::renderer
