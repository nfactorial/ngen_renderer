// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/rhi/command_list.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ngen::rhi::vulkan
{
    // Whether the device may present: Expected enables the surface and swap chain extensions so attachWindow
    // may be called; None makes a device that never presents (for tests and offscreen use).
    enum class WindowSupport
    {
        None,
        Expected,
    };

    class DeviceImpl;

    // The Vulkan implementation of Device, owning every Vulkan object it creates. The Vulkan objects live in
    // DeviceImpl, so no Vulkan type appears here.
    class VulkanDevice final : public Device
    {
    public:
        [[nodiscard]] static std::expected<std::unique_ptr<Device>, ngen::Error> create(
            const DeviceDescription &description, WindowSupport windowSupport);

        ~VulkanDevice() override;

        [[nodiscard]] std::expected<BufferHandle, ngen::Error> createBuffer(
            const BufferDescription &description) override;
        [[nodiscard]] std::expected<void, ngen::Error> writeBuffer(BufferHandle buffer, uint64_t offset,
                                                                   std::span<const std::byte> data) override;
        [[nodiscard]] std::expected<ShaderHandle, ngen::Error> createShader(
            const ShaderDescription &description) override;
        [[nodiscard]] std::expected<PipelineHandle, ngen::Error> createPipeline(
            const GraphicsPipelineDescription &description) override;
        [[nodiscard]] std::expected<TextureHandle, ngen::Error> createTexture(
            const TextureDescription &description) override;
        [[nodiscard]] std::expected<void, ngen::Error> writeTexture(TextureHandle texture,
                                                                    std::span<const std::byte> pixels) override;
        [[nodiscard]] std::optional<TextureDescription> textureDescription(TextureHandle texture) const override;
        [[nodiscard]] std::expected<SamplerHandle, ngen::Error> createSampler(
            const SamplerDescription &description) override;
        [[nodiscard]] std::expected<BindGroupHandle, ngen::Error> createBindGroup(
            const BindGroupDescription &description) override;

        void destroy(BufferHandle buffer) override;
        void destroy(ShaderHandle shader) override;
        void destroy(PipelineHandle pipeline) override;
        void destroy(TextureHandle texture) override;
        void destroy(SamplerHandle sampler) override;
        void destroy(BindGroupHandle group) override;

        [[nodiscard]] std::expected<void, ngen::Error> attachWindow(const ngen::platform::NativeWindow &window,
                                                                    ngen::platform::PixelSize size) override;
        void onResized(ngen::platform::PixelSize size) override;
        void onSuspended() override;
        [[nodiscard]] std::expected<void, ngen::Error> onResumed(const ngen::platform::NativeWindow &window,
                                                                 ngen::platform::PixelSize size) override;

        [[nodiscard]] std::expected<CommandList *, ngen::Error> beginFrame() override;
        [[nodiscard]] std::expected<void, ngen::Error> endFrame() override;
        [[nodiscard]] ngen::platform::PixelSize swapChainSize() const override;
        [[nodiscard]] SurfaceTransform swapChainTransform() const override;
        [[nodiscard]] ngen::platform::PixelSize swapChainWindowSize() const override;
        [[nodiscard]] DepthFormat depthFormat() const override;
        [[nodiscard]] uint32_t sampleCount() const override;
        [[nodiscard]] std::expected<std::vector<std::byte>, ngen::Error> pipelineCacheData() const override;
        void waitIdle() override;
        [[nodiscard]] uint32_t bufferOffsetAlignment() const override;
        [[nodiscard]] uint64_t framesBegun() const override;
        [[nodiscard]] uint64_t framesFinished() const override;

    private:
        // The backend's tests wrap an implementation they made, to render into their own image and read it back.
        friend class VulkanDeviceTestAccess;

        explicit VulkanDevice(std::unique_ptr<DeviceImpl> impl);

        std::unique_ptr<DeviceImpl> impl_;
    };
} // namespace ngen::rhi::vulkan
