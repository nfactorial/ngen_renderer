// Spec: rhi. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace ngen::rhi
{
    // Tells whether a handle a bind group was made from still names a live resource. A device implements it over
    // its own handle pools. One function per alternative of BindGroupEntry::resource.
    class ResourceLiveness
    {
    public:
        ResourceLiveness() = default;
        ResourceLiveness(const ResourceLiveness &) = delete;
        ResourceLiveness &operator=(const ResourceLiveness &) = delete;
        virtual ~ResourceLiveness() = default;

        [[nodiscard]] virtual bool isLive(BufferHandle buffer) const = 0;
        [[nodiscard]] virtual bool isLive(TextureHandle texture) const = 0;
        [[nodiscard]] virtual bool isLive(SamplerHandle sampler) const = 0;
    };

    // Whether the entry's handle names a live resource.
    [[nodiscard]] bool isLive(const ResourceLiveness &resources, const BindGroupEntry &entry);

    // A command list's bind group and push-constant state, and the CommandList rules about it, for every command
    // list to share as validate(Barrier, ...) is. The bound pipeline lasts the frame (as it does in a GPU command
    // buffer); a pipeline bound in the pass, its groups and its push constants last until the end of the pass, and
    // bindPipeline clears the groups and push constants.
    //
    // Each check returns InvalidArgument whose message the command list sends to its sink; a check that fails
    // changes nothing, and the command list skips the command. Whether the command list is recording, and inside a
    // pass, is the command list's to check first.
    class BindingState
    {
    public:
        // A new frame: no pipeline is bound.
        void beginFrame();

        // A new pass: no pipeline is bound in it, and no group or push constants are set. The frame's pipeline stays
        // bound.
        void beginPass();

        // Binds the pipeline for the frame and in this pass, clearing every group and the push constants. What the
        // rules need of it is copied, as the pipeline may be destroyed while it is bound.
        void bindPipeline(const GraphicsPipelineDescription &pipeline);

        // Whether a pipeline has been bound in this frame.
        [[nodiscard]] bool pipelineBound() const;

        // bindGroup's rules: a pipeline bound in this pass, a slot that is a BindingSlot, a group (null for a null or
        // stale handle) none of whose resources has been destroyed, and whose layout is the pipeline's at the slot.
        // On success the slot has a group until the pass ends or a pipeline is bound.
        [[nodiscard]] std::expected<void, ngen::Error> bindGroup(BindingSlot slot, const BindGroupDescription *group,
                                                                 const ResourceLiveness &resources);

        // pushConstants' rules: a pipeline bound in this pass, and exactly its pushConstantSize bytes. On success the
        // push constants are set until the pass ends or a pipeline is bound.
        [[nodiscard]] std::expected<void, ngen::Error> pushConstants(size_t size);

        // draw's rules: every slot whose layout in the bound pipeline is non-empty has a group, then the push
        // constants are set if the pipeline has any. With no pipeline bound there is nothing to check here.
        [[nodiscard]] std::expected<void, ngen::Error> draw() const;

    private:
        void clearPassBindings();

        // The bound pipeline's, kept apart from pipelineBound_ so their storage is reused from frame to frame.
        bool pipelineBound_ = false;
        std::array<BindGroupLayout, kBindingSlotCount> pipelineGroups_;
        uint32_t pushConstantSize_ = 0;

        bool pipelineBoundInPass_ = false;
        std::array<bool, kBindingSlotCount> groupBound_{};
        bool pushConstantsSet_ = false;
    };
} // namespace ngen::rhi
