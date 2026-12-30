// Spec: rhi-vulkan-context. Behaviour changes go through it.
#include "device_selection.h"

#include <algorithm>
#include <array>
#include <variant>
#include <vector>

namespace ngen::rhi::vulkan
{
    namespace
    {
        // Why a candidate is unsuitable; empty when it is suitable.
        std::vector<std::string> rejectionReasons(const PhysicalDeviceCandidate &candidate, const bool windowExpected)
        {
            std::vector<std::string> reasons;
            if (!candidate.graphicsFamily.has_value())
            {
                reasons.emplace_back("has no graphics queue family");
            }
            if (candidate.apiVersion < VK_API_VERSION_1_1)
            {
                reasons.emplace_back("does not support Vulkan 1.1");
            }
            if (windowExpected && !candidate.hasSwapchain)
            {
                reasons.emplace_back("does not offer VK_KHR_swapchain");
            }
            if (windowExpected && candidate.graphicsFamily.has_value() && !candidate.presentFamily.has_value())
            {
                reasons.emplace_back("has no graphics queue family that can present");
            }
            return reasons;
        }
    } // namespace

    std::expected<DeviceChoice, std::string> choosePhysicalDevice(
        const std::span<const PhysicalDeviceCandidate> candidates, const bool windowExpected)
    {
        if (candidates.empty())
        {
            return std::unexpected(std::string("no Vulkan physical devices were found"));
        }

        std::optional<DeviceChoice> chosen;
        bool chosenIsDiscrete = false;
        std::string rejections;

        for (size_t index = 0; index < candidates.size(); ++index)
        {
            const PhysicalDeviceCandidate &candidate = candidates[index];

            const std::vector<std::string> reasons = rejectionReasons(candidate, windowExpected);
            if (!reasons.empty())
            {
                rejections += rejections.empty() ? "" : "; ";
                rejections += candidate.name + " ";
                for (size_t i = 0; i < reasons.size(); ++i)
                {
                    rejections += (i == 0 ? "" : ", ") + reasons[i];
                }
                continue;
            }

            const uint32_t family = windowExpected ? *candidate.presentFamily : *candidate.graphicsFamily;
            if (!chosen.has_value() || (candidate.discrete && !chosenIsDiscrete))
            {
                chosen = DeviceChoice{index, family};
                chosenIsDiscrete = candidate.discrete;
            }
        }

        if (!chosen.has_value())
        {
            return std::unexpected("no suitable Vulkan device: " + rejections);
        }
        return *chosen;
    }

    bool depthFormatUsable(const VkFormatFeatureFlags optimalTilingFeatures)
    {
        constexpr VkFormatFeatureFlags needed =
            VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        return (optimalTilingFeatures & needed) == needed;
    }

    std::optional<ngen::rhi::DepthFormat> chooseDepthFormat(const std::span<const ngen::rhi::DepthFormat> supported)
    {
        using ngen::rhi::DepthFormat;
        constexpr std::array<DepthFormat, 3> preferred = {DepthFormat::D32Float, DepthFormat::X8D24Unorm,
                                                          DepthFormat::D16Unorm};
        for (const DepthFormat format : preferred)
        {
            if (std::ranges::find(supported, format) != supported.end())
            {
                return format;
            }
        }
        return std::nullopt;
    }

    namespace
    {
        std::unexpected<ngen::Error> noCubeArrays(const std::string &what)
        {
            return std::unexpected(ngen::makeError(
                ngen::ErrorCode::Unsupported,
                what + " needs the imageCubeArray feature, which this device lacks"));
        }

        // Whether a device that draws with the supported counts can with this one; field names it in the message.
        std::expected<void, ngen::Error> checkSampleCount(const uint32_t sampleCount,
                                                          const VkSampleCountFlags supported,
                                                          const std::string &field)
        {
            // A VkSampleCountFlagBits value is its count.
            if ((supported & sampleCount) == 0)
            {
                return std::unexpected(ngen::makeError(ngen::ErrorCode::Unsupported,
                                                       field + " " + std::to_string(sampleCount) +
                                                           " is not a count this device can draw with"));
            }
            return {};
        }
    } // namespace

    std::expected<void, ngen::Error> checkCubeArraySupport(const TextureDescription &description,
                                                           const bool imageCubeArray)
    {
        if (!imageCubeArray && description.dimension == TextureDimension::TextureCubeArray)
        {
            return noCubeArrays("TextureDescription.dimension TextureCubeArray");
        }
        return {};
    }

    std::expected<void, ngen::Error> checkCubeArraySupport(const std::span<const BindGroupLayout> layouts,
                                                           const bool imageCubeArray)
    {
        if (imageCubeArray)
        {
            return {};
        }
        for (const BindGroupLayout &layout : layouts)
        {
            for (const LayoutBinding &binding : layout.bindings)
            {
                if (binding.dimension == TextureDimension::TextureCubeArray)
                {
                    return noCubeArrays("GraphicsPipelineDescription.groups with a TextureCubeArray binding");
                }
            }
        }
        return {};
    }

    VkSampleCountFlags drawableSampleCounts(const VkPhysicalDeviceLimits &limits)
    {
        return limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts;
    }

    std::expected<void, ngen::Error> checkSampleCountSupport(const TextureDescription &description,
                                                             const VkSampleCountFlags supported)
    {
        return checkSampleCount(description.sampleCount, supported, "TextureDescription.sampleCount");
    }

    std::expected<void, ngen::Error> checkSampleCountSupport(const std::span<const PipelineTarget> targets,
                                                             const VkSampleCountFlags supported)
    {
        for (size_t i = 0; i < targets.size(); ++i)
        {
            // The swap chain has the device's own count.
            if (const TextureTarget *const texture = std::get_if<TextureTarget>(&targets[i]); texture != nullptr)
            {
                if (auto checked = checkSampleCount(texture->sampleCount, supported,
                                                    "GraphicsPipelineDescription.targets[" + std::to_string(i) +
                                                        "].sampleCount");
                    !checked)
                {
                    return checked;
                }
            }
        }
        return {};
    }

    uint32_t chooseSampleCount(const uint32_t requested, const VkSampleCountFlags supported)
    {
        // Each VkSampleCountFlagBits value is the count it stands for.
        for (uint32_t count = VK_SAMPLE_COUNT_64_BIT; count > 1; count /= 2)
        {
            if (count <= requested && (supported & count) != 0)
            {
                return count;
            }
        }
        return 1;
    }
} // namespace ngen::rhi::vulkan
