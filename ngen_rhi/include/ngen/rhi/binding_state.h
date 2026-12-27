// Spec: rhi-binding-state. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace ngen::rhi
{
    // Tells whether a handle still names a live resource, and what a texture is. A device implements it over its own
    // handle pools. One isLive per kind of handle a BoundResource names.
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

        // What the texture was created from; none for a null or stale handle.
        [[nodiscard]] virtual std::optional<TextureDescription> textureDescription(TextureHandle texture) const = 0;
    };

    // Whether the handle the entry's resource names, a range's or a texel buffer's being its buffer, names a live
    // resource.
    [[nodiscard]] bool isLive(const ResourceLiveness &resources, const BindGroupEntry &entry);

    // What a pass draws to, and whether it has depth.
    struct PassTarget
    {
        PipelineTarget color;
        bool hasDepth = false;
    };

    // A command list's bind group, push-constant, index buffer and vertex buffer state, and the CommandList rules
    // about it, for every command list to share as validate(Barrier, ...) is. The bound pipeline and the vertex
    // buffers last the frame (as they do in a GPU command buffer); a pipeline bound in the pass, its groups, its push
    // constants and the index buffer last until the end of the pass, and bindPipeline clears the groups and push
    // constants.
    //
    // Each check returns InvalidArgument whose message the command list sends to its sink; a check that fails
    // changes nothing (except a refused bindPipeline, which still replaces the bound pipeline and clears the groups
    // and push constants), and the command list skips the command. Whether the command list is recording, and inside a
    // pass, is the command list's to check first.
    class BindingState
    {
    public:
        // A new frame: no pipeline is bound, and no vertex buffer.
        void beginFrame();

        // A new pass drawing to the target: no pipeline is bound in it, and no group, push constants or index buffer
        // are set. The frame's pipeline and vertex buffers stay bound.
        void beginPass(const PassTarget &target);

        // Binds the pipeline for the frame, clearing every group and the push constants. What the rules need of it is
        // copied, as the pipeline may be destroyed while it is bound. A pipeline whose targets do not include the
        // pass's, then one that uses depth in a pass without depth, or one that does not in a pass with depth, is
        // InvalidArgument: it is bound for the frame but not in this pass, so every draw is refused, in this pass and
        // any later one, until a matching pipeline is bound. The description must have passed validate (its vertex
        // binding numbers are below kMaxVertexBindings).
        [[nodiscard]] std::expected<void, ngen::Error> bindPipeline(const GraphicsPipelineDescription &pipeline);

        // Whether the pipeline's targets include the pass's, the first thing bindPipeline requires. After a pass has
        // ended it still answers for that pass, and before a frame's first pass for one that draws to the swap chain.
        [[nodiscard]] bool drawsToPassTarget(const GraphicsPipelineDescription &pipeline) const;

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

        // draw's rules, in this order: a pipeline is bound in the frame, its targets include the pass's, its depth use
        // matches the pass's, its last bindPipeline was not refused, every vertex binding it reads has a buffer bound
        // in the frame, every slot whose layout is non-empty has a group, the push constants are set if the pipeline
        // has any, then the draw stays inside every bound vertex buffer it reads: a binding's extent is the largest
        // offset + formatSize of the pipeline's attributes on it; with vertexCount (per-vertex) or instanceCount
        // (per-instance) above 0, the binding's buffer offset + (first + count - 1) * stride + extent must be at most
        // the buffer's size, where overflow counts as past the end. A binding with no attributes is not read.
        [[nodiscard]] std::expected<void, ngen::Error> draw(uint32_t vertexCount, uint32_t instanceCount,
                                                            uint32_t firstVertex, uint32_t firstInstance) const;

        // bindVertexBuffer's rules, given the buffer's usage and size (the caller has checked the handle), checked in
        // this order: the usage has Vertex, the offset is inside the buffer, the binding is below kMaxVertexBindings.
        // On success the binding has a buffer for the rest of the frame, across passes and pipeline binds.
        [[nodiscard]] std::expected<void, ngen::Error> bindVertexBuffer(uint32_t binding, BufferUsage usage,
                                                                        uint64_t size, uint64_t offset);

        // bindIndexBuffer's rules, given the buffer's usage and size (the caller has checked the handle): the
        // usage has Index, and the offset is inside the buffer and a multiple of the index size. On success an
        // index buffer is bound until the pass ends.
        [[nodiscard]] std::expected<void, ngen::Error> bindIndexBuffer(BufferUsage usage, uint64_t size, IndexType type,
                                                                       uint64_t offset);

        // drawIndexed's rules: an index buffer bound in this pass, then draw's, with the range check made on
        // per-instance bindings only (which vertices it reads depends on the indices), then, with indexCount above 0,
        // index buffer offset + (firstIndex + indexCount) * index size at most the index buffer's size.
        [[nodiscard]] std::expected<void, ngen::Error> drawIndexed(uint32_t indexCount, uint32_t instanceCount,
                                                                   uint32_t firstIndex, uint32_t firstInstance) const;

    private:
        struct BoundVertexBuffer
        {
            uint64_t size = 0;
            uint64_t offset = 0;
        };

        struct BoundIndexBuffer
        {
            uint64_t size = 0;
            uint64_t offset = 0;
            IndexType type = IndexType::Uint16;
        };

        // What a draw needs of a vertex binding the pipeline reads.
        struct PipelineVertexBinding
        {
            uint32_t binding = 0;
            uint32_t stride = 0;
            bool perInstance = false;
            uint64_t extent = 0; // bytes one element reads from its start; 0 when no attribute is on the binding
        };

        [[nodiscard]] std::expected<void, ngen::Error> checkDraw(const char *command) const;
        // Whether the draw's elements, from `first`, stay inside each bound vertex buffer of the kind (per-instance or
        // per-vertex) that the pipeline reads.
        [[nodiscard]] std::expected<void, ngen::Error> checkVertexRanges(const char *command, bool perInstance,
                                                                         uint32_t count, uint32_t first) const;
        // drawsToPassTarget, given a pipeline's targets: a draw has only the bound pipeline's, copied.
        [[nodiscard]] bool includesPassTarget(std::span<const PipelineTarget> targets) const;
        // Whether the pass can use the bound pipeline: its targets, then its depth use.
        [[nodiscard]] std::expected<void, ngen::Error> checkPassUse(const char *command) const;
        void clearPassBindings();

        // The bound pipeline's, kept apart from pipelineBound_ so their storage is reused from frame to frame.
        bool pipelineBound_ = false;
        std::array<BindGroupLayout, kBindingSlotCount> pipelineGroups_;
        uint32_t pushConstantSize_ = 0;
        std::vector<PipelineVertexBinding> pipelineVertexBindings_; // the vertex bindings the pipeline reads
        std::vector<PipelineTarget> pipelineTargets_;
        bool pipelineUsesDepth_ = false;
        // What the last bindPipeline was refused for, for a message; null when it was not. While it is set draws are
        // refused, in any pass, until a pipeline is bound that the pass can use.
        const char *refusedFor_ = nullptr;

        PassTarget passTarget_;
        bool pipelineBoundInPass_ = false;
        std::array<bool, kBindingSlotCount> groupBound_{};
        bool pushConstantsSet_ = false;
        std::optional<BoundIndexBuffer> indexBuffer_;
        // Vertex buffers last the frame, as the pipeline does; the pipeline's binding numbers are below kMaxVertexBindings.
        std::array<std::optional<BoundVertexBuffer>, kMaxVertexBindings> vertexBuffers_;
    };
} // namespace ngen::rhi
