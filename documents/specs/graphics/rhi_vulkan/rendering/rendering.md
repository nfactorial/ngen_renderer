# RHI Vulkan rendering — Spec

> - **Template:** v1 · **ID:** rhi-vulkan-rendering
> - **Status:** built
> - **Blocked by:** [RHI descriptions](../../rhi/descriptions/descriptions.md)
> - **Background (not needed to build):** Feature: [RHI Vulkan backend](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

The Vulkan render passes and graphics pipelines a Vulkan device renders with: a cache of render
passes, one per distinct combination of formats and load and store ops, and pipelines that keep a
variant per colour format they are used with, so a pipeline handle survives a swap chain whose
format changes.

## Scope

**In:**
- The render pass cache and what its passes guarantee about image layouts.
- Graphics pipelines: their layout, variants, blend, depth, topology and dynamic state.

**Out (non-goals):**
- Dynamic rendering: every pass is a `VkRenderPass` on the Vulkan 1.1 path.
- Descriptor set layouts (they are given to a pipeline).

## Constraints and key decisions

- It is internal to `ngen_rhi_vulkan` (under `ngen_rhi_vulkan/source/`), in namespace
  `ngen::rhi::vulkan`.

## Modules and interfaces

### RenderPassCache  (ngen_rhi_vulkan/source/render_pass_cache.h)

Owns every `VkRenderPass` a device uses, made on first use and kept until the cache is destroyed.

**Interface:**
- `RenderPassCache(VkDevice, VkFormat depthFormat)`
- `get(colourFormat, LoadOp, StoreOp, optional depth LoadOp and StoreOp) → std::expected<VkRenderPass, ngen::Error>`
- `compatible(colourFormat, withDepth) → std::expected<VkRenderPass, ngen::Error>`: the pass
  pipelines and framebuffers are made against: load `Clear` and store `Store`, for depth too.

**Requirements:**
- There is one single-subpass `VkRenderPass` per distinct (colour format, colour `LoadOp`,
  `StoreOp`, and none or the depth `LoadOp` and `StoreOp`). A pass with depth uses the depth
  format as its second attachment.
- Every pass of a colour format and depth use is compatible with every other, so pipelines and
  framebuffers made against one work with all of them.
- Every pass starts and ends with its colour image in `COLOR_ATTACHMENT_OPTIMAL` and its depth
  image in `DEPTH_STENCIL_ATTACHMENT_OPTIMAL` (the depth-only layouts are Vulkan 1.2), so a render
  pass never changes an image's layout. A `Load` pass keeps the image's contents, and any other
  load discards them.
- Each pass keeps a subpass dependency from `VK_SUBPASS_EXTERNAL`, so a pass that follows another
  with no barrier between them is still ordered after it.

### Pipeline  (ngen_rhi_vulkan/source/pipeline.h)

A pipeline handle's resource: its layout and one `VkPipeline` per colour format it has been used
with, with its own copy of its shaders.

**Interface:**
- `static create(VkDevice, RenderPassCache&, GraphicsPipelineDescription, vertex stage, fragment stage, the three set layouts, initialFormat) → std::expected<Pipeline, ngen::Error>`:
  makes the layout and the variant for `initialFormat`. A stage is its SPIR-V words and entry
  point.
- `variant(RenderPassCache&, VkFormat) → std::expected<VkPipeline, ngen::Error>`: the variant
  for the colour format, created when the pipeline has none for it yet.
- `description()`, `layout()`.
- `toVulkan(CompareOp)` and `toVulkan(DepthState)`: the compare op mapped one to one, and the
  depth-stencil state with test and write as given.

**Requirements:**
- The layout has all three set layouts, empty ones included, so set numbers match `BindingSlot`
  whichever slots a pipeline uses, and one push-constant range of `pushConstantSize` bytes, for
  the vertex and fragment stages, when that is above 0.
- Each variant is created against the cache's compatible pass of its format, with depth when the
  pipeline uses depth and without when it does not, so it works with every cached pass of that
  format and depth use.
- The pipeline keeps its own copy of its shaders' bytecode and entry points, so destroying a
  shader handle never affects it.
- `Opaque` disables blending on the colour attachment; `Alpha` enables it with colour factors
  `SRC_ALPHA`, `ONE_MINUS_SRC_ALPHA` and alpha factors `ONE`, `ONE_MINUS_SRC_ALPHA`, both with
  `ADD`. All four channels are written.
- `DepthState` maps to the pipeline's depth test, write and compare op.
- Primitive restart is enabled for `TriangleStrip` pipelines and disabled for list topologies:
  Metal cannot disable it (MoltenVK warns when asked to), and core Vulkan forbids it on lists.
- Viewport and scissor are dynamic state.

## Pending changes

### Blend modes and shader constants  (in [RHI descriptions](../../rhi/descriptions/descriptions.md))

### Multisampling and alpha-to-coverage  (in [RHI](../../rhi/rhi.md))

### Pipeline cache  (in [RHI](../../rhi/rhi.md))

### Draw-time pipeline report  (in [RHI Vulkan backend](../rhi_vulkan.md))
