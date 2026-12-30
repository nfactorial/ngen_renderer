# RHI Vulkan rendering — Spec

> - **Template:** v1 · **ID:** rhi-vulkan-rendering
> - **Status:** built
> - **Blocked by:** [RHI descriptions](../../rhi/descriptions/descriptions.md), [RHI Vulkan context](../context/context.md)
> - **Background (not needed to build):** Feature: [RHI Vulkan backend](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

The Vulkan render passes and graphics pipelines a Vulkan device renders with: a cache of render
passes, one per distinct combination of formats, sample counts and load and store ops, pipelines that keep a
variant per colour format and sample count they draw with, so one handle serves several targets and
survives a swap chain whose format changes, and the pipeline cache they are made with, which a later device can start from.

## Scope

**In:**
- The render pass cache and what its passes guarantee about image layouts.
- Graphics pipelines: their layout, variants, blend, depth, topology and dynamic state.
- The pipeline cache, and the bytes it is saved as and loaded from.

**Out (non-goals):**
- Dynamic rendering: every pass is a `VkRenderPass` on the Vulkan 1.1 path.
- Descriptor set layouts (they are given to a pipeline).

## Constraints and key decisions

- It is internal to `ngen_rhi_vulkan` (under `graphics/rhi_vulkan/source/`), in namespace
  `ngen::rhi::vulkan`.

## Modules and interfaces

### RenderPassCache  (graphics/rhi_vulkan/source/render_pass_cache.h)

Owns every `VkRenderPass` a device uses, made on first use and kept until the cache is destroyed.

**Interface:**
- `RenderPassCache(VkDevice, VkFormat depthFormat)`.
  `struct AttachmentKind { VkFormat format; uint32_t sampleCount; }`, comparable with `==`, is a pass's colour
  format and the samples of its attachments.
- `get(AttachmentKind, LoadOp, StoreOp, optional depth LoadOp and StoreOp) → std::expected<VkRenderPass, ngen::Error>`
- `compatible(AttachmentKind, withDepth) → std::expected<VkRenderPass, ngen::Error>`: the pass
  pipelines and framebuffers are made against: load `Clear` and store `Store`, for depth too.

**Requirements:**
- There is one single-subpass `VkRenderPass` per distinct (`AttachmentKind`, colour `LoadOp`,
  `StoreOp`, and none or the depth `LoadOp` and `StoreOp`). A pass with depth uses the depth
  format as its second attachment.
- Every pass of an `AttachmentKind` and depth use is compatible with every other, so pipelines and
  framebuffers made against one work with all of them.
- Every pass starts and ends with its colour image in `COLOR_ATTACHMENT_OPTIMAL` and its depth
  image in `DEPTH_STENCIL_ATTACHMENT_OPTIMAL` (the depth-only layouts are Vulkan 1.2), so a render
  pass never changes an image's layout. A `Load` pass keeps the image's contents, and any other
  load discards them.
- Each pass keeps a subpass dependency from `VK_SUBPASS_EXTERNAL`, so a pass that follows another
  with no barrier between them is still ordered after it.
- With a sample count above 1, the colour and depth attachments have that count, and the subpass
  resolves the colour into a last, single-sampled attachment of the same format, whose load op is
  `DONT_CARE`, whose store op is the pass's colour store op, and whose layout is
  `COLOR_ATTACHMENT_OPTIMAL` throughout.

### Pipeline  (graphics/rhi_vulkan/source/pipeline.h)

A pipeline handle's resource: its layout and one `VkPipeline` per `AttachmentKind` it draws with, with its own copy of its shaders.

**Interface:**
- `static create(VkDevice, RenderPassCache&, GraphicsPipelineDescription, vertex stage, fragment stage, the three set layouts, VkPipelineCache, std::span<const AttachmentKind> kinds) → std::expected<Pipeline, ngen::Error>`:
  makes the layout and a variant for each of `kinds`. A stage is its SPIR-V words; its entry
  point and constants are the description's.
- `variant(RenderPassCache&, AttachmentKind) → std::expected<VkPipeline, ngen::Error>`: the variant
  for it, created when the pipeline has none for it yet.
- `hasVariant(AttachmentKind) → bool`: whether the pipeline has a variant for it.
- `struct Variant { AttachmentKind kind; VkPipeline pipeline; }` and `variants()`: those it has.
- `description()`, `layout()`.
- `toVulkan(CompareOp)` and `toVulkan(DepthState)`: the compare op mapped one to one, and the
  depth-stencil state with test and write as given.
- `toVulkan(BlendMode)`: the colour attachment's blend state for the mode, as *Requirements* gives it.

**Requirements:**
- The layout has all three set layouts, empty ones included, so set numbers match `BindingSlot`
  whichever slots a pipeline uses, and one push-constant range of `pushConstantSize` bytes, for
  the vertex and fragment stages, when that is above 0.
- Each variant is created against the cache's compatible pass of its `AttachmentKind`, with depth when the
  pipeline uses depth and without when it does not, so it works with every cached pass of that
  kind and depth use.
- The pipeline keeps its own copy of its shaders' bytecode and entry points, so destroying a
  shader handle never affects it.
- `Opaque` disables blending on the colour attachment; `Alpha` enables it with colour factors
  `SRC_ALPHA`, `ONE_MINUS_SRC_ALPHA` and alpha factors `ONE`, `ONE_MINUS_SRC_ALPHA`, both with
  `ADD`. All four channels are written.
- `Premultiplied`, `Additive` and `Multiply` enable blending with `ADD` and these factors (source,
  then destination): `Premultiplied` colour and alpha `ONE`, `ONE_MINUS_SRC_ALPHA`; `Additive` colour
  `ONE`, `ONE`, alpha `ZERO`, `ONE`; `Multiply` colour `DST_COLOR`, `ZERO`, alpha `ZERO`, `ONE`. All four
  channels are written.
- Each stage's `constants` are its `VkSpecializationInfo`, one 4-byte map entry per constant; a stage
  with none has no specialization info.
- `DepthState` maps to the pipeline's depth test, write and compare op.
- Each variant has its `AttachmentKind`'s sample count. `alphaToCoverage` enables alpha-to-coverage when that count
  is above 1, and is left off otherwise.
- Primitive restart is enabled for `TriangleStrip` pipelines and disabled for list topologies:
  Metal cannot disable it (MoltenVK warns when asked to), and core Vulkan forbids it on lists.
- Viewport and scissor are dynamic state.
- Every variant is made with the `VkPipelineCache` given to `create`, which outlives the pipeline.

**Acceptance:**
- On a real device with validation on, a pipeline of each `BlendMode`, and one whose fragment shader
  declares a `uint`, a `float` and a `bool` specialization constant and is given all three, are created
  with no `Warning` or `Error` message.
- A pipeline created for `B8G8R8A8_UNORM` and `R16G16B16A16_SFLOAT`, each with 1 sample, has a variant for
  both and none for `R8G8B8A8_UNORM` or for `R16G16B16A16_SFLOAT` with 4; after `variant` of either it has that
  one too.

### PipelineCache  (graphics/rhi_vulkan/source/pipeline_cache.h)

Owns the one `VkPipelineCache` every pipeline of a device is made with, and turns it to and from bytes
that can be checked before a driver sees them.

**Interface:**
- `static create(const VulkanContext&, std::span<const std::byte> saved) → std::expected<PipelineCache, ngen::Error>`:
  starts from `saved` when it is usable, else empty.
- `get()`: the `VkPipelineCache`.
- `data() → std::expected<std::vector<std::byte>, ngen::Error>`: the cache packed as below.
- `packPipelineCache(driverData) → std::vector<std::byte>` and
  `unpackPipelineCache(saved, const VkPhysicalDeviceProperties&) → std::expected<std::span<const std::byte>, std::string>`:
  the driver's bytes with ngen's header, and the driver's bytes out of them or why they cannot be used.

**Requirements:**
- Packed bytes are a header (a 4-byte magic number, a 4-byte format version, the driver data's size as
  8 bytes and its 64-bit FNV-1a hash), then the driver data, because Vulkan requires initial data to be
  exactly what a driver returned.
- `unpackPipelineCache` refuses bytes that are shorter than the header; whose magic number, version, size
  or hash does not match; or whose driver data does not begin with a `VkPipelineCacheHeaderVersionOne`
  of this GPU's vendor ID, device ID and pipeline cache UUID, with a `headerSize` of 32 and header version
  one.
- `create` sends one `Info` message, or none when `saved` is empty: `pipeline cache: starting from <n> bytes`, `<n>` being the size of `saved`, or
  `pipeline cache: starting empty, because <why>`. It is sent only once
  `vkCreatePipelineCache` has succeeded; a failure of that call returns the error alone.
- `data()` accepts `VK_INCOMPLETE` from the `vkGetPipelineCacheData` call that reads the data, because
  what was written is still valid initial data.

**Acceptance:**
- Driver data with a matching Vulkan header, packed then unpacked, is the same bytes. It is refused, with
  a different reason each, when one byte of the driver data is changed, when its last byte is missing,
  and when the device ID differs.
- 3 bytes are refused.
