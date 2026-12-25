// Spec: rhi-descriptions, rhi-barriers. Behaviour changes go through them.
#include <ngen/rhi/descriptions.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace ngen::rhi
{
    ngen::platform::PixelSize rotateSize(const ngen::platform::PixelSize size, const SurfaceTransform transform)
    {
        if (transform == SurfaceTransform::Rotate90 || transform == SurfaceTransform::Rotate270)
        {
            return ngen::platform::PixelSize{size.height, size.width};
        }
        return size;
    }

    namespace
    {
        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument, std::move(message)));
        }

        std::string_view name(const ResourceState state)
        {
            switch (state)
            {
            case ResourceState::Undefined:
                return "Undefined";
            case ResourceState::ColorAttachment:
                return "ColorAttachment";
            case ResourceState::DepthAttachment:
                return "DepthAttachment";
            case ResourceState::ShaderRead:
                return "ShaderRead";
            case ResourceState::Present:
                return "Present";
            }
            return "an unknown state";
        }

        // The target's name in a message, and whether it ever takes the state. One overload of each per
        // BarrierTarget alternative, named apart from the visit that calls them so a target added later has no
        // viable overload and fails to compile here.
        std::string_view alternativeName(const SwapChainImage &)
        {
            return "the swap chain image";
        }

        std::string_view alternativeName(const SwapChainDepth &)
        {
            return "the swap chain depth image";
        }

        std::string_view alternativeName(const TestImage &)
        {
            return "a TestImage";
        }

        // The swap chain image is only ever rendered to and presented.
        bool alternativeTakes(const SwapChainImage &, const ResourceState state)
        {
            return state != ResourceState::ShaderRead && state != ResourceState::DepthAttachment;
        }

        // The depth image is only ever rendered to.
        bool alternativeTakes(const SwapChainDepth &, const ResourceState state)
        {
            return state != ResourceState::ColorAttachment && state != ResourceState::ShaderRead &&
                   state != ResourceState::Present;
        }

        bool alternativeTakes(const TestImage &, ResourceState)
        {
            return true;
        }

        // Vulkan 1.1's guaranteed per-stage descriptor limits. Every binding is visible to both stages, so a
        // pipeline's layouts together stay within them.
        uint32_t maxBindings(const BindingKind kind)
        {
            switch (kind)
            {
            case BindingKind::UniformBuffer:
                return 12;
            case BindingKind::SampledTexture:
                return 16;
            case BindingKind::Sampler:
                break;
            }
            return 16;
        }

        // The push-constant size every Vulkan device supports.
        constexpr uint32_t kMaxPushConstantSize = 128;

        constexpr std::array<BindingKind, 3> kBindingKinds = {BindingKind::UniformBuffer, BindingKind::SampledTexture,
                                                              BindingKind::Sampler};

        std::string_view name(const BindingKind kind)
        {
            switch (kind)
            {
            case BindingKind::UniformBuffer:
                return "UniformBuffer";
            case BindingKind::SampledTexture:
                return "SampledTexture";
            case BindingKind::Sampler:
                break;
            }
            return "Sampler";
        }

        // The resource types a binding of the kind takes.
        std::string_view takenName(const BindingKind kind)
        {
            switch (kind)
            {
            case BindingKind::UniformBuffer:
                return "BufferHandle or BufferRange";
            case BindingKind::SampledTexture:
                return "TextureHandle";
            case BindingKind::Sampler:
                break;
            }
            return "SamplerHandle";
        }

        // The kind of binding an entry's resource fills. One overload per alternative of BindGroupEntry::resource,
        // named apart from the visit that calls them so a resource added later fails to compile here.
        BindingKind alternativeKind(const BufferHandle &)
        {
            return BindingKind::UniformBuffer;
        }

        BindingKind alternativeKind(const BufferRange &)
        {
            return BindingKind::UniformBuffer;
        }

        BindingKind alternativeKind(const TextureHandle &)
        {
            return BindingKind::SampledTexture;
        }

        BindingKind alternativeKind(const SamplerHandle &)
        {
            return BindingKind::Sampler;
        }

        // The resource's type name, one overload per alternative as alternativeKind has.
        std::string_view resourceName(const BufferHandle &)
        {
            return "BufferHandle";
        }

        std::string_view resourceName(const BufferRange &)
        {
            return "BufferRange";
        }

        std::string_view resourceName(const TextureHandle &)
        {
            return "TextureHandle";
        }

        std::string_view resourceName(const SamplerHandle &)
        {
            return "SamplerHandle";
        }

        std::expected<void, ngen::Error> validateConstantIds(const ShaderEntry &entry, const std::string &field)
        {
            std::set<uint32_t> ids;
            for (size_t i = 0; i < entry.constants.size(); ++i)
            {
                const uint32_t id = entry.constants[i].id;
                if (!ids.insert(id).second)
                {
                    return invalid(field + ".constants[" + std::to_string(i) + "].id " + std::to_string(id) +
                                   " is used more than once");
                }
            }
            return {};
        }

        std::expected<void, ngen::Error> validateBindingNumbers(const BindGroupLayout &layout, const std::string &field)
        {
            std::set<uint32_t> numbers;
            for (size_t i = 0; i < layout.bindings.size(); ++i)
            {
                const uint32_t binding = layout.bindings[i].binding;
                if (!numbers.insert(binding).second)
                {
                    return invalid(field + ".bindings[" + std::to_string(i) + "].binding " + std::to_string(binding) +
                                   " is used more than once");
                }
            }
            return {};
        }

        // The layouts together hold no more bindings of each kind than its limit.
        std::expected<void, ngen::Error> validateBindingCounts(const std::span<const BindGroupLayout> layouts,
                                                               const std::string &field)
        {
            for (const BindingKind kind : kBindingKinds)
            {
                size_t count = 0;
                for (const BindGroupLayout &layout : layouts)
                {
                    count += static_cast<size_t>(std::ranges::count(layout.bindings, kind, &LayoutBinding::kind));
                }
                if (count > maxBindings(kind))
                {
                    return invalid(field + " has " + std::to_string(count) + " " + std::string(name(kind)) +
                                   " bindings, but at most " + std::to_string(maxBindings(kind)) + " are allowed");
                }
            }
            return {};
        }
    } // namespace

    uint32_t formatSize(const Format format)
    {
        switch (format)
        {
        case Format::R32G32Float:
            return 8;
        case Format::R32G32B32Float:
            return 12;
        case Format::R32G32B32A32Float:
            return 16;
        }
        return 0;
    }

    std::expected<void, ngen::Error> validate(const BufferDescription &description)
    {
        if (description.size == 0)
        {
            return invalid("BufferDescription.size must be above 0");
        }

        constexpr uint32_t knownUsage = static_cast<uint32_t>(BufferUsage::Vertex | BufferUsage::Uniform | BufferUsage::Index);
        const uint32_t usage = static_cast<uint32_t>(description.usage);
        if (usage == 0 || (usage & ~knownUsage) != 0)
        {
            return invalid("BufferDescription.usage must be a non-empty combination of Vertex, Uniform and Index");
        }
        return {};
    }

    std::expected<void, ngen::Error> validate(const ShaderDescription &description)
    {
        if (description.bytecode.empty())
        {
            return invalid("ShaderDescription.bytecode must not be empty");
        }
        return {};
    }

    std::expected<void, ngen::Error> validate(const GraphicsPipelineDescription &description)
    {
        if (description.vertex.entryPoint.empty())
        {
            return invalid("GraphicsPipelineDescription.vertex.entryPoint must not be empty");
        }
        if (description.fragment.entryPoint.empty())
        {
            return invalid("GraphicsPipelineDescription.fragment.entryPoint must not be empty");
        }
        if (auto valid = validateConstantIds(description.vertex, "GraphicsPipelineDescription.vertex"); !valid)
        {
            return valid;
        }
        if (auto valid = validateConstantIds(description.fragment, "GraphicsPipelineDescription.fragment"); !valid)
        {
            return valid;
        }

        std::set<uint32_t> bindings;
        for (size_t i = 0; i < description.bindings.size(); ++i)
        {
            const uint32_t binding = description.bindings[i].binding;
            if (binding >= kMaxVertexBindings)
            {
                return invalid("GraphicsPipelineDescription.bindings[" + std::to_string(i) + "].binding " +
                               std::to_string(binding) + " is not below kMaxVertexBindings (" +
                               std::to_string(kMaxVertexBindings) + ")");
            }
            if (!bindings.insert(binding).second)
            {
                return invalid("GraphicsPipelineDescription.bindings[" + std::to_string(i) + "].binding " +
                               std::to_string(binding) + " is used more than once");
            }
        }

        std::set<uint32_t> locations;
        for (size_t i = 0; i < description.attributes.size(); ++i)
        {
            const VertexAttribute &attribute = description.attributes[i];
            const std::string prefix = "GraphicsPipelineDescription.attributes[" + std::to_string(i) + "].";
            if (!bindings.contains(attribute.binding))
            {
                return invalid(prefix + "binding " + std::to_string(attribute.binding) +
                               " is not in GraphicsPipelineDescription.bindings");
            }
            if (!locations.insert(attribute.location).second)
            {
                return invalid(prefix + "location " + std::to_string(attribute.location) + " is used more than once");
            }
        }

        for (size_t slot = 0; slot < description.groups.size(); ++slot)
        {
            const std::string field = "GraphicsPipelineDescription.groups[" + std::to_string(slot) + "]";
            if (auto valid = validateBindingNumbers(description.groups[slot], field); !valid)
            {
                return valid;
            }
        }
        if (auto valid = validateBindingCounts(description.groups, "GraphicsPipelineDescription.groups"); !valid)
        {
            return valid;
        }
        if (description.pushConstantSize % 4 != 0 || description.pushConstantSize > kMaxPushConstantSize)
        {
            return invalid("GraphicsPipelineDescription.pushConstantSize must be a multiple of 4 and at most " +
                           std::to_string(kMaxPushConstantSize));
        }
        if (description.depth.write && !description.depth.test)
        {
            return invalid("GraphicsPipelineDescription.depth.write needs depth.test, because depth is written only by "
                           "fragments that pass the test");
        }
        return {};
    }

    std::expected<void, ngen::Error> validate(const DepthTarget &target)
    {
        if (!std::isfinite(target.clearDepth) || target.clearDepth < 0.0f || target.clearDepth > 1.0f)
        {
            return invalid("DepthTarget.clearDepth must be finite and from 0 to 1");
        }
        return {};
    }

    std::expected<void, ngen::Error> validate(const TextureDescription &description)
    {
        if (description.width == 0 || description.width > kMaxTextureSize)
        {
            return invalid("TextureDescription.width must be 1 to " + std::to_string(kMaxTextureSize));
        }
        if (description.height == 0 || description.height > kMaxTextureSize)
        {
            return invalid("TextureDescription.height must be 1 to " + std::to_string(kMaxTextureSize));
        }
        return {};
    }

    std::expected<void, ngen::Error> validate(const BindGroupDescription &description)
    {
        const BindGroupLayout &layout = description.layout;
        if (auto valid = validateBindingNumbers(layout, "BindGroupDescription.layout"); !valid)
        {
            return valid;
        }
        if (auto valid = validateBindingCounts(std::span(&layout, 1), "BindGroupDescription.layout"); !valid)
        {
            return valid;
        }

        std::set<uint32_t> filled;
        for (size_t i = 0; i < description.entries.size(); ++i)
        {
            const BindGroupEntry &entry = description.entries[i];
            const std::string prefix = "BindGroupDescription.entries[" + std::to_string(i) + "]: binding " +
                                       std::to_string(entry.binding);
            const auto binding = std::ranges::find(layout.bindings, entry.binding, &LayoutBinding::binding);
            if (binding == layout.bindings.end())
            {
                return invalid(prefix + " is not in the layout");
            }
            if (!filled.insert(entry.binding).second)
            {
                return invalid(prefix + " has more than one entry");
            }
            const BindingKind given =
                std::visit([](const auto &resource) { return alternativeKind(resource); }, entry.resource);
            if (given != binding->kind)
            {
                return invalid(prefix + " is " + std::string(name(binding->kind)) + ", which takes a " +
                               std::string(takenName(binding->kind)) + ", but the entry gives a " +
                               std::string(std::visit([](const auto &resource) { return resourceName(resource); },
                                                      entry.resource)));
            }
            if (const BufferRange *const range = std::get_if<BufferRange>(&entry.resource);
                range != nullptr && range->size == 0)
            {
                return invalid(prefix + " has a BufferRange whose size is 0");
            }
        }
        for (const LayoutBinding &binding : layout.bindings)
        {
            if (!filled.contains(binding.binding))
            {
                return invalid("BindGroupDescription.entries: binding " + std::to_string(binding.binding) +
                               " has no entry");
            }
        }
        return {};
    }

    std::expected<void, ngen::Error> validate(const BufferRange &range, const uint32_t binding,
                                              const uint64_t bufferSize, const uint32_t alignment)
    {
        const std::string prefix = "BindGroupDescription.entries: binding " + std::to_string(binding);
        if (range.offset % alignment != 0)
        {
            return invalid(prefix + " has a BufferRange offset of " + std::to_string(range.offset) +
                           ", not a multiple of bufferOffsetAlignment() (" + std::to_string(alignment) + ")");
        }
        if (range.offset > bufferSize || range.size > bufferSize - range.offset)
        {
            return invalid(prefix + " has a BufferRange that ends past the end of its buffer of " +
                           std::to_string(bufferSize) + " bytes");
        }
        return {};
    }

    std::expected<void, ngen::Error> validate(const Barrier &barrier, const ResourceState trackedState)
    {
        const auto takes = [&barrier](const ResourceState state) {
            return std::visit([state](const auto &target) { return alternativeTakes(target, state); }, barrier.target);
        };
        if (!takes(barrier.before) || !takes(barrier.after))
        {
            const ResourceState refused = takes(barrier.before) ? barrier.after : barrier.before;
            return invalid("barrier: " +
                           std::string(std::visit([](const auto &target) { return alternativeName(target); },
                                                  barrier.target)) +
                           " never takes the state " + std::string(name(refused)));
        }
        if (barrier.after == ResourceState::Undefined)
        {
            return invalid("barrier: after must not be Undefined");
        }
        if (barrier.before != trackedState)
        {
            return invalid("barrier: before is " + std::string(name(barrier.before)) + ", but the target is " +
                           std::string(name(trackedState)));
        }
        return {};
    }
} // namespace ngen::rhi
