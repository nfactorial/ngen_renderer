// Spec: rhi-vulkan-rendering. Behaviour changes go through it.
#include "pipeline_cache.h"

#include "vulkan_result.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>

namespace ngen::rhi::vulkan
{
    namespace
    {
        constexpr uint32_t kMagic = 0x43504e4e; // "NNPC" in the bytes
        constexpr uint32_t kFormatVersion = 1;

        // Written as it is in memory: every target is little-endian, and the bytes are used only on the GPU they
        // came from.
        struct PackedHeader
        {
            uint32_t magic;
            uint32_t version;
            uint64_t driverDataSize;
            uint64_t driverDataHash;
        };
        static_assert(sizeof(PackedHeader) == 24, "the packed header has padding");

        // 64-bit FNV-1a.
        uint64_t hashOf(const std::span<const std::byte> data)
        {
            uint64_t hash = 0xcbf29ce484222325;
            for (const std::byte byte : data)
            {
                hash ^= std::to_integer<uint64_t>(byte);
                hash *= 0x100000001b3;
            }
            return hash;
        }

        std::unexpected<std::string> unusable(std::string why)
        {
            return std::unexpected(std::move(why));
        }
    } // namespace

    std::vector<std::byte> packPipelineCache(const std::span<const std::byte> driverData)
    {
        const PackedHeader header{kMagic, kFormatVersion, driverData.size(), hashOf(driverData)};
        std::vector<std::byte> packed(sizeof(header) + driverData.size());
        std::memcpy(packed.data(), &header, sizeof(header));
        std::ranges::copy(driverData, packed.begin() + sizeof(header));
        return packed;
    }

    std::expected<std::span<const std::byte>, std::string> unpackPipelineCache(
        const std::span<const std::byte> saved, const VkPhysicalDeviceProperties &properties)
    {
        PackedHeader header{};
        if (saved.size() < sizeof(header))
        {
            return unusable("the saved data is only " + std::to_string(saved.size()) + " bytes");
        }
        std::memcpy(&header, saved.data(), sizeof(header));
        if (header.magic != kMagic)
        {
            return unusable("the saved data is not a pipeline cache");
        }
        if (header.version != kFormatVersion)
        {
            return unusable("the saved data has format version " + std::to_string(header.version) + ", not " +
                            std::to_string(kFormatVersion));
        }
        const std::span<const std::byte> driverData = saved.subspan(sizeof(header));
        if (header.driverDataSize != driverData.size())
        {
            return unusable("the saved data holds " + std::to_string(driverData.size()) + " bytes from the driver, not " +
                            std::to_string(header.driverDataSize));
        }
        if (header.driverDataHash != hashOf(driverData))
        {
            return unusable("the saved data is damaged: its hash does not match");
        }

        VkPipelineCacheHeaderVersionOne vulkanHeader{};
        if (driverData.size() < sizeof(vulkanHeader))
        {
            return unusable("the driver's data is too short for a Vulkan pipeline cache header");
        }
        std::memcpy(&vulkanHeader, driverData.data(), sizeof(vulkanHeader));
        if (vulkanHeader.headerSize != sizeof(vulkanHeader) ||
            vulkanHeader.headerVersion != VK_PIPELINE_CACHE_HEADER_VERSION_ONE)
        {
            return unusable("the driver's data does not begin with a version one Vulkan pipeline cache header");
        }
        if (vulkanHeader.vendorID != properties.vendorID)
        {
            return unusable("it was saved on a GPU from another vendor");
        }
        if (vulkanHeader.deviceID != properties.deviceID)
        {
            return unusable("it was saved on another GPU");
        }
        if (!std::ranges::equal(vulkanHeader.pipelineCacheUUID, properties.pipelineCacheUUID))
        {
            return unusable("it was saved by another driver");
        }
        return driverData;
    }

    std::expected<PipelineCache, ngen::Error> PipelineCache::create(const VulkanContext &context,
                                                                    const std::span<const std::byte> saved)
    {
        VkPipelineCacheCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
        std::string message;
        if (!saved.empty())
        {
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(context.physicalDevice(), &properties);
            if (const auto driverData = unpackPipelineCache(saved, properties); driverData)
            {
                createInfo.initialDataSize = driverData->size();
                createInfo.pInitialData = driverData->data();
                message = "pipeline cache: starting from " + std::to_string(saved.size()) + " bytes";
            }
            else
            {
                message = "pipeline cache: starting empty, because " + driverData.error();
            }
        }

        VkPipelineCache cache = VK_NULL_HANDLE;
        if (const VkResult result = vkCreatePipelineCache(context.device(), &createInfo, nullptr, &cache);
            result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkCreatePipelineCache", result));
        }
        PipelineCache created(context.device(), cache);
        if (!message.empty())
        {
            context.report(Severity::Info, message);
        }
        return created;
    }

    PipelineCache::PipelineCache(const VkDevice device, const VkPipelineCache cache) : device_(device), cache_(cache)
    {
    }

    PipelineCache::PipelineCache(PipelineCache &&other) noexcept
        : device_(std::exchange(other.device_, VK_NULL_HANDLE)), cache_(std::exchange(other.cache_, VK_NULL_HANDLE))
    {
    }

    PipelineCache &PipelineCache::operator=(PipelineCache &&other) noexcept
    {
        if (this != &other)
        {
            release();
            device_ = std::exchange(other.device_, VK_NULL_HANDLE);
            cache_ = std::exchange(other.cache_, VK_NULL_HANDLE);
        }
        return *this;
    }

    PipelineCache::~PipelineCache()
    {
        release();
    }

    void PipelineCache::release()
    {
        if (cache_ != VK_NULL_HANDLE)
        {
            vkDestroyPipelineCache(device_, cache_, nullptr);
            cache_ = VK_NULL_HANDLE;
        }
    }

    std::expected<std::vector<std::byte>, ngen::Error> PipelineCache::data() const
    {
        size_t size = 0;
        if (const VkResult result = vkGetPipelineCacheData(device_, cache_, &size, nullptr); result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkGetPipelineCacheData", result));
        }
        std::vector<std::byte> driverData(size);
        // VK_INCOMPLETE means the cache grew since its size was read; what was written is still valid initial data.
        if (const VkResult result = vkGetPipelineCacheData(device_, cache_, &size, driverData.data());
            result != VK_SUCCESS && result != VK_INCOMPLETE)
        {
            return std::unexpected(vulkanError("vkGetPipelineCacheData", result));
        }
        driverData.resize(size);
        return packPipelineCache(driverData);
    }
} // namespace ngen::rhi::vulkan
