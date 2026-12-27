// Spec: rhi-vulkan. Behaviour changes go through it.
#include "command_list.h"

#include "bind_group.h"
#include "device_impl.h"
#include "device_resource_pools.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <variant>

namespace ngen::rhi::vulkan
{
    namespace
    {
        VkImageMemoryBarrier imageBarrier(const VkImage image, const VkImageAspectFlags aspect,
                                          const ImageStateUse &from, const ImageStateUse &to)
        {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcAccessMask = from.access;
            barrier.dstAccessMask = to.access;
            barrier.oldLayout = from.layout;
            barrier.newLayout = to.layout;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image;
            barrier.subresourceRange.aspectMask = aspect;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.layerCount = 1;
            return barrier;
        }
    } // namespace

    ImageStateUse imageStateUse(const ResourceState state, const bool presents)
    {
        switch (state)
        {
        case ResourceState::Undefined:
            // A barrier from Undefined waits at the colour output stage, where the acquire semaphore's wait is.
            return ImageStateUse{VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0};
        case ResourceState::ColorAttachment:
        case ResourceState::DepthAttachment: // validate(Barrier) keeps DepthAttachment off a colour image
            return ImageStateUse{VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};
        case ResourceState::ShaderRead:
            return ImageStateUse{VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 VK_ACCESS_SHADER_READ_BIT};
        case ResourceState::Present:
            break;
        }
        return ImageStateUse{presents ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                             VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0};
    }

    ImageStateUse depthImageStateUse(const ResourceState state)
    {
        // Depth is written and cleared in both test stages, and one image is shared by every frame in flight.
        constexpr VkPipelineStageFlags depthTests =
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        if (state == ResourceState::Undefined)
        {
            return ImageStateUse{VK_IMAGE_LAYOUT_UNDEFINED, depthTests, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
        }
        return ImageStateUse{VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, depthTests,
                             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    }

    ImageStateUse multisampledImageStateUse(const ResourceState state)
    {
        if (state == ResourceState::Undefined)
        {
            return ImageStateUse{VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};
        }
        return ImageStateUse{VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};
    }

    LoadOp passLoad(const LoadOp requested, const ResourceState imageState)
    {
        // While the image is Undefined its contents are undefined, so loading them is the same as not caring
        // about them.
        return requested == LoadOp::Load && imageState == ResourceState::Undefined ? LoadOp::DontCare : requested;
    }

    VulkanCommandList::VulkanCommandList(DeviceImpl &device) : device_(device)
    {
    }

    void VulkanCommandList::begin(const FrameTarget &target)
    {
        target_ = target;
        state_.beginFrame();
        pipelineBarrierCount_ = 0;
    }

    std::optional<VulkanCommandList::TrackedImage> VulkanCommandList::tracked(const BarrierTarget &target) const
    {
        return std::visit(
            [this](const auto &alternative) -> std::optional<TrackedImage> { return alternativeImage(alternative); },
            target);
    }

    VulkanCommandList::TrackedImage VulkanCommandList::alternativeImage(const SwapChainImage &) const
    {
        return TrackedImage{target_.image->image, VK_IMAGE_ASPECT_COLOR_BIT, target_.multisampledImage};
    }

    VulkanCommandList::TrackedImage VulkanCommandList::alternativeImage(const SwapChainDepth &) const
    {
        return TrackedImage{target_.depthImage, VK_IMAGE_ASPECT_DEPTH_BIT};
    }

    std::optional<VulkanCommandList::TrackedImage> VulkanCommandList::alternativeImage(const TestImage &) const
    {
        return std::nullopt;
    }

    void VulkanCommandList::transition(const Barrier &barrier)
    {
        // CommandState accepts transitions only on the images it tracks, and each of those has an image.
        const TrackedImage image = *tracked(barrier.target);
        const bool presents = device_.context().windowExpected();
        const auto useOf = [&image, presents](const ResourceState state) {
            return image.aspect == VK_IMAGE_ASPECT_DEPTH_BIT ? depthImageStateUse(state)
                                                             : imageStateUse(state, presents);
        };
        const ImageStateUse from = useOf(barrier.before);
        const ImageStateUse to = useOf(barrier.after);

        std::array<VkImageMemoryBarrier, 2> imageBarriers = {imageBarrier(image.image, image.aspect, from, to)};
        uint32_t imageBarrierCount = 1;
        VkPipelineStageFlags fromStages = from.stage;
        VkPipelineStageFlags toStages = to.stage;
        if (image.multisampled != VK_NULL_HANDLE)
        {
            const ImageStateUse multisampledFrom = multisampledImageStateUse(barrier.before);
            const ImageStateUse multisampledTo = multisampledImageStateUse(barrier.after);
            imageBarriers[imageBarrierCount++] =
                imageBarrier(image.multisampled, image.aspect, multisampledFrom, multisampledTo);
            fromStages |= multisampledFrom.stage;
            toStages |= multisampledTo.stage;
        }
        vkCmdPipelineBarrier(target_.commandBuffer, fromStages, toStages, 0, 0, nullptr, 0, nullptr, imageBarrierCount,
                             imageBarriers.data());
        ++pipelineBarrierCount_;
    }

    void VulkanCommandList::applyViewport(const VkViewport &viewport)
    {
        vkCmdSetViewport(target_.commandBuffer, 0, 1, &viewport);
        viewport_ = viewport;
    }

    void VulkanCommandList::applyScissor(const VkRect2D &scissor)
    {
        vkCmdSetScissor(target_.commandBuffer, 0, 1, &scissor);
        scissor_ = scissor;
    }

    bool VulkanCommandList::passes(const std::expected<void, ngen::Error> &check) const
    {
        if (check)
        {
            return true;
        }
        device_.report(Severity::Error, check.error().message);
        return false;
    }

    void VulkanCommandList::finish()
    {
        const CommandState::FrameEnd end = state_.endFrame();
        if (end.openPass)
        {
            device_.report(Severity::Error, end.openPass->message);
            vkCmdEndRenderPass(target_.commandBuffer);
        }
        if (end.present)
        {
            transition(*end.present);
        }
    }

    void VulkanCommandList::barrier(const Barrier &barrier)
    {
        if (!passes(state_.barrier(barrier)))
        {
            return;
        }
        transition(barrier);
    }

    void VulkanCommandList::beginRendering(const ColorTarget &target, const DepthTarget *const depth)
    {
        const auto pass = state_.checkBeginRendering(depth);
        if (!pass)
        {
            device_.report(Severity::Error, pass.error().message);
            return;
        }

        // The render pass is chosen from the states the images start the pass in: a transition's before, or the
        // tracked state of an image that needs none. It is looked up before any state changes, so a pass that
        // cannot begin leaves every state as it was.
        const auto startState = [this](const std::optional<Barrier> &transition, const BarrierTarget &image) {
            return transition ? transition->before : *state_.state(image);
        };
        std::optional<DepthOps> depthOps;
        if (depth != nullptr)
        {
            depthOps = DepthOps{passLoad(depth->load, startState(pass->depth, SwapChainDepth{})), depth->store};
        }
        const auto renderPass = device_.renderPasses().get(
            target_.kind, passLoad(target.load, startState(pass->color, SwapChainImage{})), target.store, depthOps);
        if (!renderPass)
        {
            device_.report(Severity::Error, "beginRendering: " + renderPass.error().message);
            return;
        }

        // Render passes start with their images attachments and never change their layouts.
        if (pass->color)
        {
            transition(*pass->color);
        }
        if (pass->depth)
        {
            transition(*pass->depth);
        }
        state_.beginRendering(*pass);

        // Indexed by attachment: colour, then depth. The image a multisampled pass resolves into is never cleared.
        std::array<VkClearValue, 2> clears{};
        std::ranges::copy(target.clearColor, clears[0].color.float32);
        if (depth != nullptr)
        {
            clears[1].depthStencil = VkClearDepthStencilValue{depth->clearDepth, 0};
        }

        VkRenderPassBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        beginInfo.renderPass = *renderPass;
        beginInfo.framebuffer = depth != nullptr ? target_.image->depthFramebuffer : target_.image->framebuffer;
        beginInfo.renderArea = VkRect2D{{0, 0}, target_.extent};
        beginInfo.clearValueCount = depth != nullptr ? 2 : 1;
        beginInfo.pClearValues = clears.data();
        vkCmdBeginRenderPass(target_.commandBuffer, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);

        // Every pass starts with the full image as viewport and scissor, whatever an earlier pass (or a call
        // before this one) set: a setViewport or setScissor lasts only until the end of its pass.
        applyViewport(VkViewport{0.0f, 0.0f, static_cast<float>(target_.extent.width),
                                 static_cast<float>(target_.extent.height), 0.0f, 1.0f});
        applyScissor(VkRect2D{{0, 0}, target_.extent});
    }

    void VulkanCommandList::endRendering()
    {
        if (!passes(state_.endRendering()))
        {
            return;
        }
        vkCmdEndRenderPass(target_.commandBuffer);
    }

    void VulkanCommandList::setViewport(const float x, const float y, const float width, const float height,
                                        const float minDepth, const float maxDepth)
    {
        if (!passes(state_.require("setViewport", false)))
        {
            return;
        }
        applyViewport(VkViewport{x, y, width, height, minDepth, maxDepth});
    }

    void VulkanCommandList::setScissor(const int32_t x, const int32_t y, const uint32_t width, const uint32_t height)
    {
        if (!passes(state_.setScissor(x, y)))
        {
            return;
        }
        applyScissor(VkRect2D{{x, y}, {width, height}});
    }

    void VulkanCommandList::bindPipeline(const PipelineHandle pipeline)
    {
        if (!passes(state_.require("bindPipeline", true)))
        {
            return;
        }
        Pipeline *const target = device_.resources().find(pipeline);
        if (target == nullptr)
        {
            device_.report(Severity::Error, "bindPipeline: the pipeline handle is null or stale");
            return;
        }
        const GraphicsPipelineDescription &description = target->description();
        // Every pass draws to the swap chain. BindingState refuses a pipeline that does not, for which no variant is
        // made.
        if (std::ranges::find(description.targets, PipelineTarget(SwapChainTarget{})) == description.targets.end())
        {
            (void)passes(state_.bindings().bindPipeline(description));
            return;
        }
        // A swap chain recreation may have changed the format; the variant for it is made on first use, which can
        // stall the frame, so it is reported.
        const bool makesVariant = !target->hasVariant(target_.kind);
        const auto variant = target->variant(device_.renderPasses(), target_.kind);
        if (!variant)
        {
            device_.report(Severity::Error, "bindPipeline: " + variant.error().message);
            return;
        }
        if (makesVariant)
        {
            device_.report(Severity::Warning, "bindPipeline: made a pipeline while recording, because it was not made "
                                              "for the swap chain's format");
        }
        // A pipeline whose depth use differs from the pass's is not bound in Vulkan either, and refuses the draws.
        if (!passes(state_.bindings().bindPipeline(description)))
        {
            return;
        }
        vkCmdBindPipeline(target_.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, *variant);
        pipelineLayout_ = target->layout();
    }

    void VulkanCommandList::bindGroup(const BindingSlot slot, const BindGroupHandle group)
    {
        if (!passes(state_.require("bindGroup", true)))
        {
            return;
        }
        // A group whose resource was destroyed is rejected: its set still names that resource's Vulkan object, which
        // may already be freed.
        DeviceResourcePools &resources = device_.resources();
        const BindGroup *const target = resources.find(group);
        if (!passes(state_.bindings().bindGroup(slot, target != nullptr ? &target->description() : nullptr, resources)))
        {
            return;
        }

        const VkDescriptorSet set = target->set();
        vkCmdBindDescriptorSets(target_.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_,
                                static_cast<uint32_t>(slot), 1, &set, 0, nullptr);
    }

    void VulkanCommandList::pushConstants(const std::span<const std::byte> data)
    {
        if (!passes(state_.require("pushConstants", true)) || !passes(state_.bindings().pushConstants(data.size())))
        {
            return;
        }
        // A pipeline with no push constants has no range to push to; setting none is still allowed.
        if (!data.empty())
        {
            vkCmdPushConstants(target_.commandBuffer, pipelineLayout_, kBindingStages, 0,
                               static_cast<uint32_t>(data.size()), data.data());
        }
    }

    void VulkanCommandList::bindVertexBuffer(const uint32_t binding, const BufferHandle buffer, const uint64_t offset)
    {
        if (!passes(state_.require("bindVertexBuffer", true)))
        {
            return;
        }
        const Buffer *const target = device_.resources().find(buffer);
        if (target == nullptr)
        {
            device_.report(Severity::Error, "bindVertexBuffer: the buffer handle is null or stale");
            return;
        }
        if (!passes(state_.bindings().bindVertexBuffer(binding, target->usage(), target->size(), offset)))
        {
            return;
        }

        const VkBuffer handle = target->handle();
        const VkDeviceSize vulkanOffset = offset;
        vkCmdBindVertexBuffers(target_.commandBuffer, binding, 1, &handle, &vulkanOffset);
    }

    void VulkanCommandList::draw(const uint32_t vertexCount, const uint32_t instanceCount, const uint32_t firstVertex,
                                 const uint32_t firstInstance)
    {
        if (!passes(state_.require("draw", true)) ||
            !passes(state_.bindings().draw(vertexCount, instanceCount, firstVertex, firstInstance)))
        {
            return;
        }
        vkCmdDraw(target_.commandBuffer, vertexCount, instanceCount, firstVertex, firstInstance);
    }

    void VulkanCommandList::bindIndexBuffer(const BufferHandle buffer, const IndexType type, const uint64_t offset)
    {
        if (!passes(state_.require("bindIndexBuffer", true)))
        {
            return;
        }
        const Buffer *const target = device_.resources().find(buffer);
        if (target == nullptr)
        {
            device_.report(Severity::Error, "bindIndexBuffer: the buffer handle is null or stale");
            return;
        }
        if (!passes(state_.bindings().bindIndexBuffer(target->usage(), target->size(), type, offset)))
        {
            return;
        }
        vkCmdBindIndexBuffer(target_.commandBuffer, target->handle(), offset,
                             type == IndexType::Uint16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
    }

    void VulkanCommandList::drawIndexed(const uint32_t indexCount, const uint32_t instanceCount,
                                        const uint32_t firstIndex, const int32_t vertexOffset,
                                        const uint32_t firstInstance)
    {
        if (!passes(state_.require("drawIndexed", true)) ||
            !passes(state_.bindings().drawIndexed(indexCount, instanceCount, firstIndex, firstInstance)))
        {
            return;
        }
        vkCmdDrawIndexed(target_.commandBuffer, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
    }
} // namespace ngen::rhi::vulkan
