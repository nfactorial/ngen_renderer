// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/render_list.h>
#include <ngen/rhi/command_list.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace ngen::renderer
{
    // One frame's sprite resources: the instance buffer and the bind groups, and the batches that draw them. Owns
    // the buffer and groups and destroys them with itself, so the renderer keeps it alive until after endFrame.
    class SpriteFrame
    {
    public:
        SpriteFrame() = default;
        ~SpriteFrame();
        SpriteFrame(const SpriteFrame &) = delete;
        SpriteFrame &operator=(const SpriteFrame &) = delete;
        SpriteFrame(SpriteFrame &&other) noexcept;
        SpriteFrame &operator=(SpriteFrame &&other) noexcept;

        // Whether the stage has sprites to draw.
        [[nodiscard]] bool hasSprites(size_t stage) const;

        // Records the stage's sprites inside a pass: the pipeline (the depth one when the pass has depth), the frame
        // group at BindingSlot::Frame, the instance buffer and the push constants once, then each batch's group (when
        // it differs from the one bound) and its draw.
        void record(size_t stage, bool passHasDepth, rhi::BindGroupHandle frameGroup,
                    rhi::CommandList &commands) const;

    private:
        friend class SpritePath;

        // Destroys the buffer and groups, leaving the frame empty.
        void release();

        // A run of neighbouring sprites sharing a texture and sampler: one instanced draw.
        struct Batch
        {
            rhi::BindGroupHandle group;
            uint32_t instanceCount;
            uint32_t firstInstance;
        };

        rhi::Device *device_ = nullptr;
        rhi::PipelineHandle pipeline_;
        rhi::PipelineHandle depthPipeline_;
        rhi::BufferHandle instances_;
        std::vector<rhi::BindGroupHandle> groups_;
        std::array<float, 2> targetSize_{}; // the window's size in pixels, in window orientation
        std::vector<std::vector<Batch>> stages_; // indexed by stage; empty when the frame has no sprites
    };

    // The renderer's sprite shader and pipelines, on a device, destroyed with it.
    class SpritePath
    {
    public:
        // Creates the shader and the sprite pipeline and, when `withDepth`, a second pipeline for passes with depth.
        // A failure leaves nothing it created live.
        [[nodiscard]] static std::expected<SpritePath, ngen::Error> create(rhi::Device &device, bool withDepth);

        ~SpritePath();
        SpritePath(const SpritePath &) = delete;
        SpritePath &operator=(const SpritePath &) = delete;
        SpritePath(SpritePath &&other) noexcept;
        SpritePath &operator=(SpritePath &&other) noexcept;

        // Sorts each stage's sprites by layer, batches them, and creates the frame's instance buffer and bind
        // groups. Called after beginFrame; the sprites' stages must be below stageCount. An empty span creates
        // nothing.
        [[nodiscard]] std::expected<SpriteFrame, ngen::Error> prepare(std::span<const Sprite> sprites,
                                                                      size_t stageCount) const;

    private:
        SpritePath(rhi::Device &device, rhi::ShaderHandle shader);

        // Destroys the pipelines and shader, leaving the object empty.
        void release();

        rhi::Device *device_;
        rhi::ShaderHandle shader_;
        rhi::PipelineHandle pipeline_;
        rhi::PipelineHandle depthPipeline_; // null when no stage has depth
    };
} // namespace ngen::renderer
