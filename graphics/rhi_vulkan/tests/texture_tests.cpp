// Spec: rhi-descriptions, rhi-vulkan. Behaviour changes go through them.
// Render target textures, passes that draw to them, and the formats that came with them, on real Vulkan with validation
// on.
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
#include <utility>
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

    // A pipeline and the Frame group it reads.
    struct Drawing
    {
        PipelineHandle pipeline;
        BindGroupHandle group;
    };

    // A pipeline of the shader's, for the swap chain, and a group sampling the texture.
    Drawing makeSampling(VulkanDeviceOffscreenTest &test, const char *const shader, const TextureHandle texture)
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
        return Drawing{pipeline, group.value_or(BindGroupHandle{})};
    }

    // A swap chain pass drawing the full-image triangle with the sampling and its push constants, over an opaque white
    // clear, so that what is read back was written by the shader.
    void recordSampling(CommandList &commands, const Drawing &sampling, const BufferHandle vertices,
                        const std::array<float, 4> &push)
    {
        commands.beginRendering(ColorTarget{LoadOp::Clear, StoreOp::Store, {1.0f, 1.0f, 1.0f, 1.0f}});
        commands.bindPipeline(sampling.pipeline);
        commands.bindVertexBuffer(0, vertices);
        commands.bindGroup(BindingSlot::Frame, sampling.group);
        commands.pushConstants(std::as_bytes(std::span(push)));
        commands.draw(3);
        commands.endRendering();
    }

    constexpr std::array<float, 4> kMiddle = {0.5f, 0.5f, 0.0f, 0.0f};

    // A frame that shows the texture's middle with the shader.
    std::vector<Pixel> drawSampling(VulkanDeviceOffscreenTest &test, const char *const shader,
                                    const TextureHandle texture, const BufferHandle vertices)
    {
        const Drawing sampling = makeSampling(test, shader, texture);
        return test.render([&](CommandList &commands) { recordSampling(commands, sampling, vertices, kMiddle); });
    }

    // test_sample_image's push constants, which stretch the texture over the image read back.
    constexpr std::array<float, 4> kWholeImage = {test_support::kExtent.width, test_support::kExtent.height, 0.0f, 0.0f};

    // A frame that shows the whole texture.
    std::vector<Pixel> drawWhole(VulkanDeviceOffscreenTest &test, const TextureHandle texture,
                                 const BufferHandle vertices)
    {
        const Drawing sampling = makeSampling(test, "test_sample_image", texture);
        return test.render([&](CommandList &commands) { recordSampling(commands, sampling, vertices, kWholeImage); });
    }

    // Draws one colour to each of the targets.
    Drawing makePaint(VulkanDeviceOffscreenTest &test, const std::array<float, 4> &color,
                      const std::vector<PipelineTarget> &targets, const DepthState &depth = {})
    {
        Device &device = test.device();
        const std::vector<std::byte> code = test_support::loadTestShader("test_uniform_color");
        GraphicsPipelineDescription description = test_support::testPipelineDescription(test.makeShader(code));
        const BindGroupLayout layout = test_support::texturedFrameLayout();
        description.groups[static_cast<uint32_t>(BindingSlot::Frame)] = layout;
        description.targets = targets;
        description.depth = depth;
        const BufferHandle uniform = device.createBuffer({sizeof(color), BufferUsage::Uniform}).value();
        EXPECT_TRUE(device.writeBuffer(uniform, 0, std::as_bytes(std::span(color))).has_value());
        const auto group = device.createBindGroup(BindGroupDescription{layout, {{0, uniform}}});
        EXPECT_TRUE(group.has_value()) << (group.has_value() ? "" : group.error().message);
        return Drawing{test.makePipeline(description), group.value_or(BindGroupHandle{})};
    }

    // Draws a triangle with the paint, inside a pass.
    void paint(CommandList &commands, const Drawing &paint, const BufferHandle triangle)
    {
        commands.bindPipeline(paint.pipeline);
        commands.bindVertexBuffer(0, triangle);
        commands.bindGroup(BindingSlot::Frame, paint.group);
        commands.draw(3);
    }

    BufferHandle makeTriangle(Device &device, const std::array<float, 9> &positions)
    {
        const BufferHandle buffer = device.createBuffer({sizeof(positions), BufferUsage::Vertex}).value();
        EXPECT_TRUE(device.writeBuffer(buffer, 0, std::as_bytes(std::span(positions))).has_value());
        return buffer;
    }

    // One triangle that covers the left half of the target, one its top quarter, and one all of it.
    BufferHandle makeLeftHalf(Device &device, const float z = 0.0f)
    {
        return makeTriangle(device, {0.0f, -5.0f, z, 0.0f, 5.0f, z, -10.0f, 0.0f, z});
    }

    BufferHandle makeTopQuarter(Device &device)
    {
        return makeTriangle(device, {-5.0f, -0.5f, 0.0f, 5.0f, -0.5f, 0.0f, 0.0f, -10.0f, 0.0f});
    }

    BufferHandle makeWhole(Device &device, const float z)
    {
        return makeTriangle(device, {-1.0f, -1.0f, z, 3.0f, -1.0f, z, -1.0f, 3.0f, z});
    }

    // The image's pixels in columns [left, right) of rows [top, bottom).
    std::vector<Pixel> region(const std::vector<Pixel> &pixels, const uint32_t left, const uint32_t right,
                              const uint32_t top = 0, const uint32_t bottom = test_support::kExtent.height)
    {
        std::vector<Pixel> found;
        for (uint32_t y = top; y < bottom; ++y)
        {
            for (uint32_t x = left; x < right; ++x)
            {
                found.push_back(pixels.at(size_t{y} * test_support::kExtent.width + x));
            }
        }
        return found;
    }

    constexpr uint32_t kWidth = test_support::kExtent.width;
    constexpr uint32_t kHeight = test_support::kExtent.height;

    ColorTarget colorTo(const TextureHandle texture, const LoadOp load = LoadOp::Clear,
                        const std::array<float, 4> &clearColor = {0.0f, 0.0f, 0.0f, 1.0f})
    {
        return ColorTarget{load, StoreOp::Store, clearColor, texture};
    }

    constexpr Color kRed{1.0, 0.0, 0.0, 1.0};
    constexpr Color kGreen{0.0, 1.0, 0.0, 1.0};
    constexpr std::array<float, 4> kPaintRed = {1.0f, 0.0f, 0.0f, 1.0f};
    constexpr std::array<float, 4> kPaintGreen = {0.0f, 1.0f, 0.0f, 1.0f};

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

// Passes that draw to textures

TEST_F(VulkanDeviceOffscreenTest, ATextureClearedInOnePassIsSampledInTheNextWithItsValuesAboveOne)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    for (const uint32_t samples : {1u, 4u})
    {
        SCOPED_TRACE(samples);
        const auto texture = device().createTexture(renderTarget(TextureFormat::R16G16B16A16Float, samples));
        ASSERT_TRUE(texture.has_value()) << texture.error().message;
        const Drawing sampling = makeSampling(*this, "test_scaled", *texture);
        const std::vector<Pixel> pixels = render([&](CommandList &commands) {
            commands.beginRendering(colorTo(*texture, LoadOp::Clear, {4.0f, 2.0f, 1.0f, 1.0f}));
            commands.endRendering();
            commands.barrier({*texture, ResourceState::ColorAttachment, ResourceState::ShaderRead});
            recordSampling(commands, sampling, fullImageVertices(), kMiddle);
        });
        expectColor(pixels, {1.0, 0.5, 0.25, 0.25}, 2);
    }
}

// The texture is wider and shorter than the image, so a viewport, scissor or render area of any other size than its own
// would move or cut what is drawn to it.
TEST_F(VulkanDeviceOffscreenTest, WhatIsDrawnToATextureIsWhereItWouldBeInTheImageThatSamplesIt)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const BufferHandle leftHalf = makeLeftHalf(device());
    const BufferHandle topQuarter = makeTopQuarter(device());
    for (const uint32_t samples : {1u, 4u})
    {
        SCOPED_TRACE(samples);
        TextureDescription description = renderTarget(TextureFormat::R16G16B16A16Float, samples);
        description.width = 3 * kWidth;
        description.height = kHeight / 2;
        const auto texture = device().createTexture(description);
        ASSERT_TRUE(texture.has_value()) << texture.error().message;
        const std::vector<PipelineTarget> targets = {SwapChainTarget{},
                                                     TextureTarget{TextureFormat::R16G16B16A16Float, samples}};
        const Drawing red = makePaint(*this, kPaintRed, targets);
        const Drawing green = makePaint(*this, kPaintGreen, targets);
        const Drawing sampling = makeSampling(*this, "test_sample_image", *texture);
        const auto draw = [&](CommandList &commands, const ColorTarget &target) {
            commands.beginRendering(target);
            paint(commands, red, leftHalf);
            paint(commands, green, topQuarter);
            commands.endRendering();
        };

        const std::vector<Pixel> sampled = render([&](CommandList &commands) {
            draw(commands, colorTo(*texture));
            commands.barrier({*texture, ResourceState::ColorAttachment, ResourceState::ShaderRead});
            recordSampling(commands, sampling, fullImageVertices(), kWholeImage);
        });

        expectColor(region(sampled, 0, kWidth, 0, kHeight / 4), kGreen, 2);
        expectColor(region(sampled, 0, kWidth / 2, kHeight / 4), kRed, 2);
        expectColor(region(sampled, kWidth / 2, kWidth, kHeight / 4), {0.0, 0.0, 0.0, 1.0}, 2);
        const std::vector<Pixel> direct =
            render([&](CommandList &commands) { draw(commands, ColorTarget{}); });
        EXPECT_EQ(sampled, direct);
    }
}

// Reversed-Z: the nearer triangle, on the left half, has the greater depth.
TEST_F(VulkanDeviceOffscreenTest, ATextureShowsTheNearerTriangleInEitherOrderAndItsDepthTextureIsSampled)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const std::vector<PipelineTarget> targets = {TextureTarget{TextureFormat::R16G16B16A16Float}};
    const Drawing red = makePaint(*this, kPaintRed, targets, DepthState{true, true});
    const Drawing green = makePaint(*this, kPaintGreen, targets, DepthState{true, true});
    const BufferHandle near = makeLeftHalf(device(), 0.75f);
    const BufferHandle far = makeWhole(device(), 0.25f);
    for (const bool nearFirst : {true, false})
    {
        SCOPED_TRACE(nearFirst);
        const auto texture = device().createTexture(renderTarget(TextureFormat::R16G16B16A16Float, 1, kWidth));
        const auto depth = device().createTexture(renderTarget(TextureFormat::Depth, 1, kWidth));
        ASSERT_TRUE(texture.has_value() && depth.has_value());
        const std::vector<Pixel> colors = render([&](CommandList &commands) {
            const DepthTarget depthTarget{LoadOp::Clear, StoreOp::Store, 0.0f, *depth};
            commands.beginRendering(colorTo(*texture), &depthTarget);
            if (nearFirst)
            {
                paint(commands, red, near);
            }
            paint(commands, green, far);
            if (!nearFirst)
            {
                paint(commands, red, near);
            }
            commands.endRendering();
            commands.barrier({*texture, ResourceState::ColorAttachment, ResourceState::ShaderRead});
            recordSampling(commands, makeSampling(*this, "test_sample_image", *texture), fullImageVertices(),
                           kWholeImage);
        });
        expectColor(region(colors, 0, kWidth / 2), kRed, 2);
        expectColor(region(colors, kWidth / 2, kWidth), kGreen, 2);

        // Only the red channel of a Depth texture is its depth.
        const std::vector<Pixel> depths = drawWhole(*this, *depth, fullImageVertices());
        for (const Pixel &pixel : region(depths, 0, kWidth / 2))
        {
            ASSERT_NEAR(pixel[2] / 255.0, 0.75, 2 / 255.0);
        }
        for (const Pixel &pixel : region(depths, kWidth / 2, kWidth))
        {
            ASSERT_NEAR(pixel[2] / 255.0, 0.25, 2 / 255.0);
        }
    }
}

TEST_F(VulkanDeviceOffscreenTest, ATexturesContentsAreKeptFromFrameToFrameWithNoBarrierRecorded)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const BufferHandle leftHalf = makeLeftHalf(device());
    for (const uint32_t samples : {1u, 4u})
    {
        SCOPED_TRACE(samples);
        const auto texture = device().createTexture(renderTarget(TextureFormat::R16G16B16A16Float, samples, kWidth));
        ASSERT_TRUE(texture.has_value()) << texture.error().message;
        const Drawing red =
            makePaint(*this, kPaintRed, {TextureTarget{TextureFormat::R16G16B16A16Float, samples}});

        (void)render([&](CommandList &commands) {
            commands.beginRendering(colorTo(*texture, LoadOp::Clear, kPaintGreen));
            commands.endRendering();
        });
        (void)render([&](CommandList &commands) {
            commands.beginRendering(colorTo(*texture, LoadOp::Load));
            paint(commands, red, leftHalf);
            commands.endRendering();
        });
        const std::vector<Pixel> pixels = drawWhole(*this, *texture, fullImageVertices());
        expectColor(region(pixels, 0, kWidth / 2), kRed, 2);
        expectColor(region(pixels, kWidth / 2, kWidth), kGreen, 2);
    }
}

TEST_F(VulkanDeviceOffscreenTest, ADepthTexturesContentsAreKeptFromFrameToFrameWhateverItsSampleCount)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const BufferHandle near = makeLeftHalf(device(), 0.75f);
    const BufferHandle far = makeWhole(device(), 0.25f);
    for (const uint32_t samples : {1u, 4u})
    {
        SCOPED_TRACE(samples);
        const auto texture = device().createTexture(renderTarget(TextureFormat::R16G16B16A16Float, samples, kWidth));
        const auto depth = device().createTexture(renderTarget(TextureFormat::Depth, samples, kWidth));
        ASSERT_TRUE(texture.has_value() && depth.has_value());
        const std::vector<PipelineTarget> targets = {TextureTarget{TextureFormat::R16G16B16A16Float, samples}};
        const Drawing red = makePaint(*this, kPaintRed, targets, DepthState{true, true});
        const Drawing green = makePaint(*this, kPaintGreen, targets, DepthState{true, true});
        const auto drawFrame = [&](const LoadOp load, const Drawing &with, const BufferHandle triangle) {
            (void)render([&](CommandList &commands) {
                const DepthTarget depthTarget{load, StoreOp::Store, 0.0f, *depth};
                commands.beginRendering(colorTo(*texture, load), &depthTarget);
                paint(commands, with, triangle);
                commands.endRendering();
            });
        };
        drawFrame(LoadOp::Clear, red, near);
        drawFrame(LoadOp::Load, green, far); // hidden where the frame before drew nearer
        const std::vector<Pixel> pixels = drawWhole(*this, *texture, fullImageVertices());
        expectColor(region(pixels, 0, kWidth / 2), kRed, 2);
        expectColor(region(pixels, kWidth / 2, kWidth), kGreen, 2);
    }
}

// A new target's multisampled image is zero too: a pass that loads it and draws nothing resolves it into the image that
// is sampled.
TEST_F(VulkanDeviceOffscreenTest, ANewMultisampledTargetLoadedByAPassResolvesToZero)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const auto texture =
        createOverUsedMemory(device(), renderTarget(TextureFormat::R8G8B8A8Unorm, 4, 64), TextureDescription{512, 512});
    ASSERT_TRUE(texture.has_value()) << texture.error().message;
    (void)render([&](CommandList &commands) {
        commands.beginRendering(colorTo(*texture, LoadOp::Load));
        commands.endRendering();
    });
    expectColor(drawWhole(*this, *texture, fullImageVertices()), {0.0, 0.0, 0.0, 0.0}, 0);
}

// A pipeline that needs no group or push constants draws in a later pass without being bound again, and needs the
// variant for that pass's target, whichever of the two comes first and though its handle has been destroyed.
TEST_F(VulkanDeviceOffscreenTest, APipelineBoundInAnEarlierPassDrawsInALaterPassToAnotherOfItsTargets)
{
    ASSERT_NO_FATAL_FAILURE(create(1));
    const Color orange{1.0, 0.5, 0.0, 1.0}; // what test_triangle draws
    const auto texture = device().createTexture(renderTarget(TextureFormat::R16G16B16A16Float, 4));
    ASSERT_TRUE(texture.has_value()) << texture.error().message;
    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    GraphicsPipelineDescription description = test_support::testPipelineDescription(makeShader(code));
    description.targets = {SwapChainTarget{}, TextureTarget{TextureFormat::R16G16B16A16Float, 4}};

    for (const bool textureFirst : {true, false})
    {
        SCOPED_TRACE(textureFirst);
        const PipelineHandle pipeline = makePipeline(description);
        const std::vector<Pixel> pixels = render([&](CommandList &commands) {
            commands.beginRendering(textureFirst ? colorTo(*texture) : ColorTarget{});
            commands.bindPipeline(pipeline);
            commands.bindVertexBuffer(0, fullImageVertices());
            commands.draw(3);
            commands.endRendering();
            device().destroy(pipeline);
            commands.beginRendering(textureFirst ? ColorTarget{} : colorTo(*texture));
            commands.draw(3);
            commands.endRendering();
        });
        expectColor(pixels, orange, 2);
        expectColor(drawSampling(*this, "test_sample_2d", *texture, fullImageVertices()), orange, 2);
    }
}

// The variant a changed swap chain format needs is made, with its warning, where the pipeline is bound, because a later
// pass may draw with it there.
TEST_F(VulkanDeviceOffscreenTest, APipelineBoundInAPassToATextureWarnsOfTheSwapChainVariantItMakes)
{
    ASSERT_NO_FATAL_FAILURE(create(1, VK_FORMAT_R8G8B8A8_UNORM));
    const auto texture = device().createTexture(renderTarget(TextureFormat::R16G16B16A16Float, 1));
    ASSERT_TRUE(texture.has_value()) << texture.error().message;
    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    GraphicsPipelineDescription description = test_support::testPipelineDescription(makeShader(code));
    description.targets = {TextureTarget{TextureFormat::R16G16B16A16Float}};
    const PipelineHandle textureOnly = makePipeline(description);
    description.targets.push_back(SwapChainTarget{});
    const PipelineHandle both = makePipeline(description);

    const std::vector<Pixel> pixels = render([&](CommandList &commands) {
        commands.beginRendering(colorTo(*texture));
        commands.bindVertexBuffer(0, fullImageVertices());
        commands.bindPipeline(textureOnly);
        commands.draw(3);
        EXPECT_EQ(log().problems(), "");
        commands.bindPipeline(both);
        commands.draw(3);
        commands.endRendering();
        commands.beginRendering(ColorTarget{});
        commands.draw(3);
        commands.endRendering();
    });
    EXPECT_EQ(log().problems(), "[warning] bindPipeline: made a pipeline while recording, because it was not made for "
                                "the swap chain's format\n");
    log().clear();
    // The image's bytes are red first, so its red and blue change places here.
    expectColor(pixels, {0.0, 0.5, 1.0, 1.0}, 2);
}

TEST(VulkanDeviceRenderTarget, AFramebufferIsKeptForEachPairOfTexturesUntilEitherIsFreed)
{
    const MessageLog log;
    {
        auto device = DeviceImpl::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink()},
                                         WindowSupport::None);
        ASSERT_TRUE(device.has_value()) << device.error().message;
        DeviceResourcePools &resources = (*device)->resources();
        const TextureHandle color = (*device)->createTexture(renderTarget(TextureFormat::R16G16B16A16Float, 4)).value();
        const TextureHandle first = (*device)->createTexture(renderTarget(TextureFormat::Depth, 4)).value();
        const TextureHandle second = (*device)->createTexture(renderTarget(TextureFormat::Depth, 4)).value();
        EXPECT_EQ(resources.framebufferCount(), 0u);

        std::vector<VkFramebuffer> made;
        for (const TextureHandle depth : {TextureHandle{}, first, second})
        {
            const auto framebuffer = resources.framebuffer(color, depth);
            ASSERT_TRUE(framebuffer.has_value()) << framebuffer.error().message;
            made.push_back(*framebuffer);
            EXPECT_EQ(resources.framebuffer(color, depth).value(), *framebuffer);
            EXPECT_EQ(resources.framebufferCount(), made.size());
        }
        EXPECT_NE(made[0], made[1]);
        EXPECT_NE(made[1], made[2]);

        // With no frame begun, the next beginFrame frees what was destroyed. A null handle destroys nothing, though a
        // pair without depth holds one.
        const auto countAfterDestroying = [&](const TextureHandle texture) {
            (*device)->destroy(texture);
            EXPECT_TRUE((*device)->beginFrame().has_value());
            return resources.framebufferCount();
        };
        EXPECT_EQ(countAfterDestroying(TextureHandle{}), 3u);
        EXPECT_EQ(countAfterDestroying(first), 2u);
        EXPECT_EQ(countAfterDestroying(first), 2u); // stale by now
        EXPECT_EQ(resources.framebuffer(color, second).value(), made[2]);
        EXPECT_EQ(countAfterDestroying(color), 0u);

        // Left for the device's destructor to free, before the textures.
        const TextureHandle left = (*device)->createTexture(renderTarget(TextureFormat::R16G16B16A16Float, 4)).value();
        EXPECT_TRUE(resources.framebuffer(left, second).has_value());
    }
    EXPECT_EQ(log.problems(), "");
}
