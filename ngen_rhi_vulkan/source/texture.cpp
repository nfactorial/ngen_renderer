// Spec: rhi-vulkan. Behaviour changes go through it.
#include "texture.h"

#include "command_list.h"
#include "vulkan_result.h"

#include <cstring>
#include <expected>
#include <utility>
#include <vector>

namespace ngen::rhi::vulkan
{
    VkFormat vulkanFormat(const TextureFormat format, const VkFormat depthFormat)
    {
        switch (format)
        {
        case TextureFormat::R8G8B8A8Unorm:
            return VK_FORMAT_R8G8B8A8_UNORM;
        case TextureFormat::R8G8B8A8Srgb:
            return VK_FORMAT_R8G8B8A8_SRGB;
        case TextureFormat::R16G16B16A16Float:
            return VK_FORMAT_R16G16B16A16_SFLOAT;
        case TextureFormat::Depth:
            return depthFormat;
        }
        return VK_FORMAT_R8G8B8A8_UNORM;
    }

    namespace
    {
        // A cube is a 2D image whose layers are its faces.
        VkImageType vulkanImageType(const TextureDimension dimension)
        {
            switch (dimension)
            {
            case TextureDimension::Texture1D:
            case TextureDimension::Texture1DArray:
                return VK_IMAGE_TYPE_1D;
            case TextureDimension::Texture3D:
                return VK_IMAGE_TYPE_3D;
            case TextureDimension::Texture2D:
            case TextureDimension::Texture2DArray:
            case TextureDimension::TextureCube:
            case TextureDimension::TextureCubeArray:
                break;
            }
            return VK_IMAGE_TYPE_2D;
        }

        VkImageViewType vulkanViewType(const TextureDimension dimension)
        {
            switch (dimension)
            {
            case TextureDimension::Texture1D:
                return VK_IMAGE_VIEW_TYPE_1D;
            case TextureDimension::Texture1DArray:
                return VK_IMAGE_VIEW_TYPE_1D_ARRAY;
            case TextureDimension::Texture2D:
                break;
            case TextureDimension::Texture2DArray:
                return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            case TextureDimension::Texture3D:
                return VK_IMAGE_VIEW_TYPE_3D;
            case TextureDimension::TextureCube:
                return VK_IMAGE_VIEW_TYPE_CUBE;
            case TextureDimension::TextureCubeArray:
                return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
            }
            return VK_IMAGE_VIEW_TYPE_2D;
        }

        VkFilter vulkanFilter(const Filter filter)
        {
            return filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        }

        VkSamplerAddressMode vulkanAddressMode(const AddressMode mode)
        {
            return mode == AddressMode::Repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                                               : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        }

        VkImageMemoryBarrier imageBarrier(const Image &image, const VkImageLayout oldLayout,
                                          const VkImageLayout newLayout, const VkAccessFlags srcAccess,
                                          const VkAccessFlags dstAccess)
        {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcAccessMask = srcAccess;
            barrier.dstAccessMask = dstAccess;
            barrier.oldLayout = oldLayout;
            barrier.newLayout = newLayout;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image.image();
            barrier.subresourceRange = image.range();
            return barrier;
        }

        void recordBarrier(const VkCommandBuffer commandBuffer, const VkPipelineStageFlags srcStage,
                           const VkPipelineStageFlags dstStage, const VkImageMemoryBarrier &barrier)
        {
            vkCmdPipelineBarrier(commandBuffer, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }

        // Records a new image's clear to zero (depth 0 for a depth image), leaving it as `rest` says.
        void recordClear(const VkCommandBuffer commandBuffer, const Image &image, const ImageStateUse &rest)
        {
            recordBarrier(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                          imageBarrier(image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                                       VK_ACCESS_TRANSFER_WRITE_BIT));

            if (image.range().aspectMask == VK_IMAGE_ASPECT_DEPTH_BIT)
            {
                const VkClearDepthStencilValue zero{};
                vkCmdClearDepthStencilImage(commandBuffer, image.image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero,
                                            1, &image.range());
            }
            else
            {
                const VkClearColorValue zero{};
                vkCmdClearColorImage(commandBuffer, image.image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1,
                                     &image.range());
            }

            recordBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, rest.stage,
                          imageBarrier(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, rest.layout,
                                       VK_ACCESS_TRANSFER_WRITE_BIT, rest.access));
        }

        // A host-visible staging buffer that exists only for one upload. Move-only.
        class StagingBuffer
        {
        public:
            // A buffer holding a copy of data.
            [[nodiscard]] static std::expected<StagingBuffer, ngen::Error> create(
                const VmaAllocator allocator, const std::span<const std::byte> data)
            {
                VkBufferCreateInfo bufferInfo{};
                bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
                bufferInfo.size = data.size();
                bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
                bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

                VmaAllocationCreateInfo allocationInfo{};
                allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
                allocationInfo.flags =
                    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
                allocationInfo.requiredFlags =
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

                StagingBuffer staging(allocator);
                VmaAllocationInfo allocated{};
                if (const VkResult result = vmaCreateBuffer(allocator, &bufferInfo, &allocationInfo,
                                                            &staging.buffer_, &staging.allocation_, &allocated);
                    result != VK_SUCCESS)
                {
                    staging.buffer_ = VK_NULL_HANDLE;
                    staging.allocation_ = VK_NULL_HANDLE;
                    return std::unexpected(vulkanError("vmaCreateBuffer", result));
                }
                // The memory is coherent, so no flush is needed.
                std::memcpy(allocated.pMappedData, data.data(), data.size());
                return staging;
            }

            StagingBuffer(StagingBuffer &&other) noexcept
                : allocator_(std::exchange(other.allocator_, VK_NULL_HANDLE)),
                  buffer_(std::exchange(other.buffer_, VK_NULL_HANDLE)),
                  allocation_(std::exchange(other.allocation_, VK_NULL_HANDLE))
            {
            }

            StagingBuffer &operator=(StagingBuffer &&other) noexcept
            {
                if (this != &other)
                {
                    release();
                    allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
                    buffer_ = std::exchange(other.buffer_, VK_NULL_HANDLE);
                    allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
                }
                return *this;
            }

            StagingBuffer(const StagingBuffer &) = delete;
            StagingBuffer &operator=(const StagingBuffer &) = delete;

            ~StagingBuffer()
            {
                release();
            }

            [[nodiscard]] VkBuffer handle() const
            {
                return buffer_;
            }

        private:
            explicit StagingBuffer(const VmaAllocator allocator) : allocator_(allocator)
            {
            }

            void release()
            {
                if (buffer_ != VK_NULL_HANDLE)
                {
                    vmaDestroyBuffer(allocator_, buffer_, allocation_);
                    buffer_ = VK_NULL_HANDLE;
                    allocation_ = VK_NULL_HANDLE;
                }
            }

            VmaAllocator allocator_;
            VkBuffer buffer_ = VK_NULL_HANDLE;
            VmaAllocation allocation_ = VK_NULL_HANDLE;
        };
    } // namespace

    // Texture

    std::expected<Texture, ngen::Error> Texture::create(const VkDevice device, const VmaAllocator allocator,
                                                        const TextureDescription &description,
                                                        const VkFormat depthFormat)
    {
        const bool depth = description.format == TextureFormat::Depth;
        const bool multisampled = description.sampleCount > 1;

        ImageDescription imageDescription;
        if (description.dimension == TextureDimension::TextureCube ||
            description.dimension == TextureDimension::TextureCubeArray)
        {
            imageDescription.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        }
        imageDescription.type = vulkanImageType(description.dimension);
        imageDescription.viewType = vulkanViewType(description.dimension);
        imageDescription.format = vulkanFormat(description.format, depthFormat);
        imageDescription.extent = {description.width, description.height, description.depth};
        imageDescription.layers = description.layers;
        imageDescription.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (description.renderTarget)
        {
            imageDescription.usage |=
                depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        }
        if (depth)
        {
            imageDescription.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
            // Depth is not resolved, so the one image has the samples and is never sampled when it has several.
            imageDescription.sampleCount = description.sampleCount;
            if (multisampled)
            {
                imageDescription.usage &= ~VkImageUsageFlags{VK_IMAGE_USAGE_SAMPLED_BIT};
            }
        }

        auto image = Image::create(device, allocator, imageDescription, "texture");
        if (!image)
        {
            return std::unexpected(std::move(image.error()));
        }

        Image drawnTo;
        if (multisampled && !depth)
        {
            imageDescription.sampleCount = description.sampleCount;
            imageDescription.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            auto created = Image::create(device, allocator, imageDescription, "multisampled texture");
            if (!created)
            {
                return std::unexpected(std::move(created.error()));
            }
            drawnTo = std::move(*created);
        }
        return Texture(std::move(*image), std::move(drawnTo), description);
    }

    Texture::Texture(Image image, Image multisampled, const TextureDescription &description)
        : image_(std::move(image)), multisampled_(std::move(multisampled)), description_(description)
    {
    }

    // TextureFramebuffer

    std::expected<TextureFramebuffer, ngen::Error> TextureFramebuffer::create(const VkDevice device,
                                                                              const VkRenderPass renderPass,
                                                                              const Texture &color,
                                                                              const Texture *const depth)
    {
        // In the order of the pass's attachments: the image drawn to, the depth, and the image resolved into.
        const bool multisampled = color.multisampled().image() != VK_NULL_HANDLE;
        std::vector<VkImageView> attachments = {multisampled ? color.multisampled().view() : color.view()};
        if (depth != nullptr)
        {
            attachments.push_back(depth->view());
        }
        if (multisampled)
        {
            attachments.push_back(color.view());
        }

        VkFramebufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        info.renderPass = renderPass;
        info.attachmentCount = static_cast<uint32_t>(attachments.size());
        info.pAttachments = attachments.data();
        info.width = color.extent().width;
        info.height = color.extent().height;
        info.layers = 1;
        TextureFramebuffer framebuffer(device);
        if (const VkResult result = vkCreateFramebuffer(device, &info, nullptr, &framebuffer.framebuffer_);
            result != VK_SUCCESS)
        {
            framebuffer.framebuffer_ = VK_NULL_HANDLE;
            return std::unexpected(vulkanError("vkCreateFramebuffer (textures)", result));
        }
        return framebuffer;
    }

    TextureFramebuffer::TextureFramebuffer(const VkDevice device) : device_(device)
    {
    }

    TextureFramebuffer::TextureFramebuffer(TextureFramebuffer &&other) noexcept
        : device_(std::exchange(other.device_, VK_NULL_HANDLE)),
          framebuffer_(std::exchange(other.framebuffer_, VK_NULL_HANDLE))
    {
    }

    TextureFramebuffer &TextureFramebuffer::operator=(TextureFramebuffer &&other) noexcept
    {
        if (this != &other)
        {
            release();
            device_ = std::exchange(other.device_, VK_NULL_HANDLE);
            framebuffer_ = std::exchange(other.framebuffer_, VK_NULL_HANDLE);
        }
        return *this;
    }

    TextureFramebuffer::~TextureFramebuffer()
    {
        release();
    }

    void TextureFramebuffer::release()
    {
        if (framebuffer_ != VK_NULL_HANDLE)
        {
            vkDestroyFramebuffer(device_, framebuffer_, nullptr);
            framebuffer_ = VK_NULL_HANDLE;
        }
    }

    // Sampler

    std::expected<Sampler, ngen::Error> Sampler::create(const VkDevice device, const SamplerDescription &description)
    {
        VkSamplerCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        info.minFilter = vulkanFilter(description.minFilter);
        info.magFilter = vulkanFilter(description.magFilter);
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.addressModeU = vulkanAddressMode(description.addressU);
        info.addressModeV = vulkanAddressMode(description.addressV);
        info.addressModeW = vulkanAddressMode(description.addressW);
        info.anisotropyEnable = VK_FALSE;
        info.compareEnable = VK_FALSE;
        info.maxLod = 0.0f;
        info.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;

        Sampler sampler(device, description);
        if (const VkResult result = vkCreateSampler(device, &info, nullptr, &sampler.sampler_); result != VK_SUCCESS)
        {
            sampler.sampler_ = VK_NULL_HANDLE;
            return std::unexpected(vulkanError("vkCreateSampler", result));
        }
        return sampler;
    }

    Sampler::Sampler(const VkDevice device, const SamplerDescription &description)
        : device_(device), description_(description)
    {
    }

    Sampler::Sampler(Sampler &&other) noexcept
        : device_(std::exchange(other.device_, VK_NULL_HANDLE)), description_(other.description_),
          sampler_(std::exchange(other.sampler_, VK_NULL_HANDLE))
    {
    }

    Sampler &Sampler::operator=(Sampler &&other) noexcept
    {
        if (this != &other)
        {
            release();
            device_ = std::exchange(other.device_, VK_NULL_HANDLE);
            description_ = other.description_;
            sampler_ = std::exchange(other.sampler_, VK_NULL_HANDLE);
        }
        return *this;
    }

    Sampler::~Sampler()
    {
        release();
    }

    void Sampler::release()
    {
        if (sampler_ != VK_NULL_HANDLE)
        {
            vkDestroySampler(device_, sampler_, nullptr);
            sampler_ = VK_NULL_HANDLE;
        }
    }

    // Uploader

    std::expected<Uploader, ngen::Error> Uploader::create(const VkDevice device, const VkQueue queue,
                                                          const uint32_t queueFamily, const VmaAllocator allocator)
    {
        Uploader uploader(device, queue, allocator);

        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        poolInfo.queueFamilyIndex = queueFamily;
        if (const VkResult result = vkCreateCommandPool(device, &poolInfo, nullptr, &uploader.pool_);
            result != VK_SUCCESS)
        {
            uploader.pool_ = VK_NULL_HANDLE;
            return std::unexpected(vulkanError("vkCreateCommandPool", result));
        }

        VkCommandBufferAllocateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        bufferInfo.commandPool = uploader.pool_;
        bufferInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        bufferInfo.commandBufferCount = 1;
        if (const VkResult result = vkAllocateCommandBuffers(device, &bufferInfo, &uploader.commandBuffer_);
            result != VK_SUCCESS)
        {
            uploader.commandBuffer_ = VK_NULL_HANDLE;
            return std::unexpected(vulkanError("vkAllocateCommandBuffers", result));
        }

        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (const VkResult result = vkCreateFence(device, &fenceInfo, nullptr, &uploader.fence_);
            result != VK_SUCCESS)
        {
            uploader.fence_ = VK_NULL_HANDLE;
            return std::unexpected(vulkanError("vkCreateFence", result));
        }
        return uploader;
    }

    Uploader::Uploader(const VkDevice device, const VkQueue queue, const VmaAllocator allocator)
        : device_(device), queue_(queue), allocator_(allocator)
    {
    }

    Uploader::Uploader(Uploader &&other) noexcept
        : device_(std::exchange(other.device_, VK_NULL_HANDLE)), queue_(std::exchange(other.queue_, VK_NULL_HANDLE)),
          allocator_(std::exchange(other.allocator_, VK_NULL_HANDLE)),
          pool_(std::exchange(other.pool_, VK_NULL_HANDLE)),
          commandBuffer_(std::exchange(other.commandBuffer_, VK_NULL_HANDLE)),
          fence_(std::exchange(other.fence_, VK_NULL_HANDLE))
    {
    }

    Uploader &Uploader::operator=(Uploader &&other) noexcept
    {
        if (this != &other)
        {
            release();
            device_ = std::exchange(other.device_, VK_NULL_HANDLE);
            queue_ = std::exchange(other.queue_, VK_NULL_HANDLE);
            allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
            pool_ = std::exchange(other.pool_, VK_NULL_HANDLE);
            commandBuffer_ = std::exchange(other.commandBuffer_, VK_NULL_HANDLE);
            fence_ = std::exchange(other.fence_, VK_NULL_HANDLE);
        }
        return *this;
    }

    Uploader::~Uploader()
    {
        release();
    }

    void Uploader::release()
    {
        if (fence_ != VK_NULL_HANDLE)
        {
            vkDestroyFence(device_, fence_, nullptr);
            fence_ = VK_NULL_HANDLE;
        }
        // Destroying the pool frees its command buffer.
        if (pool_ != VK_NULL_HANDLE)
        {
            vkDestroyCommandPool(device_, pool_, nullptr);
            pool_ = VK_NULL_HANDLE;
            commandBuffer_ = VK_NULL_HANDLE;
        }
    }

    std::expected<void, ngen::Error> Uploader::beginRecording()
    {
        if (const VkResult result = vkResetCommandPool(device_, pool_, 0); result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkResetCommandPool", result));
        }
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (const VkResult result = vkBeginCommandBuffer(commandBuffer_, &beginInfo); result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkBeginCommandBuffer", result));
        }
        return {};
    }

    std::expected<void, ngen::Error> Uploader::submitAndWait()
    {
        if (const VkResult result = vkEndCommandBuffer(commandBuffer_); result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkEndCommandBuffer", result));
        }
        if (const VkResult result = vkResetFences(device_, 1, &fence_); result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkResetFences", result));
        }
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &commandBuffer_;
        if (const VkResult result = vkQueueSubmit(queue_, 1, &submitInfo, fence_); result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkQueueSubmit", result));
        }
        if (const VkResult result = vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX); result != VK_SUCCESS)
        {
            // The batch was submitted and may still run, using the staging buffer and image; drain the queue so
            // the caller can free them.
            (void)vkQueueWaitIdle(queue_);
            return std::unexpected(vulkanError("vkWaitForFences", result));
        }
        return {};
    }

    std::expected<void, ngen::Error> Uploader::clear(const Texture &texture)
    {
        if (auto begun = beginRecording(); !begun)
        {
            return begun;
        }
        if (texture.multisampled().image() != VK_NULL_HANDLE)
        {
            recordClear(commandBuffer_, texture.multisampled(),
                        multisampledImageStateUse(ResourceState::ShaderRead));
        }
        recordClear(commandBuffer_, texture.image(), textureStateUse(ResourceState::ShaderRead, texture.description()));
        return submitAndWait();
    }

    std::expected<void, ngen::Error> Uploader::write(const Texture &texture, const std::span<const std::byte> pixels)
    {
        auto staging = StagingBuffer::create(allocator_, pixels);
        if (!staging)
        {
            return std::unexpected(std::move(staging.error()));
        }
        if (auto begun = beginRecording(); !begun)
        {
            return begun;
        }
        const TextureDescription &description = texture.description();
        const ImageStateUse sampled = textureStateUse(ResourceState::ShaderRead, description);
        recordBarrier(commandBuffer_, sampled.stage, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      imageBarrier(texture.image(), sampled.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   sampled.access, VK_ACCESS_TRANSFER_WRITE_BIT));

        VkBufferImageCopy region{};
        // Tightly packed in the staging buffer: layer by layer, and in each depth slice by slice.
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, description.layers};
        region.imageExtent = {description.width, description.height, description.depth};
        vkCmdCopyBufferToImage(commandBuffer_, staging->handle(), texture.image().image(),
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

        recordBarrier(commandBuffer_, VK_PIPELINE_STAGE_TRANSFER_BIT, sampled.stage,
                      imageBarrier(texture.image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, sampled.layout,
                                   VK_ACCESS_TRANSFER_WRITE_BIT, sampled.access));
        // The staging buffer is destroyed when this returns, after the fence has signalled.
        return submitAndWait();
    }
} // namespace ngen::rhi::vulkan
