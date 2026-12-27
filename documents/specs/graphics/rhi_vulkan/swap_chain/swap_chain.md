# RHI Vulkan swap chain — Spec

> - **Template:** v1 · **ID:** rhi-vulkan-swap-chain
> - **Status:** built
> - **Blocked by:** [RHI Vulkan context](../context/context.md), [RHI Vulkan rendering](../rendering/rendering.md), [RHI descriptions](../../rhi/descriptions/descriptions.md), [Platform](../../../platform/platform.md)
> - **Background (not needed to build):** Feature: [RHI Vulkan backend](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

One Vulkan swap chain for a surface, with what goes with each of its images (a view, the
framebuffers and a render-finished semaphore), the one depth image every frame uses and, with more
than one sample per pixel, the one multisampled colour image. Its
format, present mode, transform, extent, image count and composite alpha are chosen from what the
surface offers each time one is made, by pure functions that are tested without a GPU.

## Scope

**In:**
- The swap chain choices, and making a swap chain from the surface and the window size,
  replacing an old one.
- Image views, framebuffers, render-finished semaphores, the depth image and the multisampled
  colour image.

**Out (non-goals):**
- When a swap chain is made, recreated or destroyed, and acquiring and presenting.
- Surfaces.

## Constraints and key decisions

- It is internal to `ngen_rhi_vulkan` (under `ngen_rhi_vulkan/source/`), in namespace
  `ngen::rhi::vulkan`.

## Modules and interfaces

### SwapChain  (ngen_rhi_vulkan/source/swap_chain.h)

Owns a `VkSwapchainKHR`, the resources of each of its images, its depth image and its
multisampled colour image.

**Interface:**
- `chooseSurfaceFormat(formats)`, `choosePresentMode(modes)`,
  `chooseExtent(capabilities, windowSize, SurfaceTransform)`, `toSurfaceTransform(VkSurfaceTransformFlagBitsKHR)`,
  `chooseImageCount(capabilities)`, `chooseCompositeAlpha(supported)`: the choices below.
- `static create(const VulkanContext&, RenderPassCache&, VkSurfaceKHR, windowSize, const SwapChain *old) → std::expected<std::unique_ptr<SwapChain>, ngen::Error>`:
  makes a swap chain passing `old` as `oldSwapchain`; the caller has waited for the GPU to finish
  with `old` and destroys it afterwards, whether or not this succeeds. An empty pointer (no
  error) when the surface's extent is 0 in either dimension; `Unsupported` when the surface offers no formats.
- `handle()`, `format()`, `extent()` (native orientation), `transform()`, `depthImage()`, `multisampledImage()`, and
  `images()`: each `VkImage` with its view, colour-only framebuffer, colour-and-depth framebuffer and
  render-finished semaphore, and a place for the fence of the frame that last rendered it, null until the caller
  sets it.

**Requirements:**
- The format is `B8G8R8A8_UNORM` with sRGB non-linear colour space when offered, else the first
  offered format.
- The present mode is `FIFO` (always available, so frame pacing follows the display); the first
  offered mode only when a driver leaves `FIFO` out.
- The swap chain applies the surface's current transform (`currentTransform`).
  `VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR` maps to `Identity`, `ROTATE_90` to `Rotate90`,
  `ROTATE_180` to `Rotate180` and `ROTATE_270` to `Rotate270`; any other (mirrored) transform is
  applied as reported and maps to `Identity`.
- The image extent is in native orientation: the window-orientation extent (the surface's
  `currentExtent`, or the window size when that is undefined) with width and height exchanged
  when the transform is a 90° or 270° rotation, by the RHI's `rotateSize`; when `currentExtent`
  is undefined, that native-orientation extent is then clamped to the surface's limits, because
  Vulkan checks the image extent against them. A defined `currentExtent` is taken as window
  orientation.
- The image count is one more than the surface's minimum, within its maximum (a maximum of 0
  means none).
- Composite alpha is opaque when the surface supports it, else the first mode it offers.
- Each image has a colour-only framebuffer and a colour-and-depth framebuffer, made against the
  render pass cache's compatible passes, and its own render-finished semaphore.
- The depth image is a device-local VMA image in the context's depth format, with
  `DEPTH_STENCIL_ATTACHMENT` usage and a depth-aspect view, made at the swap chain's extent and
  destroyed with it.
- With a context sample count above 1, the depth image has that count, and the swap chain owns one
  multisampled colour image of its format and extent: device-local, from VMA, with `COLOR_ATTACHMENT`
  usage and a view, made and destroyed with it. Each framebuffer's attachments are then the multisampled
  image, the depth image when it has depth, and the swap chain image last. `multisampledImage()` gives
  the image, null with one sample.

**Acceptance:**
- Offered `B8G8R8A8_UNORM` with sRGB non-linear among others, that is chosen; offered neither, the
  first format is.
- Offered `MAILBOX` and `FIFO`, `FIFO` is chosen.
- With the `Identity` transform, a defined `currentExtent` is the extent, and an undefined one
  gives the window size clamped to the surface's limits.
- A defined `currentExtent` of 640 × 480 gives 480 × 640 at `Rotate270`. With an undefined one, a
  1500 × 800 window on a surface whose maximum is 1000 × 2000 gives 800 × 1500 at `Rotate90`.

## Pending changes

### Images owned by one class  (in [RHI Vulkan backend](../rhi_vulkan.md))

### Pipelines for each target they draw to  (in [RHI descriptions](../../rhi/descriptions/descriptions.md))
