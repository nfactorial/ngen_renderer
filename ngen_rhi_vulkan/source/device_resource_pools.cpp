// Spec: rhi-vulkan. Behaviour changes go through it.
#include "device_resource_pools.h"

#include "device_selection.h"
#include "vulkan_result.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace ngen::rhi::vulkan
{
    namespace
    {
        constexpr uint32_t kSpirvMagic = 0x07230203;
    } // namespace

    uint32_t bufferOffsetAlignment(const VkPhysicalDeviceLimits &limits)
    {
        // Each limit is a power of two, so the largest is a multiple of all three.
        return static_cast<uint32_t>(std::max({limits.minUniformBufferOffsetAlignment,
                                               limits.minStorageBufferOffsetAlignment,
                                               limits.minTexelBufferOffsetAlignment}));
    }

    std::expected<std::unique_ptr<DeviceResourcePools>, ngen::Error> DeviceResourcePools::create(
        const VulkanContext &context, RenderPassCache &renderPasses, const VkPipelineCache pipelineCache)
    {
        auto uploader =
            Uploader::create(context.device(), context.queue(), context.queueFamily(), context.allocator());
        if (!uploader)
        {
            return std::unexpected(std::move(uploader.error()));
        }
        return std::unique_ptr<DeviceResourcePools>(
            new DeviceResourcePools(context, renderPasses, pipelineCache, std::move(*uploader)));
    }

    DeviceResourcePools::DeviceResourcePools(const VulkanContext &context, RenderPassCache &renderPasses,
                                             const VkPipelineCache pipelineCache, Uploader uploader)
        : context_(context), renderPasses_(renderPasses), pipelineCache_(pipelineCache),
          setLayouts_(context.device()), descriptorPools_(context.device()), uploader_(std::move(uploader))
    {
    }

    std::expected<BufferHandle, ngen::Error> DeviceResourcePools::createBuffer(const BufferDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        auto buffer = Buffer::create(context_.allocator(), description);
        if (!buffer)
        {
            return std::unexpected(std::move(buffer.error()));
        }
        return buffers_.insert(std::move(*buffer));
    }

    std::expected<void, ngen::Error> DeviceResourcePools::writeBuffer(const BufferHandle buffer, const uint64_t offset,
                                                                      const std::span<const std::byte> data)
    {
        Buffer *const target = buffers_.get(buffer);
        if (target == nullptr)
        {
            return invalid("writeBuffer: the buffer handle is null or stale");
        }
        return target->write(offset, data);
    }

    std::expected<ShaderHandle, ngen::Error> DeviceResourcePools::createShader(const ShaderDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        const std::span<const std::byte> bytecode = description.bytecode;
        if (bytecode.size() % sizeof(uint32_t) != 0)
        {
            return invalid("ShaderDescription.bytecode is not SPIR-V: its size is not a multiple of 4 bytes");
        }
        std::vector<uint32_t> code(bytecode.size() / sizeof(uint32_t));
        std::memcpy(code.data(), bytecode.data(), bytecode.size());
        if (code.front() != kSpirvMagic)
        {
            return invalid("ShaderDescription.bytecode is not SPIR-V: it does not start with the SPIR-V magic number");
        }
        return shaders_.insert(VulkanShader{std::move(code)});
    }

    std::expected<PipelineHandle, ngen::Error> DeviceResourcePools::createPipeline(
        const GraphicsPipelineDescription &description, const VkFormat swapChainFormat)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        const VulkanShader *const vertex = shaders_.get(description.vertex.shader);
        if (vertex == nullptr)
        {
            return invalid("GraphicsPipelineDescription.vertex.shader is a null or stale handle");
        }
        const VulkanShader *const fragment = shaders_.get(description.fragment.shader);
        if (fragment == nullptr)
        {
            return invalid("GraphicsPipelineDescription.fragment.shader is a null or stale handle");
        }
        if (description.polygonMode == PolygonMode::Line && !context_.fillModeNonSolid())
        {
            return std::unexpected(makeError(ErrorCode::Unsupported,
                                             "GraphicsPipelineDescription.polygonMode Line needs the "
                                             "fillModeNonSolid feature, which this device lacks"));
        }
        if (auto supported = checkCubeArraySupport(description.groups, context_.imageCubeArray()); !supported)
        {
            return std::unexpected(std::move(supported.error()));
        }

        if (auto supported = checkSampleCountSupport(description.targets, drawableSampleCounts(context_.limits()));
            !supported)
        {
            return std::unexpected(std::move(supported.error()));
        }

        std::array<VkDescriptorSetLayout, kBindingSlotCount> setLayouts{};
        for (size_t slot = 0; slot < setLayouts.size(); ++slot)
        {
            const auto setLayout = setLayouts_.get(description.groups[slot]);
            if (!setLayout)
            {
                return std::unexpected(setLayout.error());
            }
            setLayouts[slot] = *setLayout;
        }

        std::vector<AttachmentKind> kinds;
        kinds.reserve(description.targets.size());
        for (const PipelineTarget &target : description.targets)
        {
            kinds.push_back(std::visit([this, swapChainFormat](const auto &alternative)
                                       { return attachmentKind(alternative, swapChainFormat); }, target));
        }
        auto pipeline = Pipeline::create(context_.device(), renderPasses_, description, *vertex, *fragment,
                                         setLayouts, pipelineCache_, kinds);
        if (!pipeline)
        {
            return std::unexpected(std::move(pipeline.error()));
        }
        return pipelines_.insert(std::move(*pipeline));
    }

    std::expected<TextureHandle, ngen::Error> DeviceResourcePools::createTexture(const TextureDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        if (auto supported = checkCubeArraySupport(description, context_.imageCubeArray()); !supported)
        {
            return std::unexpected(std::move(supported.error()));
        }
        if (auto supported = checkSampleCountSupport(description, drawableSampleCounts(context_.limits())); !supported)
        {
            return std::unexpected(std::move(supported.error()));
        }
        auto texture = Texture::create(context_.device(), context_.allocator(), description,
                                       toVulkan(context_.depthFormat()));
        if (!texture)
        {
            return std::unexpected(std::move(texture.error()));
        }
        // Frames being recorded are not submitted yet, so this upload's submit comes first on the queue.
        if (auto cleared = uploader_.clear(*texture); !cleared)
        {
            return std::unexpected(std::move(cleared.error()));
        }
        return textures_.insert(std::move(*texture));
    }

    std::optional<TextureDescription> DeviceResourcePools::textureDescription(const TextureHandle texture) const
    {
        const Texture *const target = textures_.get(texture);
        return target != nullptr ? std::optional(target->description()) : std::nullopt;
    }

    std::expected<void, ngen::Error> DeviceResourcePools::checkTextureWrite(const TextureHandle texture,
                                                                            const size_t bytes) const
    {
        const Texture *const target = textures_.get(texture);
        if (target == nullptr)
        {
            return invalid("writeTexture: the texture handle is null or stale");
        }
        if (target->description().renderTarget)
        {
            return invalid("writeTexture: the texture is a render target, which is only drawn to");
        }
        if (const uint64_t expected = textureBytes(target->description()); bytes != expected)
        {
            return invalid("writeTexture: pixels is " + std::to_string(bytes) +
                           " bytes, but the texture's textureBytes is " + std::to_string(expected));
        }
        return {};
    }

    std::expected<void, ngen::Error> DeviceResourcePools::writeTexture(const TextureHandle texture,
                                                                       const std::span<const std::byte> pixels)
    {
        return uploader_.write(*textures_.get(texture), pixels);
    }

    std::expected<SamplerHandle, ngen::Error> DeviceResourcePools::createSampler(const SamplerDescription &description)
    {
        auto sampler = Sampler::create(context_.device(), description);
        if (!sampler)
        {
            return std::unexpected(std::move(sampler.error()));
        }
        return samplers_.insert(std::move(*sampler));
    }

    std::expected<BindGroupHandle, ngen::Error> DeviceResourcePools::createBindGroup(
        const BindGroupDescription &description)
    {
        if (auto valid = validate(description); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        std::vector<DescriptorWrite> writes;
        writes.reserve(description.entries.size());
        for (const BindGroupEntry &entry : description.entries)
        {
            // validate has found the entry's binding in the layout.
            const auto binding =
                std::ranges::find(description.layout.bindings, entry.binding, &LayoutBinding::binding);
            const BoundDescription found =
                std::visit([this](const auto &resource) { return findBound(resource); }, entry.resource);
            if (auto valid = validate(entry, *binding, found, bufferOffsetAlignment(context_.limits())); !valid)
            {
                return std::unexpected(std::move(valid.error()));
            }
            auto write = std::visit(
                [this, &binding](const auto &resource) { return descriptorWrite(*binding, resource); },
                entry.resource);
            if (!write)
            {
                return std::unexpected(std::move(write.error()));
            }
            write->element = entry.element;
            writes.push_back(std::move(*write));
        }

        const auto setLayout = setLayouts_.get(description.layout);
        if (!setLayout)
        {
            return std::unexpected(setLayout.error());
        }
        // Nothing being recorded can use the new set yet, so it is written at once, whether or not a frame is open.
        auto group =
            BindGroup::create(context_.device(), descriptorPools_, *setLayout, description, std::move(writes));
        if (!group)
        {
            return std::unexpected(std::move(group.error()));
        }
        return bindGroups_.insert(std::move(*group));
    }

    AttachmentKind DeviceResourcePools::attachmentKind(const SwapChainTarget &, const VkFormat swapChainFormat) const
    {
        return AttachmentKind{swapChainFormat, context_.sampleCount()};
    }

    AttachmentKind DeviceResourcePools::attachmentKind(const TextureTarget &target, const VkFormat) const
    {
        return AttachmentKind{vulkanFormat(target.format, toVulkan(context_.depthFormat())), target.sampleCount};
    }

    BoundDescription DeviceResourcePools::findBound(const BufferHandle buffer) const
    {
        const Buffer *const target = buffers_.get(buffer);
        return target != nullptr ? BoundDescription(BufferDescription{target->size(), target->usage()})
                                 : BoundDescription();
    }

    BoundDescription DeviceResourcePools::findBound(const BufferRange &range) const
    {
        return findBound(range.buffer);
    }

    BoundDescription DeviceResourcePools::findBound(const TexelBuffer &texels) const
    {
        return findBound(texels.range.buffer);
    }

    BoundDescription DeviceResourcePools::findBound(const TextureHandle texture) const
    {
        const Texture *const target = textures_.get(texture);
        return target != nullptr ? BoundDescription(target->description()) : BoundDescription();
    }

    BoundDescription DeviceResourcePools::findBound(const SamplerHandle sampler) const
    {
        const Sampler *const target = samplers_.get(sampler);
        return target != nullptr ? BoundDescription(target->description()) : BoundDescription();
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceResourcePools::descriptorWrite(const LayoutBinding &binding,
                                                                                     const BufferHandle buffer) const
    {
        return descriptorWrite(binding, BufferRange{buffer, 0, buffers_.get(buffer)->size()});
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceResourcePools::descriptorWrite(const LayoutBinding &binding,
                                                                                     const BufferRange &range) const
    {
        // The limit is on what the descriptor covers, not on the buffer it lies in. A storage buffer's is
        // kMaxStorageRange, which the entry's validate has checked.
        if (binding.kind == BindingKind::UniformBuffer && range.size > context_.limits().maxUniformBufferRange)
        {
            return invalid("BindGroupDescription.entries: binding " + std::to_string(binding.binding) + " binds " +
                           std::to_string(range.size) + " bytes, past the device's maxUniformBufferRange of " +
                           std::to_string(context_.limits().maxUniformBufferRange));
        }
        DescriptorWrite write;
        write.binding = binding.binding;
        write.type = toDescriptorType(binding.kind);
        write.buffer = VkDescriptorBufferInfo{buffers_.get(range.buffer)->handle(), range.offset, range.size};
        return write;
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceResourcePools::descriptorWrite(const LayoutBinding &binding,
                                                                                     const TexelBuffer &texels) const
    {
        auto view = BufferView::create(context_.device(), buffers_.get(texels.range.buffer)->handle(), texels.format,
                                       texels.range.offset, texels.range.size);
        if (!view)
        {
            return std::unexpected(std::move(view.error()));
        }
        DescriptorWrite write;
        write.binding = binding.binding;
        write.type = toDescriptorType(binding.kind);
        write.view = std::move(*view);
        return write;
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceResourcePools::descriptorWrite(const LayoutBinding &binding,
                                                                                     const TextureHandle texture) const
    {
        const Texture *const target = textures_.get(texture);
        // Between frames and uploads every texture that can be bound is in SHADER_READ_ONLY_OPTIMAL, the only layout it
        // is sampled in.
        DescriptorWrite write;
        write.binding = binding.binding;
        write.type = toDescriptorType(binding.kind);
        write.image = VkDescriptorImageInfo{VK_NULL_HANDLE, target->view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        return write;
    }

    std::expected<DescriptorWrite, ngen::Error> DeviceResourcePools::descriptorWrite(const LayoutBinding &binding,
                                                                                     const SamplerHandle sampler) const
    {
        const Sampler *const target = samplers_.get(sampler);
        DescriptorWrite write;
        write.binding = binding.binding;
        write.type = toDescriptorType(binding.kind);
        write.image = VkDescriptorImageInfo{target->handle(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        return write;
    }

    void DeviceResourcePools::retire(const BufferHandle buffer, const uint64_t framesBegun)
    {
        buffers_.retire(buffer, framesBegun);
    }

    void DeviceResourcePools::retire(const ShaderHandle shader, uint64_t)
    {
        // A shader is only bytecode, which no frame uses (pipelines keep their own copy), so it goes at once.
        (void)shaders_.remove(shader);
    }

    void DeviceResourcePools::retire(const PipelineHandle pipeline, const uint64_t framesBegun)
    {
        pipelines_.retire(pipeline, framesBegun);
    }

    void DeviceResourcePools::retire(const TextureHandle texture, const uint64_t framesBegun)
    {
        // A null handle, which is ignored, is also what a pair with no depth holds.
        if (textures_.get(texture) == nullptr)
        {
            return;
        }
        textures_.retire(texture, framesBegun);
        for (PairFramebuffer &pair : framebuffers_)
        {
            if ((pair.color == texture || pair.depth == texture) && !pair.retiredAt)
            {
                pair.retiredAt = framesBegun;
            }
        }
    }

    void DeviceResourcePools::retire(const SamplerHandle sampler, const uint64_t framesBegun)
    {
        samplers_.retire(sampler, framesBegun);
    }

    void DeviceResourcePools::retire(const BindGroupHandle group, const uint64_t framesBegun)
    {
        bindGroups_.retire(group, framesBegun);
    }

    void DeviceResourcePools::freeRetired(const uint64_t framesFinished)
    {
        bindGroups_.freeFinished(framesFinished);
        pipelines_.freeFinished(framesFinished);
        buffers_.freeFinished(framesFinished);
        std::erase_if(framebuffers_, [framesFinished](const PairFramebuffer &pair) {
            return pair.retiredAt && *pair.retiredAt <= framesFinished;
        });
        textures_.freeFinished(framesFinished);
        samplers_.freeFinished(framesFinished);
    }

    Buffer *DeviceResourcePools::find(const BufferHandle buffer)
    {
        return buffers_.get(buffer);
    }

    Pipeline *DeviceResourcePools::find(const PipelineHandle pipeline)
    {
        return pipelines_.get(pipeline);
    }

    BindGroup *DeviceResourcePools::find(const BindGroupHandle group)
    {
        return bindGroups_.get(group);
    }

    Texture *DeviceResourcePools::find(const TextureHandle texture)
    {
        return textures_.get(texture);
    }

    std::expected<VkFramebuffer, ngen::Error> DeviceResourcePools::framebuffer(const TextureHandle color,
                                                                               const TextureHandle depth)
    {
        const auto kept = std::ranges::find_if(framebuffers_, [color, depth](const PairFramebuffer &pair) {
            return pair.color == color && pair.depth == depth;
        });
        if (kept != framebuffers_.end())
        {
            return kept->framebuffer.handle();
        }

        const Texture &colorTexture = *textures_.get(color);
        const Texture *const depthTexture = textures_.get(depth);
        const auto renderPass = renderPasses_.compatible(colorTexture.attachmentKind(), depthTexture != nullptr);
        if (!renderPass)
        {
            return std::unexpected(renderPass.error());
        }
        auto made = TextureFramebuffer::create(context_.device(), *renderPass, colorTexture, depthTexture);
        if (!made)
        {
            return std::unexpected(std::move(made.error()));
        }
        const VkFramebuffer handle = made->handle();
        framebuffers_.push_back(PairFramebuffer{color, depth, std::move(*made), std::nullopt});
        return handle;
    }

    size_t DeviceResourcePools::framebufferCount() const
    {
        return framebuffers_.size();
    }

    bool DeviceResourcePools::isLive(const BufferHandle buffer) const
    {
        return buffers_.get(buffer) != nullptr;
    }

    bool DeviceResourcePools::isLive(const TextureHandle texture) const
    {
        return textures_.get(texture) != nullptr;
    }

    bool DeviceResourcePools::isLive(const SamplerHandle sampler) const
    {
        return samplers_.get(sampler) != nullptr;
    }
} // namespace ngen::rhi::vulkan
