// Spec: rhi-vulkan-rendering. Behaviour changes go through it.
#pragma once

#include "vulkan_context.h"

#include <ngen/error.h>

#include <vulkan/vulkan.h>

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace ngen::rhi::vulkan
{
    // The driver's pipeline cache bytes behind ngen's header: a magic number, a format version, and the driver
    // bytes' size and hash. Vulkan requires a cache's initial data to be exactly what a driver returned, and the
    // header is what lets that be checked before a driver sees the bytes.
    [[nodiscard]] std::vector<std::byte> packPipelineCache(std::span<const std::byte> driverData);

    // The driver's bytes within saved, or why they cannot be used: saved is not what packPipelineCache returned, or
    // the driver's bytes do not begin with the Vulkan header of the GPU and driver the properties describe. The
    // reason completes "because ...".
    [[nodiscard]] std::expected<std::span<const std::byte>, std::string> unpackPipelineCache(
        std::span<const std::byte> saved, const VkPhysicalDeviceProperties &properties);

    // The one VkPipelineCache every pipeline of a device is made with. Move-only; destroying it destroys the
    // VkPipelineCache.
    class PipelineCache
    {
    public:
        // Starts from saved, which data() of an earlier cache returned, when it is usable, else empty. Unless saved is
        // empty, sends one Info message saying which.
        [[nodiscard]] static std::expected<PipelineCache, ngen::Error> create(const VulkanContext &context,
                                                                              std::span<const std::byte> saved);

        PipelineCache(PipelineCache &&other) noexcept;
        PipelineCache &operator=(PipelineCache &&other) noexcept;
        PipelineCache(const PipelineCache &) = delete;
        PipelineCache &operator=(const PipelineCache &) = delete;
        ~PipelineCache();

        [[nodiscard]] VkPipelineCache get() const
        {
            return cache_;
        }

        // What the cache holds now, packed by packPipelineCache.
        [[nodiscard]] std::expected<std::vector<std::byte>, ngen::Error> data() const;

    private:
        PipelineCache(VkDevice device, VkPipelineCache cache);
        void release();

        VkDevice device_ = VK_NULL_HANDLE;
        VkPipelineCache cache_ = VK_NULL_HANDLE;
    };
} // namespace ngen::rhi::vulkan
