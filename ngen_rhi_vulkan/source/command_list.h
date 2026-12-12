// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include "swap_chain.h"

#include <ngen/rhi/binding_state.h>
#include <ngen/rhi/command_list.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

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

    // The use a barrier maps a colour image's state to. Present is PRESENT_SRC_KHR on a device that presents, and
    // COLOR_ATTACHMENT_OPTIMAL on one that never does (PRESENT_SRC_KHR needs VK_KHR_swapchain). DepthAttachment is
    // never a colour image's state.
    [[nodiscard]] ImageStateUse imageStateUse(ResourceState state, bool presents);

    // The use a barrier maps the depth image's state to; only Undefined and DepthAttachment are its states.
    // Undefined's stage and access order a frame's first depth use after every earlier frame's depth writes, because
    // one depth image serves every frame in flight.
    [[nodiscard]] ImageStateUse depthImageStateUse(ResourceState state);

    // The load op of the render pass beginRendering uses: a Load while the image is Undefined is DontCare,
    // because its contents are undefined; every other load op is used as requested.
    [[nodiscard]] LoadOp passLoad(LoadOp requested, ResourceState imageState);

    // What one frame records into: its slot's command buffer, the acquired swap chain image and the swap chain's
    // depth image.
    struct FrameTarget
    {
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        SwapChainImageResources *image = nullptr;
        VkImage depthImage = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkExtent2D extent{0, 0};
    };

    // Records one frame's commands into its command buffer, after checking call order and handles. Misuse
    // skips the command and sends an Error message to the device's sink.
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
        // A barrier target's image, and the state the command list tracks for it.
        struct TrackedImage
        {
            VkImage image;
            ResourceState *state;
            VkImageAspectFlags aspect;
        };

        [[nodiscard]] std::optional<TrackedImage> tracked(const BarrierTarget &target);
        [[nodiscard]] TrackedImage alternativeImage(const SwapChainImage &);
        [[nodiscard]] TrackedImage alternativeImage(const SwapChainDepth &);
        [[nodiscard]] std::optional<TrackedImage> alternativeImage(const TestImage &);

        // Records one vkCmdPipelineBarrier with one image barrier moving the image from before to after, and
        // leaves the tracked state in after.
        void transition(const TrackedImage &image, ResourceState after);

        // Record the state and remember it.
        void applyViewport(const VkViewport &viewport);
        void applyScissor(const VkRect2D &scissor);

        bool requireRecording(const char *command) const;
        bool requireRendering(const char *command) const;

        // Whether the bound pipeline's vertex bindings all have a buffer; sends an Error naming `command` if not.
        bool requireVertexBuffers(const char *command) const;

        DeviceImpl &device_;
        FrameTarget target_;
        bool recording_ = false;
        bool rendering_ = false;
        VkViewport viewport_{};
        VkRect2D scissor_{};
        ResourceState imageState_ = ResourceState::Undefined; // the swap chain image's tracked state
        ResourceState depthState_ = ResourceState::Undefined; // the depth image's tracked state
        uint32_t pipelineBarrierCount_ = 0;

        // Bound pipeline and vertex buffers last the whole frame (Vulkan keeps them across render passes in a
        // command buffer). What draw needs of the pipeline is copied, as the pipeline may be destroyed while bound.
        std::vector<uint32_t> pipelineBindings_; // the vertex bindings the bound pipeline reads
        std::vector<uint32_t> boundBindings_;    // the bindings a vertex buffer is bound to
        VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
        // Whether a pipeline is bound, and its bind groups and push constants.
        BindingState bindingState_;
    };
} // namespace ngen::rhi::vulkan
