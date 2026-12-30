// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include "device_impl.h"

#include <ngen/rhi/vulkan/vulkan_device.h>

#include <memory>
#include <utility>

namespace ngen::rhi::vulkan
{
    // VulkanDevice's friend: the Device over an implementation a test made, so the test can also record into an image of
    // its own and read it back.
    class VulkanDeviceTestAccess
    {
    public:
        [[nodiscard]] static std::unique_ptr<VulkanDevice> wrap(std::unique_ptr<DeviceImpl> impl)
        {
            return std::unique_ptr<VulkanDevice>(new VulkanDevice(std::move(impl)));
        }
    };
} // namespace ngen::rhi::vulkan
