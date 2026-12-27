// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/descriptions.h>

#include <vulkan/vulkan.h>

namespace ngen::rhi::vulkan
{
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

    // The use a barrier on the swap chain image, or on a colour texture, maps its state to for the multisampled colour
    // image. Undefined's access orders a frame's first use after every earlier frame's writes, because one multisampled
    // image serves every frame in flight. The image is never presented or sampled, so Present and ShaderRead leave it a
    // colour attachment.
    [[nodiscard]] ImageStateUse multisampledImageStateUse(ResourceState state);

    // The use a barrier on a texture of the description maps its state to for the texture's image(). ShaderRead's stages
    // are both of those a binding is visible to, so a frame's first barrier waits for the draws of earlier frames that
    // sample the texture, because one image serves every frame in flight. A multisampled Depth texture is never sampled,
    // so ShaderRead leaves it a depth attachment.
    [[nodiscard]] ImageStateUse textureStateUse(ResourceState state, const TextureDescription &description);
} // namespace ngen::rhi::vulkan
