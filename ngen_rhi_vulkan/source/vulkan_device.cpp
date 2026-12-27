// Spec: rhi-vulkan. Behaviour changes go through it.
#include <ngen/rhi/vulkan/vulkan_device.h>

#include "device_impl.h"

#include <utility>

namespace ngen::rhi::vulkan
{
    std::expected<std::unique_ptr<Device>, ngen::Error> VulkanDevice::create(const DeviceDescription &description,
                                                                            const WindowSupport windowSupport)
    {
        auto impl = DeviceImpl::create(description, windowSupport);
        if (!impl)
        {
            return std::unexpected(std::move(impl.error()));
        }
        return std::unique_ptr<Device>(new VulkanDevice(std::move(*impl)));
    }

    VulkanDevice::VulkanDevice(std::unique_ptr<DeviceImpl> impl) : impl_(std::move(impl))
    {
    }

    VulkanDevice::~VulkanDevice() = default;

    std::expected<BufferHandle, ngen::Error> VulkanDevice::createBuffer(const BufferDescription &description)
    {
        return impl_->createBuffer(description);
    }

    std::expected<void, ngen::Error> VulkanDevice::writeBuffer(const BufferHandle buffer, const uint64_t offset,
                                                               const std::span<const std::byte> data)
    {
        return impl_->writeBuffer(buffer, offset, data);
    }

    std::expected<ShaderHandle, ngen::Error> VulkanDevice::createShader(const ShaderDescription &description)
    {
        return impl_->createShader(description);
    }

    std::expected<PipelineHandle, ngen::Error> VulkanDevice::createPipeline(
        const GraphicsPipelineDescription &description)
    {
        return impl_->createPipeline(description);
    }

    std::expected<TextureHandle, ngen::Error> VulkanDevice::createTexture(const TextureDescription &description)
    {
        return impl_->createTexture(description);
    }

    std::expected<void, ngen::Error> VulkanDevice::writeTexture(const TextureHandle texture,
                                                                const std::span<const std::byte> pixels)
    {
        return impl_->writeTexture(texture, pixels);
    }

    std::optional<TextureDescription> VulkanDevice::textureDescription(const TextureHandle texture) const
    {
        return impl_->textureDescription(texture);
    }

    std::expected<SamplerHandle, ngen::Error> VulkanDevice::createSampler(const SamplerDescription &description)
    {
        return impl_->createSampler(description);
    }

    std::expected<BindGroupHandle, ngen::Error> VulkanDevice::createBindGroup(const BindGroupDescription &description)
    {
        return impl_->createBindGroup(description);
    }

    void VulkanDevice::destroy(const BindGroupHandle group)
    {
        impl_->destroy(group);
    }

    void VulkanDevice::destroy(const TextureHandle texture)
    {
        impl_->destroy(texture);
    }

    void VulkanDevice::destroy(const SamplerHandle sampler)
    {
        impl_->destroy(sampler);
    }

    void VulkanDevice::destroy(const BufferHandle buffer)
    {
        impl_->destroy(buffer);
    }

    void VulkanDevice::destroy(const ShaderHandle shader)
    {
        impl_->destroy(shader);
    }

    void VulkanDevice::destroy(const PipelineHandle pipeline)
    {
        impl_->destroy(pipeline);
    }

    std::expected<void, ngen::Error> VulkanDevice::attachWindow(const ngen::platform::NativeWindow &window,
                                                                const ngen::platform::PixelSize size)
    {
        return impl_->attachWindow(window, size);
    }

    void VulkanDevice::onResized(const ngen::platform::PixelSize size)
    {
        impl_->onResized(size);
    }

    void VulkanDevice::onSuspended()
    {
        impl_->onSuspended();
    }

    std::expected<void, ngen::Error> VulkanDevice::onResumed(const ngen::platform::NativeWindow &window,
                                                             const ngen::platform::PixelSize size)
    {
        return impl_->onResumed(window, size);
    }

    std::expected<CommandList *, ngen::Error> VulkanDevice::beginFrame()
    {
        return impl_->beginFrame();
    }

    std::expected<void, ngen::Error> VulkanDevice::endFrame()
    {
        return impl_->endFrame();
    }

    ngen::platform::PixelSize VulkanDevice::swapChainSize() const
    {
        return impl_->swapChainSize();
    }

    SurfaceTransform VulkanDevice::swapChainTransform() const
    {
        return impl_->swapChainTransform();
    }

    ngen::platform::PixelSize VulkanDevice::swapChainWindowSize() const
    {
        return impl_->swapChainWindowSize();
    }

    DepthFormat VulkanDevice::depthFormat() const
    {
        return impl_->depthFormat();
    }

    uint32_t VulkanDevice::sampleCount() const
    {
        return impl_->sampleCount();
    }

    std::expected<std::vector<std::byte>, ngen::Error> VulkanDevice::pipelineCacheData() const
    {
        return impl_->pipelineCacheData();
    }

    void VulkanDevice::waitIdle()
    {
        impl_->waitIdle();
    }

    uint32_t VulkanDevice::bufferOffsetAlignment() const
    {
        return impl_->bufferOffsetAlignment();
    }

    uint64_t VulkanDevice::framesBegun() const
    {
        return impl_->framesBegun();
    }

    uint64_t VulkanDevice::framesFinished() const
    {
        return impl_->framesFinished();
    }
} // namespace ngen::rhi::vulkan
