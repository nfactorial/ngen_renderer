// Spec: renderer. Behaviour changes go through it.
//
// This is a simple sprite path, not the intended fast one. Each frame, every render list with sprites creates a new
// instance buffer and a new bind group per distinct (texture, sampler) pair, destroyed after the frame. It batches only
// sprites that are already neighbours after the layer sort: it never reorders by texture. Do not mistake it for a
// path tuned for large sprite counts.
#include "frame_group.h"
#include "sprite_path.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace ngen::renderer
{
    // The sprite shader's SPIR-V, generated from shaders/sprite.slang by the build.
    extern const unsigned char kSpriteShaderSpirv[];
    extern const size_t kSpriteShaderSpirvSize;

    namespace
    {
        constexpr uint32_t kInstanceStride = 12 * sizeof(float);

        // The Material group: the sprite's texture and sampler.
        rhi::BindGroupLayout materialLayout()
        {
            return {{{0, rhi::BindingKind::SampledTexture}, {1, rhi::BindingKind::Sampler}}};
        }

        rhi::GraphicsPipelineDescription spritePipelineDescription(const rhi::ShaderHandle shader,
                                                                   std::vector<rhi::PipelineTarget> targets)
        {
            rhi::GraphicsPipelineDescription description;
            description.vertex = {shader, "vertexMain"};
            description.fragment = {shader, "fragmentMain"};
            description.bindings = {{0, kInstanceStride, true}};
            description.attributes = {
                {0, 0, rhi::Format::R32G32B32A32Float, 0},  // position and size
                {1, 0, rhi::Format::R32G32B32A32Float, 16}, // uv
                {2, 0, rhi::Format::R32G32B32A32Float, 32}, // tint
            };
            description.topology = rhi::Topology::TriangleStrip;
            description.cull = rhi::CullMode::None;
            description.blend = rhi::BlendMode::Alpha;
            description.groups[static_cast<size_t>(rhi::BindingSlot::Frame)] = frameGroupLayout();
            description.groups[static_cast<size_t>(rhi::BindingSlot::Material)] = materialLayout();
            description.pushConstantSize = sizeof(float) * 2;
            description.targets = std::move(targets);
            return description;
        }

        // For passes with depth. Sprites are drawn over what the pass drew whatever its depth, and write none: the
        // test always passes, and is set only so the pipeline's depth use matches the pass's.
        rhi::GraphicsPipelineDescription depthSpritePipelineDescription(const rhi::ShaderHandle shader,
                                                                        std::vector<rhi::PipelineTarget> targets)
        {
            rhi::GraphicsPipelineDescription description = spritePipelineDescription(shader, std::move(targets));
            description.depth = {true, false, rhi::CompareOp::Always};
            return description;
        }

        void appendInstance(std::vector<float> &data, const Sprite &sprite)
        {
            data.insert(data.end(), sprite.position.begin(), sprite.position.end());
            data.insert(data.end(), sprite.size.begin(), sprite.size.end());
            data.insert(data.end(), sprite.uv.begin(), sprite.uv.end());
            data.insert(data.end(), sprite.tint.begin(), sprite.tint.end());
        }

        // A bind group made for one (texture, sampler) pair this frame.
        struct PairGroup
        {
            rhi::TextureHandle texture;
            rhi::SamplerHandle sampler;
            rhi::BindGroupHandle group;
        };
    } // namespace

    bool SpriteFrame::hasSprites(const size_t stage) const
    {
        return stage < stages_.size() && !stages_[stage].empty();
    }

    void SpriteFrame::record(const size_t stage, const bool passHasDepth, const rhi::BindGroupHandle frameGroup,
                             rhi::CommandList &commands) const
    {
        if (!hasSprites(stage))
        {
            return;
        }
        commands.bindPipeline(passHasDepth ? depthPipeline_ : pipeline_);
        commands.bindGroup(rhi::BindingSlot::Frame, frameGroup);
        commands.bindVertexBuffer(0, instances_);
        commands.pushConstants(std::as_bytes(std::span(targetSize_)));

        std::optional<rhi::BindGroupHandle> bound;
        for (const Batch &batch : stages_[stage])
        {
            if (!bound || !(*bound == batch.group))
            {
                commands.bindGroup(rhi::BindingSlot::Material, batch.group);
                bound = batch.group;
            }
            commands.draw(4, batch.instanceCount, 0, batch.firstInstance);
        }
    }

    std::expected<SpritePath, ngen::Error> SpritePath::create(rhi::Device &device,
                                                              std::vector<rhi::PipelineTarget> targets,
                                                              std::vector<rhi::PipelineTarget> depthTargets)
    {
        const bool withDepth = !depthTargets.empty();
        // The path owns what it creates, so an early return destroys it; room is reserved before each handle is
        // created so recording it cannot fail and leak it.
        SpritePath path(device);
        path.resources_.reserve({.pipelines = withDepth ? size_t{2} : size_t{1}, .shaders = 1});

        const std::span<const unsigned char> spirv(kSpriteShaderSpirv, kSpriteShaderSpirvSize);
        auto shader = device.createShader(rhi::ShaderDescription{std::as_bytes(spirv)});
        if (!shader)
        {
            return std::unexpected(std::move(shader.error()));
        }
        path.resources_.add(*shader);

        auto pipeline = device.createPipeline(spritePipelineDescription(*shader, std::move(targets)));
        if (!pipeline)
        {
            return std::unexpected(std::move(pipeline.error()));
        }
        path.resources_.add(*pipeline);
        path.pipeline_ = *pipeline;

        if (withDepth)
        {
            auto depthPipeline =
                device.createPipeline(depthSpritePipelineDescription(*shader, std::move(depthTargets)));
            if (!depthPipeline)
            {
                return std::unexpected(std::move(depthPipeline.error()));
            }
            path.resources_.add(*depthPipeline);
            path.depthPipeline_ = *depthPipeline;
        }
        return path;
    }

    SpritePath::SpritePath(rhi::Device &device) : device_(&device), resources_(device)
    {
    }

    std::expected<void, ngen::Error> SpritePath::prepare(const std::span<const Sprite> sprites,
                                                         const size_t stageCount, const platform::PixelSize targetSize,
                                                         SpriteFrame &frame) const
    {
        if (sprites.empty())
        {
            return {};
        }

        // Each stage's sprites by layer, lowest first, keeping list order among equal layers.
        std::vector<std::vector<const Sprite *>> byStage(stageCount);
        for (const Sprite &sprite : sprites)
        {
            byStage[sprite.stage.index].push_back(&sprite);
        }
        for (std::vector<const Sprite *> &stageSprites : byStage)
        {
            std::ranges::stable_sort(stageSprites,
                                     [](const Sprite *a, const Sprite *b) { return a->layer < b->layer; });
        }

        // Room for a bind group per sprite at most, and the instance buffer, so no add below can allocate after a
        // handle is created.
        frame.resources_ = DeviceResources(*device_);
        frame.resources_.reserve({.buffers = 1, .groups = sprites.size()});
        frame.pipeline_ = pipeline_;
        frame.depthPipeline_ = depthPipeline_;
        frame.stages_.resize(stageCount);

        std::vector<float> instanceData;
        std::vector<PairGroup> pairGroups;
        uint32_t instanceCount = 0;
        for (size_t stage = 0; stage < stageCount; ++stage)
        {
            const Sprite *previous = nullptr;
            for (const Sprite *sprite : byStage[stage])
            {
                if (previous != nullptr && previous->texture == sprite->texture &&
                    previous->sampler == sprite->sampler)
                {
                    ++frame.stages_[stage].back().instanceCount;
                }
                else
                {
                    const auto existing = std::ranges::find_if(pairGroups, [sprite](const PairGroup &pair) {
                        return pair.texture == sprite->texture && pair.sampler == sprite->sampler;
                    });
                    rhi::BindGroupHandle group;
                    if (existing != pairGroups.end())
                    {
                        group = existing->group;
                    }
                    else
                    {
                        rhi::BindGroupDescription description;
                        description.layout = materialLayout();
                        description.entries = {{0, sprite->texture}, {1, sprite->sampler}};
                        auto created = device_->createBindGroup(description);
                        if (!created)
                        {
                            return std::unexpected(std::move(created.error()));
                        }
                        group = *created;
                        frame.resources_.add(group);
                        pairGroups.push_back({sprite->texture, sprite->sampler, group});
                    }
                    frame.stages_[stage].push_back({group, 1, instanceCount});
                }
                previous = sprite;
                appendInstance(instanceData, *sprite);
                ++instanceCount;
            }
        }

        auto buffer = device_->createBuffer(rhi::BufferDescription{instanceData.size() * sizeof(float),
                                                                   rhi::BufferUsage::Vertex});
        if (!buffer)
        {
            return std::unexpected(std::move(buffer.error()));
        }
        frame.resources_.add(*buffer);
        frame.instances_ = *buffer;
        if (auto written = device_->writeBuffer(frame.instances_, 0, std::as_bytes(std::span(instanceData)));
            !written)
        {
            return std::unexpected(std::move(written.error()));
        }

        // Sprites are placed in the target's pixels, the window's for the swap chain: the frame group's rotation turns
        // them to its orientation.
        frame.targetSize_ = {static_cast<float>(targetSize.width), static_cast<float>(targetSize.height)};
        return {};
    }
} // namespace ngen::renderer
