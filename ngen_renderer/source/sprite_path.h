// Spec: renderer. Behaviour changes go through it.
#pragma once

#include "device_resources.h"

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/renderer/configuration.h>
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
    // What one render list's sprites draw in the frame being recorded: the batches, and where their instances are. It
    // owns no resource, and the sprite path fills it again each frame, reusing its storage.
    class SpriteFrame
    {
    public:
        SpriteFrame() = default;

        // Whether the stage has sprites to draw.
        [[nodiscard]] bool hasSprites(size_t stage) const;

        // Records the stage's sprites inside a pass: the pipeline (the depth one when the pass has depth), the frame
        // group at BindingSlot::Frame, the instance buffer, from the list's first instance, and the push constants
        // once, then each batch's group (when it differs from the one bound) and its draw.
        void record(size_t stage, bool passHasDepth, rhi::BindGroupHandle frameGroup,
                    rhi::CommandList &commands) const;

    private:
        friend class SpritePath;

        // A run of neighbouring sprites of a stage sharing a texture and sampler: one instanced draw.
        struct Batch
        {
            size_t stage;
            rhi::BindGroupHandle group;
            uint32_t instanceCount;
            uint32_t firstInstance; // counted from the list's first
        };

        [[nodiscard]] std::span<const Batch> batchesOf(size_t stage) const;

        rhi::PipelineHandle pipeline_;
        rhi::PipelineHandle depthPipeline_;
        rhi::BufferHandle instances_;
        uint64_t instancesOffset_ = 0;      // of the list's first instance, in bytes
        std::array<float, 2> targetSize_{}; // in pixels; the window's is in window orientation
        std::vector<Batch> batches_;        // in draw order, so by stage; empty when the list has no sprites
    };

    // The renderer's sprite shader and pipelines, the instance buffers of the budget's sprites, and the bind group of
    // each texture and sampler drawn together, on a device, destroyed with it.
    //
    // There is an instance buffer for each frame that may be in flight. The device's framesBegun() picks the frame's:
    // the last frame that used it is kMaxFramesInFlight frames back, which the device has finished once beginFrame has
    // returned a command list, so nothing the GPU may still be reading is overwritten.
    class SpritePath
    {
    public:
        // Creates the shader and the sprite pipeline, which draws to `targets`, and, when there are any `depthTargets`,
        // a second pipeline for passes with depth, which draws to those, and the instance buffers, none for a budget of
        // no sprites. Each target is listed once, and there is at least one in `targets`. A failure leaves nothing it
        // created live.
        [[nodiscard]] static std::expected<SpritePath, ngen::Error> create(
            rhi::Device &device, std::vector<rhi::PipelineTarget> targets,
            std::vector<rhi::PipelineTarget> depthTargets, const FrameBudget &budget);

        // Destroys the groups whose texture the game has destroyed. Called in a frame with sprites, after beginFrame
        // and before any prepare, so no frame binds one of them again and the device frees each once the frames that
        // did have finished.
        void releaseDeadGroups();

        // Sorts each stage's sprites, all of one render list, by layer, batches them, and writes their instances to the
        // frame's buffer. `list` is the render list's index in the frame, below the budget's renderLists, and
        // `firstSprite` how many sprites the lists before it have; the frame's are within the budget. `targetSize` is
        // the size of what they are drawn to, the window's in window orientation. Called after beginFrame. Returns what
        // the list draws, empty for an empty span, which is valid until the list of that index is prepared again.
        [[nodiscard]] std::expected<const SpriteFrame *, ngen::Error> prepare(size_t list,
                                                                              std::span<const Sprite> sprites,
                                                                              size_t firstSprite,
                                                                              platform::PixelSize targetSize);

    private:
        // The bind group of a texture and sampler, kept from the first frame that draws them together.
        struct PairGroup
        {
            rhi::TextureHandle texture;
            rhi::SamplerHandle sampler;
            rhi::BindGroupHandle group;
            DeviceResources resources; // owns the group
        };

        // A sprite's vertex data, as the pipeline reads it.
        struct Instance
        {
            std::array<float, 2> position;
            std::array<float, 2> size;
            std::array<float, 4> uv;
            std::array<float, 4> tint;
        };

        explicit SpritePath(rhi::Device &device);

        // The pair's kept group, made now when it has none.
        [[nodiscard]] std::expected<rhi::BindGroupHandle, ngen::Error> groupOf(rhi::TextureHandle texture,
                                                                               rhi::SamplerHandle sampler);

        rhi::Device *device_;
        DeviceResources resources_; // owns the shader, the pipelines and the instance buffers
        rhi::PipelineHandle pipeline_;
        rhi::PipelineHandle depthPipeline_; // null when no stage has depth
        std::array<rhi::BufferHandle, rhi::kMaxFramesInFlight> instanceBuffers_; // null when the budget has no sprites
        std::vector<PairGroup> pairGroups_;
        std::vector<SpriteFrame> lists_; // one for each render list of the budget
        // What prepare works in, kept for their storage.
        std::vector<uint32_t> order_;
        std::vector<Instance> instances_;
    };
} // namespace ngen::renderer
