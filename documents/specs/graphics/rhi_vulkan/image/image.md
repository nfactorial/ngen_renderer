# RHI Vulkan image — Spec

> - **Template:** v1 · **ID:** rhi-vulkan-image
> - **Status:** ready
> - **Blocked by:** [RHI Vulkan context](../context/context.md)
> - **Background (not needed to build):** Feature: [RHI Vulkan backend](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

One Vulkan image with the memory it lives in and one view over all of it, made together and freed
together. It is the only owner of an image the Vulkan backend allocates.

## Scope

**In:**
- Making an image, its VMA allocation and its view from one description, and releasing them.

**Out (non-goals):**
- An image's contents, its layout and the barriers that change it.
- Images a swap chain owns.
- Buffers, and views of part of an image.

## Constraints and key decisions

- It is internal to `ngen_rhi_vulkan` (under `ngen_rhi_vulkan/source/`), in namespace
  `ngen::rhi::vulkan`.

## Modules and interfaces

### Image  (ngen_rhi_vulkan/source/image.h)

Owns a `VkImage`, its VMA allocation and its `VkImageView`.

**Interface:**
- `struct ImageDescription { VkImageCreateFlags flags = 0; VkImageType type = VK_IMAGE_TYPE_2D; VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D; VkFormat format; VkExtent3D extent; uint32_t layers = 1; uint32_t sampleCount = 1; VkImageUsageFlags usage; VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT; }`
- `static create(VkDevice, VmaAllocator, const ImageDescription&, const std::string &name) → std::expected<Image, ngen::Error>`:
  `name` says which image it is in an error.
- `image()`, `view()`, `format()`, and `range()`: the `VkImageSubresourceRange` of the whole image in its aspect.

**Requirements:**
- The image has one mip level, optimal tiling, exclusive sharing and the initial layout `UNDEFINED`, in
  device-local memory. Its view covers every layer, in the image's own format and aspect.
- It is move-only. A default-constructed or moved-from one owns nothing, and its `image()` and `view()` are null.
- Destroying it, or assigning to it, destroys the view, then the image with its memory.
- A creation that fails part-way frees what it made. The error names the call and the image:
  `vmaCreateImage (<name>)` or `vkCreateImageView (<name>)`.

**Acceptance (a `gpu` test: real Vulkan device, validation on):**
- A 16 × 16 colour image, a 16 × 16 depth image of 4 samples in the context's depth format, and a cube image of 6
  layers are created and destroyed with no `Warning` or `Error` message.
- After a move, the source's `image()` and `view()` are null and the destination's are those the source had; destroying
  both sends no message.

## Build

**Milestone:** [Render to texture](../../../README.md)

**Read first:** `ngen_rhi_vulkan/source/texture.cpp` (`Texture::create`, its moves and `release`),
`ngen_rhi_vulkan/source/swap_chain.cpp` (`createAttachmentImage`), `ngen_rhi_vulkan/source/vulkan_context.h`,
`ngen_rhi_vulkan/tests/pipeline_cache_tests.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi_vulkan/source/image.h`, `image.cpp` | create | code |
| `ngen_rhi_vulkan/tests/image_tests.cpp` | create | code |
| `ngen_rhi_vulkan/CMakeLists.txt`, `ngen_rhi_vulkan/tests/CMakeLists.txt` | modify | config |

**Fixed:** the class name `Image` and its paths. Each created file opens with `// Spec: rhi-vulkan-image. Behaviour changes go through it.`
**Free:** private helpers, and what the test creates the images from.
**Guardrails:**
- Nothing uses `Image` yet: `Texture` and `SwapChain` stay as they are in this build.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test · CLAUDE.md's checks pass for the
  machine in use, existing tests each checking what they checked.
- *Human check:* none: nothing the examples draw uses it yet. The change that moves `Texture` and `SwapChain` onto it proves it.

**Delegation:** Sonnet implementer, light review: one small internal class that nothing else relies on yet.
