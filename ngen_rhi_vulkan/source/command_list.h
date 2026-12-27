// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include "render_pass_cache.h"
#include "swap_chain.h"

#include <ngen/rhi/command_list.h>
#include <ngen/rhi/command_state.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>

namespace ngen::rhi::vulkan
{
    class DeviceImpl;

    // How an image is used in a ResourceState: the layout, pipeline stage and access mask a barrier maps the state
    // to.
    struct ImageStateUse
    {
        VkImageLayout layout;
        VkPipelineStageFlags stage;
        VkAccessFlags access;
    };

    // The use a barrier maps the swap chain image's state to. Present is PRESENT_SRC_KHR on a device that presents,
    // and COLOR_ATTACHMENT_OPTIMAL on one that never does (PRESENT_SRC_KHR needs VK_KHR_swapchain). DepthAttachment
    // is never the swap chain image's state.
    [[nodiscard]] ImageStateUse imageStateUse(ResourceState state, bool presents);

    // The use a barrier maps the depth image's state to; only Undefined and DepthAttachment are its states.
    // Undefined's stage and access order a frame's first depth use after every earlier frame's depth writes, because
    // one depth image serves every frame in flight.
    [[nodiscard]] ImageStateUse depthImageStateUse(ResourceState state);

    // The use a barrier on the swap chain image maps its state to for the multisampled colour image. Undefined's access
    // orders a frame's first use after every earlier frame's writes, because one multisampled image serves every frame
    // in flight. The image is never presented, so Present leaves it a colour attachment.
    [[nodiscard]] ImageStateUse multisampledImageStateUse(ResourceState state);

    // The load op of the render pass beginRendering uses: a Load while the image is Undefined is DontCare,
    // because its contents are undefined; every other load op is used as requested.
    [[nodiscard]] LoadOp passLoad(LoadOp requested, ResourceState imageState);

    // What one frame records into: its slot's command buffer, the acquired swap chain image and the swap chain's
    // multisampled image (null with one sample per pixel) and depth image.
    struct FrameTarget
    {
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        SwapChainImageResources *image = nullptr;
        VkImage multisampledImage = VK_NULL_HANDLE;
        VkImage depthImage = VK_NULL_HANDLE;
        AttachmentKind kind{VK_FORMAT_UNDEFINED, 1}; // the swap chain's format and the device's sample count
        VkExtent2D extent{0, 0};
    };

    // Records one frame's commands into its command buffer, after checking them with the RHI's CommandState and
    // their handles. Misuse skips the command and sends an Error message to the device's sink.
    class VulkanCommandList final : public CommandList
    {
    public:
        explicit VulkanCommandList(DeviceImpl &device);

        // Starts a frame; the command buffer is already recording.
        void begin(const FrameTarget &target);

        // Ends a frame's commands: closes a render pass left open (an Error message), and moves the swap chain image
        // from its tracked state to Present unless it is already there. The depth image is left as it is.
        void finish();

        void barrier(const Barrier &barrier) override;
        void beginRendering(const ColorTarget &target, const DepthTarget *depth) override;
        void endRendering() override;
        void setViewport(float x, float y, float width, float height, float minDepth, float maxDepth) override;
        void setScissor(int32_t x, int32_t y, uint32_t width, uint32_t height) override;
        void bindPipeline(PipelineHandle pipeline) override;
        void bindVertexBuffer(uint32_t binding, BufferHandle buffer, uint64_t offset) override;
        void bindIndexBuffer(BufferHandle buffer, IndexType type, uint64_t offset) override;
        void bindGroup(BindingSlot slot, BindGroupHandle group) override;
        void pushConstants(std::span<const std::byte> data) override;
        void draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) override;
        void drawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset,
                         uint32_t firstInstance) override;

        // The viewport and scissor most recently recorded into the command buffer (for tests).
        [[nodiscard]] const VkViewport &viewport() const
        {
            return viewport_;
        }

        [[nodiscard]] const VkRect2D &scissor() const
        {
            return scissor_;
        }

        // The vkCmdPipelineBarrier calls recorded in the frame being recorded, or in the last one after its
        // endFrame (for tests).
        [[nodiscard]] uint32_t pipelineBarrierCount() const
        {
            return pipelineBarrierCount_;
        }

    private:
        // A barrier target's image, and the multisampled image the target also names, if any.
        struct TrackedImage
        {
            VkImage image;
            VkImageAspectFlags aspect;
            VkImage multisampled = VK_NULL_HANDLE;
        };

        // The image behind a target, or none for one with no image behind it. One overload of alternativeImage per
        // BarrierTarget alternative, named apart from this entry point so a target added later has no viable
        // overload and fails to compile here.
        [[nodiscard]] std::optional<TrackedImage> tracked(const BarrierTarget &target) const;
        [[nodiscard]] TrackedImage alternativeImage(const SwapChainImage &) const;
        [[nodiscard]] TrackedImage alternativeImage(const SwapChainDepth &) const;
        [[nodiscard]] std::optional<TrackedImage> alternativeImage(const TestImage &) const;

        // Records one vkCmdPipelineBarrier with one image barrier moving the target's image from before to after, and
        // a second one when the target also names a multisampled image. The target is one CommandState tracks, which
        // has accepted the transition.
        void transition(const Barrier &barrier);

        // Record the state and remember it.
        void applyViewport(const VkViewport &viewport);
        void applyScissor(const VkRect2D &scissor);

        // Whether the check passed; when it did not, its message goes to the device's sink.
        bool passes(const std::expected<void, ngen::Error> &check) const;

        DeviceImpl &device_;
        FrameTarget target_;
        VkViewport viewport_{};
        VkRect2D scissor_{};
        uint32_t pipelineBarrierCount_ = 0;

        VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
        // Recording and pass state, the images' tracked states, and the bound pipeline, bind groups, push constants,
        // index buffer and vertex buffers.
        CommandState state_;
    };
} // namespace ngen::rhi::vulkan
