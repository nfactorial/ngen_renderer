// Spec: rhi-vulkan-image. Behaviour changes go through it.
#include "image.h"

#include "vulkan_result.h"

#include <utility>

namespace ngen::rhi::vulkan
{
    std::expected<Image, ngen::Error> Image::create(const VkDevice device, const VmaAllocator allocator,
                                                    const ImageDescription &description, const std::string &name)
    {
        VkImageCreateInfo imageInfo{};
        imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.flags = description.flags;
        imageInfo.imageType = description.type;
        imageInfo.format = description.format;
        imageInfo.extent = description.extent;
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = description.layers;
        imageInfo.samples = static_cast<VkSampleCountFlagBits>(description.sampleCount);
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = description.usage;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VmaAllocationCreateInfo allocationInfo{};
        allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        allocationInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

        // Returning early destroys result, which frees whatever part of it was made.
        Image result;
        result.device_ = device;
        result.allocator_ = allocator;
        result.format_ = description.format;
        result.range_ = {description.aspect, 0, 1, 0, description.layers};
        if (const VkResult created = vmaCreateImage(allocator, &imageInfo, &allocationInfo, &result.image_,
                                                    &result.allocation_, nullptr);
            created != VK_SUCCESS)
        {
            result.image_ = VK_NULL_HANDLE;
            result.allocation_ = VK_NULL_HANDLE;
            return std::unexpected(vulkanError("vmaCreateImage (" + name + ")", created));
        }

        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = result.image_;
        viewInfo.viewType = description.viewType;
        viewInfo.format = description.format;
        viewInfo.subresourceRange = result.range_;
        if (const VkResult created = vkCreateImageView(device, &viewInfo, nullptr, &result.view_);
            created != VK_SUCCESS)
        {
            result.view_ = VK_NULL_HANDLE;
            return std::unexpected(vulkanError("vkCreateImageView (" + name + ")", created));
        }
        return result;
    }

    Image::Image(Image &&other) noexcept
        : device_(std::exchange(other.device_, VK_NULL_HANDLE)),
          allocator_(std::exchange(other.allocator_, VK_NULL_HANDLE)), format_(other.format_), range_(other.range_),
          image_(std::exchange(other.image_, VK_NULL_HANDLE)),
          allocation_(std::exchange(other.allocation_, VK_NULL_HANDLE)),
          view_(std::exchange(other.view_, VK_NULL_HANDLE))
    {
    }

    Image &Image::operator=(Image &&other) noexcept
    {
        if (this != &other)
        {
            release();
            device_ = std::exchange(other.device_, VK_NULL_HANDLE);
            allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
            format_ = other.format_;
            range_ = other.range_;
            image_ = std::exchange(other.image_, VK_NULL_HANDLE);
            allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
            view_ = std::exchange(other.view_, VK_NULL_HANDLE);
        }
        return *this;
    }

    Image::~Image()
    {
        release();
    }

    void Image::release()
    {
        if (view_ != VK_NULL_HANDLE)
        {
            vkDestroyImageView(device_, view_, nullptr);
            view_ = VK_NULL_HANDLE;
        }
        if (image_ != VK_NULL_HANDLE)
        {
            vmaDestroyImage(allocator_, image_, allocation_);
            image_ = VK_NULL_HANDLE;
            allocation_ = VK_NULL_HANDLE;
        }
    }
} // namespace ngen::rhi::vulkan
