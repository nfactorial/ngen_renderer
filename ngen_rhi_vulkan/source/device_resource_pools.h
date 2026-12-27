// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include "bind_group.h"
#include "buffer.h"
#include "pipeline.h"
#include "render_pass_cache.h"
#include "texture.h"
#include "vulkan_context.h"

#include <ngen/error.h>
#include <ngen/rhi/binding_state.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>
#include <ngen/rhi/retiring_pool.h>

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ngen::rhi::vulkan
{
    // What a BufferRange's offset is a multiple of on a device with these limits.
    [[nodiscard]] uint32_t bufferOffsetAlignment(const VkPhysicalDeviceLimits &limits);

    // Every resource a device's handles name, and what they are made with: the pools, the set-layout cache, the
    // descriptor pools and the uploader. It knows no frame: it is told the frame counts it needs, and recording a
    // lost device is the caller's. Destroying it frees every resource, live or retired; the caller has waited for the
    // GPU.
    class DeviceResourcePools final : public ResourceLiveness
    {
    public:
        // The context, render pass cache and pipeline cache outlive the pools.
        [[nodiscard]] static std::expected<std::unique_ptr<DeviceResourcePools>, ngen::Error> create(
            const VulkanContext &context, RenderPassCache &renderPasses, VkPipelineCache pipelineCache);

        // As the Device's members of the same names.
        [[nodiscard]] std::expected<BufferHandle, ngen::Error> createBuffer(const BufferDescription &description);
        [[nodiscard]] std::expected<void, ngen::Error> writeBuffer(BufferHandle buffer, uint64_t offset,
                                                                   std::span<const std::byte> data);
        [[nodiscard]] std::expected<ShaderHandle, ngen::Error> createShader(const ShaderDescription &description);
        [[nodiscard]] std::expected<TextureHandle, ngen::Error> createTexture(const TextureDescription &description);
        [[nodiscard]] std::expected<SamplerHandle, ngen::Error> createSampler(const SamplerDescription &description);
        [[nodiscard]] std::expected<BindGroupHandle, ngen::Error> createBindGroup(
            const BindGroupDescription &description);

        // As the Device's; the SwapChainTarget's variant is made for swapChainFormat.
        [[nodiscard]] std::expected<PipelineHandle, ngen::Error> createPipeline(
            const GraphicsPipelineDescription &description, VkFormat swapChainFormat);

        // As the Device's.
        [[nodiscard]] std::optional<TextureDescription> textureDescription(TextureHandle texture) const override;

        // writeTexture's refusals: a null or stale handle, a render target, or a byte count that is not the texture's
        // textureBytes.
        [[nodiscard]] std::expected<void, ngen::Error> checkTextureWrite(TextureHandle texture, size_t bytes) const;

        // The upload. The caller's pixels have passed checkTextureWrite, and the GPU has finished every submitted
        // frame.
        [[nodiscard]] std::expected<void, ngen::Error> writeTexture(TextureHandle texture,
                                                                    std::span<const std::byte> pixels);

        // The handle is stale at once; its resource is kept until freeRetired reaches framesBegun (a shader, which no
        // frame uses, is freed here). A null or stale handle is ignored.
        void retire(BufferHandle buffer, uint64_t framesBegun);
        void retire(ShaderHandle shader, uint64_t framesBegun);
        void retire(PipelineHandle pipeline, uint64_t framesBegun);
        void retire(TextureHandle texture, uint64_t framesBegun);
        void retire(SamplerHandle sampler, uint64_t framesBegun);
        void retire(BindGroupHandle group, uint64_t framesBegun);

        // Frees what was retired when no more than framesFinished frames had begun.
        void freeRetired(uint64_t framesFinished);

        // The resource; null for a null or stale handle.
        [[nodiscard]] Buffer *find(BufferHandle buffer);
        [[nodiscard]] Pipeline *find(PipelineHandle pipeline);
        [[nodiscard]] BindGroup *find(BindGroupHandle group);
        [[nodiscard]] Texture *find(TextureHandle texture);

        // The framebuffer a pass to the textures, which checkBeginRendering has accepted, draws through; depth is null
        // for none. It is made the first time the two are asked for together, kept, and freed when either texture is.
        [[nodiscard]] std::expected<VkFramebuffer, ngen::Error> framebuffer(TextureHandle color, TextureHandle depth);

        // Those kept, and those of a retired texture not yet freed (for tests).
        [[nodiscard]] size_t framebufferCount() const;

        [[nodiscard]] bool isLive(BufferHandle buffer) const override;
        [[nodiscard]] bool isLive(TextureHandle texture) const override;
        [[nodiscard]] bool isLive(SamplerHandle sampler) const override;

    private:
        // The framebuffer of a pair of textures, depth being null for none.
        struct PairFramebuffer
        {
            TextureHandle color;
            TextureHandle depth;
            TextureFramebuffer framebuffer;
            std::optional<uint64_t> retiredAt; // the frames begun when the first of its textures was retired
        };

        DeviceResourcePools(const VulkanContext &context, RenderPassCache &renderPasses, VkPipelineCache pipelineCache,
                            Uploader uploader);

        // What a pipeline draws with for a target. One overload per alternative of PipelineTarget; the swap chain's has
        // swapChainFormat and the context's sample count.
        [[nodiscard]] AttachmentKind attachmentKind(const SwapChainTarget &target, VkFormat swapChainFormat) const;
        [[nodiscard]] AttachmentKind attachmentKind(const TextureTarget &target, VkFormat swapChainFormat) const;

        // What a bind group entry's resource names, for validate. One overload per alternative of BoundResource.
        [[nodiscard]] BoundDescription findBound(BufferHandle buffer) const;
        [[nodiscard]] BoundDescription findBound(const BufferRange &range) const;
        [[nodiscard]] BoundDescription findBound(const TexelBuffer &texels) const;
        [[nodiscard]] BoundDescription findBound(TextureHandle texture) const;
        [[nodiscard]] BoundDescription findBound(SamplerHandle sampler) const;

        // The descriptor for a bind group entry's resource at its layout binding, whose element the caller sets, once
        // the entry has passed validate; InvalidArgument naming the binding for a UniformBuffer past the device's
        // maxUniformBufferRange. One overload per alternative of BoundResource; a BufferHandle is the range that covers
        // its buffer.
        [[nodiscard]] std::expected<DescriptorWrite, ngen::Error> descriptorWrite(const LayoutBinding &binding,
                                                                                  BufferHandle buffer) const;
        [[nodiscard]] std::expected<DescriptorWrite, ngen::Error> descriptorWrite(const LayoutBinding &binding,
                                                                                  const BufferRange &range) const;
        [[nodiscard]] std::expected<DescriptorWrite, ngen::Error> descriptorWrite(const LayoutBinding &binding,
                                                                                  const TexelBuffer &texels) const;
        [[nodiscard]] std::expected<DescriptorWrite, ngen::Error> descriptorWrite(const LayoutBinding &binding,
                                                                                  TextureHandle texture) const;
        [[nodiscard]] std::expected<DescriptorWrite, ngen::Error> descriptorWrite(const LayoutBinding &binding,
                                                                                  SamplerHandle sampler) const;

        const VulkanContext &context_;
        RenderPassCache &renderPasses_;
        VkPipelineCache pipelineCache_; // not owned; every pipeline is made with it

        // Members are destroyed in reverse: the bind groups go before the descriptor pools, the pipelines before the set
        // layouts, and the framebuffers before the textures.
        SetLayoutCache setLayouts_;
        DescriptorPools descriptorPools_;
        RetiringPool<BufferTag, Buffer> buffers_;
        HandlePool<ShaderTag, VulkanShader> shaders_;
        RetiringPool<PipelineTag, Pipeline> pipelines_;
        RetiringPool<TextureTag, Texture> textures_;
        std::vector<PairFramebuffer> framebuffers_;
        RetiringPool<SamplerTag, Sampler> samplers_;
        RetiringPool<BindGroupTag, BindGroup> bindGroups_;
        Uploader uploader_; // the device's own upload batch, apart from the frame slots
    };
} // namespace ngen::rhi::vulkan
