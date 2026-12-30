// Spec: rhi, rhi-vulkan, rhi-vulkan-rendering. Behaviour changes go through them.
// Real Vulkan with validation on and WindowSupport::None: passes are recorded by the backend's command list into an
// image that stands in for the swap chain's, so what a pipeline leaves in it can be read back.
#pragma once

#include "command_list.h"
#include "device_impl.h"
#include "message_log.h"
#include "vulkan_device_test_access.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace ngen::rhi::vulkan::test_support
{
    constexpr VkFormat kFormat = VK_FORMAT_B8G8R8A8_UNORM; // the format pipelines are made for with no swap chain
    constexpr VkExtent2D kExtent{16, 16};
    constexpr VkDeviceSize kByteSize = VkDeviceSize{kExtent.width} * kExtent.height * 4;

    // Blue, green, red, alpha in kFormat; the bytes are in the image's format's order.
    using Pixel = std::array<uint8_t, 4>;

    struct Color
    {
        double red;
        double green;
        double blue;
        double alpha;
    };

    // Every pixel is within `steps` 8-bit steps of the colour.
    inline void expectColor(const std::vector<Pixel> &pixels, const Color &want, const int steps)
    {
        const double tolerance = steps / 255.0;
        ASSERT_FALSE(pixels.empty());
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            SCOPED_TRACE(i);
            // Blue, green, red, alpha in kFormat; the bytes are in the image's format's order.
            const Pixel &pixel = pixels[i];
            ASSERT_NEAR(pixel[2] / 255.0, want.red, tolerance);
            ASSERT_NEAR(pixel[1] / 255.0, want.green, tolerance);
            ASSERT_NEAR(pixel[0] / 255.0, want.blue, tolerance);
            ASSERT_NEAR(pixel[3] / 255.0, want.alpha, tolerance);
        }
    }

    // A new texture made just after `used` was filled with `fill` and destroyed, so that it is likely to take that
    // memory, where anything its creation leaves uncleared reads as other than zero. Where it takes other memory, a
    // zero check on it may prove nothing.
    inline std::expected<TextureHandle, ngen::Error> createOverUsedMemory(Device &device,
                                                                          const TextureDescription &description,
                                                                          const TextureDescription &used,
                                                                          const std::byte fill = std::byte{0xff})
    {
        const auto dirtied = device.createTexture(used);
        if (!dirtied)
        {
            return dirtied;
        }
        EXPECT_TRUE(device.writeTexture(*dirtied, std::vector<std::byte>(textureBytes(used), fill)).has_value());
        device.destroy(*dirtied);
        // With no window there is no frame to record, but beginFrame still frees what has been destroyed.
        EXPECT_TRUE(device.beginFrame().has_value());
        return device.createTexture(description);
    }

    class VulkanDeviceOffscreenTest : public ::testing::Test
    {
    public:
        // Public so that helpers outside the fixture can make what a test draws with, and draw it.
        // A shader of the device's from SPIR-V; a null handle and a failure when it cannot be made.
        [[nodiscard]] ShaderHandle makeShader(const std::vector<std::byte> &code)
        {
            const auto shader = device().createShader({code});
            EXPECT_TRUE(shader.has_value()) << (shader.has_value() ? "" : shader.error().message);
            return shader.value_or(ShaderHandle{});
        }

        // A pipeline of the device's; a null handle and a failure when it cannot be made.
        [[nodiscard]] PipelineHandle makePipeline(const GraphicsPipelineDescription &description)
        {
            const auto pipeline = device().createPipeline(description);
            EXPECT_TRUE(pipeline.has_value()) << (pipeline.has_value() ? "" : pipeline.error().message);
            return pipeline.value_or(PipelineHandle{});
        }

        // The device create made, for what a test draws with besides a shader and a pipeline.
        [[nodiscard]] rhi::Device &device()
        {
            return *device_;
        }

        // A pass clearing to black and drawing the full-image triangle with the Frame group and the push constants.
        void drawWithGroup(CommandList &commands, const PipelineHandle pipeline, const BindGroupHandle group,
                           const std::span<const std::byte> pushConstants) const
        {
            commands.beginRendering(ColorTarget{});
            commands.bindPipeline(pipeline);
            commands.bindVertexBuffer(0, vertices_);
            commands.bindGroup(BindingSlot::Frame, group);
            commands.pushConstants(pushConstants);
            commands.draw(3);
            commands.endRendering();
        }

        // Records a frame with the backend's command list, runs it, and gives the pixels it leaves in the image.
        template <typename Record>
        [[nodiscard]] std::vector<Pixel> render(const Record &record)
        {
            VkCommandBufferAllocateInfo allocateInfo{};
            allocateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            allocateInfo.commandPool = commandPool_;
            allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            allocateInfo.commandBufferCount = 1;
            VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
            EXPECT_EQ(vkAllocateCommandBuffers(vulkanDevice(), &allocateInfo, &commandBuffer), VK_SUCCESS);
            VkCommandBufferBeginInfo beginInfo{};
            beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            EXPECT_EQ(vkBeginCommandBuffer(commandBuffer, &beginInfo), VK_SUCCESS);

            SwapChainImageResources image;
            image.image = target_.image;
            image.framebuffer = framebuffer_;
            FrameTarget frame;
            frame.commandBuffer = commandBuffer;
            frame.image = &image;
            frame.multisampledImage = multisampled_.image;
            frame.kind = {format_, device_->sampleCount()};
            frame.extent = kExtent;
            VulkanCommandList commands(*impl_);
            commands.begin(frame);
            record(commands);
            commands.finish();

            // finish leaves the image a colour attachment, because the device never presents.
            VkImageMemoryBarrier toSource{};
            toSource.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            toSource.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            toSource.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            toSource.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            toSource.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toSource.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toSource.image = target_.image;
            toSource.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                 0, nullptr, 0, nullptr, 1, &toSource);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {kExtent.width, kExtent.height, 1};
            vkCmdCopyImageToBuffer(commandBuffer, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_, 1,
                                   &region);
            VkMemoryBarrier toHost{};
            toHost.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                                 &toHost, 0, nullptr, 0, nullptr);
            EXPECT_EQ(vkEndCommandBuffer(commandBuffer), VK_SUCCESS);

            VkSubmitInfo submitInfo{};
            submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            submitInfo.commandBufferCount = 1;
            submitInfo.pCommandBuffers = &commandBuffer;
            EXPECT_EQ(vkQueueSubmit(impl_->context().queue(), 1, &submitInfo, VK_NULL_HANDLE), VK_SUCCESS);
            impl_->waitIdle();

            EXPECT_EQ(vmaInvalidateAllocation(impl_->context().allocator(), readbackAllocation_, 0, kByteSize),
                      VK_SUCCESS);
            std::vector<Pixel> pixels(size_t{kExtent.width} * kExtent.height);
            std::memcpy(pixels.data(), readbackInfo_.pMappedData, kByteSize);
            return pixels;
        }

    protected:
        // Makes the device with sampleCount samples per pixel, the image of the given format that is rendered to,
        // and a full-image triangle.
        void create(const uint32_t sampleCount, const VkFormat format = kFormat)
        {
            format_ = format;
            auto device = DeviceImpl::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log_.sink(), sampleCount},
                                             WindowSupport::None);
            ASSERT_TRUE(device.has_value()) << device.error().message;
            impl_ = device->get();
            device_ = VulkanDeviceTestAccess::wrap(std::move(*device));
            ASSERT_EQ(device_->sampleCount(), sampleCount);

            ASSERT_NO_FATAL_FAILURE(
                makeImage(target_, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
            std::vector<VkImageView> attachments = {target_.view};
            if (sampleCount > 1)
            {
                ASSERT_NO_FATAL_FAILURE(makeImage(multisampled_, sampleCount, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT));
                attachments.insert(attachments.begin(), multisampled_.view);
            }

            const auto renderPass = impl_->renderPasses().compatible({format_, sampleCount}, false);
            ASSERT_TRUE(renderPass.has_value()) << renderPass.error().message;
            VkFramebufferCreateInfo framebufferInfo{};
            framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebufferInfo.renderPass = *renderPass;
            framebufferInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
            framebufferInfo.pAttachments = attachments.data();
            framebufferInfo.width = kExtent.width;
            framebufferInfo.height = kExtent.height;
            framebufferInfo.layers = 1;
            ASSERT_EQ(vkCreateFramebuffer(vulkanDevice(), &framebufferInfo, nullptr, &framebuffer_), VK_SUCCESS);

            VkBufferCreateInfo bufferInfo{};
            bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            bufferInfo.size = kByteSize;
            bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            VmaAllocationCreateInfo allocationInfo{};
            allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
            allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            ASSERT_EQ(vmaCreateBuffer(impl_->context().allocator(), &bufferInfo, &allocationInfo, &readback_,
                                      &readbackAllocation_, &readbackInfo_),
                      VK_SUCCESS);

            VkCommandPoolCreateInfo poolInfo{};
            poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            poolInfo.queueFamilyIndex = impl_->context().queueFamily();
            ASSERT_EQ(vkCreateCommandPool(vulkanDevice(), &poolInfo, nullptr, &commandPool_), VK_SUCCESS);

            const float positions[] = {-1.0f, -1.0f, 0.0f, 3.0f, -1.0f, 0.0f, -1.0f, 3.0f, 0.0f};
            const auto vertices = impl_->createBuffer({sizeof(positions), BufferUsage::Vertex});
            ASSERT_TRUE(vertices.has_value()) << vertices.error().message;
            vertices_ = *vertices;
            ASSERT_TRUE(impl_->writeBuffer(vertices_, 0, std::as_bytes(std::span(positions))).has_value());
        }

        void TearDown() override
        {
            if (device_ != nullptr)
            {
                impl_->waitIdle();
                const VmaAllocator allocator = impl_->context().allocator();
                vkDestroyCommandPool(vulkanDevice(), commandPool_, nullptr);
                vmaDestroyBuffer(allocator, readback_, readbackAllocation_);
                vkDestroyFramebuffer(vulkanDevice(), framebuffer_, nullptr);
                for (const Image &image : {multisampled_, target_})
                {
                    vkDestroyImageView(vulkanDevice(), image.view, nullptr);
                    vmaDestroyImage(allocator, image.image, image.allocation);
                }
                impl_ = nullptr;
                device_.reset();
            }
            EXPECT_EQ(log_.problems(), "");
        }

        // What the device has sent to its message sink; TearDown fails on any Warning or Error left in it.
        [[nodiscard]] const MessageLog &log() const
        {
            return log_;
        }

        // Whether the pipeline has a variant for the kind; a null or stale handle fails the test.
        [[nodiscard]] bool hasVariant(const PipelineHandle pipeline, const AttachmentKind kind) const
        {
            const Pipeline *const found = impl_->resources().find(pipeline);
            EXPECT_NE(found, nullptr);
            return found != nullptr && found->hasVariant(kind);
        }

        // The full-image triangle's three float3 positions, for a test that records its own pass.
        [[nodiscard]] BufferHandle fullImageVertices() const
        {
            return vertices_;
        }

        // A pass clearing to clearColor and drawing the full-image triangle.
        void drawOver(CommandList &commands, const PipelineHandle pipeline,
                      const std::array<float, 4> &clearColor) const
        {
            commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, clearColor});
            commands.bindPipeline(pipeline);
            commands.bindVertexBuffer(0, vertices_);
            commands.draw(3);
            commands.endRendering();
        }

        void drawOverBlack(CommandList &commands, const PipelineHandle pipeline) const
        {
            drawOver(commands, pipeline, {0.0f, 0.0f, 0.0f, 1.0f});
        }

        // The mean of the pixels' red, from 0 to 1.
        [[nodiscard]] static double meanRed(const std::vector<Pixel> &pixels)
        {
            double sum = 0;
            for (const Pixel &pixel : pixels)
            {
                sum += pixel[2];
            }
            return sum / (255.0 * static_cast<double>(pixels.size()));
        }

    private:
        struct Image
        {
            VkImage image = VK_NULL_HANDLE;
            VmaAllocation allocation = VK_NULL_HANDLE;
            VkImageView view = VK_NULL_HANDLE;
        };

        [[nodiscard]] VkDevice vulkanDevice() const
        {
            return impl_->context().device();
        }

        void makeImage(Image &image, const uint32_t sampleCount, const VkImageUsageFlags usage) const
        {
            VkImageCreateInfo imageInfo{};
            imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            imageInfo.imageType = VK_IMAGE_TYPE_2D;
            imageInfo.format = format_;
            imageInfo.extent = {kExtent.width, kExtent.height, 1};
            imageInfo.mipLevels = 1;
            imageInfo.arrayLayers = 1;
            imageInfo.samples = static_cast<VkSampleCountFlagBits>(sampleCount);
            imageInfo.usage = usage;
            VmaAllocationCreateInfo allocationInfo{};
            allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
            ASSERT_EQ(vmaCreateImage(impl_->context().allocator(), &imageInfo, &allocationInfo, &image.image,
                                     &image.allocation, nullptr),
                      VK_SUCCESS);

            VkImageViewCreateInfo viewInfo{};
            viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewInfo.image = image.image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = format_;
            viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            ASSERT_EQ(vkCreateImageView(vulkanDevice(), &viewInfo, nullptr, &image.view), VK_SUCCESS);
        }

        MessageLog log_;
        std::unique_ptr<VulkanDevice> device_;
        DeviceImpl *impl_ = nullptr; // device_'s implementation, for the Vulkan work the Device does not offer
        VkFormat format_ = kFormat;
        Image target_;
        Image multisampled_;
        VkFramebuffer framebuffer_ = VK_NULL_HANDLE;
        VkBuffer readback_ = VK_NULL_HANDLE;
        VmaAllocation readbackAllocation_ = VK_NULL_HANDLE;
        VmaAllocationInfo readbackInfo_{};
        VkCommandPool commandPool_ = VK_NULL_HANDLE;
        BufferHandle vertices_;
    };
} // namespace ngen::rhi::vulkan::test_support
