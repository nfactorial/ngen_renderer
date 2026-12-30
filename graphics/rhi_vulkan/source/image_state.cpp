// Spec: rhi-vulkan. Behaviour changes go through it.
#include "image_state.h"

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
} // namespace ngen::rhi::vulkan
