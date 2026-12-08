// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include "render_pass_cache.h"
#include "vulkan_context.h"

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/rhi/descriptions.h>

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <vector>

namespace ngen::rhi::vulkan
{
    // B8G8R8A8_UNORM with sRGB non-linear colour space if offered, else the first offered format.
    [[nodiscard]] VkSurfaceFormatKHR chooseSurfaceFormat(std::span<const VkSurfaceFormatKHR> formats);

    // FIFO (always available, so frame pacing follows the display); the first offered mode only if a broken
    // driver leaves FIFO out.
    [[nodiscard]] VkPresentModeKHR choosePresentMode(std::span<const VkPresentModeKHR> modes);

    // The image extent, in native orientation: the surface's current extent, or the window size when the
    // surface lets the swap chain decide, rotated for the transform; the window size is clamped to the surface's
    // limits after rotating, as they apply to native-orientation images.
    [[nodiscard]] VkExtent2D chooseExtent(const VkSurfaceCapabilitiesKHR &capabilities,
                                          ngen::platform::PixelSize windowSize, ngen::rhi::SurfaceTransform transform);

    // The RHI transform for a surface's currentTransform. A mirrored transform is applied as reported by the
    // swap chain but maps to Identity.
    [[nodiscard]] ngen::rhi::SurfaceTransform toSurfaceTransform(VkSurfaceTransformFlagBitsKHR transform);

    // An extent with width and height exchanged when the transform is Rotate90 or Rotate270. Converts between
    // window orientation and native orientation (it is its own inverse).
    [[nodiscard]] VkExtent2D rotateExtent(VkExtent2D extent, ngen::rhi::SurfaceTransform transform);

    // One more than the minimum, within the maximum (0 means none).
    [[nodiscard]] uint32_t chooseImageCount(const VkSurfaceCapabilitiesKHR &capabilities);

    // Opaque if supported, else the first supported mode.
    [[nodiscard]] VkCompositeAlphaFlagBitsKHR chooseCompositeAlpha(VkCompositeAlphaFlagsKHR supported);

    // One swap chain image and what goes with it. (The RHI's SwapChainImage is the barrier target naming the
    // image a frame renders to.)
    struct SwapChainImageResources
    {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;      // colour only
        VkFramebuffer depthFramebuffer = VK_NULL_HANDLE; // colour and the swap chain's depth image
        VkSemaphore renderFinished = VK_NULL_HANDLE;
        VkFence inFlight = VK_NULL_HANDLE; // the fence of the frame slot that last rendered this image
    };

    // A swap chain, its image views, two framebuffers (colour only, and colour with depth) and one render-finished
    // semaphore per image, and the one depth image every frame uses, of the swap chain's extent. The format, extent,
    // image count and present mode are read from the surface each time one is made.
    class SwapChain
    {
    public:
        // Makes a swap chain for the surface at the window size, passing old (if any) as oldSwapchain; the
        // caller destroys old afterwards, whether or not this succeeds, and has waited for the GPU to finish
        // with it. An empty pointer (no error) when the surface's extent is 0 in either dimension.
        [[nodiscard]] static std::expected<std::unique_ptr<SwapChain>, ngen::Error> create(
            const VulkanContext &context, RenderPassCache &renderPasses, VkSurfaceKHR surface,
            ngen::platform::PixelSize windowSize, const SwapChain *old);

        ~SwapChain();
        SwapChain(const SwapChain &) = delete;
        SwapChain &operator=(const SwapChain &) = delete;

        [[nodiscard]] VkSwapchainKHR handle() const
        {
            return swapChain_;
        }

        [[nodiscard]] VkFormat format() const
        {
            return format_;
        }

        // The image extent, in the display's native orientation.
        [[nodiscard]] VkExtent2D extent() const
        {
            return extent_;
        }

        [[nodiscard]] ngen::rhi::SurfaceTransform transform() const
        {
            return transform_;
        }

        // The depth image, in the context's depth format.
        [[nodiscard]] VkImage depthImage() const
        {
            return depthImage_;
        }

        [[nodiscard]] std::vector<SwapChainImageResources> &images()
        {
            return images_;
        }

    private:
        SwapChain(VkDevice device, VmaAllocator allocator);

        // Makes the depth image and its view, once the extent is known.
        [[nodiscard]] std::expected<void, ngen::Error> createDepthImage(VkFormat depthFormat);

        VkDevice device_;
        VmaAllocator allocator_;
        VkSwapchainKHR swapChain_ = VK_NULL_HANDLE;
        VkFormat format_ = VK_FORMAT_UNDEFINED;
        VkExtent2D extent_{0, 0};
        ngen::rhi::SurfaceTransform transform_ = ngen::rhi::SurfaceTransform::Identity;
        VkImage depthImage_ = VK_NULL_HANDLE;
        VmaAllocation depthAllocation_ = VK_NULL_HANDLE;
        VkImageView depthView_ = VK_NULL_HANDLE;
        std::vector<SwapChainImageResources> images_;
    };
} // namespace ngen::rhi::vulkan
