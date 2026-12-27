// Spec: renderer. Behaviour changes go through it.
#pragma once

#include "device_resources.h"

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/renderer/render_list.h>
#include <ngen/rhi/command_list.h>
#include <ngen/rhi/descriptions.h>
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
    // One render list's sprite resources for a frame: the instance buffer and the bind groups, and the batches that draw them. Owns
    // the buffer and groups, through `DeviceResources`, and destroys them with itself, so the renderer keeps it alive
    // until after endFrame.
    class SpriteFrame
    {
    public:
        SpriteFrame() = default;

        // Whether the stage has sprites to draw.
        [[nodiscard]] bool hasSprites(size_t stage) const;

        // Records the stage's sprites inside a pass: the pipeline (the depth one when the pass has depth), the frame
        // group at BindingSlot::Frame, the instance buffer and the push constants once, then each batch's group (when
        // it differs from the one bound) and its draw.
        void record(size_t stage, bool passHasDepth, rhi::BindGroupHandle frameGroup,
                    rhi::CommandList &commands) const;

    private:
        friend class SpritePath;

        // A run of neighbouring sprites sharing a texture and sampler: one instanced draw.
        struct Batch
        {
            rhi::BindGroupHandle group;
            uint32_t instanceCount;
            uint32_t firstInstance;
        };

        DeviceResources resources_; // owns the instance buffer and the bind groups
        rhi::PipelineHandle pipeline_;
        rhi::PipelineHandle depthPipeline_;
        rhi::BufferHandle instances_;
        std::array<float, 2> targetSize_{}; // in pixels; the window's is in window orientation
        std::vector<std::vector<Batch>> stages_; // indexed by stage; empty when the list has no sprites
    };

    // The renderer's sprite shader and pipelines, on a device, destroyed with it.
    class SpritePath
    {
    public:
        // Creates the shader and the sprite pipeline, which draws to `targets`, and, when there are any `depthTargets`,
        // a second pipeline for passes with depth, which draws to those. Each target is listed once, and there is at
        // least one in `targets`. A failure leaves nothing it created live.
        [[nodiscard]] static std::expected<SpritePath, ngen::Error> create(
            rhi::Device &device, std::vector<rhi::PipelineTarget> targets,
            std::vector<rhi::PipelineTarget> depthTargets);

        // Sorts each stage's sprites, all of one render list, by layer, batches them, and creates their instance buffer
        // and bind groups. `targetSize` is the size of what they are drawn to, the window's in window orientation.
        // Called after beginFrame; the sprites' stages must be below stageCount. An empty span creates nothing. `frame`
        // is empty, and owns whatever is created, also when a step fails, so the caller decides when it is released:
        // after endFrame. A frame whose prepare failed is only destroyed.
        [[nodiscard]] std::expected<void, ngen::Error> prepare(std::span<const Sprite> sprites, size_t stageCount,
                                                               platform::PixelSize targetSize,
                                                               SpriteFrame &frame) const;

    private:
        explicit SpritePath(rhi::Device &device);

        rhi::Device *device_; // what prepare creates the frame's resources on
        DeviceResources resources_; // owns the shader and pipelines
        rhi::PipelineHandle pipeline_;
        rhi::PipelineHandle depthPipeline_; // null when no stage has depth
    };
} // namespace ngen::renderer
