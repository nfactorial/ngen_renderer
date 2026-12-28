// Spec: renderer. Behaviour changes go through it.
//
// This is a simple sprite path, not one tuned for large sprite counts. It draws at most a fixed budget of sprites a
// frame, the game's FrameBudget::sprites. It batches only sprites that are already neighbours after the layer sort: it
// never reorders by texture. A game with thousands of sprites draws them as draw items of its own.
#include "frame_group.h"
#include "sprite_path.h"

#include <algorithm>
#include <numeric>
#include <optional>
#include <tuple>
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
    } // namespace

    std::span<const SpriteFrame::Batch> SpriteFrame::batchesOf(const size_t stage) const
    {
        const auto found = std::ranges::equal_range(batches_, stage, {}, &Batch::stage);
        return {found.begin(), found.end()};
    }

    bool SpriteFrame::hasSprites(const size_t stage) const
    {
        return !batchesOf(stage).empty();
    }

    void SpriteFrame::record(const size_t stage, const bool passHasDepth, const rhi::BindGroupHandle frameGroup,
                             rhi::CommandList &commands) const
    {
        const std::span<const Batch> batches = batchesOf(stage);
        if (batches.empty())
        {
            return;
        }
        commands.bindPipeline(passHasDepth ? depthPipeline_ : pipeline_);
        commands.bindGroup(rhi::BindingSlot::Frame, frameGroup);
        commands.bindVertexBuffer(0, instances_, instancesOffset_);
        commands.pushConstants(std::as_bytes(std::span(targetSize_)));

        std::optional<rhi::BindGroupHandle> bound;
        for (const Batch &batch : batches)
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
                                                              std::vector<rhi::PipelineTarget> depthTargets,
                                                              const FrameBudget &budget)
    {
        static_assert(sizeof(Instance) == kInstanceStride);
        const bool withDepth = !depthTargets.empty();
        // The path owns what it creates, so an early return destroys it; room is reserved before each handle is
        // created so recording it cannot fail and leak it.
        SpritePath path(device);
        path.resources_.reserve({.buffers = path.instanceBuffers_.size(),
                                 .pipelines = withDepth ? size_t{2} : size_t{1},
                                 .shaders = 1});
        path.lists_.resize(budget.renderLists);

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

        if (budget.sprites > 0)
        {
            for (rhi::BufferHandle &instances : path.instanceBuffers_)
            {
                auto buffer = device.createBuffer(
                    rhi::BufferDescription{uint64_t{budget.sprites} * kInstanceStride, rhi::BufferUsage::Vertex});
                if (!buffer)
                {
                    return std::unexpected(std::move(buffer.error()));
                }
                path.resources_.add(*buffer);
                instances = *buffer;
            }
        }
        return path;
    }

    SpritePath::SpritePath(rhi::Device &device) : device_(&device), resources_(device)
    {
    }

    void SpritePath::releaseDeadGroups()
    {
        std::erase_if(pairGroups_, [this](const PairGroup &pair) {
            return !device_->textureDescription(pair.texture).has_value();
        });
    }

    std::expected<rhi::BindGroupHandle, ngen::Error> SpritePath::groupOf(const rhi::TextureHandle texture,
                                                                         const rhi::SamplerHandle sampler)
    {
        const auto existing = std::ranges::find_if(pairGroups_, [texture, sampler](const PairGroup &pair) {
            return pair.texture == texture && pair.sampler == sampler;
        });
        if (existing != pairGroups_.end())
        {
            return existing->group;
        }

        // Owns the group once it is made, with room reserved first, so a failure to keep the pair cannot leak it.
        PairGroup pair{texture, sampler, {}, DeviceResources(*device_)};
        pair.resources.reserve({.groups = 1});
        auto created = device_->createBindGroup({materialLayout(), {{0, texture}, {1, sampler}}});
        if (!created)
        {
            return std::unexpected(std::move(created.error()));
        }
        pair.resources.add(*created);
        pair.group = *created;
        pairGroups_.push_back(std::move(pair));
        return *created;
    }

    std::expected<const SpriteFrame *, ngen::Error> SpritePath::prepare(const size_t list,
                                                                        const std::span<const Sprite> sprites,
                                                                        const size_t firstSprite,
                                                                        const platform::PixelSize targetSize)
    {
        SpriteFrame &frame = lists_[list];
        frame.batches_.clear();
        if (sprites.empty())
        {
            return &frame;
        }

        // The sprites' places in the list, by stage, then by layer, lowest first, then in list order. The place is part
        // of the key because std::ranges::stable_sort would allocate.
        order_.resize(sprites.size());
        std::iota(order_.begin(), order_.end(), 0u);
        std::ranges::sort(order_, {}, [sprites](const uint32_t place) {
            return std::tuple(sprites[place].stage.index, sprites[place].layer, place);
        });

        instances_.clear();
        const Sprite *previous = nullptr;
        for (const uint32_t place : order_)
        {
            const Sprite &sprite = sprites[place];
            if (previous != nullptr && previous->stage == sprite.stage && previous->texture == sprite.texture &&
                previous->sampler == sprite.sampler)
            {
                ++frame.batches_.back().instanceCount;
            }
            else
            {
                auto group = groupOf(sprite.texture, sprite.sampler);
                if (!group)
                {
                    return std::unexpected(std::move(group.error()));
                }
                frame.batches_.push_back({sprite.stage.index, *group, 1, static_cast<uint32_t>(instances_.size())});
            }
            previous = &sprite;
            instances_.push_back({sprite.position, sprite.size, sprite.uv, sprite.tint});
        }

        // The device's own count, because the game may begin frames on it that the renderer does not see.
        frame.instances_ = instanceBuffers_[device_->framesBegun() % rhi::kMaxFramesInFlight];
        frame.instancesOffset_ = uint64_t{firstSprite} * kInstanceStride;
        if (auto written =
                device_->writeBuffer(frame.instances_, frame.instancesOffset_, std::as_bytes(std::span(instances_)));
            !written)
        {
            return std::unexpected(std::move(written.error()));
        }

        frame.pipeline_ = pipeline_;
        frame.depthPipeline_ = depthPipeline_;
        // Sprites are placed in the target's pixels, the window's for the swap chain: the frame group's rotation turns
        // them to its orientation.
        frame.targetSize_ = {static_cast<float>(targetSize.width), static_cast<float>(targetSize.height)};
        return &frame;
    }
} // namespace ngen::renderer
