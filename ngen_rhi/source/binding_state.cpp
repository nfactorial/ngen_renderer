// Spec: rhi. Behaviour changes go through it.
#include <ngen/rhi/binding_state.h>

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
    } // namespace

    bool isLive(const ResourceLiveness &resources, const BindGroupEntry &entry)
    {
        return std::visit([&resources](const auto handle) { return resources.isLive(handle); }, entry.resource);
    }

    void BindingState::beginFrame()
    {
        pipelineBound_ = false;
        pipelineUsesDepth_ = false;
        pipelineRefused_ = false;
        passHasDepth_ = false;
        pipelineBoundInPass_ = false;
        clearPassBindings();
        indexBufferBound_ = false;
        vertexBound_.fill(false);
    }

    void BindingState::beginPass(const bool hasDepth)
    {
        passHasDepth_ = hasDepth;
        pipelineBoundInPass_ = false;
        clearPassBindings();
        indexBufferBound_ = false;
    }

    std::expected<void, ngen::Error> BindingState::bindPipeline(const GraphicsPipelineDescription &pipeline)
    {
        pipelineBound_ = true;
        pipelineGroups_ = pipeline.groups;
        pushConstantSize_ = pipeline.pushConstantSize;
        pipelineUsesDepth_ = pipeline.depth.test;
        pipelineVertexBindings_.clear();
        for (const VertexBinding &binding : pipeline.bindings)
        {
            pipelineVertexBindings_.push_back(binding.binding);
        }
        clearPassBindings();
        // A pipeline the pass cannot use is no pipeline bound in the pass: bindGroup and pushConstants refuse too.
        pipelineBoundInPass_ = pipelineUsesDepth_ == passHasDepth_;
        pipelineRefused_ = !pipelineBoundInPass_;
        return pipelineBoundInPass_ ? std::expected<void, ngen::Error>() : checkDepthUse("bindPipeline");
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

    std::expected<void, ngen::Error> BindingState::draw() const
    {
        return checkDraw("draw");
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
        indexBufferBound_ = true;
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
        vertexBound_[binding] = true;
        return {};
    }

    std::expected<void, ngen::Error> BindingState::drawIndexed() const
    {
        if (!indexBufferBound_)
        {
            return invalid("drawIndexed: no index buffer is bound in this pass");
        }
        return checkDraw("drawIndexed");
    }

    std::expected<void, ngen::Error> BindingState::checkDraw(const char *const command) const
    {
        const std::string name = command;
        if (!pipelineBound_)
        {
            return invalid(name + ": no pipeline is bound");
        }
        if (auto matching = checkDepthUse(command); !matching)
        {
            return matching;
        }
        if (pipelineRefused_)
        {
            return invalid(name + ": the last pipeline bound was refused for its depth use, so no pipeline is bound");
        }
        for (const uint32_t binding : pipelineVertexBindings_)
        {
            if (!vertexBound_[binding])
            {
                return invalid(name + ": the bound pipeline reads vertex binding " + std::to_string(binding) +
                               ", which has no buffer bound");
            }
        }
        for (uint32_t slot = 0; slot < kBindingSlotCount; ++slot)
        {
            if (!pipelineGroups_[slot].bindings.empty() && !groupBound_[slot])
            {
                return invalid(name + ": the bound pipeline's layout at slot " + std::to_string(slot) +
                               " has bindings, but no group is bound there in this pass");
            }
        }
        if (pushConstantSize_ > 0 && !pushConstantsSet_)
        {
            return invalid(name + ": the bound pipeline has push constants, but none were set in this pass since it "
                                  "was bound");
        }
        return {};
    }

    std::expected<void, ngen::Error> BindingState::checkDepthUse(const char *const command) const
    {
        if (pipelineUsesDepth_ == passHasDepth_)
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
