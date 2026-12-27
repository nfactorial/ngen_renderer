// Spec: rhi-vulkan-image. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <expected>
#include <string>

namespace ngen::rhi::vulkan
{
    // What an Image is made from. format, extent and usage have no usable default.
    struct ImageDescription
    {
        VkImageCreateFlags flags = 0;
        VkImageType type = VK_IMAGE_TYPE_2D;
        VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D;
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkExtent3D extent{};
        uint32_t layers = 1;
        uint32_t sampleCount = 1;
        VkImageUsageFlags usage = 0;
        VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    };

    // A one-mip image in device-local memory from VMA, with a view over every layer. Its layout starts UNDEFINED;
    // changing it is the caller's job. Move-only; destroying it frees the view, then the image and memory.
    // A default-constructed or moved-from one owns nothing.
    class Image
    {
    public:
        // name says which image it is in an error.
        [[nodiscard]] static std::expected<Image, ngen::Error> create(VkDevice device, VmaAllocator allocator,
                                                                      const ImageDescription &description,
                                                                      const std::string &name);

        Image() = default;
        Image(Image &&other) noexcept;
        Image &operator=(Image &&other) noexcept;
        Image(const Image &) = delete;
        Image &operator=(const Image &) = delete;
        ~Image();

        [[nodiscard]] VkImage image() const
        {
            return image_;
        }

        [[nodiscard]] VkImageView view() const
        {
            return view_;
        }

        [[nodiscard]] VkFormat format() const
        {
            return format_;
        }

        // The whole image in its aspect.
        [[nodiscard]] const VkImageSubresourceRange &range() const
        {
            return range_;
        }

    private:
        void release();

        VkDevice device_ = VK_NULL_HANDLE;
        VmaAllocator allocator_ = VK_NULL_HANDLE;
        VkFormat format_ = VK_FORMAT_UNDEFINED;
        VkImageSubresourceRange range_{};
        VkImage image_ = VK_NULL_HANDLE;
        VmaAllocation allocation_ = VK_NULL_HANDLE;
        VkImageView view_ = VK_NULL_HANDLE;
    };
} // namespace ngen::rhi::vulkan
