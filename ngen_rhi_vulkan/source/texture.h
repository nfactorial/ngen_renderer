// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include "image.h"
#include "render_pass_cache.h"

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
    // The Vulkan format of a texture format; Depth's is depthFormat, the device's.
    [[nodiscard]] VkFormat vulkanFormat(TextureFormat format, VkFormat depthFormat);

    // A texture handle's resource: an Image of its dimension's type and layers, whose view is of its dimension's view
    // type, and which shaders sample; a colour render target of more than one sample has a multisampled Image besides,
    // which is drawn to and resolved into it. A Depth texture of more than one sample is the one Image of that count,
    // which shaders cannot sample. Between frames and uploads a multisampled image is in its attachment layout, and
    // every other image in SHADER_READ_ONLY_OPTIMAL. Move-only, as its Images are.
    class Texture
    {
    public:
        // Makes the images and views only; their contents and layouts are set by Uploader::clear. The description has
        // already been validated, and the device draws with its sampleCount. depthFormat is a Depth texture's.
        [[nodiscard]] static std::expected<Texture, ngen::Error> create(VkDevice device, VmaAllocator allocator,
                                                                        const TextureDescription &description,
                                                                        VkFormat depthFormat);

        // The image the view is of: the one shaders sample, or a multisampled Depth texture's one image.
        [[nodiscard]] const Image &image() const
        {
            return image_;
        }

        // A multisampled colour render target's image of its sampleCount; owns nothing for every other texture.
        [[nodiscard]] const Image &multisampled() const
        {
            return multisampled_;
        }

        [[nodiscard]] VkImageView view() const
        {
            return image_.view();
        }

        [[nodiscard]] const TextureDescription &description() const
        {
            return description_;
        }

        [[nodiscard]] VkExtent2D extent() const
        {
            return VkExtent2D{description_.width, description_.height};
        }

        // What a pass to this colour render target draws with.
        [[nodiscard]] AttachmentKind attachmentKind() const
        {
            return AttachmentKind{image_.format(), description_.sampleCount};
        }

    private:
        Texture(Image image, Image multisampled, const TextureDescription &description);

        Image image_;
        Image multisampled_;
        TextureDescription description_{};
    };

    // The framebuffer a pass to a colour render target, and to a Depth one of its size and sample count when the pass
    // has depth, draws through. It is destroyed before the textures' views. Move-only; destroying it destroys the
    // VkFramebuffer.
    class TextureFramebuffer
    {
    public:
        // renderPass is any pass of the colour texture's attachmentKind and the depth use; depth is null for none.
        [[nodiscard]] static std::expected<TextureFramebuffer, ngen::Error> create(VkDevice device,
                                                                                   VkRenderPass renderPass,
                                                                                   const Texture &color,
                                                                                   const Texture *depth);

        TextureFramebuffer(TextureFramebuffer &&other) noexcept;
        TextureFramebuffer &operator=(TextureFramebuffer &&other) noexcept;
        TextureFramebuffer(const TextureFramebuffer &) = delete;
        TextureFramebuffer &operator=(const TextureFramebuffer &) = delete;
        ~TextureFramebuffer();

        [[nodiscard]] VkFramebuffer handle() const
        {
            return framebuffer_;
        }

    private:
        explicit TextureFramebuffer(VkDevice device);
        void release();

        VkDevice device_ = VK_NULL_HANDLE;
        VkFramebuffer framebuffer_ = VK_NULL_HANDLE;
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

        // Every layer and slice of each of the texture's images: UNDEFINED -> TRANSFER_DST_OPTIMAL, clear to zero
        // (depth 0), -> the layout the image is in between frames.
        [[nodiscard]] std::expected<void, ngen::Error> clear(const Texture &texture);

        // Every layer and slice: SHADER_READ_ONLY_OPTIMAL -> TRANSFER_DST_OPTIMAL, copy from a staging buffer,
        // -> SHADER_READ_ONLY_OPTIMAL.
        // The caller has waited for every submitted frame and checked that the texture is no render target and that
        // pixels.size() is textureBytes of its description.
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
