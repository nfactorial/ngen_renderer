# RHI Vulkan backend

> - **Template:** v1
> - **Head:** [RHI Vulkan backend](rhi_vulkan.md)
> - **Design:** [renderer](../../../design/renderer.md) · **Technical:** [renderer](../../../technical/renderer.md)

The Vulkan implementation of ngen's RHI, and the context, swap chain and rendering parts it is
built from. Its milestones and later work are listed in the [ngen index](../../README.md).

## Specs

- [RHI Vulkan backend](rhi_vulkan.md): `VulkanDevice` and its command list: resources, descriptors, uploads, frames, swap chain lifetime, barriers, and device and surface loss.
- [RHI Vulkan context](context/context.md): instance, extensions, validation, physical device, queue and depth format choice, surfaces, and Vulkan result mapping.
- [RHI Vulkan swap chain](swap_chain/swap_chain.md): the swap chain choices, its images' framebuffers and semaphores, and the depth image.
- [RHI Vulkan rendering](rendering/rendering.md): the render pass cache and graphics pipelines with their per-format variants.

## Not yet planned

RHI Vulkan work is planned in the milestones of the [ngen index](../../README.md).
