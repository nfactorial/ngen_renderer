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

    bool isSampleCount(const uint32_t samples)
    {
        return samples == 1 || samples == 2 || samples == 4 || samples == 8;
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

        // The traits of each kind of target. One overload per BarrierTarget alternative, named apart from the visit
        // that calls them so a target added later has no viable overload and fails to compile here.
        BarrierTargetTraits alternativeTraits(const SwapChainImage &)
        {
            return {.name = "the swap chain image",
                    .shaderReadable = false,
                    .deviceImage = true,
                    .colorRenderable = true,
                    .depthRenderable = false,
                    .presentable = true};
        }

        BarrierTargetTraits alternativeTraits(const SwapChainDepth &)
        {
            return {.name = "the swap chain's depth image",
                    .shaderReadable = false,
                    .deviceImage = true,
                    .colorRenderable = false,
                    .depthRenderable = true,
                    .presentable = false};
        }

        BarrierTargetTraits alternativeTraits(const TextureHandle &)
        {
            return {.name = "a render target texture",
                    .shaderReadable = true,
                    .deviceImage = true,
                    .colorRenderable = true,
                    .depthRenderable = true,
                    .presentable = false};
        }

        BarrierTargetTraits alternativeTraits(const TestImage &)
        {
            return {.name = "a TestImage",
                    .shaderReadable = true,
                    .deviceImage = false,
                    .colorRenderable = true,
                    .depthRenderable = true,
                    .presentable = true};
        }

        // How each kind of target is spelled, one overload per alternative as for the traits.
        std::string alternativeSpelling(const SwapChainImage &)
        {
            return "SwapChainImage";
        }

        std::string alternativeSpelling(const SwapChainDepth &)
        {
            return "SwapChainDepth";
        }

        std::string alternativeSpelling(const TextureHandle &texture)
        {
            return "Texture{" + std::to_string(texture.index) + ", " + std::to_string(texture.generation) + "}";
        }

        std::string alternativeSpelling(const TestImage &image)
        {
            return "TestImage{" + std::to_string(image.id) + "}";
        }

        // Whether a target with these traits ever takes the state.
        bool takes(const BarrierTargetTraits &traits, const ResourceState state)
        {
            switch (state)
            {
            case ResourceState::ColorAttachment:
                return traits.colorRenderable;
            case ResourceState::DepthAttachment:
                return traits.depthRenderable;
            case ResourceState::ShaderRead:
                return traits.shaderReadable;
            case ResourceState::Present:
                return traits.presentable;
            case ResourceState::Undefined:
                break;
            }
            return true;
        }

        // The push-constant size every Vulkan device supports.
        constexpr uint32_t kMaxPushConstantSize = 128;

        std::string_view name(const BindingKind kind)
        {
            switch (kind)
            {
            case BindingKind::UniformBuffer:
                return "UniformBuffer";
            case BindingKind::SampledTexture:
                return "SampledTexture";
            case BindingKind::Sampler:
                return "Sampler";
            case BindingKind::StorageBuffer:
                return "StorageBuffer";
            case BindingKind::TexelBuffer:
                break;
            }
            return "TexelBuffer";
        }

        std::string_view name(const TextureDimension dimension)
        {
            switch (dimension)
            {
            case TextureDimension::Texture1D:
                return "Texture1D";
            case TextureDimension::Texture1DArray:
                return "Texture1DArray";
            case TextureDimension::Texture2D:
                return "Texture2D";
            case TextureDimension::Texture2DArray:
                return "Texture2DArray";
            case TextureDimension::Texture3D:
                return "Texture3D";
            case TextureDimension::TextureCube:
                return "TextureCube";
            case TextureDimension::TextureCubeArray:
                return "TextureCubeArray";
            }
            return "an unknown dimension";
        }

        // Whether `layers` is a number of layers the dimension has.
        bool layersFit(const TextureDimension dimension, const uint32_t layers)
        {
            switch (dimension)
            {
            case TextureDimension::Texture1D:
            case TextureDimension::Texture2D:
            case TextureDimension::Texture3D:
                return layers == 1;
            case TextureDimension::TextureCube:
                return layers == 6;
            case TextureDimension::TextureCubeArray:
                return layers % 6 == 0;
            case TextureDimension::Texture1DArray:
            case TextureDimension::Texture2DArray:
                break;
            }
            return true;
        }

        // A field of a TextureDescription that must be from 1 to max.
        std::expected<void, ngen::Error> validateExtent(const uint32_t value, const uint32_t max,
                                                        const std::string_view field)
        {
            if (value == 0 || value > max)
            {
                return invalid("TextureDescription." + std::string(field) + " is " + std::to_string(value) +
                               ", but must be 1 to " + std::to_string(max));
            }
            return {};
        }

        // The resource types a binding of the kind takes.
        std::string_view takenName(const BindingKind kind)
        {
            switch (kind)
            {
            case BindingKind::UniformBuffer:
            case BindingKind::StorageBuffer:
                return "BufferHandle or BufferRange";
            case BindingKind::TexelBuffer:
                return "TexelBuffer";
            case BindingKind::SampledTexture:
                return "TextureHandle";
            case BindingKind::Sampler:
                break;
            }
            return "SamplerHandle";
        }

        // Whether an entry's resource can fill a binding of the kind. One overload per alternative of
        // BindGroupEntry::resource, named apart from the visit that calls them so a resource added later fails to
        // compile here.
        bool alternativeFits(const BufferHandle &, const BindingKind kind)
        {
            return kind == BindingKind::UniformBuffer || kind == BindingKind::StorageBuffer;
        }

        bool alternativeFits(const BufferRange &, const BindingKind kind)
        {
            return kind == BindingKind::UniformBuffer || kind == BindingKind::StorageBuffer;
        }

        bool alternativeFits(const TexelBuffer &, const BindingKind kind)
        {
            return kind == BindingKind::TexelBuffer;
        }

        bool alternativeFits(const TextureHandle &, const BindingKind kind)
        {
            return kind == BindingKind::SampledTexture;
        }

        bool alternativeFits(const SamplerHandle &, const BindingKind kind)
        {
            return kind == BindingKind::Sampler;
        }

        // The resource's type name, one overload per alternative as alternativeFits has.
        std::string_view resourceName(const BufferHandle &)
        {
            return "BufferHandle";
        }

        std::string_view resourceName(const BufferRange &)
        {
            return "BufferRange";
        }

        std::string_view resourceName(const TexelBuffer &)
        {
            return "TexelBuffer";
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

        // Binding numbers are unique, each count is at least 1, and 1 for a UniformBuffer, and only a SampledTexture
        // has a dimension other than the default.
        std::expected<void, ngen::Error> validateBindings(const BindGroupLayout &layout, const std::string &field)
        {
            std::set<uint32_t> numbers;
            for (size_t i = 0; i < layout.bindings.size(); ++i)
            {
                const LayoutBinding &binding = layout.bindings[i];
                const std::string prefix =
                    field + ".bindings[" + std::to_string(i) + "].binding " + std::to_string(binding.binding);
                if (!numbers.insert(binding.binding).second)
                {
                    return invalid(prefix + " is used more than once");
                }
                if (binding.count == 0)
                {
                    return invalid(prefix + " has a count of 0, but a count is at least 1");
                }
                if (binding.kind == BindingKind::UniformBuffer && binding.count != 1)
                {
                    return invalid(prefix + " is a UniformBuffer with a count of " + std::to_string(binding.count) +
                                   ", but a UniformBuffer's count is 1");
                }
                if (binding.kind != BindingKind::SampledTexture && binding.dimension != LayoutBinding{}.dimension)
                {
                    return invalid(prefix + " is a " + std::string(name(binding.kind)) + " with the dimension " +
                                   std::string(name(binding.dimension)) +
                                   ", but only a SampledTexture has a dimension");
                }
            }
            return {};
        }

        // The elements of the kind that the layouts together hold.
        uint64_t elementCount(const std::span<const BindGroupLayout> layouts, const BindingKind kind)
        {
            uint64_t count = 0;
            for (const BindGroupLayout &layout : layouts)
            {
                for (const LayoutBinding &binding : layout.bindings)
                {
                    count += binding.kind == kind ? binding.count : 0;
                }
            }
            return count;
        }

        // The layouts together stay within Vulkan 1.1's guaranteed per-stage descriptor limits: every binding is
        // visible to both stages.
        std::expected<void, ngen::Error> validateElementCounts(const std::span<const BindGroupLayout> layouts,
                                                               const std::string &field)
        {
            struct Limit
            {
                std::string_view kinds;
                uint64_t count;
                uint32_t max;
            };
            const std::array<Limit, 4> limits = {{
                {"UniformBuffer", elementCount(layouts, BindingKind::UniformBuffer), 12},
                // Vulkan counts a uniform texel buffer as a sampled image.
                {"SampledTexture and TexelBuffer",
                 elementCount(layouts, BindingKind::SampledTexture) + elementCount(layouts, BindingKind::TexelBuffer), 16},
                {"Sampler", elementCount(layouts, BindingKind::Sampler), 16},
                {"StorageBuffer", elementCount(layouts, BindingKind::StorageBuffer), 4},
            }};
            for (const Limit &limit : limits)
            {
                if (limit.count > limit.max)
                {
                    return invalid(field + " has " + std::to_string(limit.count) + " " + std::string(limit.kinds) +
                                   " bindings, counting each array element, but at most " + std::to_string(limit.max) +
                                   " are allowed");
                }
            }
            return {};
        }

        // What a pipeline draws to: at least one target, each listed once, and a texture's of a colour format and a
        // number of samples a texture can have.
        std::expected<void, ngen::Error> validateTargets(const std::span<const PipelineTarget> targets)
        {
            if (targets.empty())
            {
                return invalid("GraphicsPipelineDescription.targets must not be empty");
            }
            for (size_t i = 0; i < targets.size(); ++i)
            {
                const std::string prefix = "GraphicsPipelineDescription.targets[" + std::to_string(i) + "]";
                const std::span<const PipelineTarget> earlier = targets.first(i);
                if (std::ranges::find(earlier, targets[i]) != earlier.end())
                {
                    return invalid(prefix + " is listed more than once");
                }
                const TextureTarget *const texture = std::get_if<TextureTarget>(&targets[i]);
                if (texture == nullptr)
                {
                    continue;
                }
                if (texture->format < TextureFormat::R8G8B8A8Unorm || texture->format >= TextureFormat::Depth)
                {
                    return invalid(prefix + ".format is not a colour TextureFormat");
                }
                if (!isSampleCount(texture->sampleCount))
                {
                    return invalid(prefix + ".sampleCount is " + std::to_string(texture->sampleCount) +
                                   ", but must be 1, 2, 4 or 8");
                }
            }
            return {};
        }

        // The binding a bind group entry's message names, with the element when the binding is an array.
        std::string elementName(const LayoutBinding &binding, const uint32_t element)
        {
            std::string text = "binding " + std::to_string(binding.binding);
            if (binding.count > 1)
            {
                text += " element " + std::to_string(element);
            }
            return text;
        }

        // A texel buffer's range holds 1 to kMaxTexels whole texels of its format.
        std::expected<void, ngen::Error> validateTexels(const TexelBuffer &texels, const std::string &prefix)
        {
            const uint32_t size = texelSize(texels.format);
            if (size == 0)
            {
                return invalid(prefix + " has a TexelBuffer whose format is not a TexelFormat");
            }
            if (texels.range.size == 0 || texels.range.size % size != 0)
            {
                return invalid(prefix + " has a TexelBuffer whose range size is " + std::to_string(texels.range.size) +
                               ", not a multiple above 0 of its texelSize (" + std::to_string(size) + ")");
            }
            if (texels.range.size / size > kMaxTexels)
            {
                return invalid(prefix + " has a TexelBuffer of more than kMaxTexels (" + std::to_string(kMaxTexels) +
                               ") texels");
            }
            return {};
        }

        // The usage a buffer bound at a binding of the kind has. Only the buffer kinds reach it.
        std::pair<BufferUsage, std::string_view> requiredUsage(const BindingKind kind)
        {
            switch (kind)
            {
            case BindingKind::StorageBuffer:
                return {BufferUsage::Storage, "Storage"};
            case BindingKind::TexelBuffer:
                return {BufferUsage::Texel, "Texel"};
            case BindingKind::UniformBuffer:
            case BindingKind::SampledTexture:
            case BindingKind::Sampler:
                break;
            }
            return {BufferUsage::Uniform, "Uniform"};
        }

        std::unexpected<ngen::Error> nullOrStale(const LayoutBinding &binding, const std::string_view handleName)
        {
            return invalid("BindGroupDescription.entries: binding " + std::to_string(binding.binding) +
                           " names a null or stale " + std::string(handleName));
        }

        // What an entry's resource needs of what was found for its handle. One overload per alternative of
        // BoundResource, as alternativeFits has.
        std::expected<void, ngen::Error> validateAlternative(const BufferRange &range, const LayoutBinding &binding,
                                                             const BoundDescription &found, const uint32_t alignment)
        {
            const BufferDescription *const buffer = std::get_if<BufferDescription>(&found);
            if (buffer == nullptr)
            {
                return nullOrStale(binding, "BufferHandle");
            }
            const std::string prefix = "BindGroupDescription.entries: binding " + std::to_string(binding.binding);
            const auto [flag, flagName] = requiredUsage(binding.kind);
            if ((buffer->usage & flag) == static_cast<BufferUsage>(0))
            {
                return invalid(prefix + " is a buffer not created with BufferUsage::" + std::string(flagName));
            }
            if (range.offset % alignment != 0)
            {
                return invalid(prefix + " has a BufferRange offset of " + std::to_string(range.offset) +
                               ", not a multiple of bufferOffsetAlignment() (" + std::to_string(alignment) + ")");
            }
            if (range.offset > buffer->size || range.size > buffer->size - range.offset)
            {
                return invalid(prefix + " has a BufferRange that ends past the end of its buffer of " +
                               std::to_string(buffer->size) + " bytes");
            }
            if (binding.kind == BindingKind::StorageBuffer && range.size > kMaxStorageRange)
            {
                return invalid(prefix + " is a StorageBuffer of " + std::to_string(range.size) +
                               " bytes, above kMaxStorageRange (" + std::to_string(kMaxStorageRange) + ")");
            }
            return {};
        }

        std::expected<void, ngen::Error> validateAlternative(const BufferHandle buffer, const LayoutBinding &binding,
                                                             const BoundDescription &found, const uint32_t alignment)
        {
            // The whole buffer; the size is not reached when there is none.
            const BufferDescription *const whole = std::get_if<BufferDescription>(&found);
            return validateAlternative(BufferRange{buffer, 0, whole != nullptr ? whole->size : 0}, binding, found,
                                       alignment);
        }

        std::expected<void, ngen::Error> validateAlternative(const TexelBuffer &texels, const LayoutBinding &binding,
                                                             const BoundDescription &found, const uint32_t alignment)
        {
            return validateAlternative(texels.range, binding, found, alignment);
        }

        std::expected<void, ngen::Error> validateAlternative(const TextureHandle, const LayoutBinding &binding,
                                                             const BoundDescription &found, const uint32_t)
        {
            const TextureDescription *const texture = std::get_if<TextureDescription>(&found);
            if (texture == nullptr)
            {
                return nullOrStale(binding, "TextureHandle");
            }
            if (texture->dimension != binding.dimension)
            {
                return invalid("BindGroupDescription.entries: binding " + std::to_string(binding.binding) +
                               " takes a " + std::string(name(binding.dimension)) + ", but the texture is a " +
                               std::string(name(texture->dimension)));
            }
            if (texture->format == TextureFormat::Depth && texture->sampleCount > 1)
            {
                return invalid("BindGroupDescription.entries: binding " + std::to_string(binding.binding) +
                               " is a Depth texture of " + std::to_string(texture->sampleCount) +
                               " samples, which shaders cannot read because depth is not resolved");
            }
            return {};
        }

        std::expected<void, ngen::Error> validateAlternative(const SamplerHandle, const LayoutBinding &binding,
                                                             const BoundDescription &found, const uint32_t)
        {
            if (!std::holds_alternative<SamplerDescription>(found))
            {
                return nullOrStale(binding, "SamplerHandle");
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

    uint32_t texelSize(const TexelFormat format)
    {
        switch (format)
        {
        case TexelFormat::R8G8B8A8Unorm:
        case TexelFormat::R32Uint:
        case TexelFormat::R32Float:
            return 4;
        case TexelFormat::R16G16B16A16Float:
            return 8;
        case TexelFormat::R32G32B32A32Float:
            return 16;
        }
        return 0;
    }

    uint32_t texelSize(const TextureFormat format)
    {
        switch (format)
        {
        case TextureFormat::R8G8B8A8Unorm:
        case TextureFormat::R8G8B8A8Srgb:
            return 4;
        case TextureFormat::R16G16B16A16Float:
            return 8;
        case TextureFormat::Depth:
            break;
        }
        return 0;
    }

    std::expected<void, ngen::Error> validate(const BufferDescription &description)
    {
        if (description.size == 0)
        {
            return invalid("BufferDescription.size must be above 0");
        }

        constexpr uint32_t knownUsage = static_cast<uint32_t>(BufferUsage::Vertex | BufferUsage::Uniform |
                                                              BufferUsage::Index | BufferUsage::Storage |
                                                              BufferUsage::Texel);
        const uint32_t usage = static_cast<uint32_t>(description.usage);
        if (usage == 0 || (usage & ~knownUsage) != 0)
        {
            return invalid("BufferDescription.usage must be a non-empty combination of Vertex, Uniform, Index, "
                           "Storage and Texel");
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
            if (auto valid = validateBindings(description.groups[slot], field); !valid)
            {
                return valid;
            }
        }
        if (auto valid = validateElementCounts(description.groups, "GraphicsPipelineDescription.groups"); !valid)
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
        return validateTargets(description.targets);
    }

    std::expected<void, ngen::Error> validate(const DepthTarget &target)
    {
        if (!std::isfinite(target.clearDepth) || target.clearDepth < 0.0f || target.clearDepth > 1.0f)
        {
            return invalid("DepthTarget.clearDepth must be finite and from 0 to 1");
        }
        return {};
    }

    uint64_t textureBytes(const TextureDescription &description)
    {
        return uint64_t{description.width} * description.height * description.depth * description.layers *
               texelSize(description.format);
    }

    std::expected<void, ngen::Error> validate(const TextureDescription &description)
    {
        const TextureDimension dimension = description.dimension;
        const std::string dimensionName(name(dimension));
        if (dimension < TextureDimension::Texture1D || dimension > TextureDimension::TextureCubeArray)
        {
            return invalid("TextureDescription.dimension is not a TextureDimension");
        }
        if (description.format < TextureFormat::R8G8B8A8Unorm || description.format > TextureFormat::Depth)
        {
            return invalid("TextureDescription.format is not a TextureFormat");
        }

        const bool volume = dimension == TextureDimension::Texture3D;
        const uint32_t maxSize = volume ? kMaxTextureSize3D : kMaxTextureSize;
        if (auto valid = validateExtent(description.width, maxSize, "width"); !valid)
        {
            return valid;
        }
        if (auto valid = validateExtent(description.height, maxSize, "height"); !valid)
        {
            return valid;
        }
        if (auto valid = validateExtent(description.depth, volume ? kMaxTextureSize3D : 1, "depth"); !valid)
        {
            return valid;
        }
        if (auto valid = validateExtent(description.layers, kMaxTextureLayers, "layers"); !valid)
        {
            return valid;
        }

        const bool oneDimensional =
            dimension == TextureDimension::Texture1D || dimension == TextureDimension::Texture1DArray;
        if (oneDimensional && description.height != 1)
        {
            return invalid("TextureDescription.height must be 1 for a " + dimensionName);
        }
        if (!layersFit(dimension, description.layers))
        {
            return invalid("TextureDescription.layers is " + std::to_string(description.layers) +
                           ", which a " + dimensionName + " cannot have");
        }
        const bool cube =
            dimension == TextureDimension::TextureCube || dimension == TextureDimension::TextureCubeArray;
        if (cube && description.width != description.height)
        {
            return invalid("TextureDescription.height must equal width for a " + dimensionName);
        }
        // Within the limits above, only layers can take a texture past this.
        if (textureBytes(description) > kMaxTextureBytes)
        {
            return invalid("TextureDescription.layers makes " + std::to_string(textureBytes(description)) +
                           " bytes of pixels, above kMaxTextureBytes (" + std::to_string(kMaxTextureBytes) + ")");
        }
        if (description.renderTarget && dimension != TextureDimension::Texture2D)
        {
            return invalid("TextureDescription.renderTarget is set on a " + dimensionName +
                           ", but a render target is a Texture2D");
        }
        if (description.format == TextureFormat::Depth && !description.renderTarget)
        {
            return invalid("TextureDescription.format is Depth, which only a renderTarget can have");
        }
        const uint32_t samples = description.sampleCount;
        if (!isSampleCount(samples))
        {
            return invalid("TextureDescription.sampleCount is " + std::to_string(samples) + ", but must be 1, 2, 4 or 8");
        }
        if (samples != 1 && !description.renderTarget)
        {
            return invalid("TextureDescription.sampleCount is " + std::to_string(samples) +
                           ", but only a renderTarget has more than 1");
        }
        return {};
    }

    std::expected<void, ngen::Error> validate(const BindGroupDescription &description)
    {
        const BindGroupLayout &layout = description.layout;
        if (auto valid = validateBindings(layout, "BindGroupDescription.layout"); !valid)
        {
            return valid;
        }
        if (auto valid = validateElementCounts(std::span(&layout, 1), "BindGroupDescription.layout"); !valid)
        {
            return valid;
        }

        std::set<std::pair<uint32_t, uint32_t>> filled; // binding and element
        for (size_t i = 0; i < description.entries.size(); ++i)
        {
            const BindGroupEntry &entry = description.entries[i];
            const std::string entryName = "BindGroupDescription.entries[" + std::to_string(i) + "]: ";
            const auto binding = std::ranges::find(layout.bindings, entry.binding, &LayoutBinding::binding);
            if (binding == layout.bindings.end())
            {
                return invalid(entryName + "binding " + std::to_string(entry.binding) + " is not in the layout");
            }
            const std::string prefix = entryName + elementName(*binding, entry.element);
            if (entry.element >= binding->count)
            {
                return invalid(prefix + " has an entry past its count of " + std::to_string(binding->count));
            }
            if (!filled.emplace(entry.binding, entry.element).second)
            {
                return invalid(prefix + " has more than one entry");
            }
            const BindingKind kind = binding->kind;
            if (!std::visit([kind](const auto &resource) { return alternativeFits(resource, kind); }, entry.resource))
            {
                return invalid(prefix + " is " + std::string(name(kind)) + ", which takes a " +
                               std::string(takenName(kind)) + ", but the entry gives a " +
                               std::string(std::visit([](const auto &resource) { return resourceName(resource); },
                                                      entry.resource)));
            }
            if (const BufferRange *const range = std::get_if<BufferRange>(&entry.resource);
                range != nullptr && range->size == 0)
            {
                return invalid(prefix + " has a BufferRange whose size is 0");
            }
            if (const TexelBuffer *const texels = std::get_if<TexelBuffer>(&entry.resource); texels != nullptr)
            {
                if (auto valid = validateTexels(*texels, prefix); !valid)
                {
                    return valid;
                }
            }
        }
        // The counts have passed their limits, so each is small.
        for (const LayoutBinding &binding : layout.bindings)
        {
            for (uint32_t element = 0; element < binding.count; ++element)
            {
                if (!filled.contains({binding.binding, element}))
                {
                    return invalid("BindGroupDescription.entries: " + elementName(binding, element) + " has no entry");
                }
            }
        }
        return {};
    }

    std::expected<void, ngen::Error> validate(const BindGroupEntry &entry, const LayoutBinding &binding,
                                              const BoundDescription &found, const uint32_t alignment)
    {
        return std::visit(
            [&](const auto &resource) { return validateAlternative(resource, binding, found, alignment); },
            entry.resource);
    }

    BarrierTargetTraits barrierTargetTraits(const BarrierTarget &target)
    {
        return std::visit([](const auto &alternative) { return alternativeTraits(alternative); }, target);
    }

    std::string barrierTargetSpelling(const BarrierTarget &target)
    {
        return std::visit([](const auto &alternative) { return alternativeSpelling(alternative); }, target);
    }

    std::expected<void, ngen::Error> validate(const Barrier &barrier, const ResourceState trackedState)
    {
        const BarrierTargetTraits traits = barrierTargetTraits(barrier.target);
        if (!takes(traits, barrier.before) || !takes(traits, barrier.after))
        {
            const ResourceState refused = takes(traits, barrier.before) ? barrier.after : barrier.before;
            return invalid("barrier: " + std::string(traits.name) + " never takes the state " +
                           std::string(name(refused)));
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
