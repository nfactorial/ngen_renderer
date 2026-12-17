// Spec: rhi-vulkan-rendering. Behaviour changes go through it.
#include "render_pass_cache.h"

#include "vulkan_result.h"

#include <array>

namespace ngen::rhi::vulkan
{
    namespace
    {
        VkAttachmentLoadOp toVulkan(const LoadOp load)
        {
            switch (load)
            {
            case LoadOp::Load:
                return VK_ATTACHMENT_LOAD_OP_LOAD;
            case LoadOp::Clear:
                return VK_ATTACHMENT_LOAD_OP_CLEAR;
            case LoadOp::DontCare:
                break;
            }
            return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        }

        VkAttachmentStoreOp toVulkan(const StoreOp store)
        {
            return store == StoreOp::Store ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        }
    } // namespace

    RenderPassCache::RenderPassCache(const VkDevice device, const VkFormat depthFormat)
        : device_(device), depthFormat_(depthFormat)
    {
    }

    RenderPassCache::~RenderPassCache()
    {
        for (auto entry = entries_.rbegin(); entry != entries_.rend(); ++entry)
        {
            vkDestroyRenderPass(device_, entry->renderPass, nullptr);
        }
    }

    std::expected<VkRenderPass, ngen::Error> RenderPassCache::get(const VkFormat format, const LoadOp load,
                                                                  const StoreOp store,
                                                                  const std::optional<DepthOps> depth)
    {
        for (const Entry &entry : entries_)
        {
            if (entry.format == format && entry.load == load && entry.store == store && entry.depth == depth)
            {
                return entry.renderPass;
            }
        }

        // The images are already attachments when the pass begins (beginRendering moves them there), and stay
        // ones: Load keeps their contents, and every other load op discards them.
        std::array<VkAttachmentDescription, 2> attachments{};
        attachments[0].format = format;
        attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[0].loadOp = toVulkan(load);
        attachments[0].storeOp = toVulkan(store);
        attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentReference reference{};
        reference.attachment = 0;
        reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        // DEPTH_STENCIL_ATTACHMENT_OPTIMAL, not the depth-only layouts, which are Vulkan 1.2.
        VkAttachmentReference depthReference{};
        depthReference.attachment = 1;
        depthReference.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &reference;

        // Orders the attachments' loads after any earlier pass's writes to the same images in this frame, so a
        // pass that follows another with no barrier between them is still ordered after it.
        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        if (depth.has_value())
        {
            attachments[1].format = depthFormat_;
            attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
            attachments[1].loadOp = toVulkan(depth->load);
            attachments[1].storeOp = toVulkan(depth->store);
            attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachments[1].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            subpass.pDepthStencilAttachment = &depthReference;

            constexpr VkPipelineStageFlags depthStages =
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            dependency.srcStageMask |= depthStages;
            dependency.srcAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            dependency.dstStageMask |= depthStages;
            dependency.dstAccessMask |=
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        }

        VkRenderPassCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        createInfo.attachmentCount = depth.has_value() ? 2 : 1;
        createInfo.pAttachments = attachments.data();
        createInfo.subpassCount = 1;
        createInfo.pSubpasses = &subpass;
        createInfo.dependencyCount = 1;
        createInfo.pDependencies = &dependency;

        VkRenderPass renderPass = VK_NULL_HANDLE;
        if (const VkResult result = vkCreateRenderPass(device_, &createInfo, nullptr, &renderPass);
            result != VK_SUCCESS)
        {
            return std::unexpected(vulkanError("vkCreateRenderPass", result));
        }
        entries_.push_back(Entry{format, load, store, depth, renderPass});
        return renderPass;
    }
} // namespace ngen::rhi::vulkan
