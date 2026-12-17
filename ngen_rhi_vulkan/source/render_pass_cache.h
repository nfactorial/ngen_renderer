// Spec: rhi-vulkan-rendering. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>

#include <vulkan/vulkan.h>

#include <expected>
#include <optional>
#include <vector>

namespace ngen::rhi::vulkan
{
    // What a pass does with the depth image.
    struct DepthOps
    {
        LoadOp load;
        StoreOp store;

        friend bool operator==(const DepthOps &, const DepthOps &) = default;
    };

    // One single-subpass VkRenderPass per distinct (colour format, LoadOp, StoreOp, and none or the depth LoadOp
    // and StoreOp), created on first use and kept until the cache is destroyed. A pass with depth has the depth
    // format as its second attachment. Every pass of a colour format and depth use is compatible with every other,
    // so pipelines and framebuffers made against one work with all of them.
    //
    // Every pass starts and ends with its images in COLOR_ATTACHMENT_OPTIMAL and DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
    // render passes never change an image's layout, which only barriers do.
    class RenderPassCache
    {
    public:
        RenderPassCache(VkDevice device, VkFormat depthFormat);
        ~RenderPassCache();
        RenderPassCache(const RenderPassCache &) = delete;
        RenderPassCache &operator=(const RenderPassCache &) = delete;

        [[nodiscard]] std::expected<VkRenderPass, ngen::Error> get(VkFormat format, LoadOp load, StoreOp store,
                                                                   std::optional<DepthOps> depth = std::nullopt);

        // The pass pipelines and framebuffers are made against: load Clear, store Store, and with depth load Clear
        // and store Store too.
        [[nodiscard]] std::expected<VkRenderPass, ngen::Error> compatible(VkFormat format, bool withDepth)
        {
            return get(format, LoadOp::Clear, StoreOp::Store,
                       withDepth ? std::optional<DepthOps>(DepthOps{LoadOp::Clear, StoreOp::Store}) : std::nullopt);
        }

    private:
        struct Entry
        {
            VkFormat format;
            LoadOp load;
            StoreOp store;
            std::optional<DepthOps> depth;
            VkRenderPass renderPass;
        };

        VkDevice device_;
        VkFormat depthFormat_;
        std::vector<Entry> entries_;
    };
} // namespace ngen::rhi::vulkan
