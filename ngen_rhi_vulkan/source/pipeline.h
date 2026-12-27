// Spec: rhi-vulkan-rendering. Behaviour changes go through it.
#pragma once

#include "render_pass_cache.h"

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace ngen::rhi::vulkan
{
    // The Vulkan compare op of a compare op, and the depth-stencil state of a depth state: test and write enables
    // as given, the compare op mapped one to one.
    [[nodiscard]] VkCompareOp toVulkan(CompareOp compare);
    [[nodiscard]] VkPipelineDepthStencilStateCreateInfo toVulkan(const DepthState &depth);

    // The colour attachment's blend state for a blend mode. Every mode writes all four channels.
    [[nodiscard]] VkPipelineColorBlendAttachmentState toVulkan(BlendMode mode);

    // One stage's specialization constants as Vulkan takes them: one 4-byte map entry per constant, over the constants
    // themselves, which must outlive this. Neither copied nor moved, because the info points into this object.
    class Specialization
    {
    public:
        explicit Specialization(std::span<const ShaderConstant> constants);
        Specialization(const Specialization &) = delete;
        Specialization &operator=(const Specialization &) = delete;

        // Null when there are no constants.
        [[nodiscard]] const VkSpecializationInfo *info() const
        {
            return entries_.empty() ? nullptr : &info_;
        }

    private:
        std::vector<VkSpecializationMapEntry> entries_;
        VkSpecializationInfo info_{};
    };

    // The multisample state of a pipeline drawing with sampleCount samples per pixel. Alpha-to-coverage is enabled only
    // when that count is above 1.
    [[nodiscard]] VkPipelineMultisampleStateCreateInfo multisampleState(uint32_t sampleCount, bool alphaToCoverage);

    // A shader is its SPIR-V words. A pipeline keeps its own copy of each stage's shader, so destroying the shader
    // handle never affects it, and makes modules from that copy when it needs them.
    struct VulkanShader
    {
        std::vector<uint32_t> code;
    };

    // A pipeline handle's resource: one VkPipeline per AttachmentKind it draws with, each made against that kind's
    // Clear/Store render pass (with depth when the pipeline uses depth), all sharing one layout. Move-only; destroying
    // it destroys them.
    class Pipeline
    {
    public:
        struct Variant
        {
            AttachmentKind kind;
            VkPipeline pipeline;
        };

        // Makes the layout, from the set layouts of description.groups (indexed by BindingSlot, so set numbers
        // match the slots) and one push-constant range when pushConstantSize is above 0, and a variant for
        // each of kinds. vertex and fragment are the stages' SPIR-V; description names each stage's entry point and
        // constants. Every variant is made with cache. The set layouts and cache outlive the pipeline.
        [[nodiscard]] static std::expected<Pipeline, ngen::Error> create(
            VkDevice device, RenderPassCache &renderPasses, GraphicsPipelineDescription description,
            VulkanShader vertex, VulkanShader fragment,
            const std::array<VkDescriptorSetLayout, kBindingSlotCount> &setLayouts, VkPipelineCache cache,
            std::span<const AttachmentKind> kinds);

        Pipeline(Pipeline &&other) noexcept;
        Pipeline &operator=(Pipeline &&other) noexcept;
        Pipeline(const Pipeline &) = delete;
        Pipeline &operator=(const Pipeline &) = delete;
        ~Pipeline();

        // Whether the pipeline has a variant for the kind.
        [[nodiscard]] bool hasVariant(AttachmentKind kind) const;

        // The variant for the kind, created when the pipeline has none for it yet.
        [[nodiscard]] std::expected<VkPipeline, ngen::Error> variant(RenderPassCache &renderPasses,
                                                                     AttachmentKind kind);

        // Every variant made so far.
        [[nodiscard]] std::span<const Variant> variants() const
        {
            return variants_;
        }

        [[nodiscard]] const GraphicsPipelineDescription &description() const
        {
            return description_;
        }

        [[nodiscard]] VkPipelineLayout layout() const
        {
            return layout_;
        }

    private:
        Pipeline(VkDevice device, GraphicsPipelineDescription description, VulkanShader vertex, VulkanShader fragment,
                 VkPipelineCache cache);
        void release();
        // The variant made for the kind; null when there is none.
        [[nodiscard]] const Variant *findVariant(AttachmentKind kind) const;

        VkDevice device_ = VK_NULL_HANDLE;
        GraphicsPipelineDescription description_;
        VulkanShader vertex_;
        VulkanShader fragment_;
        VkPipelineCache cache_ = VK_NULL_HANDLE; // not owned
        VkPipelineLayout layout_ = VK_NULL_HANDLE;
        std::vector<Variant> variants_;
    };
} // namespace ngen::rhi::vulkan
