// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

namespace ngen::rhi::vulkan
{
    // A texture handle's resource: a one-mip image of its dimension's type and layers in device-local memory from
    // VMA, with a view of its dimension's type over every layer.
    // Between uploads it is in SHADER_READ_ONLY_OPTIMAL. Move-only; destroying it frees the view, image and memory.
    class Texture
    {
    public:
        // Makes the image and view only; the image's contents and layout are set by Uploader::clear. The
        // description has already been validated.
        [[nodiscard]] static std::expected<Texture, ngen::Error> create(VkDevice device, VmaAllocator allocator,
                                                                        const TextureDescription &description);

        Texture(Texture &&other) noexcept;
        Texture &operator=(Texture &&other) noexcept;
        Texture(const Texture &) = delete;
        Texture &operator=(const Texture &) = delete;
        ~Texture();

        [[nodiscard]] VkImage image() const
        {
            return image_;
        }

        [[nodiscard]] VkImageView view() const
        {
            return view_;
        }

        [[nodiscard]] const TextureDescription &description() const
        {
            return description_;
        }

    private:
        Texture(VkDevice device, VmaAllocator allocator, const TextureDescription &description);
        void release();

        VkDevice device_ = VK_NULL_HANDLE;
        VmaAllocator allocator_ = VK_NULL_HANDLE;
        TextureDescription description_{};
        VkImage image_ = VK_NULL_HANDLE;
        VmaAllocation allocation_ = VK_NULL_HANDLE;
        VkImageView view_ = VK_NULL_HANDLE;
    };

    // A sampler handle's resource. Move-only; destroying it destroys the VkSampler.
    class Sampler
    {
    public:
        [[nodiscard]] static std::expected<Sampler, ngen::Error> create(VkDevice device,
                                                                        const SamplerDescription &description);

        Sampler(Sampler &&other) noexcept;
        Sampler &operator=(Sampler &&other) noexcept;
        Sampler(const Sampler &) = delete;
        Sampler &operator=(const Sampler &) = delete;
        ~Sampler();

        [[nodiscard]] VkSampler handle() const
        {
            return sampler_;
        }

        [[nodiscard]] const SamplerDescription &description() const
        {
            return description_;
        }

    private:
        Sampler(VkDevice device, const SamplerDescription &description);
        void release();

        VkDevice device_ = VK_NULL_HANDLE;
        SamplerDescription description_{};
        VkSampler sampler_ = VK_NULL_HANDLE;
    };

    // The device's own command pool, command buffer and fence for immediate uploads, apart from the frame slots.
    // Every call records one batch, submits it to the device's queue, waits on the fence and returns; a staging
    // buffer lives only until the fence has signalled. Move-only.
    class Uploader
    {
    public:
        [[nodiscard]] static std::expected<Uploader, ngen::Error> create(VkDevice device, VkQueue queue,
                                                                         uint32_t queueFamily,
                                                                         VmaAllocator allocator);

        Uploader(Uploader &&other) noexcept;
        Uploader &operator=(Uploader &&other) noexcept;
        Uploader(const Uploader &) = delete;
        Uploader &operator=(const Uploader &) = delete;
        ~Uploader();

        // Every layer and slice: UNDEFINED -> TRANSFER_DST_OPTIMAL, clear to zero, -> SHADER_READ_ONLY_OPTIMAL.
        [[nodiscard]] std::expected<void, ngen::Error> clear(const Texture &texture);

        // Every layer and slice: SHADER_READ_ONLY_OPTIMAL -> TRANSFER_DST_OPTIMAL, copy from a staging buffer,
        // -> SHADER_READ_ONLY_OPTIMAL.
        // The caller has waited for every submitted frame and checked that pixels.size() is textureBytes of the
        // texture's description.
        [[nodiscard]] std::expected<void, ngen::Error> write(const Texture &texture,
                                                             std::span<const std::byte> pixels);

    private:
        Uploader(VkDevice device, VkQueue queue, VmaAllocator allocator);
        void release();

        [[nodiscard]] std::expected<void, ngen::Error> beginRecording();
        // Ends, submits and waits for the batch.
        [[nodiscard]] std::expected<void, ngen::Error> submitAndWait();

        VkDevice device_ = VK_NULL_HANDLE;
        VkQueue queue_ = VK_NULL_HANDLE;
        VmaAllocator allocator_ = VK_NULL_HANDLE;
        VkCommandPool pool_ = VK_NULL_HANDLE;
        VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
        VkFence fence_ = VK_NULL_HANDLE;
    };
} // namespace ngen::rhi::vulkan
