// Spec: rhi-vulkan-context. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>

namespace ngen::rhi::vulkan
{
    // What device selection needs to know about one physical device.
    struct PhysicalDeviceCandidate
    {
        std::string name;
        bool discrete = false;
        uint32_t apiVersion = 0;
        std::optional<uint32_t> graphicsFamily; // the first family with a graphics queue
        std::optional<uint32_t> presentFamily;  // the first graphics family the platform reports can present
        bool hasSwapchain = false;              // offers VK_KHR_swapchain
    };

    struct DeviceChoice
    {
        size_t index;         // into the candidates
        uint32_t queueFamily; // the one family used for graphics and presentation
    };

    // A suitable device has a graphics queue family and Vulkan 1.1 and, when a window may be attached, the
    // swap chain extension and a graphics family that can present. A discrete GPU is preferred over any other
    // suitable device; otherwise the first suitable one is chosen. With none, the error says why each device
    // was rejected.
    [[nodiscard]] std::expected<DeviceChoice, std::string> choosePhysicalDevice(
        std::span<const PhysicalDeviceCandidate> candidates, bool windowExpected);

    // Whether a depth format with these optimal-tiling features can be the device's: a depth attachment for the swap
    // chain's depth image and Depth textures, which shaders also sample.
    [[nodiscard]] bool depthFormatUsable(VkFormatFeatureFlags optimalTilingFeatures);

    // The first of D32Float, X8D24Unorm and D16Unorm that is among the formats the physical device supports, with
    // optimal tiling, both as a depth attachment and for sampling; none when it supports none of them.
    [[nodiscard]] std::optional<ngen::rhi::DepthFormat> chooseDepthFormat(
        std::span<const ngen::rhi::DepthFormat> supported);

    // A device without cube arrays (the imageCubeArray feature) returns Unsupported for a TextureCubeArray texture,
    // and for a pipeline whose layouts have one.
    [[nodiscard]] std::expected<void, ngen::Error> checkCubeArraySupport(const TextureDescription &description,
                                                                         bool imageCubeArray);
    [[nodiscard]] std::expected<void, ngen::Error> checkCubeArraySupport(
        std::span<const ngen::rhi::BindGroupLayout> layouts, bool imageCubeArray);

    // The sample counts a device with these limits can draw with: a pass's colour and depth attachments have the same
    // count, so both support it.
    [[nodiscard]] VkSampleCountFlags drawableSampleCounts(const VkPhysicalDeviceLimits &limits);

    // A render target of a sampleCount that is not in supported (the device's drawableSampleCounts) is Unsupported,
    // and so is a pipeline with a TextureTarget of one.
    [[nodiscard]] std::expected<void, ngen::Error> checkSampleCountSupport(const TextureDescription &description,
                                                                           VkSampleCountFlags supported);
    [[nodiscard]] std::expected<void, ngen::Error> checkSampleCountSupport(std::span<const PipelineTarget> targets,
                                                                           VkSampleCountFlags supported);

    // The largest sample count in supported that is not above requested; 1 when there is none.
    [[nodiscard]] uint32_t chooseSampleCount(uint32_t requested, VkSampleCountFlags supported);
} // namespace ngen::rhi::vulkan
