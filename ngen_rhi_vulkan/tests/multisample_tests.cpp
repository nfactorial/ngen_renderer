// Spec: rhi, rhi-vulkan, rhi-vulkan-rendering. Behaviour changes go through them.
// Real Vulkan with validation on and WindowSupport::None: passes are recorded by the backend's command list into an
// image that stands in for the swap chain's, so what multisampling and alpha-to-coverage leave in it can be read back.
#include "command_list.h"
#include "device_impl.h"
#include "test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <utility>
#include <vector>

using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using test_support::MessageLog;

namespace
{
    constexpr VkFormat kFormat = VK_FORMAT_B8G8R8A8_UNORM; // the format pipelines are made for with no swap chain
    constexpr VkExtent2D kExtent{16, 16};
    constexpr VkDeviceSize kByteSize = VkDeviceSize{kExtent.width} * kExtent.height * 4;

    using Pixel = std::array<uint8_t, 4>; // blue, green, red, alpha

    class VulkanDeviceOffscreenTest : public ::testing::Test
    {
    protected:
        // Makes the device with sampleCount samples per pixel, the image that is rendered to, and a full-image
        // triangle.
        void create(const uint32_t sampleCount)
        {
            auto device = DeviceImpl::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log_.sink(), sampleCount},
                                             WindowSupport::None);
            ASSERT_TRUE(device.has_value()) << device.error().message;
            device_ = std::move(*device);
            ASSERT_EQ(device_->sampleCount(), sampleCount);

            ASSERT_NO_FATAL_FAILURE(
                makeImage(target_, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
            std::vector<VkImageView> attachments = {target_.view};
            if (sampleCount > 1)
            {
                ASSERT_NO_FATAL_FAILURE(makeImage(multisampled_, sampleCount, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT));
                attachments.insert(attachments.begin(), multisampled_.view);
            }

            const auto renderPass = device_->renderPasses().compatible(kFormat, false);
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
            ASSERT_EQ(vmaCreateBuffer(device_->context().allocator(), &bufferInfo, &allocationInfo, &readback_,
                                      &readbackAllocation_, &readbackInfo_),
                      VK_SUCCESS);

            VkCommandPoolCreateInfo poolInfo{};
            poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            poolInfo.queueFamilyIndex = device_->context().queueFamily();
            ASSERT_EQ(vkCreateCommandPool(vulkanDevice(), &poolInfo, nullptr, &commandPool_), VK_SUCCESS);

            const float positions[] = {-1.0f, -1.0f, 0.0f, 3.0f, -1.0f, 0.0f, -1.0f, 3.0f, 0.0f};
            const auto vertices = device_->createBuffer({sizeof(positions), BufferUsage::Vertex});
            ASSERT_TRUE(vertices.has_value()) << vertices.error().message;
            vertices_ = *vertices;
            ASSERT_TRUE(device_->writeBuffer(vertices_, 0, std::as_bytes(std::span(positions))).has_value());
        }

        void TearDown() override
        {
            if (device_ != nullptr)
            {
                device_->waitIdle();
                const VmaAllocator allocator = device_->context().allocator();
                vkDestroyCommandPool(vulkanDevice(), commandPool_, nullptr);
                vmaDestroyBuffer(allocator, readback_, readbackAllocation_);
                vkDestroyFramebuffer(vulkanDevice(), framebuffer_, nullptr);
                for (const Image &image : {multisampled_, target_})
                {
                    vkDestroyImageView(vulkanDevice(), image.view, nullptr);
                    vmaDestroyImage(allocator, image.image, image.allocation);
                }
                device_.reset();
            }
            EXPECT_EQ(log_.problems(), "");
        }

        // A pipeline drawing white with an alpha of a half, blending off.
        [[nodiscard]] PipelineHandle makePipeline(const bool alphaToCoverage)
        {
            const auto shader = device_->createShader({test_support::loadCoverageShader()});
            EXPECT_TRUE(shader.has_value()) << "the coverage shader: " << NGEN_TEST_COVERAGE_SHADER_PATH;
            GraphicsPipelineDescription description =
                test_support::testPipelineDescription(shader.value_or(ShaderHandle{}));
            description.alphaToCoverage = alphaToCoverage;
            const auto pipeline = device_->createPipeline(description);
            EXPECT_TRUE(pipeline.has_value()) << (pipeline.has_value() ? "" : pipeline.error().message);
            return pipeline.value_or(PipelineHandle{});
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
            frame.format = kFormat;
            frame.extent = kExtent;
            VulkanCommandList commands(*device_);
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
            EXPECT_EQ(vkQueueSubmit(device_->context().queue(), 1, &submitInfo, VK_NULL_HANDLE), VK_SUCCESS);
            device_->waitIdle();

            EXPECT_EQ(vmaInvalidateAllocation(device_->context().allocator(), readbackAllocation_, 0, kByteSize),
                      VK_SUCCESS);
            std::vector<Pixel> pixels(size_t{kExtent.width} * kExtent.height);
            std::memcpy(pixels.data(), readbackInfo_.pMappedData, kByteSize);
            return pixels;
        }

        // A pass clearing to black and drawing the full-image triangle.
        void drawOverBlack(CommandList &commands, const PipelineHandle pipeline) const
        {
            commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {0.0f, 0.0f, 0.0f, 1.0f}});
            commands.bindPipeline(pipeline);
            commands.bindVertexBuffer(0, vertices_);
            commands.draw(3);
            commands.endRendering();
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
            return device_->context().device();
        }

        void makeImage(Image &image, const uint32_t sampleCount, const VkImageUsageFlags usage) const
        {
            VkImageCreateInfo imageInfo{};
            imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            imageInfo.imageType = VK_IMAGE_TYPE_2D;
            imageInfo.format = kFormat;
            imageInfo.extent = {kExtent.width, kExtent.height, 1};
            imageInfo.mipLevels = 1;
            imageInfo.arrayLayers = 1;
            imageInfo.samples = static_cast<VkSampleCountFlagBits>(sampleCount);
            imageInfo.usage = usage;
            VmaAllocationCreateInfo allocationInfo{};
            allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
            ASSERT_EQ(vmaCreateImage(device_->context().allocator(), &imageInfo, &allocationInfo, &image.image,
                                     &image.allocation, nullptr),
                      VK_SUCCESS);

            VkImageViewCreateInfo viewInfo{};
            viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewInfo.image = image.image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = kFormat;
            viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            ASSERT_EQ(vkCreateImageView(vulkanDevice(), &viewInfo, nullptr, &image.view), VK_SUCCESS);
        }

        MessageLog log_;
        std::unique_ptr<DeviceImpl> device_;
        Image target_;
        Image multisampled_;
        VkFramebuffer framebuffer_ = VK_NULL_HANDLE;
        VkBuffer readback_ = VK_NULL_HANDLE;
        VmaAllocation readbackAllocation_ = VK_NULL_HANDLE;
        VmaAllocationInfo readbackInfo_{};
        VkCommandPool commandPool_ = VK_NULL_HANDLE;
        BufferHandle vertices_;
    };
} // namespace

// White with an alpha of a half covers half of each pixel's four samples, so the image resolved from them is halfway
// between it and the black behind. Which samples an alpha covers is the GPU's to choose, so the mean is allowed a
// sample either way.
TEST_F(VulkanDeviceOffscreenTest, WithAlphaToCoverageTheFragmentCoversItsAlphasShareOfThePixelsSamples)
{
    ASSERT_NO_FATAL_FAILURE(create(4));
    const PipelineHandle pipeline = makePipeline(true);
    const std::vector<Pixel> pixels = render([&](CommandList &commands) { drawOverBlack(commands, pipeline); });
    EXPECT_GT(meanRed(pixels), 0.2);
    EXPECT_LT(meanRed(pixels), 0.8);
}

TEST_F(VulkanDeviceOffscreenTest, WithoutAlphaToCoverageTheFragmentCoversEverySample)
{
    ASSERT_NO_FATAL_FAILURE(create(4));
    const PipelineHandle pipeline = makePipeline(false);
    const std::vector<Pixel> pixels = render([&](CommandList &commands) { drawOverBlack(commands, pipeline); });
    EXPECT_EQ(meanRed(pixels), 1.0);
}

TEST_F(VulkanDeviceOffscreenTest, WithOneSampleAlphaToCoverageHasNoEffect)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const PipelineHandle covered = makePipeline(true);
    const PipelineHandle plain = makePipeline(false);
    const std::vector<Pixel> pixels = render([&](CommandList &commands) { drawOverBlack(commands, covered); });
    EXPECT_EQ(meanRed(pixels), 1.0);
    EXPECT_EQ(pixels, render([&](CommandList &commands) { drawOverBlack(commands, plain); }));
}

// A Load pass that draws nothing keeps the samples the pass before it stored, and resolves them again.
TEST_F(VulkanDeviceOffscreenTest, AMultisampledLoadPassKeepsWhatThePassBeforeItStored)
{
    ASSERT_NO_FATAL_FAILURE(create(4));
    const PipelineHandle pipeline = makePipeline(true);
    const std::vector<Pixel> onePass = render([&](CommandList &commands) { drawOverBlack(commands, pipeline); });
    const std::vector<Pixel> twoPasses = render([&](CommandList &commands) {
        drawOverBlack(commands, pipeline);
        commands.beginRendering(ColorTarget{LoadOp::Load, StoreOp::Store});
        commands.endRendering();
    });
    EXPECT_GT(meanRed(onePass), 0.2);
    EXPECT_EQ(twoPasses, onePass);
}
