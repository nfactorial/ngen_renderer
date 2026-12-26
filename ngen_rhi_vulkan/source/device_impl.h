// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include "bind_group.h"
#include "buffer.h"
#include "command_list.h"
#include "pipeline.h"
#include "pipeline_cache.h"
#include "render_pass_cache.h"
#include "swap_chain.h"
#include "texture.h"
#include "vulkan_context.h"

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/rhi/binding_state.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>
#include <ngen/rhi/retiring_pool.h>
#include <ngen/rhi/vulkan/vulkan_device.h>

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace ngen::rhi::vulkan
{
    // One of the kMaxFramesInFlight frame slots.
    struct FrameSlot
    {
        VkCommandPool commandPool = VK_NULL_HANDLE;
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        VkFence inFlight = VK_NULL_HANDLE; // signalled by the slot's last submit; created signalled
        uint64_t frameNumber = 0;          // the frame last begun in this slot
        bool executing = false;            // submitted, and its fence not yet seen signalled
    };

    // Everything VulkanDevice does. VulkanDevice forwards to it so the public header names no Vulkan type. It answers
    // the command list's bind group checks for its own handle pools.
    class DeviceImpl final : public ResourceLiveness
    {
    public:
        [[nodiscard]] static std::expected<std::unique_ptr<DeviceImpl>, ngen::Error> create(
            const DeviceDescription &description, WindowSupport windowSupport);

        ~DeviceImpl() override;
        DeviceImpl(const DeviceImpl &) = delete;
        DeviceImpl &operator=(const DeviceImpl &) = delete;

        [[nodiscard]] std::expected<BufferHandle, ngen::Error> createBuffer(const BufferDescription &description);
        [[nodiscard]] std::expected<void, ngen::Error> writeBuffer(BufferHandle buffer, uint64_t offset,
                                                                   std::span<const std::byte> data);
        [[nodiscard]] std::expected<ShaderHandle, ngen::Error> createShader(const ShaderDescription &description);
        [[nodiscard]] std::expected<PipelineHandle, ngen::Error> createPipeline(
            const GraphicsPipelineDescription &description);
        [[nodiscard]] std::expected<TextureHandle, ngen::Error> createTexture(const TextureDescription &description);
        [[nodiscard]] std::expected<void, ngen::Error> writeTexture(TextureHandle texture,
                                                                    std::span<const std::byte> pixels);
        [[nodiscard]] std::expected<SamplerHandle, ngen::Error> createSampler(const SamplerDescription &description);
        [[nodiscard]] std::expected<BindGroupHandle, ngen::Error> createBindGroup(
            const BindGroupDescription &description);

        void destroy(BufferHandle buffer);
        void destroy(ShaderHandle shader);
        void destroy(PipelineHandle pipeline);
        void destroy(TextureHandle texture);
        void destroy(SamplerHandle sampler);
        void destroy(BindGroupHandle group);

        [[nodiscard]] std::expected<void, ngen::Error> attachWindow(const ngen::platform::NativeWindow &window,
                                                                    ngen::platform::PixelSize size);
        void onResized(ngen::platform::PixelSize size);
        void onSuspended();
        [[nodiscard]] std::expected<void, ngen::Error> onResumed(const ngen::platform::NativeWindow &window,
                                                                 ngen::platform::PixelSize size);

        [[nodiscard]] std::expected<CommandList *, ngen::Error> beginFrame();
        [[nodiscard]] std::expected<void, ngen::Error> endFrame();
        [[nodiscard]] ngen::platform::PixelSize swapChainSize() const;
        [[nodiscard]] SurfaceTransform swapChainTransform() const;
        [[nodiscard]] ngen::platform::PixelSize swapChainWindowSize() const;
        [[nodiscard]] DepthFormat depthFormat() const;
        [[nodiscard]] uint32_t sampleCount() const;
        [[nodiscard]] std::expected<std::vector<std::byte>, ngen::Error> pipelineCacheData() const;
        void waitIdle();
        [[nodiscard]] uint32_t bufferOffsetAlignment() const;
        [[nodiscard]] uint64_t framesBegun() const;
        [[nodiscard]] uint64_t framesFinished() const;

        // For the command list.
        void report(Severity severity, std::string_view message) const;
        [[nodiscard]] const VulkanContext &context() const;
        [[nodiscard]] RenderPassCache &renderPasses();
        [[nodiscard]] Buffer *findBuffer(BufferHandle buffer);
        [[nodiscard]] Pipeline *findPipeline(PipelineHandle pipeline);
        [[nodiscard]] BindGroup *findBindGroup(BindGroupHandle group);
        [[nodiscard]] bool isLive(BufferHandle buffer) const override;
        [[nodiscard]] bool isLive(TextureHandle texture) const override;
        [[nodiscard]] bool isLive(SamplerHandle sampler) const override;

    private:
        DeviceImpl(std::unique_ptr<VulkanContext> context, PipelineCache pipelineCache);

        [[nodiscard]] std::expected<void, ngen::Error> createFrameSlots();
        [[nodiscard]] std::expected<void, ngen::Error> createUploader();
        void destroyFrameSlots();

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

        // Waits for every submitted frame and brings framesFinished_ up to date; DeviceLost if the device was lost.
        [[nodiscard]] std::expected<void, ngen::Error> waitForGpu();

        // Marks slots whose fence has signalled as finished and brings framesFinished_ up to date, then frees retired
        // resources no frame in flight can still use.
        void freeFinishedResources();

        // A surface for the window, which the device's queue family must be able to present to.
        [[nodiscard]] std::expected<VkSurfaceKHR, ngen::Error> createPresentableSurface(
            const ngen::platform::NativeWindow &window);

        // After the GPU finishes its frames, replaces the swap chain with one matching the surface and window
        // size (none while either dimension is 0).
        [[nodiscard]] std::expected<void, ngen::Error> recreateSwapChain();
        void destroySwapChainAndSurface();

        // Records the consequence of a frame-path error (device loss; surface loss destroys the swap chain and
        // surface) and returns it.
        [[nodiscard]] std::unexpected<ngen::Error> frameFailure(ngen::Error error);

        void suspend();

        // endFrame's work once the command list has finished: submit, then present.
        [[nodiscard]] std::expected<void, ngen::Error> submitAndPresent(FrameSlot &slot,
                                                                        SwapChainImageResources &image);

        // For a failure after a successful acquire: unless the device was lost, flags recreation (releasing the
        // acquired image) and submits an empty batch waiting on the slot's semaphore and signalling its fence,
        // so the slot can be used again. Then records the failure as frameFailure does.
        [[nodiscard]] std::unexpected<ngen::Error> abandonAcquiredImage(FrameSlot &slot, ngen::Error error);

        // Declared in order of creation: members are destroyed in reverse, so each owner is released before what it
        // needs (the context last; the bind groups before the descriptor pools; the pipelines before their cache). The
        // destructor body releases the raw surface and frame slots, the swap chain before its surface, and commandList_
        // first (declared last though created in the constructor).
        std::unique_ptr<VulkanContext> context_;
        PipelineCache pipelineCache_; // every pipeline is made with it
        std::unique_ptr<RenderPassCache> renderPasses_;
        std::unique_ptr<SetLayoutCache> setLayouts_;
        std::unique_ptr<DescriptorPools> descriptorPools_;
        std::array<FrameSlot, kMaxFramesInFlight> slots_{};

        RetiringPool<BufferTag, Buffer> buffers_;
        HandlePool<ShaderTag, VulkanShader> shaders_;
        RetiringPool<PipelineTag, Pipeline> pipelines_;
        RetiringPool<TextureTag, Texture> textures_;
        RetiringPool<SamplerTag, Sampler> samplers_;
        RetiringPool<BindGroupTag, BindGroup> bindGroups_;
        std::optional<Uploader> uploader_; // set by create; the device's own upload batch, apart from the frame slots

        VkSurfaceKHR surface_ = VK_NULL_HANDLE;
        std::unique_ptr<SwapChain> swapChain_;
        ngen::platform::PixelSize windowSize_{0, 0};
        bool attached_ = false;
        bool suspended_ = false;
        bool suspendAfterFrame_ = false; // onSuspended arrived while a frame was being recorded
        bool surfaceLost_ = false;
        bool deviceLost_ = false;
        bool recreatePending_ = false;

        std::unique_ptr<VulkanCommandList> commandList_;
        bool recording_ = false;
        uint32_t slotIndex_ = 0;
        uint32_t imageIndex_ = 0;
        uint64_t framesBegun_ = 0;
        // The frames, counted from the first, last seen to have finished on the GPU; never decreases.
        uint64_t framesFinished_ = 0;
    };
} // namespace ngen::rhi::vulkan
