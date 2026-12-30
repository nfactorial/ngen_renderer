// Spec: rhi-vulkan-rendering. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>

#include <vulkan/vulkan.h>

#include <cstdint>
#include <expected>
#include <optional>
#include <vector>

namespace ngen::rhi::vulkan
{
    // A pass's colour format and the samples of its attachments.
    struct AttachmentKind
    {
        VkFormat format;
        uint32_t sampleCount;

        friend bool operator==(const AttachmentKind &, const AttachmentKind &) = default;
    };

    // What a pass does with the depth image.
    struct DepthOps
    {
        LoadOp load;
        StoreOp store;

        friend bool operator==(const DepthOps &, const DepthOps &) = default;
    };

    // A pass's attachments: the colour image, then the depth image when it has depth. With a sample count above 1
    // both have that count, and the single-sampled image the colour is resolved into is last; it is never loaded, and
    // is stored when the colour is.
    [[nodiscard]] std::vector<VkAttachmentDescription> passAttachments(AttachmentKind kind, VkFormat depthFormat,
                                                                       LoadOp load, StoreOp store,
                                                                       std::optional<DepthOps> depth);

    // One single-subpass VkRenderPass per distinct (AttachmentKind, LoadOp, StoreOp, and none or the depth LoadOp and
    // StoreOp), created on first use and kept until the cache is destroyed. A pass with a sample count above 1
    // resolves its colour as it ends. Every pass of an AttachmentKind and depth use is compatible with every other, so
    // pipelines and framebuffers made against one work with all of them.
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

        [[nodiscard]] std::expected<VkRenderPass, ngen::Error> get(AttachmentKind kind, LoadOp load, StoreOp store,
                                                                   std::optional<DepthOps> depth = std::nullopt);

        // The pass pipelines and framebuffers are made against: load Clear, store Store, and with depth load Clear
        // and store Store too.
        [[nodiscard]] std::expected<VkRenderPass, ngen::Error> compatible(const AttachmentKind kind,
                                                                          const bool withDepth)
        {
            return get(kind, LoadOp::Clear, StoreOp::Store,
                       withDepth ? std::optional<DepthOps>(DepthOps{LoadOp::Clear, StoreOp::Store}) : std::nullopt);
        }

    private:
        struct Entry
        {
            AttachmentKind kind;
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
