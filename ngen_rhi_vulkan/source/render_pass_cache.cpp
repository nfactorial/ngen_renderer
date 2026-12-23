// Spec: rhi-vulkan-rendering. Behaviour changes go through it.
#include "render_pass_cache.h"

#include "vulkan_result.h"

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

        // An attachment that starts and ends the pass in the layout: the images are already attachments when it
        // begins (beginRendering moves them there), and stay ones. Load keeps their contents, and every other load op
        // discards them.
        VkAttachmentDescription attachment(const VkFormat format, const uint32_t sampleCount,
                                           const VkAttachmentLoadOp load, const VkAttachmentStoreOp store,
                                           const VkImageLayout layout)
        {
            VkAttachmentDescription description{};
            description.format = format;
            description.samples = static_cast<VkSampleCountFlagBits>(sampleCount);
            description.loadOp = load;
            description.storeOp = store;
            description.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            description.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            description.initialLayout = layout;
            description.finalLayout = layout;
            return description;
        }
    } // namespace

    std::vector<VkAttachmentDescription> passAttachments(const VkFormat format, const VkFormat depthFormat,
                                                         const uint32_t sampleCount, const LoadOp load,
                                                         const StoreOp store, const std::optional<DepthOps> depth)
    {
        std::vector<VkAttachmentDescription> attachments;
        attachments.push_back(attachment(format, sampleCount, toVulkan(load), toVulkan(store),
                                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL));
        if (depth.has_value())
        {
            // DEPTH_STENCIL_ATTACHMENT_OPTIMAL, not the depth-only layouts, which are Vulkan 1.2.
            attachments.push_back(attachment(depthFormat, sampleCount, toVulkan(depth->load), toVulkan(depth->store),
                                             VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL));
        }
        if (sampleCount > 1)
        {
            attachments.push_back(attachment(format, 1, VK_ATTACHMENT_LOAD_OP_DONT_CARE, toVulkan(store),
                                             VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL));
        }
        return attachments;
    }

    RenderPassCache::RenderPassCache(const VkDevice device, const VkFormat depthFormat, const uint32_t sampleCount)
        : device_(device), depthFormat_(depthFormat), sampleCount_(sampleCount)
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

        const std::vector<VkAttachmentDescription> attachments =
            passAttachments(format, depthFormat_, sampleCount_, load, store, depth);
        const auto attachmentCount = static_cast<uint32_t>(attachments.size());

        VkAttachmentReference reference{};
        reference.attachment = 0;
        reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentReference depthReference{};
        depthReference.attachment = 1;
        depthReference.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference resolveReference{};
        resolveReference.attachment = attachmentCount - 1;
        resolveReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &reference;
        subpass.pResolveAttachments = sampleCount_ > 1 ? &resolveReference : nullptr;

        // Orders the attachments' loads after any earlier pass's writes to the same images in this frame, so a
        // pass that follows another with no barrier between them is still ordered after it. A resolve reads and
        // writes as a colour attachment does, so this orders it too.
        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        if (depth.has_value())
        {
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
        createInfo.attachmentCount = attachmentCount;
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
