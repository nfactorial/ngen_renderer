// Spec: rhi-vulkan-context. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>

#include <vulkan/vulkan.h>

#include <expected>
#include <string>
#include <string_view>

namespace ngen::rhi::vulkan
{
    // The enumerator's name, e.g. "VK_ERROR_DEVICE_LOST", or "an unknown VkResult" for one it does not name.
    [[nodiscard]] const char *resultName(VkResult result);

    // An error for a failed Vulkan call: "<what> failed: <result name> (<integer value>)". DEVICE_LOST becomes DeviceLost,
    // SURFACE_LOST SurfaceLost, the out-of-memory results OutOfMemory, the missing driver, layer, extension,
    // feature and format results Unsupported, and anything else Internal.
    [[nodiscard]] ngen::Error vulkanError(std::string_view what, VkResult result);

    // An InvalidArgument failure with the message.
    [[nodiscard]] std::unexpected<ngen::Error> invalid(std::string message);
} // namespace ngen::rhi::vulkan
