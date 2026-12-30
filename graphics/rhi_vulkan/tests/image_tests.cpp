// Spec: rhi-vulkan-image. Behaviour changes go through it.
// Image on real Vulkan with validation on.
#include "image.h"
#include "message_log.h"
#include "vulkan_context.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using test_support::MessageLog;

static_assert(!std::is_copy_constructible_v<Image> && !std::is_copy_assignable_v<Image>);
static_assert(std::is_nothrow_move_constructible_v<Image> && std::is_nothrow_move_assignable_v<Image>);

namespace
{
    ImageDescription colorDescription()
    {
        ImageDescription description;
        description.format = VK_FORMAT_R8G8B8A8_UNORM;
        description.extent = {16, 16, 1};
        description.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        return description;
    }

    ImageDescription depthDescription(const VkFormat format)
    {
        ImageDescription description;
        description.format = format;
        description.extent = {16, 16, 1};
        description.sampleCount = 4;
        description.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        description.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        return description;
    }

    ImageDescription cubeDescription()
    {
        ImageDescription description;
        description.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        description.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        description.format = VK_FORMAT_R8G8B8A8_UNORM;
        description.extent = {16, 16, 1};
        description.layers = 6;
        description.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        return description;
    }

    void expectRange(const Image &image, const VkImageAspectFlags aspect, const uint32_t layers)
    {
        const VkImageSubresourceRange &range = image.range();
        EXPECT_EQ(range.aspectMask, aspect);
        EXPECT_EQ(range.baseMipLevel, 0u);
        EXPECT_EQ(range.levelCount, 1u);
        EXPECT_EQ(range.baseArrayLayer, 0u);
        EXPECT_EQ(range.layerCount, layers);
    }

    // Returning VK_TRUE has the validation layer skip the invalid call, which then fails.
    VKAPI_ATTR VkBool32 VKAPI_CALL abortInvalidCall(VkDebugUtilsMessageSeverityFlagBitsEXT,
                                                    VkDebugUtilsMessageTypeFlagsEXT,
                                                    const VkDebugUtilsMessengerCallbackDataEXT *, void *)
    {
        return VK_TRUE;
    }

    class VulkanDeviceImageTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            auto context = VulkanContext::create("ngen_rhi_vulkan_tests", true, false, log_.sink());
            ASSERT_TRUE(context.has_value()) << context.error().message;
            context_ = std::move(*context);
        }

        // Destroying the context makes validation report any Vulkan object still alive.
        void TearDown() override
        {
            context_.reset();
            EXPECT_EQ(log_.problems(), "");
        }

        [[nodiscard]] Image makeImage(const ImageDescription &description) const
        {
            return Image::create(context_->device(), context_->allocator(), description, "test image").value();
        }

        [[nodiscard]] uint32_t allocationCount() const
        {
            VmaTotalStatistics statistics{};
            vmaCalculateStatistics(context_->allocator(), &statistics);
            return statistics.total.statistics.allocationCount;
        }

        // For a test that provokes validation: at least one problem was logged and each names one of the expected
        // rules. Only then are they cleared, so that TearDown still fails on any other.
        void clearExpectedProblems(const std::initializer_list<std::string_view> rules)
        {
            size_t problems = 0;
            bool allExpected = true;
            for (const auto &message : log_.messages())
            {
                if (message.severity == Severity::Info)
                {
                    continue;
                }
                ++problems;
                const bool expected = std::ranges::any_of(rules, [&message](const std::string_view rule) {
                    return message.text.find(rule) != std::string::npos;
                });
                EXPECT_TRUE(expected) << message.text;
                allExpected = allExpected && expected;
            }
            EXPECT_GT(problems, 0u);
            if (allExpected)
            {
                log_.clear();
            }
        }

        MessageLog log_;
        std::unique_ptr<VulkanContext> context_;
    };
} // namespace

TEST_F(VulkanDeviceImageTest, ColourMultisampledDepthAndCubeImagesAreCreatedAndDestroyed)
{
    const VkFormat depthFormat = toVulkan(context_->depthFormat());
    {
        const Image color = makeImage(colorDescription());
        const Image depth = makeImage(depthDescription(depthFormat));
        const Image cube = makeImage(cubeDescription());

        for (const Image *const image : {&color, &depth, &cube})
        {
            EXPECT_NE(image->image(), VK_NULL_HANDLE);
            EXPECT_NE(image->view(), VK_NULL_HANDLE);
        }
        EXPECT_EQ(color.format(), VK_FORMAT_R8G8B8A8_UNORM);
        EXPECT_EQ(depth.format(), depthFormat);
        EXPECT_EQ(cube.format(), VK_FORMAT_R8G8B8A8_UNORM);
        expectRange(color, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        expectRange(depth, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
        expectRange(cube, VK_IMAGE_ASPECT_COLOR_BIT, 6);
        EXPECT_EQ(allocationCount(), 3u);
    }
    EXPECT_EQ(allocationCount(), 0u);
}

TEST_F(VulkanDeviceImageTest, ItsMemoryIsDeviceLocal)
{
    const Image image = makeImage(colorDescription());
    VmaTotalStatistics statistics{};
    vmaCalculateStatistics(context_->allocator(), &statistics);
    const VkPhysicalDeviceMemoryProperties *memory = nullptr;
    vmaGetMemoryProperties(context_->allocator(), &memory);

    for (uint32_t type = 0; type < memory->memoryTypeCount; ++type)
    {
        if (statistics.memoryType[type].statistics.allocationCount > 0)
        {
            EXPECT_NE(memory->memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0u) << type;
        }
    }
    EXPECT_EQ(statistics.total.statistics.allocationCount, 1u);
}

TEST_F(VulkanDeviceImageTest, AMoveLeavesTheSourceOwningNothingAndTheDestinationWhatItHad)
{
    Image source = makeImage(cubeDescription());
    const VkImage image = source.image();
    const VkImageView view = source.view();

    Image destination(std::move(source));
    EXPECT_EQ(source.image(), VK_NULL_HANDLE);
    EXPECT_EQ(source.view(), VK_NULL_HANDLE);
    EXPECT_EQ(destination.image(), image);
    EXPECT_EQ(destination.view(), view);
    EXPECT_EQ(destination.format(), VK_FORMAT_R8G8B8A8_UNORM);
    expectRange(destination, VK_IMAGE_ASPECT_COLOR_BIT, 6);

    Image assigned;
    EXPECT_EQ(assigned.image(), VK_NULL_HANDLE);
    EXPECT_EQ(assigned.view(), VK_NULL_HANDLE);
    assigned = std::move(destination);
    EXPECT_EQ(destination.image(), VK_NULL_HANDLE);
    EXPECT_EQ(destination.view(), VK_NULL_HANDLE);
    EXPECT_EQ(assigned.image(), image);
    EXPECT_EQ(assigned.view(), view);
    EXPECT_EQ(assigned.format(), VK_FORMAT_R8G8B8A8_UNORM);
    expectRange(assigned, VK_IMAGE_ASPECT_COLOR_BIT, 6);
}

TEST_F(VulkanDeviceImageTest, AssigningToAnImageFreesWhatItHeld)
{
    Image target = makeImage(colorDescription());
    Image source = makeImage(cubeDescription());
    const VkImage image = source.image();
    ASSERT_EQ(allocationCount(), 2u);

    target = std::move(source);
    EXPECT_EQ(allocationCount(), 1u);
    EXPECT_EQ(target.image(), image);

    target = Image();
    EXPECT_EQ(allocationCount(), 0u);
    EXPECT_EQ(target.image(), VK_NULL_HANDLE);
    EXPECT_EQ(target.view(), VK_NULL_HANDLE);
}

// An allocator whose heaps hold one byte makes the image but cannot give it memory. Validation reports the image at
// the context's destruction if the failed creation left it alive.
TEST_F(VulkanDeviceImageTest, AFailedImageCreationNamesTheCallAndTheImageAndLeavesNothing)
{
    std::array<VkDeviceSize, VK_MAX_MEMORY_HEAPS> limits{};
    limits.fill(1);
    VmaAllocatorCreateInfo createInfo{};
    createInfo.physicalDevice = context_->physicalDevice();
    createInfo.device = context_->device();
    createInfo.instance = context_->instance();
    createInfo.vulkanApiVersion = VK_API_VERSION_1_1;
    createInfo.pHeapSizeLimit = limits.data();
    VmaAllocator allocator = VK_NULL_HANDLE;
    ASSERT_EQ(vmaCreateAllocator(&createInfo, &allocator), VK_SUCCESS);

    {
        const auto image = Image::create(context_->device(), allocator, colorDescription(), "shadow map");
        EXPECT_FALSE(image.has_value());
        if (!image.has_value())
        {
            EXPECT_EQ(image.error().code, ngen::ErrorCode::OutOfMemory);
            EXPECT_NE(image.error().message.find("vmaCreateImage (shadow map)"), std::string::npos)
                << image.error().message;
        }
    }
    vmaDestroyAllocator(allocator);
}

// The image is valid but a cube view of its one layer is not. The second messenger makes that call fail.
TEST_F(VulkanDeviceImageTest, AFailedViewCreationNamesTheCallAndTheImageAndFreesTheImage)
{
    const auto createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(context_->instance(), "vkCreateDebugUtilsMessengerEXT"));
    const auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(context_->instance(), "vkDestroyDebugUtilsMessengerEXT"));
    ASSERT_NE(createMessenger, nullptr);
    ASSERT_NE(destroyMessenger, nullptr);
    VkDebugUtilsMessengerCreateInfoEXT messengerInfo{};
    messengerInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    messengerInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    messengerInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
    messengerInfo.pfnUserCallback = abortInvalidCall;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    ASSERT_EQ(createMessenger(context_->instance(), &messengerInfo, nullptr, &messenger), VK_SUCCESS);

    ImageDescription description = colorDescription();
    description.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    {
        const auto image = Image::create(context_->device(), context_->allocator(), description, "sky box");
        EXPECT_FALSE(image.has_value());
        if (!image.has_value())
        {
            EXPECT_NE(image.error().message.find("vkCreateImageView (sky box)"), std::string::npos)
                << image.error().message;
        }
        EXPECT_EQ(allocationCount(), 0u);
    }
    destroyMessenger(context_->instance(), messenger, nullptr);
    clearExpectedProblems({"VUID-VkImageViewCreateInfo-viewType-02960"});
}

// Validation knows the layout a new image is in: a barrier that says otherwise is reported when it is submitted.
TEST_F(VulkanDeviceImageTest, ANewImageIsInTheUndefinedLayout)
{
    const Image image = makeImage(colorDescription());
    const VkDevice device = context_->device();

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = context_->queueFamily();
    VkCommandPool pool = VK_NULL_HANDLE;
    ASSERT_EQ(vkCreateCommandPool(device, &poolInfo, nullptr, &pool), VK_SUCCESS);
    VkCommandBufferAllocateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    bufferInfo.commandPool = pool;
    bufferInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    bufferInfo.commandBufferCount = 1;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    ASSERT_EQ(vkAllocateCommandBuffers(device, &bufferInfo, &commandBuffer), VK_SUCCESS);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    ASSERT_EQ(vkBeginCommandBuffer(commandBuffer, &beginInfo), VK_SUCCESS);
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = VK_IMAGE_LAYOUT_PREINITIALIZED;
    barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image.image();
    barrier.subresourceRange = image.range();
    vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &barrier);
    ASSERT_EQ(vkEndCommandBuffer(commandBuffer), VK_SUCCESS);

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffer;
    EXPECT_EQ(vkQueueSubmit(context_->queue(), 1, &submitInfo, VK_NULL_HANDLE), VK_SUCCESS);
    EXPECT_EQ(vkQueueWaitIdle(context_->queue()), VK_SUCCESS);
    vkDestroyCommandPool(device, pool, nullptr);
    clearExpectedProblems({"VK_IMAGE_LAYOUT_PREINITIALIZED--instead, current layout is VK_IMAGE_LAYOUT_UNDEFINED"});
}
