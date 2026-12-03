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
        pipelineBoundInPass_ = false;
        clearPassBindings();
    }

    void BindingState::beginPass()
    {
        pipelineBoundInPass_ = false;
        clearPassBindings();
    }

    void BindingState::bindPipeline(const GraphicsPipelineDescription &pipeline)
    {
        pipelineBound_ = true;
        pipelineGroups_ = pipeline.groups;
        pushConstantSize_ = pipeline.pushConstantSize;
        pipelineBoundInPass_ = true;
        clearPassBindings();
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
        if (!pipelineBound_)
        {
            return {};
        }
        for (uint32_t slot = 0; slot < kBindingSlotCount; ++slot)
        {
            if (!pipelineGroups_[slot].bindings.empty() && !groupBound_[slot])
            {
                return invalid("draw: the bound pipeline's layout at slot " + std::to_string(slot) +
                               " has bindings, but no group is bound there in this pass");
            }
        }
        if (pushConstantSize_ > 0 && !pushConstantsSet_)
        {
            return invalid("draw: the bound pipeline has push constants, but none were set in this pass since it was "
                           "bound");
        }
        return {};
    }

    void BindingState::clearPassBindings()
    {
        groupBound_.fill(false);
        pushConstantsSet_ = false;
    }
} // namespace ngen::rhi
