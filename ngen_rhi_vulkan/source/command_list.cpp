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

    ImageStateUse textureStateUse(const ResourceState state, const TextureDescription &description)
    {
        const bool depth = description.format == TextureFormat::Depth;
        const bool sampled = !depth || description.sampleCount == 1;
        if (state == ResourceState::ShaderRead && sampled)
        {
            return ImageStateUse{VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 VK_ACCESS_SHADER_READ_BIT};
        }
        // A texture is never Undefined or presented, so its only other state is its attachment's.
        return depth ? depthImageStateUse(ResourceState::DepthAttachment)
                     : imageStateUse(ResourceState::ColorAttachment, false);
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
        boundVariants_.clear();
    }

    VkImageMemoryBarrier VulkanCommandList::imageBarrier(const ImageMove &move)
    {
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcAccessMask = move.from.access;
        barrier.dstAccessMask = move.to.access;
        barrier.oldLayout = move.from.layout;
        barrier.newLayout = move.to.layout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = move.image;
        barrier.subresourceRange.aspectMask = move.aspect;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;
        return barrier;
    }

    std::optional<VulkanCommandList::TargetMoves> VulkanCommandList::moves(const Barrier &barrier) const
    {
        return std::visit([this, &barrier](const auto &alternative) -> std::optional<TargetMoves>
                          { return alternativeMoves(alternative, barrier); }, barrier.target);
    }

    VulkanCommandList::TargetMoves VulkanCommandList::alternativeMoves(const SwapChainImage &,
                                                                       const Barrier &barrier) const
    {
        const bool presents = device_.context().windowExpected();
        TargetMoves moves{{target_.image->image, VK_IMAGE_ASPECT_COLOR_BIT, imageStateUse(barrier.before, presents),
                           imageStateUse(barrier.after, presents)},
                          std::nullopt};
        if (target_.multisampledImage != VK_NULL_HANDLE)
        {
            moves.multisampled =
                ImageMove{target_.multisampledImage, VK_IMAGE_ASPECT_COLOR_BIT,
                          multisampledImageStateUse(barrier.before), multisampledImageStateUse(barrier.after)};
        }
        return moves;
    }

    VulkanCommandList::TargetMoves VulkanCommandList::alternativeMoves(const SwapChainDepth &,
                                                                       const Barrier &barrier) const
    {
        return TargetMoves{{target_.depthImage, VK_IMAGE_ASPECT_DEPTH_BIT, depthImageStateUse(barrier.before),
                            depthImageStateUse(barrier.after)},
                           std::nullopt};
    }

    VulkanCommandList::TargetMoves VulkanCommandList::alternativeMoves(const TextureHandle &texture,
                                                                       const Barrier &barrier) const
    {
        const Texture &target = *device_.resources().find(texture);
        const TextureDescription &description = target.description();
        TargetMoves moves{{target.image().image(), target.image().range().aspectMask,
                           textureStateUse(barrier.before, description), textureStateUse(barrier.after, description)},
                          std::nullopt};
        if (target.multisampled().image() != VK_NULL_HANDLE)
        {
            moves.multisampled =
                ImageMove{target.multisampled().image(), target.multisampled().range().aspectMask,
                          multisampledImageStateUse(barrier.before), multisampledImageStateUse(barrier.after)};
        }
        return moves;
    }

    std::optional<VulkanCommandList::TargetMoves> VulkanCommandList::alternativeMoves(const TestImage &,
                                                                                      const Barrier &) const
    {
        return std::nullopt;
    }

    void VulkanCommandList::transition(const Barrier &barrier)
    {
        // CommandState accepts transitions only on the images it tracks, and each of those has an image.
        const TargetMoves target = *moves(barrier);
        std::array<VkImageMemoryBarrier, 2> imageBarriers = {imageBarrier(target.image)};
        uint32_t imageBarrierCount = 1;
        VkPipelineStageFlags fromStages = target.image.from.stage;
        VkPipelineStageFlags toStages = target.image.to.stage;
        if (target.multisampled)
        {
            imageBarriers[imageBarrierCount++] = imageBarrier(*target.multisampled);
            fromStages |= target.multisampled->from.stage;
            toStages |= target.multisampled->to.stage;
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
        const CommandState::FrameEnd end = state_.endFrame(device_.resources());
        if (end.openPass)
        {
            device_.report(Severity::Error, end.openPass->message);
            vkCmdEndRenderPass(target_.commandBuffer);
        }
        if (end.present)
        {
            transition(*end.present);
        }
        for (const Barrier &texture : end.textures)
        {
            transition(texture);
        }
    }

    void VulkanCommandList::barrier(const Barrier &barrier)
    {
        if (!passes(state_.barrier(barrier, device_.resources())))
        {
            return;
        }
        transition(barrier);
    }

    std::expected<VulkanCommandList::PassImages, ngen::Error> VulkanCommandList::passImages(
        const ColorTarget &target, const DepthTarget *const depth) const
    {
        if (target.texture.isNull())
        {
            return PassImages{target_.kind,
                              depth != nullptr ? target_.image->depthFramebuffer : target_.image->framebuffer,
                              target_.extent};
        }
        DeviceResourcePools &resources = device_.resources();
        const auto framebuffer =
            resources.framebuffer(target.texture, depth != nullptr ? depth->texture : TextureHandle{});
        if (!framebuffer)
        {
            return std::unexpected(framebuffer.error());
        }
        const Texture &texture = *resources.find(target.texture);
        return PassImages{texture.attachmentKind(), *framebuffer, texture.extent()};
    }

    void VulkanCommandList::beginRendering(const ColorTarget &target, const DepthTarget *const depth)
    {
        const auto pass = state_.checkBeginRendering(target, depth, device_.resources());
        if (!pass)
        {
            device_.report(Severity::Error, pass.error().message);
            return;
        }

        // What the pass draws through and its render pass are found before any state changes, so a pass that cannot
        // begin leaves every state as it was.
        const auto images = passImages(target, depth);
        if (!images)
        {
            device_.report(Severity::Error, "beginRendering: " + images.error().message);
            return;
        }

        // The render pass is chosen from the states the images start the pass in: a transition's before, or the
        // attachment state of an image that needs none.
        std::optional<DepthOps> depthOps;
        if (depth != nullptr)
        {
            const ResourceState start = pass->depth ? pass->depth->before : ResourceState::DepthAttachment;
            depthOps = DepthOps{passLoad(depth->load, start), depth->store};
        }
        const ResourceState start = pass->color ? pass->color->before : ResourceState::ColorAttachment;
        const auto renderPass =
            device_.renderPasses().get(images->kind, passLoad(target.load, start), target.store, depthOps);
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
        passTarget_ = pass->target.color;
        passKind_ = images->kind;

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
        beginInfo.framebuffer = images->framebuffer;
        beginInfo.renderArea = VkRect2D{{0, 0}, images->extent};
        beginInfo.clearValueCount = depth != nullptr ? 2 : 1;
        beginInfo.pClearValues = clears.data();
        vkCmdBeginRenderPass(target_.commandBuffer, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);

        // Every pass starts with the full image as viewport and scissor, whatever an earlier pass (or a call
        // before this one) set: a setViewport or setScissor lasts only until the end of its pass.
        applyViewport(VkViewport{0.0f, 0.0f, static_cast<float>(images->extent.width),
                                 static_cast<float>(images->extent.height), 0.0f, 1.0f});
        applyScissor(VkRect2D{{0, 0}, images->extent});

        // A pipeline bound in an earlier pass is still bound, and the draws of a pass to another of its targets need
        // the variant for that target.
        const auto bound = std::ranges::find(boundVariants_, passKind_, &Pipeline::Variant::kind);
        if (bound != boundVariants_.end())
        {
            vkCmdBindPipeline(target_.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, bound->pipeline);
        }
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
        const auto drawsTo = [&description](const PipelineTarget &drawnTo) {
            return std::ranges::find(description.targets, drawnTo) != description.targets.end();
        };
        // BindingState refuses a pipeline that does not draw to the pass's target, for which no variant is made.
        if (!drawsTo(passTarget_))
        {
            (void)passes(state_.bindings().bindPipeline(description));
            return;
        }
        // createPipeline made a variant for each texture target. A swap chain recreation may have changed the format of
        // the swap chain's; the variant for it is made on first use, which can stall the frame, so it is reported. A
        // pass to a texture makes it too, because the pipeline stays bound for a later pass to the swap chain.
        if (drawsTo(SwapChainTarget{}) && !target->hasVariant(target_.kind))
        {
            if (const auto made = target->variant(device_.renderPasses(), target_.kind); !made)
            {
                device_.report(Severity::Error, "bindPipeline: " + made.error().message);
                return;
            }
            device_.report(Severity::Warning, "bindPipeline: made a pipeline while recording, because it was not made "
                                              "for the swap chain's format");
        }
        const auto variant = target->variant(device_.renderPasses(), passKind_);
        if (!variant)
        {
            device_.report(Severity::Error, "bindPipeline: " + variant.error().message);
            return;
        }
        // A pipeline whose depth use differs from the pass's is not bound in Vulkan either, and refuses the draws.
        if (!passes(state_.bindings().bindPipeline(description)))
        {
            return;
        }
        vkCmdBindPipeline(target_.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, *variant);
        pipelineLayout_ = target->layout();
        const std::span<const Pipeline::Variant> variants = target->variants();
        boundVariants_.assign(variants.begin(), variants.end());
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
        if (!passes(state_.bindGroup(slot, target != nullptr ? &target->description() : nullptr, resources)))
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
