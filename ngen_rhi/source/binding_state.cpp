// Spec: rhi-binding-state. Behaviour changes go through it.
#include <ngen/rhi/binding_state.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace ngen::rhi
{
    namespace
    {
        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument, std::move(message)));
        }

        // Whether reading `count` (above 0) elements of `stride` bytes from element `first`, each `extent` bytes long
        // from its start, from a range beginning at `offset`, ends within `size`. An overflow counts as past the end.
        bool endsWithin(const uint64_t offset, const uint32_t first, const uint32_t count, const uint64_t stride,
                        const uint64_t extent, const uint64_t size)
        {
            constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();
            const uint64_t last = static_cast<uint64_t>(first) + count - 1;
            if (stride != 0 && last > kMax / stride)
            {
                return false;
            }
            const uint64_t lastStart = last * stride;
            if (offset > kMax - lastStart)
            {
                return false;
            }
            const uint64_t start = offset + lastStart;
            return extent <= kMax - start && start + extent <= size;
        }

        // The handle a bind group entry's resource names.
        template <typename Tag>
        Handle<Tag> namedHandle(const Handle<Tag> handle)
        {
            return handle;
        }

        BufferHandle namedHandle(const BufferRange &range)
        {
            return range.buffer;
        }

        BufferHandle namedHandle(const TexelBuffer &texels)
        {
            return texels.range.buffer;
        }

        std::string name(const TextureFormat format)
        {
            switch (format)
            {
            case TextureFormat::R8G8B8A8Unorm:
                return "R8G8B8A8Unorm";
            case TextureFormat::R8G8B8A8Srgb:
                return "R8G8B8A8Srgb";
            case TextureFormat::R16G16B16A16Float:
                return "R16G16B16A16Float";
            case TextureFormat::Depth:
                return "Depth";
            }
            return "an unknown format";
        }

        // How a message names each kind of target. One overload per PipelineTarget alternative, named apart from the
        // visit that calls them so a target added later has no viable overload and fails to compile here.
        std::string alternativeName(const SwapChainTarget &)
        {
            return "SwapChainTarget";
        }

        std::string alternativeName(const TextureTarget &target)
        {
            return "TextureTarget{" + name(target.format) + ", " + std::to_string(target.sampleCount) + "}";
        }
    } // namespace

    bool isLive(const ResourceLiveness &resources, const BindGroupEntry &entry)
    {
        return std::visit([&resources](const auto &resource) { return resources.isLive(namedHandle(resource)); },
                          entry.resource);
    }

    void BindingState::beginFrame()
    {
        pipelineBound_ = false;
        pipelineTargets_.clear();
        pipelineUsesDepth_ = false;
        refusedFor_ = nullptr;
        passTarget_ = PassTarget{};
        pipelineBoundInPass_ = false;
        clearPassBindings();
        indexBuffer_.reset();
        vertexBuffers_.fill(std::nullopt);
    }

    void BindingState::beginPass(const PassTarget &target)
    {
        passTarget_ = target;
        pipelineBoundInPass_ = false;
        clearPassBindings();
        indexBuffer_.reset();
    }

    std::expected<void, ngen::Error> BindingState::bindPipeline(const GraphicsPipelineDescription &pipeline)
    {
        pipelineBound_ = true;
        pipelineGroups_ = pipeline.groups;
        pushConstantSize_ = pipeline.pushConstantSize;
        pipelineTargets_ = pipeline.targets;
        pipelineUsesDepth_ = pipeline.depth.test;
        pipelineVertexBindings_.clear();
        for (const VertexBinding &binding : pipeline.bindings)
        {
            uint64_t extent = 0;
            for (const VertexAttribute &attribute : pipeline.attributes)
            {
                if (attribute.binding == binding.binding)
                {
                    extent = std::max(extent, static_cast<uint64_t>(attribute.offset) + formatSize(attribute.format));
                }
            }
            pipelineVertexBindings_.push_back({binding.binding, binding.stride, binding.perInstance, extent});
        }
        clearPassBindings();
        // A pipeline the pass cannot use is no pipeline bound in the pass: bindGroup and pushConstants refuse too.
        auto usable = checkPassUse("bindPipeline");
        pipelineBoundInPass_ = usable.has_value();
        refusedFor_ = nullptr;
        if (!usable)
        {
            refusedFor_ = drawsToPassTarget(pipeline) ? "its depth use" : "its targets";
        }
        return usable;
    }

    bool BindingState::drawsToPassTarget(const GraphicsPipelineDescription &pipeline) const
    {
        return includesPassTarget(pipeline.targets);
    }

    bool BindingState::pipelineBound() const
    {
        return pipelineBound_;
    }

    std::expected<void, ngen::Error> BindingState::bindGroup(const BindingSlot slot, const BindGroupDescription *group,
                                                             const ResourceLiveness &resources)
    {
        if (!pipelineBoundInPass_)
        {
            return invalid("bindGroup: no pipeline is bound in this pass");
        }
        const auto index = static_cast<uint32_t>(slot);
        if (index >= kBindingSlotCount)
        {
            return invalid("bindGroup: slot " + std::to_string(index) + " is not a BindingSlot");
        }
        if (group == nullptr)
        {
            return invalid("bindGroup: the bind group handle is null or stale");
        }
        for (const BindGroupEntry &entry : group->entries)
        {
            if (!isLive(resources, entry))
            {
                return invalid("bindGroup: the resource at binding " + std::to_string(entry.binding) +
                               " has been destroyed");
            }
        }
        if (group->layout != pipelineGroups_[index])
        {
            return invalid("bindGroup: the group's layout differs from the bound pipeline's layout at slot " +
                           std::to_string(index));
        }
        groupBound_[index] = true;
        return {};
    }

    std::expected<void, ngen::Error> BindingState::pushConstants(const size_t size)
    {
        if (!pipelineBoundInPass_)
        {
            return invalid("pushConstants: no pipeline is bound in this pass");
        }
        if (size != pushConstantSize_)
        {
            return invalid("pushConstants: " + std::to_string(size) +
                           " bytes, but the bound pipeline's pushConstantSize is " + std::to_string(pushConstantSize_));
        }
        pushConstantsSet_ = true;
        return {};
    }

    std::expected<void, ngen::Error> BindingState::draw(const uint32_t vertexCount, const uint32_t instanceCount,
                                                        const uint32_t firstVertex, const uint32_t firstInstance) const
    {
        if (auto checked = checkDraw("draw"); !checked)
        {
            return checked;
        }
        if (auto perVertex = checkVertexRanges("draw", false, vertexCount, firstVertex); !perVertex)
        {
            return perVertex;
        }
        return checkVertexRanges("draw", true, instanceCount, firstInstance);
    }

    std::expected<void, ngen::Error> BindingState::bindIndexBuffer(const BufferUsage usage, const uint64_t size,
                                                                   const IndexType type, const uint64_t offset)
    {
        if ((usage & BufferUsage::Index) == static_cast<BufferUsage>(0))
        {
            return invalid("bindIndexBuffer: the buffer was not created with BufferUsage::Index");
        }
        if (offset >= size)
        {
            return invalid("bindIndexBuffer: the offset is not inside the buffer");
        }
        const uint64_t indexSize = type == IndexType::Uint16 ? 2 : 4;
        if (offset % indexSize != 0)
        {
            return invalid("bindIndexBuffer: the offset is not a multiple of the index size (" +
                           std::to_string(indexSize) + " bytes)");
        }
        indexBuffer_ = BoundIndexBuffer{size, offset, type};
        return {};
    }

    std::expected<void, ngen::Error> BindingState::bindVertexBuffer(const uint32_t binding, const BufferUsage usage,
                                                                    const uint64_t size, const uint64_t offset)
    {
        if ((usage & BufferUsage::Vertex) == static_cast<BufferUsage>(0))
        {
            return invalid("bindVertexBuffer: the buffer was not created with BufferUsage::Vertex");
        }
        if (offset >= size)
        {
            return invalid("bindVertexBuffer: the offset is not inside the buffer");
        }
        if (binding >= kMaxVertexBindings)
        {
            return invalid("bindVertexBuffer: binding " + std::to_string(binding) +
                           " is not below kMaxVertexBindings (" + std::to_string(kMaxVertexBindings) + ")");
        }
        vertexBuffers_[binding] = BoundVertexBuffer{size, offset};
        return {};
    }

    std::expected<void, ngen::Error> BindingState::drawIndexed(const uint32_t indexCount, const uint32_t instanceCount,
                                                               const uint32_t firstIndex,
                                                               const uint32_t firstInstance) const
    {
        if (!indexBuffer_)
        {
            return invalid("drawIndexed: no index buffer is bound in this pass");
        }
        if (auto checked = checkDraw("drawIndexed"); !checked)
        {
            return checked;
        }
        if (auto perInstance = checkVertexRanges("drawIndexed", true, instanceCount, firstInstance); !perInstance)
        {
            return perInstance;
        }
        const uint64_t indexSize = indexBuffer_->type == IndexType::Uint16 ? 2 : 4;
        if (indexCount > 0 &&
            !endsWithin(indexBuffer_->offset, firstIndex, indexCount, indexSize, indexSize, indexBuffer_->size))
        {
            return invalid("drawIndexed: the draw reads past the end of the index buffer");
        }
        return {};
    }

    std::expected<void, ngen::Error> BindingState::checkVertexRanges(const char *const command, const bool perInstance,
                                                                     const uint32_t count, const uint32_t first) const
    {
        if (count == 0)
        {
            return {};
        }
        for (const PipelineVertexBinding &binding : pipelineVertexBindings_)
        {
            // checkDraw has already found every binding the pipeline reads bound.
            const BoundVertexBuffer &buffer = *vertexBuffers_[binding.binding];
            if (binding.perInstance == perInstance && binding.extent > 0 &&
                !endsWithin(buffer.offset, first, count, binding.stride, binding.extent, buffer.size))
            {
                return invalid(std::string(command) + ": the draw reads past the end of the buffer bound at vertex binding " +
                               std::to_string(binding.binding));
            }
        }
        return {};
    }

    std::expected<void, ngen::Error> BindingState::checkDraw(const char *const command) const
    {
        if (!pipelineBound_)
        {
            return invalid(std::string(command) + ": no pipeline is bound");
        }
        if (auto matching = checkPassUse(command); !matching)
        {
            return matching;
        }
        if (refusedFor_ != nullptr)
        {
            return invalid(std::string(command) + ": the last pipeline bound was refused for " + refusedFor_ +
                           ", so no pipeline is bound");
        }
        for (const PipelineVertexBinding &binding : pipelineVertexBindings_)
        {
            if (!vertexBuffers_[binding.binding])
            {
                return invalid(std::string(command) + ": the bound pipeline reads vertex binding " +
                               std::to_string(binding.binding) + ", which has no buffer bound");
            }
        }
        for (uint32_t slot = 0; slot < kBindingSlotCount; ++slot)
        {
            if (!pipelineGroups_[slot].bindings.empty() && !groupBound_[slot])
            {
                return invalid(std::string(command) + ": the bound pipeline's layout at slot " + std::to_string(slot) +
                               " has bindings, but no group is bound there in this pass");
            }
        }
        if (pushConstantSize_ > 0 && !pushConstantsSet_)
        {
            return invalid(std::string(command) + ": the bound pipeline has push constants, but none were set in this "
                                                  "pass since it was bound");
        }
        return {};
    }

    bool BindingState::includesPassTarget(const std::span<const PipelineTarget> targets) const
    {
        return std::ranges::find(targets, passTarget_.color) != targets.end();
    }

    std::expected<void, ngen::Error> BindingState::checkPassUse(const char *const command) const
    {
        if (!includesPassTarget(pipelineTargets_))
        {
            const std::string target =
                std::visit([](const auto &alternative) { return alternativeName(alternative); }, passTarget_.color);
            return invalid(std::string(command) + ": the pass draws to " + target +
                           ", which is not one of the pipeline's targets");
        }
        if (pipelineUsesDepth_ == passTarget_.hasDepth)
        {
            return {};
        }
        return invalid(std::string(command) + (pipelineUsesDepth_
                                                   ? ": the pipeline uses depth, but the pass has no depth target"
                                                   : ": the pipeline does not use depth, but the pass has a depth target"));
    }

    void BindingState::clearPassBindings()
    {
        groupBound_.fill(false);
        pushConstantsSet_ = false;
    }
} // namespace ngen::rhi
