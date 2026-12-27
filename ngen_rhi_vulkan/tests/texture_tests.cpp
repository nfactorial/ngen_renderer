// Spec: rhi-descriptions, rhi-vulkan. Behaviour changes go through them.
// Render target textures and the formats that came with them, on real Vulkan with validation on.
#include "device_impl.h"
#include "offscreen_test.h"
#include "test_support.h"
#include "texture.h"
#include "vulkan_context.h"

#include <ngen/rhi/vulkan/vulkan_device.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using ngen::ErrorCode;
using test_support::Color;
using test_support::createOverUsedMemory;
using test_support::expectColor;
using test_support::MessageLog;
using test_support::Pixel;
using test_support::VulkanDeviceOffscreenTest;

namespace
{
    constexpr std::array<TextureFormat, 4> kFormats = {TextureFormat::R8G8B8A8Unorm, TextureFormat::R8G8B8A8Srgb,
                                                       TextureFormat::R16G16B16A16Float, TextureFormat::Depth};

    TextureDescription renderTarget(const TextureFormat format, const uint32_t sampleCount, const uint32_t size = 4)
    {
        TextureDescription description{size, size, format};
        description.renderTarget = true;
        description.sampleCount = sampleCount;
        return description;
    }

    // Draws the full-image triangle with the shader, sampling the texture at its middle, over an opaque white clear,
    // so that what is read back was written by the shader.
    std::vector<Pixel> drawSampling(VulkanDeviceOffscreenTest &test, const char *const shader,
                                    const TextureHandle texture, const BufferHandle vertices)
    {
        Device &device = test.device();
        const std::vector<std::byte> code = test_support::loadTestShader(shader);
        GraphicsPipelineDescription description = test_support::testPipelineDescription(test.makeShader(code));
        const BindGroupLayout layout{{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}};
        description.groups[static_cast<uint32_t>(BindingSlot::Frame)] = layout;
        description.pushConstantSize = 4 * sizeof(float);
        const PipelineHandle pipeline = test.makePipeline(description);
        const auto group = device.createBindGroup(BindGroupDescription{
            layout, {{0, texture}, {1, device.createSampler({Filter::Nearest, Filter::Nearest}).value()}}});
        EXPECT_TRUE(group.has_value()) << (group.has_value() ? "" : group.error().message);
        if (!group)
        {
            return {};
        }
        const std::array<float, 4> middle = {0.5f, 0.5f, 0.0f, 0.0f};
        return test.render([&](CommandList &commands) {
            commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {1.0f, 1.0f, 1.0f, 1.0f}});
            commands.bindPipeline(pipeline);
            commands.bindVertexBuffer(0, vertices);
            commands.bindGroup(BindingSlot::Frame, *group);
            commands.pushConstants(std::as_bytes(std::span(middle)));
            commands.draw(3);
            commands.endRendering();
        });
    }

    // Submits a barrier that takes each image to be in its layout and leaves it there. Validation reports one that is
    // in another layout when the batch is submitted.
    void expectLayouts(const VulkanContext &context, const std::vector<std::pair<const Image *, VkImageLayout>> &images)
    {
        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.queueFamilyIndex = context.queueFamily();
        VkCommandPool pool = VK_NULL_HANDLE;
        ASSERT_EQ(vkCreateCommandPool(context.device(), &poolInfo, nullptr, &pool), VK_SUCCESS);
        VkCommandBufferAllocateInfo allocateInfo{};
        allocateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocateInfo.commandPool = pool;
        allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocateInfo.commandBufferCount = 1;
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        ASSERT_EQ(vkAllocateCommandBuffers(context.device(), &allocateInfo, &commandBuffer), VK_SUCCESS);
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        ASSERT_EQ(vkBeginCommandBuffer(commandBuffer, &beginInfo), VK_SUCCESS);
        for (const auto &[image, layout] : images)
        {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.oldLayout = layout;
            barrier.newLayout = layout;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image->image();
            barrier.subresourceRange = image->range();
            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }
        ASSERT_EQ(vkEndCommandBuffer(commandBuffer), VK_SUCCESS);
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &commandBuffer;
        EXPECT_EQ(vkQueueSubmit(context.queue(), 1, &submitInfo, VK_NULL_HANDLE), VK_SUCCESS);
        EXPECT_EQ(vkQueueWaitIdle(context.queue()), VK_SUCCESS);
        vkDestroyCommandPool(context.device(), pool, nullptr);
    }
} // namespace

TEST(VulkanDeviceRenderTarget, OneOfEachFormatWithOneAndFourSamplesIsCreatedAndDestroyedWithNoValidationMessages)
{
    const MessageLog log;
    {
        auto device = VulkanDevice::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink()},
                                           WindowSupport::None);
        ASSERT_TRUE(device.has_value()) << device.error().message;
        for (const TextureFormat format : kFormats)
        {
            for (const uint32_t samples : {1u, 4u})
            {
                const auto texture = (*device)->createTexture(renderTarget(format, samples));
                ASSERT_TRUE(texture.has_value()) << texture.error().message;
                (*device)->destroy(*texture);
            }
        }
    }
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceRenderTarget, ItsDescriptionIsGivenItIsNotWrittenAndMultisampledDepthIsNotBound)
{
    const MessageLog log;
    {
        auto device = VulkanDevice::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink()},
                                           WindowSupport::None);
        ASSERT_TRUE(device.has_value()) << device.error().message;
        const TextureDescription description = renderTarget(TextureFormat::R8G8B8A8Unorm, 4);
        const auto texture = (*device)->createTexture(description);
        ASSERT_TRUE(texture.has_value()) << texture.error().message;

        const auto found = (*device)->textureDescription(*texture);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(found->width, 4u);
        EXPECT_TRUE(found->renderTarget);
        EXPECT_EQ(found->sampleCount, 4u);

        const auto written =
            (*device)->writeTexture(*texture, std::vector<std::byte>(textureBytes(description), std::byte{0xff}));
        ASSERT_FALSE(written.has_value());
        EXPECT_EQ(written.error().code, ErrorCode::InvalidArgument);

        const auto depth = (*device)->createTexture(renderTarget(TextureFormat::Depth, 4));
        ASSERT_TRUE(depth.has_value()) << depth.error().message;
        const auto group = (*device)->createBindGroup(
            BindGroupDescription{BindGroupLayout{{{3, BindingKind::SampledTexture}}}, {{3, *depth}}});
        ASSERT_FALSE(group.has_value());
        EXPECT_EQ(group.error().code, ErrorCode::InvalidArgument);
        EXPECT_NE(group.error().message.find("binding 3"), std::string::npos) << group.error().message;

        (*device)->destroy(*texture);
        EXPECT_FALSE((*device)->textureDescription(*texture).has_value());
        EXPECT_FALSE((*device)->textureDescription(TextureHandle{}).has_value());
    }
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceRenderTarget, ASampleCountIsRefusedAsUnsupportedOnlyWhenTheGpuCannotDrawWithIt)
{
    const MessageLog log;
    {
        auto device = DeviceImpl::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink()},
                                         WindowSupport::None);
        ASSERT_TRUE(device.has_value()) << device.error().message;
        const VkPhysicalDeviceLimits &limits = (*device)->context().limits();
        const VkSampleCountFlags supported =
            limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts;
        for (const uint32_t samples : {1u, 2u, 4u, 8u})
        {
            const auto texture = (*device)->createTexture(renderTarget(TextureFormat::R8G8B8A8Unorm, samples));
            EXPECT_EQ(texture.has_value(), (supported & samples) != 0) << samples;
            if (!texture)
            {
                EXPECT_EQ(texture.error().code, ErrorCode::Unsupported) << texture.error().message;
            }
        }
    }
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceRenderTarget, ItsImagesAreLeftInTheLayoutsTheyRestInBetweenFrames)
{
    const MessageLog log;
    {
        auto context = VulkanContext::create("ngen_rhi_vulkan_tests", true, false, log.sink());
        ASSERT_TRUE(context.has_value()) << context.error().message;
        const VulkanContext &vulkan = **context;
        auto uploader = Uploader::create(vulkan.device(), vulkan.queue(), vulkan.queueFamily(), vulkan.allocator());
        ASSERT_TRUE(uploader.has_value()) << uploader.error().message;
        const VkFormat depthFormat = toVulkan(vulkan.depthFormat());

        for (const TextureFormat format : kFormats)
        {
            for (const uint32_t samples : {1u, 4u})
            {
                SCOPED_TRACE(std::to_string(static_cast<int>(format)) + " with " + std::to_string(samples));
                const bool depth = format == TextureFormat::Depth;
                const auto texture = Texture::create(vulkan.device(), vulkan.allocator(),
                                                     renderTarget(format, samples), depthFormat);
                ASSERT_TRUE(texture.has_value()) << texture.error().message;
                ASSERT_TRUE(uploader->clear(*texture).has_value());

                const Image &image = texture->image();
                const Image &multisampled = texture->multisampled();
                EXPECT_EQ(image.range().aspectMask,
                          static_cast<VkImageAspectFlags>(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT));
                if (depth)
                {
                    EXPECT_EQ(image.format(), depthFormat);
                }
                // Only a colour target of several samples has a second image, of the same format.
                ASSERT_EQ(multisampled.image() != VK_NULL_HANDLE, !depth && samples > 1);
                std::vector<std::pair<const Image *, VkImageLayout>> layouts = {
                    {&image, depth && samples > 1 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                                  : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
                if (multisampled.image() != VK_NULL_HANDLE)
                {
                    EXPECT_EQ(multisampled.format(), image.format());
                    layouts.emplace_back(&multisampled, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                }
                expectLayouts(vulkan, layouts);
                ASSERT_EQ(log.problems(), "");
            }
        }
    }
    EXPECT_EQ(log.problems(), "");
}

TEST_F(VulkanDeviceOffscreenTest, AShaderReadsAFloatTexturesValuesAboveOneAndANewRenderTargetsAsZero)
{
    ASSERT_NO_FATAL_FAILURE(create(1));

    const auto texture = device().createTexture({1, 1, TextureFormat::R16G16B16A16Float});
    ASSERT_TRUE(texture.has_value()) << texture.error().message;
    // (4, 2, 1, 1) as half floats.
    const std::array<uint16_t, 4> pixel = {0x4400, 0x4000, 0x3C00, 0x3C00};
    const auto written = device().writeTexture(*texture, std::as_bytes(std::span(pixel)));
    ASSERT_TRUE(written.has_value()) << written.error().message;
    expectColor(drawSampling(*this, "test_scaled", *texture, fullImageVertices()), {1.0, 0.5, 0.25, 0.25}, 2);

    for (const uint32_t samples : {1u, 4u})
    {
        SCOPED_TRACE(samples);
        // A render target cannot be written, so an ordinary texture of its size dirties the memory.
        const auto target = createOverUsedMemory(device(), renderTarget(TextureFormat::R8G8B8A8Unorm, samples, 1),
                                                 TextureDescription{1, 1});
        ASSERT_TRUE(target.has_value()) << target.error().message;
        expectColor(drawSampling(*this, "test_scaled", *target, fullImageVertices()), {0.0, 0.0, 0.0, 0.0}, 0);
    }
}

TEST_F(VulkanDeviceOffscreenTest, AShaderReadsANewDepthTargetsDepthOfZeroInTheRedChannel)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    // 0x3f in every byte is about 0.75 as D32 and 0.25 as D24 or D16; 0xff would be a NaN as D32, which may read as 0.
    const auto target = createOverUsedMemory(device(), renderTarget(TextureFormat::Depth, 1, 1),
                                             TextureDescription{1, 1}, std::byte{0x3f});
    ASSERT_TRUE(target.has_value()) << target.error().message;

    const std::vector<Pixel> pixels = drawSampling(*this, "test_sample_2d", *target, fullImageVertices());

    ASSERT_FALSE(pixels.empty());
    for (const Pixel &pixel : pixels)
    {
        ASSERT_EQ(pixel[2], 0); // red; the clear was white
    }
}
