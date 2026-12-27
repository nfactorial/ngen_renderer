// Spec: rhi-vulkan-context, rhi-vulkan-swap-chain, rhi-vulkan-rendering, rhi-vulkan. Behaviour changes go through
// them.
// The backend's selection rules, barrier mapping, render pass attachments, pipeline multisample state and Vulkan
// error mapping, checked without a device.
#include "command_list.h"
#include "device_selection.h"
#include "image_state.h"
#include "pipeline.h"
#include "render_pass_cache.h"
#include "swap_chain.h"
#include "vulkan_context.h"
#include "vulkan_result.h"

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>
#include <vector>

using namespace ngen::rhi::vulkan;
using ngen::rhi::BindGroupLayout;
using ngen::rhi::BindingKind;
using ngen::rhi::PipelineTarget;
using ngen::rhi::SurfaceTransform;
using ngen::rhi::SwapChainTarget;
using ngen::rhi::TextureDescription;
using ngen::rhi::TextureDimension;
using ngen::rhi::TextureFormat;
using ngen::rhi::TextureTarget;

namespace
{
    PhysicalDeviceCandidate suitable(const std::string &name, const bool discrete, const uint32_t family = 0)
    {
        PhysicalDeviceCandidate candidate;
        candidate.name = name;
        candidate.discrete = discrete;
        candidate.apiVersion = VK_API_VERSION_1_1;
        candidate.graphicsFamily = family;
        candidate.presentFamily = family;
        candidate.hasSwapchain = true;
        return candidate;
    }
} // namespace

TEST(DeviceSelection, ADiscreteGpuIsPreferredOverAnEarlierIntegratedOne)
{
    const std::vector<PhysicalDeviceCandidate> candidates = {suitable("integrated", false),
                                                             suitable("discrete", true)};
    const auto choice = choosePhysicalDevice(candidates, true);
    ASSERT_TRUE(choice.has_value()) << choice.error();
    EXPECT_EQ(choice->index, 1u);
}

TEST(DeviceSelection, WithNoDiscreteGpuTheFirstSuitableDeviceIsChosen)
{
    PhysicalDeviceCandidate old = suitable("old", false);
    old.apiVersion = VK_API_VERSION_1_0;
    const std::vector<PhysicalDeviceCandidate> candidates = {old, suitable("first", false),
                                                             suitable("second", false)};
    const auto choice = choosePhysicalDevice(candidates, true);
    ASSERT_TRUE(choice.has_value()) << choice.error();
    EXPECT_EQ(choice->index, 1u);
}

TEST(DeviceSelection, AnUnsuitableDiscreteGpuLosesToASuitableIntegratedOne)
{
    PhysicalDeviceCandidate discrete = suitable("discrete", true);
    discrete.hasSwapchain = false;
    const std::vector<PhysicalDeviceCandidate> candidates = {discrete, suitable("integrated", false)};
    const auto choice = choosePhysicalDevice(candidates, true);
    ASSERT_TRUE(choice.has_value()) << choice.error();
    EXPECT_EQ(choice->index, 1u);
}

TEST(DeviceSelection, WithAWindowTheQueueFamilyIsTheFirstGraphicsFamilyThatCanPresent)
{
    PhysicalDeviceCandidate candidate = suitable("gpu", true);
    candidate.graphicsFamily = 0;
    candidate.presentFamily = 2;
    const std::vector<PhysicalDeviceCandidate> candidates = {candidate};

    const auto windowed = choosePhysicalDevice(candidates, true);
    ASSERT_TRUE(windowed.has_value()) << windowed.error();
    EXPECT_EQ(windowed->queueFamily, 2u);

    const auto offscreen = choosePhysicalDevice(candidates, false);
    ASSERT_TRUE(offscreen.has_value()) << offscreen.error();
    EXPECT_EQ(offscreen->queueFamily, 0u);
}

TEST(DeviceSelection, WithoutAWindowNoSwapChainOrPresentationIsNeeded)
{
    PhysicalDeviceCandidate headless = suitable("headless", false);
    headless.hasSwapchain = false;
    headless.presentFamily.reset();
    const std::vector<PhysicalDeviceCandidate> candidates = {headless};

    EXPECT_TRUE(choosePhysicalDevice(candidates, false).has_value());
    EXPECT_FALSE(choosePhysicalDevice(candidates, true).has_value());
}

TEST(DeviceSelection, WithNoSuitableDeviceTheErrorSaysWhyEachWasRejected)
{
    PhysicalDeviceCandidate noGraphics = suitable("compute-only", true);
    noGraphics.graphicsFamily.reset();
    noGraphics.presentFamily.reset();
    PhysicalDeviceCandidate old = suitable("vulkan-1.0", false);
    old.apiVersion = VK_API_VERSION_1_0;
    PhysicalDeviceCandidate cannotPresent = suitable("no-present", false);
    cannotPresent.presentFamily.reset();
    cannotPresent.hasSwapchain = false;
    const std::vector<PhysicalDeviceCandidate> candidates = {noGraphics, old, cannotPresent};

    const auto choice = choosePhysicalDevice(candidates, true);
    ASSERT_FALSE(choice.has_value());
    const std::string &message = choice.error();
    EXPECT_NE(message.find("compute-only has no graphics queue family"), std::string::npos) << message;
    EXPECT_NE(message.find("vulkan-1.0 does not support Vulkan 1.1"), std::string::npos) << message;
    EXPECT_NE(message.find("no-present does not offer VK_KHR_swapchain"), std::string::npos) << message;
    EXPECT_NE(message.find("has no graphics queue family that can present"), std::string::npos) << message;
}

TEST(DeviceSelection, NoDevicesAtAllIsAnError)
{
    const auto choice = choosePhysicalDevice({}, false);
    ASSERT_FALSE(choice.has_value());
    EXPECT_NE(choice.error().find("no Vulkan physical devices"), std::string::npos);
}

TEST(SwapChainChoice, PrefersBgra8UnormWithSrgbNonLinearElseTheFirstFormat)
{
    const std::vector<VkSurfaceFormatKHR> withPreferred = {
        {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        {VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}};
    const VkSurfaceFormatKHR chosen = chooseSurfaceFormat(withPreferred);
    EXPECT_EQ(chosen.format, VK_FORMAT_B8G8R8A8_UNORM);
    EXPECT_EQ(chosen.colorSpace, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);

    const std::vector<VkSurfaceFormatKHR> without = {
        {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT}};
    EXPECT_EQ(chooseSurfaceFormat(without).format, VK_FORMAT_R8G8B8A8_UNORM);
}

TEST(SwapChainChoice, PrefersFifo)
{
    const std::vector<VkPresentModeKHR> modes = {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR,
                                                 VK_PRESENT_MODE_FIFO_KHR};
    EXPECT_EQ(choosePresentMode(modes), VK_PRESENT_MODE_FIFO_KHR);
}

TEST(SwapChainChoice, TheExtentIsTheSurfacesUnlessTheSurfaceLetsTheSwapChainDecide)
{
    VkSurfaceCapabilitiesKHR capabilities{};
    capabilities.currentExtent = {1024, 768};
    capabilities.minImageExtent = {1, 1};
    capabilities.maxImageExtent = {4096, 4096};
    EXPECT_EQ(chooseExtent(capabilities, {800, 600}, SurfaceTransform::Identity).width, 1024u);
    EXPECT_EQ(chooseExtent(capabilities, {800, 600}, SurfaceTransform::Identity).height, 768u);

    capabilities.currentExtent = {std::numeric_limits<uint32_t>::max(), std::numeric_limits<uint32_t>::max()};
    EXPECT_EQ(chooseExtent(capabilities, {800, 600}, SurfaceTransform::Identity).width, 800u);
    EXPECT_EQ(chooseExtent(capabilities, {800, 600}, SurfaceTransform::Identity).height, 600u);
    EXPECT_EQ(chooseExtent(capabilities, {8000, 600}, SurfaceTransform::Identity).width, 4096u);
}

TEST(SwapChainChoice, SurfaceTransformsMapToTheRhiTransforms)
{
    EXPECT_EQ(toSurfaceTransform(VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR), SurfaceTransform::Identity);
    EXPECT_EQ(toSurfaceTransform(VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR), SurfaceTransform::Rotate90);
    EXPECT_EQ(toSurfaceTransform(VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR), SurfaceTransform::Rotate180);
    EXPECT_EQ(toSurfaceTransform(VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR), SurfaceTransform::Rotate270);
    EXPECT_EQ(toSurfaceTransform(VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_BIT_KHR), SurfaceTransform::Identity);
    EXPECT_EQ(toSurfaceTransform(VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_90_BIT_KHR),
              SurfaceTransform::Identity);
    EXPECT_EQ(toSurfaceTransform(VK_SURFACE_TRANSFORM_INHERIT_BIT_KHR), SurfaceTransform::Identity);
}

TEST(SwapChainChoice, TheWindowSizeIsRotatedBeforeItIsClampedToTheSurfacesLimits)
{
    VkSurfaceCapabilitiesKHR capabilities{};
    capabilities.currentExtent = {std::numeric_limits<uint32_t>::max(), std::numeric_limits<uint32_t>::max()};
    capabilities.minImageExtent = {1, 1};
    capabilities.maxImageExtent = {1000, 2000}; // asymmetric: native images are at most 1000 wide, 2000 tall

    // A 1500 x 800 window at Rotate90 is a 800 x 1500 image, within the limits. Clamping first would give
    // 1000 x 800 and then 800 x 1000.
    const VkExtent2D rotated = chooseExtent(capabilities, {1500, 800}, SurfaceTransform::Rotate90);
    EXPECT_EQ(rotated.width, 800u);
    EXPECT_EQ(rotated.height, 1500u);

    // Unrotated, the width is clamped to 1000.
    const VkExtent2D identity = chooseExtent(capabilities, {1500, 800}, SurfaceTransform::Identity);
    EXPECT_EQ(identity.width, 1000u);
    EXPECT_EQ(identity.height, 800u);

    // A defined current extent is rotated, not clamped.
    capabilities.currentExtent = {640, 480};
    const VkExtent2D current = chooseExtent(capabilities, {1, 1}, SurfaceTransform::Rotate270);
    EXPECT_EQ(current.width, 480u);
    EXPECT_EQ(current.height, 640u);
}

TEST(SwapChainChoice, TheImageCountIsOneAboveTheMinimumWithinTheMaximum)
{
    VkSurfaceCapabilitiesKHR capabilities{};
    capabilities.minImageCount = 2;
    capabilities.maxImageCount = 0; // no maximum
    EXPECT_EQ(chooseImageCount(capabilities), 3u);
    capabilities.maxImageCount = 2;
    EXPECT_EQ(chooseImageCount(capabilities), 2u);
}

TEST(SwapChainChoice, CompositeAlphaIsOpaqueWhenSupportedElseTheFirstSupported)
{
    EXPECT_EQ(chooseCompositeAlpha(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR | VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR),
              VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
    EXPECT_EQ(chooseCompositeAlpha(VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR), VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR);
}

TEST(BarrierMapping, EachStateMapsToItsLayoutStageAndAccess)
{
    using ngen::rhi::ResourceState;
    const auto expectUse = [](const ImageStateUse &use, const VkImageLayout layout, const VkPipelineStageFlags stage,
                              const VkAccessFlags access, const char *const state) {
        EXPECT_EQ(use.layout, layout) << state;
        EXPECT_EQ(use.stage, stage) << state;
        EXPECT_EQ(use.access, access) << state;
    };
    for (const bool presents : {true, false})
    {
        expectUse(imageStateUse(ResourceState::Undefined, presents), VK_IMAGE_LAYOUT_UNDEFINED,
                  VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, "Undefined");
        expectUse(imageStateUse(ResourceState::ColorAttachment, presents), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                  VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                  VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, "ColorAttachment");
        expectUse(imageStateUse(ResourceState::ShaderRead, presents), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT, "ShaderRead");
    }
    expectUse(imageStateUse(ResourceState::Present, true), VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
              VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, "Present");
    // PRESENT_SRC_KHR needs VK_KHR_swapchain, which a WindowSupport::None device does not enable.
    expectUse(imageStateUse(ResourceState::Present, false), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, "Present without a window");
}

TEST(RenderPassChoice, ALoadPassWhileTheImageIsUndefinedUsesTheDontCarePass)
{
    using ngen::rhi::LoadOp;
    using ngen::rhi::ResourceState;
    EXPECT_EQ(passLoad(LoadOp::Load, ResourceState::Undefined), LoadOp::DontCare);
    EXPECT_EQ(passLoad(LoadOp::Load, ResourceState::ColorAttachment), LoadOp::Load);
    EXPECT_EQ(passLoad(LoadOp::Load, ResourceState::Present), LoadOp::Load);
    for (const ResourceState state : {ResourceState::Undefined, ResourceState::ColorAttachment, ResourceState::Present})
    {
        EXPECT_EQ(passLoad(LoadOp::Clear, state), LoadOp::Clear);
        EXPECT_EQ(passLoad(LoadOp::DontCare, state), LoadOp::DontCare);
    }
}

TEST(DepthFormatChoice, TheFirstSupportedOfD32FloatThenX8D24UnormThenD16UnormIsChosen)
{
    using ngen::rhi::DepthFormat;
    const std::vector<DepthFormat> all = {DepthFormat::D16Unorm, DepthFormat::X8D24Unorm, DepthFormat::D32Float};
    EXPECT_EQ(chooseDepthFormat(all), DepthFormat::D32Float);
    const std::vector<DepthFormat> noFloat = {DepthFormat::D16Unorm, DepthFormat::X8D24Unorm};
    EXPECT_EQ(chooseDepthFormat(noFloat), DepthFormat::X8D24Unorm);
    const std::vector<DepthFormat> onlySmall = {DepthFormat::D16Unorm};
    EXPECT_EQ(chooseDepthFormat(onlySmall), DepthFormat::D16Unorm);
}

TEST(DepthFormatChoice, NoSupportedFormatChoosesNone)
{
    EXPECT_FALSE(chooseDepthFormat({}).has_value());
}

TEST(DepthFormatChoice, EachDepthFormatMapsToItsVulkanFormat)
{
    using ngen::rhi::DepthFormat;
    EXPECT_EQ(toVulkan(DepthFormat::D32Float), VK_FORMAT_D32_SFLOAT);
    EXPECT_EQ(toVulkan(DepthFormat::X8D24Unorm), VK_FORMAT_X8_D24_UNORM_PACK32);
    EXPECT_EQ(toVulkan(DepthFormat::D16Unorm), VK_FORMAT_D16_UNORM);
}

TEST(SampleCountChoice, TheLargestSupportedCountNotAboveTheRequestedOneIsChosen)
{
    constexpr VkSampleCountFlags oneAndFour = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT;
    EXPECT_EQ(chooseSampleCount(8, oneAndFour), 4u);
    EXPECT_EQ(chooseSampleCount(4, oneAndFour), 4u);
    EXPECT_EQ(chooseSampleCount(2, oneAndFour), 1u);
    EXPECT_EQ(chooseSampleCount(1, oneAndFour), 1u);
    EXPECT_EQ(chooseSampleCount(4, VK_SAMPLE_COUNT_8_BIT), 1u); // none supported is not above 4
    EXPECT_EQ(chooseSampleCount(8, 0), 1u);
}

TEST(BarrierMapping, TheMultisampledImageMapsEachStateOfTheSwapChainImage)
{
    using ngen::rhi::ResourceState;
    // One multisampled image serves every frame in flight, so Undefined carries the earlier frame's writes.
    const ImageStateUse undefined = multisampledImageStateUse(ResourceState::Undefined);
    EXPECT_EQ(undefined.layout, VK_IMAGE_LAYOUT_UNDEFINED);
    EXPECT_EQ(undefined.stage, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    EXPECT_EQ(undefined.access, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);

    // It is never presented, so Present is the same use as ColorAttachment.
    for (const ResourceState state : {ResourceState::ColorAttachment, ResourceState::Present})
    {
        const ImageStateUse use = multisampledImageStateUse(state);
        EXPECT_EQ(use.layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        EXPECT_EQ(use.stage, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        EXPECT_EQ(use.access, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    }
}

namespace
{
    void expectAttachment(const VkAttachmentDescription &attachment, const VkFormat format,
                          const VkSampleCountFlagBits samples, const VkAttachmentLoadOp load,
                          const VkAttachmentStoreOp store, const VkImageLayout layout)
    {
        EXPECT_EQ(attachment.flags, 0u);
        EXPECT_EQ(attachment.format, format);
        EXPECT_EQ(attachment.samples, samples);
        EXPECT_EQ(attachment.loadOp, load);
        EXPECT_EQ(attachment.storeOp, store);
        EXPECT_EQ(attachment.stencilLoadOp, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
        EXPECT_EQ(attachment.stencilStoreOp, VK_ATTACHMENT_STORE_OP_DONT_CARE);
        EXPECT_EQ(attachment.initialLayout, layout);
        EXPECT_EQ(attachment.finalLayout, layout);
    }
} // namespace

TEST(RenderPassAttachments, WithOneSampleTheyAreTheColorAndDepthImagesOnly)
{
    using ngen::rhi::LoadOp;
    using ngen::rhi::StoreOp;
    const auto colorOnly = passAttachments({VK_FORMAT_B8G8R8A8_UNORM, 1}, VK_FORMAT_D32_SFLOAT, LoadOp::Load,
                                           StoreOp::Store, std::nullopt);
    ASSERT_EQ(colorOnly.size(), 1u);
    expectAttachment(colorOnly[0], VK_FORMAT_B8G8R8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_LOAD,
                     VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    const auto withDepth = passAttachments({VK_FORMAT_B8G8R8A8_UNORM, 1}, VK_FORMAT_D32_SFLOAT, LoadOp::DontCare,
                                           StoreOp::DontCare, DepthOps{LoadOp::Clear, StoreOp::Store});
    ASSERT_EQ(withDepth.size(), 2u);
    expectAttachment(withDepth[0], VK_FORMAT_B8G8R8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                     VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    expectAttachment(withDepth[1], VK_FORMAT_D32_SFLOAT, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR,
                     VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
}

// The pass's load op applies to the multisampled image; the resolve attachment is never loaded, and is stored when the
// colour is.
TEST(RenderPassAttachments, WithMoreSamplesASingleSampledResolveAttachmentIsLast)
{
    using ngen::rhi::LoadOp;
    using ngen::rhi::StoreOp;
    const auto colorOnly = passAttachments({VK_FORMAT_B8G8R8A8_UNORM, 4}, VK_FORMAT_D32_SFLOAT, LoadOp::Load,
                                           StoreOp::Store, std::nullopt);
    ASSERT_EQ(colorOnly.size(), 2u);
    expectAttachment(colorOnly[0], VK_FORMAT_B8G8R8A8_UNORM, VK_SAMPLE_COUNT_4_BIT, VK_ATTACHMENT_LOAD_OP_LOAD,
                     VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    expectAttachment(colorOnly[1], VK_FORMAT_B8G8R8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                     VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    const auto withDepth = passAttachments({VK_FORMAT_B8G8R8A8_UNORM, 4}, VK_FORMAT_D32_SFLOAT, LoadOp::Clear,
                                           StoreOp::DontCare, DepthOps{LoadOp::Load, StoreOp::Store});
    ASSERT_EQ(withDepth.size(), 3u);
    expectAttachment(withDepth[0], VK_FORMAT_B8G8R8A8_UNORM, VK_SAMPLE_COUNT_4_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR,
                     VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    expectAttachment(withDepth[1], VK_FORMAT_D32_SFLOAT, VK_SAMPLE_COUNT_4_BIT, VK_ATTACHMENT_LOAD_OP_LOAD,
                     VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    expectAttachment(withDepth[2], VK_FORMAT_B8G8R8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                     VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
}

TEST(MultisampleState, AlphaToCoverageIsEnabledOnlyWithMoreThanOneSample)
{
    const VkPipelineMultisampleStateCreateInfo one = multisampleState(1, true);
    EXPECT_EQ(one.sType, VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    EXPECT_EQ(one.rasterizationSamples, VK_SAMPLE_COUNT_1_BIT);
    EXPECT_EQ(one.alphaToCoverageEnable, VK_FALSE);

    const VkPipelineMultisampleStateCreateInfo four = multisampleState(4, true);
    EXPECT_EQ(four.rasterizationSamples, VK_SAMPLE_COUNT_4_BIT);
    EXPECT_EQ(four.alphaToCoverageEnable, VK_TRUE);
    EXPECT_EQ(four.sampleShadingEnable, VK_FALSE);
    EXPECT_EQ(four.pSampleMask, nullptr);

    EXPECT_EQ(multisampleState(4, false).alphaToCoverageEnable, VK_FALSE);
}

TEST(BarrierMapping, TheDepthImageMapsUndefinedAndDepthAttachment)
{
    using ngen::rhi::ResourceState;
    const ImageStateUse undefined = depthImageStateUse(ResourceState::Undefined);
    EXPECT_EQ(undefined.layout, VK_IMAGE_LAYOUT_UNDEFINED);
    EXPECT_EQ(undefined.stage, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT);
    EXPECT_EQ(undefined.access, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

    // The Vulkan 1.1 layout: the depth-only layouts are Vulkan 1.2.
    const ImageStateUse attachment = depthImageStateUse(ResourceState::DepthAttachment);
    EXPECT_EQ(attachment.layout, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    EXPECT_EQ(attachment.stage, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT);
    EXPECT_EQ(attachment.access,
              VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
}

namespace
{
    // The uses a colour attachment and a depth attachment have in every barrier.
    void expectColorAttachmentUse(const ImageStateUse &use)
    {
        EXPECT_EQ(use.layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        EXPECT_EQ(use.stage, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        EXPECT_EQ(use.access, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    }

    void expectDepthAttachmentUse(const ImageStateUse &use)
    {
        EXPECT_EQ(use.layout, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        EXPECT_EQ(use.stage, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT);
        EXPECT_EQ(use.access,
                  VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    }

    // Every binding is visible to both shader stages, so a texture's ShaderRead waits for both.
    void expectSampledUse(const ImageStateUse &use)
    {
        EXPECT_EQ(use.layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        EXPECT_EQ(use.stage, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        EXPECT_EQ(use.access, VK_ACCESS_SHADER_READ_BIT);
    }

    ngen::rhi::TextureDescription renderTarget(const ngen::rhi::TextureFormat format, const uint32_t sampleCount)
    {
        ngen::rhi::TextureDescription description{64, 32, format};
        description.renderTarget = true;
        description.sampleCount = sampleCount;
        return description;
    }
} // namespace

TEST(BarrierMapping, AColorTextureIsAColorAttachmentAndIsSampledWhateverItsSampleCount)
{
    using ngen::rhi::ResourceState;
    for (const uint32_t sampleCount : {1u, 4u})
    {
        SCOPED_TRACE(sampleCount);
        const auto description = renderTarget(ngen::rhi::TextureFormat::R16G16B16A16Float, sampleCount);
        expectColorAttachmentUse(textureStateUse(ResourceState::ColorAttachment, description));
        expectSampledUse(textureStateUse(ResourceState::ShaderRead, description));
    }
}

TEST(BarrierMapping, ADepthTextureIsADepthAttachmentAndIsSampledOnlyWithOneSample)
{
    using ngen::rhi::ResourceState;
    const auto single = renderTarget(ngen::rhi::TextureFormat::Depth, 1);
    expectDepthAttachmentUse(textureStateUse(ResourceState::DepthAttachment, single));
    expectSampledUse(textureStateUse(ResourceState::ShaderRead, single));

    const auto multisampled = renderTarget(ngen::rhi::TextureFormat::Depth, 4);
    expectDepthAttachmentUse(textureStateUse(ResourceState::DepthAttachment, multisampled));
    expectDepthAttachmentUse(textureStateUse(ResourceState::ShaderRead, multisampled));
}

TEST(BarrierMapping, ATexturesMultisampledImageStaysAColorAttachmentInShaderRead)
{
    using ngen::rhi::ResourceState;
    expectColorAttachmentUse(multisampledImageStateUse(ResourceState::ColorAttachment));
    expectColorAttachmentUse(multisampledImageStateUse(ResourceState::ShaderRead));
}

TEST(RenderPassChoice, ALoadDepthPassWhileTheDepthImageIsUndefinedUsesTheDontCarePass)
{
    using ngen::rhi::LoadOp;
    using ngen::rhi::ResourceState;
    EXPECT_EQ(passLoad(LoadOp::Load, ResourceState::Undefined), LoadOp::DontCare);
    EXPECT_EQ(passLoad(LoadOp::Load, ResourceState::DepthAttachment), LoadOp::Load);
    EXPECT_EQ(passLoad(LoadOp::Clear, ResourceState::DepthAttachment), LoadOp::Clear);
}

TEST(BlendModeMapping, EachModeMapsToItsFactorsAndOpaqueLeavesBlendingOff)
{
    using ngen::rhi::BlendMode;
    constexpr VkColorComponentFlags allChannels =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    const VkPipelineColorBlendAttachmentState opaque = toVulkan(BlendMode::Opaque);
    EXPECT_EQ(opaque.blendEnable, static_cast<VkBool32>(VK_FALSE));
    EXPECT_EQ(opaque.colorWriteMask, allChannels);

    struct Expected
    {
        BlendMode mode;
        VkBlendFactor srcColor;
        VkBlendFactor dstColor;
        VkBlendFactor srcAlpha;
        VkBlendFactor dstAlpha;
    };
    const Expected expected[] = {
        {BlendMode::Alpha, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ONE,
         VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA},
        {BlendMode::Premultiplied, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ONE,
         VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA},
        {BlendMode::Additive, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE},
        {BlendMode::Multiply, VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ZERO,
         VK_BLEND_FACTOR_ONE},
    };
    for (const Expected &want : expected)
    {
        SCOPED_TRACE(static_cast<int>(want.mode));
        const VkPipelineColorBlendAttachmentState state = toVulkan(want.mode);
        EXPECT_EQ(state.blendEnable, static_cast<VkBool32>(VK_TRUE));
        EXPECT_EQ(state.srcColorBlendFactor, want.srcColor);
        EXPECT_EQ(state.dstColorBlendFactor, want.dstColor);
        EXPECT_EQ(state.colorBlendOp, VK_BLEND_OP_ADD);
        EXPECT_EQ(state.srcAlphaBlendFactor, want.srcAlpha);
        EXPECT_EQ(state.dstAlphaBlendFactor, want.dstAlpha);
        EXPECT_EQ(state.alphaBlendOp, VK_BLEND_OP_ADD);
        EXPECT_EQ(state.colorWriteMask, allChannels);
    }
}

TEST(SpecializationMapping, EachConstantHasAFourByteMapEntryReadingItsValue)
{
    const std::vector<ngen::rhi::ShaderConstant> constants = {
        {7, 3u}, {2, std::bit_cast<uint32_t>(0.25f)}, {5, 1u}};
    const Specialization specialization(constants);

    const VkSpecializationInfo *const info = specialization.info();
    ASSERT_NE(info, nullptr);
    ASSERT_EQ(info->mapEntryCount, 3u);
    for (uint32_t i = 0; i < info->mapEntryCount; ++i)
    {
        SCOPED_TRACE(i);
        const VkSpecializationMapEntry &entry = info->pMapEntries[i];
        EXPECT_EQ(entry.constantID, constants[i].id);
        EXPECT_EQ(entry.size, 4u);
        ASSERT_LE(entry.offset + entry.size, info->dataSize);
        uint32_t value = 0;
        std::memcpy(&value, static_cast<const std::byte *>(info->pData) + entry.offset, sizeof(value));
        EXPECT_EQ(value, constants[i].value);
    }
}

TEST(SpecializationMapping, WithNoConstantsThereIsNoSpecializationInfo)
{
    EXPECT_EQ(Specialization({}).info(), nullptr);
}

TEST(DepthStateMapping, EachCompareOpMapsToItsVulkanOp)
{
    using ngen::rhi::CompareOp;
    EXPECT_EQ(toVulkan(CompareOp::Less), VK_COMPARE_OP_LESS);
    EXPECT_EQ(toVulkan(CompareOp::LessOrEqual), VK_COMPARE_OP_LESS_OR_EQUAL);
    EXPECT_EQ(toVulkan(CompareOp::Greater), VK_COMPARE_OP_GREATER);
    EXPECT_EQ(toVulkan(CompareOp::GreaterOrEqual), VK_COMPARE_OP_GREATER_OR_EQUAL);
    EXPECT_EQ(toVulkan(CompareOp::Always), VK_COMPARE_OP_ALWAYS);
}

TEST(DepthStateMapping, TestWriteAndCompareReachTheDepthStencilState)
{
    using ngen::rhi::CompareOp;
    using ngen::rhi::DepthState;
    const VkPipelineDepthStencilStateCreateInfo both = toVulkan(DepthState{true, true, CompareOp::LessOrEqual});
    EXPECT_EQ(both.sType, VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    EXPECT_EQ(both.depthTestEnable, VK_TRUE);
    EXPECT_EQ(both.depthWriteEnable, VK_TRUE);
    EXPECT_EQ(both.depthCompareOp, VK_COMPARE_OP_LESS_OR_EQUAL);

    const VkPipelineDepthStencilStateCreateInfo testOnly = toVulkan(DepthState{true, false});
    EXPECT_EQ(testOnly.depthTestEnable, VK_TRUE);
    EXPECT_EQ(testOnly.depthWriteEnable, VK_FALSE);
    EXPECT_EQ(testOnly.depthCompareOp, VK_COMPARE_OP_GREATER);
}

TEST(CubeArraySupport, WithoutTheFeatureACubeArrayTextureOrLayoutIsUnsupported)
{
    const TextureDescription cubes{4, 4, TextureFormat::R8G8B8A8Unorm, TextureDimension::TextureCubeArray, 1, 6};
    const std::array<BindGroupLayout, 2> layouts = {
        BindGroupLayout{}, BindGroupLayout{{{0, BindingKind::SampledTexture, 1, TextureDimension::TextureCubeArray}}}};

    const auto texture = checkCubeArraySupport(cubes, false);
    const auto pipeline = checkCubeArraySupport(layouts, false);

    ASSERT_FALSE(texture.has_value());
    EXPECT_EQ(texture.error().code, ngen::ErrorCode::Unsupported);
    ASSERT_FALSE(pipeline.has_value());
    EXPECT_EQ(pipeline.error().code, ngen::ErrorCode::Unsupported);
    EXPECT_TRUE(checkCubeArraySupport(cubes, true).has_value());
    EXPECT_TRUE(checkCubeArraySupport(layouts, true).has_value());
}

TEST(CubeArraySupport, WithoutTheFeatureOtherDimensionsAreSupported)
{
    const TextureDescription cube{4, 4, TextureFormat::R8G8B8A8Unorm, TextureDimension::TextureCube, 1, 6};
    const std::array<BindGroupLayout, 1> layouts = {
        BindGroupLayout{{{0, BindingKind::SampledTexture, 1, TextureDimension::TextureCube}}}};

    EXPECT_TRUE(checkCubeArraySupport(cube, false).has_value());
    EXPECT_TRUE(checkCubeArraySupport(layouts, false).has_value());
}

// DeviceResourcePools: a VK_ERROR_DEVICE_LOST from an upload is returned as DeviceLost.
TEST(VulkanResult, ADeviceLostResultIsADeviceLostErrorNamingTheCall)
{
    const ngen::Error error = vulkanError("vkQueueSubmit", VK_ERROR_DEVICE_LOST);
    EXPECT_EQ(error.code, ngen::ErrorCode::DeviceLost);
    EXPECT_EQ(error.message, "vkQueueSubmit failed: VK_ERROR_DEVICE_LOST (-4)");
}

TEST(DepthFormatChoice, AUsableFormatIsBothADepthAttachmentAndSampled)
{
    constexpr VkFormatFeatureFlags attachment = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    constexpr VkFormatFeatureFlags sampled = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    EXPECT_TRUE(depthFormatUsable(attachment | sampled));
    EXPECT_TRUE(depthFormatUsable(attachment | sampled | VK_FORMAT_FEATURE_TRANSFER_DST_BIT));
    EXPECT_FALSE(depthFormatUsable(attachment));
    EXPECT_FALSE(depthFormatUsable(sampled));
    EXPECT_FALSE(depthFormatUsable(0));
}

TEST(SampleCountChoice, ARenderTargetOfACountTheDeviceCannotDrawWithIsUnsupported)
{
    constexpr VkSampleCountFlags oneAndFour = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT;
    TextureDescription description{4, 4};
    description.renderTarget = true;
    for (const uint32_t samples : {1u, 4u})
    {
        description.sampleCount = samples;
        EXPECT_TRUE(checkSampleCountSupport(description, oneAndFour).has_value()) << samples;
    }
    for (const uint32_t samples : {2u, 8u})
    {
        description.sampleCount = samples;
        const auto checked = checkSampleCountSupport(description, oneAndFour);
        ASSERT_FALSE(checked.has_value()) << samples;
        EXPECT_EQ(checked.error().code, ngen::ErrorCode::Unsupported);
        EXPECT_NE(checked.error().message.find("sampleCount"), std::string::npos) << checked.error().message;
    }
}

TEST(SampleCountChoice, ADeviceDrawsWithTheCountsBothItsColourAndDepthAttachmentsHave)
{
    VkPhysicalDeviceLimits limits{};
    limits.framebufferColorSampleCounts = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
    limits.framebufferDepthSampleCounts = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT;
    EXPECT_EQ(drawableSampleCounts(limits),
              static_cast<VkSampleCountFlags>(VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT));
}

TEST(SampleCountChoice, APipelineForATextureOfACountTheDeviceCannotDrawWithIsUnsupported)
{
    constexpr VkSampleCountFlags oneAndFour = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT;
    const auto check = [](const uint32_t samples) {
        const std::vector<PipelineTarget> targets = {SwapChainTarget{},
                                                     TextureTarget{TextureFormat::R16G16B16A16Float, samples}};
        return checkSampleCountSupport(targets, oneAndFour);
    };
    for (const uint32_t samples : {1u, 4u})
    {
        EXPECT_TRUE(check(samples).has_value()) << samples;
    }
    for (const uint32_t samples : {2u, 8u})
    {
        const auto checked = check(samples);
        ASSERT_FALSE(checked.has_value()) << samples;
        EXPECT_EQ(checked.error().code, ngen::ErrorCode::Unsupported);
        EXPECT_NE(checked.error().message.find("targets[1]"), std::string::npos) << checked.error().message;
    }
}
