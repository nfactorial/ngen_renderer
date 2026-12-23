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
#include <string>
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

    // A shader is its SPIR-V words; modules are made from a pipeline's own copy when it needs them.
    struct VulkanShader
    {
        std::vector<uint32_t> code;
    };

    // One stage's copy of its shader's bytecode and entry point, so destroying the shader handle never
    // affects the pipeline.
    struct PipelineStage
    {
        std::vector<uint32_t> code;
        std::string entryPoint;
    };

    // A pipeline handle's resource: one VkPipeline per colour format it has been used with, each made against
    // that format's Clear/Store render pass (with depth when the pipeline uses depth), all sharing one layout. Move-only; destroying it destroys them.
    class Pipeline
    {
    public:
        // Makes the layout, from the set layouts of description.groups (indexed by BindingSlot, so set numbers
        // match the slots) and one push-constant range when pushConstantSize is above 0, and the variant for
        // initialFormat. Every variant is made with cache. The set layouts and cache outlive the pipeline.
        [[nodiscard]] static std::expected<Pipeline, ngen::Error> create(
            VkDevice device, RenderPassCache &renderPasses, GraphicsPipelineDescription description,
            PipelineStage vertex, PipelineStage fragment,
            const std::array<VkDescriptorSetLayout, kBindingSlotCount> &setLayouts, VkPipelineCache cache,
            VkFormat initialFormat);

        Pipeline(Pipeline &&other) noexcept;
        Pipeline &operator=(Pipeline &&other) noexcept;
        Pipeline(const Pipeline &) = delete;
        Pipeline &operator=(const Pipeline &) = delete;
        ~Pipeline();

        // Whether the pipeline has a variant for the colour format.
        [[nodiscard]] bool hasVariant(VkFormat format) const;

        // The variant for the colour format, created when the pipeline has none for it yet.
        [[nodiscard]] std::expected<VkPipeline, ngen::Error> variant(RenderPassCache &renderPasses, VkFormat format);

        [[nodiscard]] const GraphicsPipelineDescription &description() const
        {
            return description_;
        }

        [[nodiscard]] VkPipelineLayout layout() const
        {
            return layout_;
        }

    private:
        struct Variant
        {
            VkFormat format;
            VkPipeline pipeline;
        };

        Pipeline(VkDevice device, GraphicsPipelineDescription description, PipelineStage vertex,
                 PipelineStage fragment, VkPipelineCache cache);
        void release();
        // The variant made for the colour format; null when there is none.
        [[nodiscard]] const Variant *findVariant(VkFormat format) const;

        VkDevice device_ = VK_NULL_HANDLE;
        GraphicsPipelineDescription description_;
        PipelineStage vertex_;
        PipelineStage fragment_;
        VkPipelineCache cache_ = VK_NULL_HANDLE; // not owned
        VkPipelineLayout layout_ = VK_NULL_HANDLE;
        std::vector<Variant> variants_;
    };
} // namespace ngen::rhi::vulkan
