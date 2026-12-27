# RHI Vulkan backend — Spec

> - **Template:** v1 · **ID:** rhi-vulkan
> - **Status:** built
> - **Blocked by:** [RHI](../rhi/rhi.md), [RHI command state](../rhi_command_state.md), [RHI handles](../rhi/handles/handles.md), [RHI barriers](../rhi/barriers/barriers.md), [RHI descriptions](../rhi/descriptions/descriptions.md), [RHI Vulkan context](context/context.md), [RHI Vulkan image](image/image.md), [RHI Vulkan swap chain](swap_chain/swap_chain.md), [RHI Vulkan rendering](rendering/rendering.md), [Platform](../../platform/platform.md)
> - **Background (not needed to build):** Feature: [RHI Vulkan backend](README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

`ngen_rhi_vulkan` implements the RHI's `Device` and `CommandList` on Vulkan. Built on its Vulkan
context, swap chain and rendering parts, it owns the device's resources and descriptors, runs
frames, keeps the swap chain matching the window across resizes, minimising and suspension, and
records the command list's barriers. A device can also be created with no window, for tests.

## Scope

**In:**
- `VulkanDevice` and its command list, implementing every `Device` and `CommandList` contract.
- Frames in flight, and when the swap chain and surface are made, recreated and destroyed,
  including suspension, device loss and surface loss.
- Buffers, textures, samplers and immediate texture uploads.
- Barriers and the choice of render pass for each pass.
- Bind groups (descriptor sets) and push constants.
- A smoke test on a real device with validation on.

**Out (non-goals):**
- Dynamic rendering and synchronization2: this milestone uses the Vulkan 1.1 path only.
- Compute.
- Descriptor indexing.

## Constraints and key decisions

- Every public type is in namespace `ngen::rhi::vulkan`. The one public header is
  `ngen_rhi_vulkan/include/ngen/rhi/vulkan/vulkan_device.h`; Vulkan types appear in no public
  header.
- The CMake target is `ngen_rhi_vulkan`, alias `ngen::rhi_vulkan`, depending on `ngen::rhi`,
  `ngen::platform`, Vulkan and, privately, the Vulkan Memory Allocator. It does not depend on SDL.
- Shaders are SPIR-V 1.3.
- `attachWindow` and `onResumed` confirm that the context's queue family can present to the
  surface with `vkGetPhysicalDeviceSurfaceSupportKHR`. The swap chain's transform is reported
  through `swapChainTransform()`, and its extent through `swapChainSize()`.
- Memory for buffers comes from the context's VMA allocator, host-visible and coherent.
- A texture is an image of its dimension's type (`VK_IMAGE_TYPE_1D`, `2D`, or `3D`, a cube being a `2D`
  image with `CUBE_COMPATIBLE`) with one mip level and its description's layers, optimal tiling,
  usage `SAMPLED | TRANSFER_DST`, held in an [Image](image/image.md), named `texture` in its errors, whose
  view is of the view type its dimension names. An upload clears, copies and transitions every layer and slice.
  `R8G8B8A8Unorm` is `VK_FORMAT_R8G8B8A8_UNORM` and `R8G8B8A8Srgb` is
  `VK_FORMAT_R8G8B8A8_SRGB`; `R16G16B16A16Float` is
  `VK_FORMAT_R16G16B16A16_SFLOAT`, and `Depth` is the context's depth format. The three colour formats are
  mandatory for sampling, drawing to and blending, so no format check is made.
- A render target's image has `COLOR_ATTACHMENT` or `DEPTH_STENCIL_ATTACHMENT` usage besides. With more than
  one sample, a colour one also owns a multisampled image of the same format and extent, with
  `COLOR_ATTACHMENT | TRANSFER_DST` usage and named `multisampled texture` in its errors, which is drawn to and
  resolved into the sampled one. A `Depth` one is a single image of that sample count; with more than one
  sample it has no `SAMPLED` usage. `createTexture` clears both images. Between frames and uploads a
  multisampled image is in its attachment layout, and every other texture image in `SHADER_READ_ONLY_OPTIMAL`.
- **Uploads:** the device has its own upload command pool, command buffer and fence, apart from
  the frame slots. `createTexture` records, for each of the texture's
  images, `UNDEFINED → TRANSFER_DST_OPTIMAL`, a clear to zero (`vkCmdClearColorImage`, or
  `vkCmdClearDepthStencilImage` for a depth image), then the transition to the layout the image is in between
  frames.
  `writeTexture` first waits for every submitted frame, then copies the pixels into a staging
  buffer (host-visible, from VMA), and records `SHADER_READ_ONLY_OPTIMAL → TRANSFER_DST_OPTIMAL`
  (vertex and fragment shader read → transfer write), `vkCmdCopyBufferToImage`, and
  `TRANSFER_DST_OPTIMAL → SHADER_READ_ONLY_OPTIMAL` (transfer write → vertex and fragment shader
  read), because every binding is visible to the vertex stage too. Each submits to the device's
  one queue, waits on the upload fence, and frees the staging buffer before returning. A frame
  being recorded is not submitted yet, so the upload's submit comes first on the queue.
- A sampler uses the description's filters and address modes,
  nearest mipmap mode, and no anisotropy or compare.
- Buffers, pipelines, textures, samplers and bind groups are each held in a `RetiringPool` of
  `DeviceResourcePools`, so a destroyed one is freed by the same rule.
- The command list checks every command with the RHI's `CommandState`; the `LoadOp` of a pass is
  chosen from the states `checkBeginRendering`'s transitions start from.
- Each `BindingSlot` is that descriptor set number. `UniformBuffer` is
  `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER`, `SampledTexture` is `SAMPLED_IMAGE` (layout
  `SHADER_READ_ONLY_OPTIMAL`), `Sampler` is `SAMPLER`, `StorageBuffer` is `STORAGE_BUFFER` and
  `TexelBuffer` is `UNIFORM_TEXEL_BUFFER`; a binding's `count` is its descriptor count, and stages are
  vertex and fragment.
- A buffer with `BufferUsage::Storage` is created with `VK_BUFFER_USAGE_STORAGE_BUFFER_BIT`, and one with
  `Texel` with `VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT`. A bind group owns a `VkBufferView` for each of its
  texel buffers, and destroys them when its set is freed.
- A `VkDescriptorSetLayout` is made once per distinct `BindGroupLayout` and cached for the
  device's life; an empty layout is a set layout with no bindings.
- A bind group's set is allocated from descriptor pools created with
  `FREE_DESCRIPTOR_SET_BIT`, each holding 256 sets and 256 descriptors of each kind.
  Allocation tries each pool, newest first; when every one returns `VK_ERROR_OUT_OF_POOL_MEMORY`
  or `VK_ERROR_FRAGMENTED_POOL`, a new pool is added and the allocation tried once more. A destroyed group is retired, and its set freed to
  its pool, by the same rule as buffers: only after every frame begun before its `destroy` has
  finished.
- A uniform buffer entry's descriptor covers its range, or the whole buffer for a `BufferHandle`;
  `createBindGroup` returns `InvalidArgument` naming the binding when that is larger than the device's
  `maxUniformBufferRange`.
- `bufferOffsetAlignment()` is the largest of the device's `minUniformBufferOffsetAlignment`,
  `minStorageBufferOffsetAlignment` and `minTexelBufferOffsetAlignment`, each a power of two, so it is a
  multiple of all three.
- Each frame slot has a command pool and buffer, an image-available semaphore and an in-flight
  fence.
- `createPipeline` creates a variant for each of the description's `targets`. `SwapChainTarget`'s has
  the swap chain's current format, or `B8G8R8A8_UNORM` when there is no swap chain, and the device's sample
  count; a `TextureTarget`'s has its own. After a recreation changes the swap chain's format, binding a
  pipeline with a `SwapChainTarget` in a pass that draws to any of its targets creates the new format's
  variant if it has none, and its handle stays valid. `beginRendering` binds the variant for its pass of a
  pipeline still bound from an earlier one.
- A `bindPipeline` that has to make a variant sends one `Warning` message:
  `bindPipeline: made a pipeline while recording, because it was not made for the swap chain's format`.
  The variant is kept, so each pipeline reports a format once. It is sent as soon as the variant is made,
  so a bind then refused for its depth use sends the `Warning` and then that `Error`; one whose variant
  cannot be made sends only the `Error`. A bind refused for its target makes no variant.
- The device owns one `PipelineCache`, made from the description's `pipelineCache`; every pipeline it
  makes uses it, and `pipelineCacheData()` returns its `data()`.
- A buffer with `BufferUsage::Index` is created with `VK_BUFFER_USAGE_INDEX_BUFFER_BIT`.
  `bindIndexBuffer` is `vkCmdBindIndexBuffer` with `VK_INDEX_TYPE_UINT16` or
  `VK_INDEX_TYPE_UINT32`, and `drawIndexed` is `vkCmdDrawIndexed`.
- Every `beginRendering` sets the viewport and scissor to the full
  target image, the swap chain's or the texture's, so a `setViewport` or `setScissor` lasts until the end of its pass; one made
  outside a pass is recorded and overridden by the next `beginRendering`.
- A `Load` pass while the swap chain image's tracked state is `Undefined` uses the `DontCare`
  pass, because its contents are undefined; the image keeps no record of being rendered across
  frames. A `Load` depth target while the depth image's tracked state is `Undefined` likewise
  uses the `DontCare` pass.
- A pass uses the cached render pass for its target's format and sample count and its ops. The image's
  layout changes only through barriers: those `barrier` records, the one `beginRendering` makes
  for itself, and `endFrame`'s transitions.
- Each barrier is one `vkCmdPipelineBarrier` with one image barrier (and, as below, a second for the
  multisampled colour image), mapping each state to a layout, a stage and an access mask: `Undefined` → `UNDEFINED`, `COLOR_ATTACHMENT_OUTPUT`,
  none; `ColorAttachment` → `COLOR_ATTACHMENT_OPTIMAL`, `COLOR_ATTACHMENT_OUTPUT`, colour
  attachment read and write; `ShaderRead` → `SHADER_READ_ONLY_OPTIMAL`, `FRAGMENT_SHADER`,
  shader read; `Present` → `PRESENT_SRC_KHR` (`COLOR_ATTACHMENT_OPTIMAL` on a
  `WindowSupport::None` device), `BOTTOM_OF_PIPE`, none. A barrier from `Undefined` waits on
  `COLOR_ATTACHMENT_OUTPUT`, because the acquire semaphore's wait is at that stage. The depth
  image maps `Undefined` → `UNDEFINED`, `EARLY_FRAGMENT_TESTS | LATE_FRAGMENT_TESTS`,
  depth-attachment write, and `DepthAttachment` → `DEPTH_STENCIL_ATTACHMENT_OPTIMAL`,
  `EARLY_FRAGMENT_TESTS | LATE_FRAGMENT_TESTS`, depth-attachment read and write, with aspect
  `DEPTH`. `Undefined`'s stage and access order a frame's first depth use after every earlier
  frame's depth writes, because one depth image serves every frame in flight.
- With more than one sample, a transition of the swap chain image carries a second image barrier in the
  same call, for the multisampled colour image. There `Undefined` maps to `UNDEFINED`,
  `COLOR_ATTACHMENT_OUTPUT`, colour attachment write, because one multisampled image serves every frame
  in flight; `ColorAttachment` and `Present` both map to `COLOR_ATTACHMENT_OPTIMAL`,
  `COLOR_ATTACHMENT_OUTPUT`, colour attachment read and write, because it is never presented.
- A render target texture's states map as the swap chain image's and depth image's do, but for `ShaderRead`,
  which is `SHADER_READ_ONLY_OPTIMAL`, `VERTEX_SHADER | FRAGMENT_SHADER`, shader read, because every binding is
  visible to both stages. Its multisampled image, and a multisampled `Depth` texture, keep their attachment
  layout in every state, and `ShaderRead` maps for them to the attachment's stages and accesses. A frame's first
  barrier on a texture so waits for the draws of earlier frames that sample it, because one image serves every
  frame in flight. A transition of a colour texture that has a multisampled image carries a second image barrier
  in the same call, for that image.
- A pass to textures draws through a framebuffer of its colour and depth textures, made the first time the two
  are drawn to together and kept. It is freed when either texture is freed, so it follows their deferred
  destruction.
- A `barrier` on a `TestImage` records nothing and sends an `Error` message naming the
  test-only target.
- `VulkanDevice` and its command list are `final` and derive directly from `ngen::rhi::Device`
  and `ngen::rhi::CommandList`.
- `VulkanDevice` has one friend, the class `VulkanDeviceTestAccess`, which only the backend's tests
  define. It wraps a device implementation the test made in a `VulkanDevice`, because a test that
  renders with no window needs both: the `Device`, and the implementation to record into its own
  image and read it back.
- ngen prints nothing itself; everything is reported through the message sink or returned.
- The tests' own shaders are the Slang modules in `ngen_rhi_vulkan/tests/shaders/`, compiled by the build into one
  folder. The tests load each by its name through one helper, which records a failure naming the file's path when it
  can't be read.

## Modules and interfaces

### VulkanDevice  (ngen_rhi_vulkan/include/ngen/rhi/vulkan/vulkan_device.h)

The Vulkan implementation of `ngen::rhi::Device`, owning every Vulkan object it creates.

**Interface:**
- `enum class WindowSupport { None, Expected }`
- `static std::expected<std::unique_ptr<ngen::rhi::Device>, ngen::Error> VulkanDevice::create(const ngen::rhi::DeviceDescription&, WindowSupport)`:
  `Expected` enables the surface and swap chain extensions so `attachWindow` may be called;
  `None` makes a device that never presents (for tests and offscreen use), whose
  `attachWindow` returns `Unsupported`.
- Every `Device` and `CommandList` member, as the RHI specifies.

**Requirements:**
- `create` returns the context's creation errors: a missing validation layer, no suitable
  physical device, no surface extension when a window is expected, and no supported depth
  format.
- `create` with a `sampleCount` other than 1, 2, 4 or 8 returns `InvalidArgument` naming it, checked
  before anything is created.
- `createShader` with bytecode that is not SPIR-V (a size not a multiple of 4, or no SPIR-V
  magic number) returns `InvalidArgument`. Destroying a shader frees it at once.
- A pipeline with `PolygonMode::Line` returns `Unsupported` on a device without
  `fillModeNonSolid`.
- `createTexture` returns `Unsupported` for a `sampleCount` not in both `framebufferColorSampleCounts` and
  `framebufferDepthSampleCounts`.
- `attachWindow` with a `NativeWindow` of a kind the build's platform does not use, or whose
  surface the device's queue family cannot present to, returns `Unsupported`.
- **Swap chain recreation:** the swap chain is recreated, after the GPU finishes its frames in
  flight, when `onResized` reports a size different from the swap chain's window-orientation size
  (`swapChainWindowSize()`), when acquiring or
  presenting returns `VK_ERROR_OUT_OF_DATE_KHR`, and when presenting returns `VK_SUBOPTIMAL_KHR`.
  An acquire returning `VK_SUBOPTIMAL_KHR` still renders that frame. Recreation passes the old
  swap chain as `oldSwapchain` and rebuilds the framebuffers. Recreation for a new size happens
  at the next `beginFrame`. An out-of-date acquire recreates and acquires once more; if that
  fails too, `beginFrame` returns `nullptr` and recreation stays pending. While the window size
  is non-zero but no swap chain exists, each `beginFrame` tries to create one.
- **Abandoned frames:** when a call fails after an image is acquired (the wait on the image's
  earlier fence, command pool reset, command buffer begin or end, fence reset, or submit), and
  the failure is not device loss, the swap chain is marked for recreation and an empty submit
  waits on the acquire's semaphore and signals the slot's fence. If that recovery fails, the
  device is treated as lost.
- A window size of 0 in either dimension applies at the next `beginFrame`, which destroys the swap
  chain and returns `nullptr`, as every `beginFrame` does until the first non-zero size recreates
  it.
- `onSuspended` waits for the GPU, then destroys the swap chain and the surface; `onResumed`
  creates a new surface from the handles given (replacing any that remains) and a new swap
  chain. `onSuspended` while a frame is being recorded takes effect once `endFrame` has
  submitted; `onResumed` while recording sends an `Error` message and returns
  `InvalidArgument`.
- **Device loss:** `VK_ERROR_DEVICE_LOST` from any Vulkan call on the frame path (fence wait,
  acquire, submit, present) is returned as `DeviceLost`, and every later `beginFrame` returns
  `DeviceLost`. `VK_ERROR_DEVICE_LOST` while a texture is created or
  uploaded is returned as `DeviceLost` too, and the device is then treated as lost.
- **Surface loss:** `VK_ERROR_SURFACE_LOST_KHR` from acquire or present destroys the swap chain
  and surface (after the GPU finishes its frames in flight) and is returned as `SurfaceLost`;
  `beginFrame` then returns `nullptr` until `onResumed` succeeds.
- The destructor waits for the GPU, then destroys the command list, the swap chain and
  surface, and the frame slots; the members that own the rest (the resource pools with what
  they hold, the render-pass cache, the pipeline cache and the context) are declared in the order they are created, so they release them in reverse
  order of creation. No validation message is sent.

### DeviceResourcePools  (ngen_rhi_vulkan/source/device_resource_pools.h)

Owns every resource a device's handles name, and what they are made with: the pools, the set-layout cache, the
descriptor pools and the uploader. It makes, finds, writes, retires and frees them. It knows no frame: it is told
the frame counts it needs.

**Interface:**
- `static create(const VulkanContext&, RenderPassCache&, VkPipelineCache) → std::expected<std::unique_ptr<DeviceResourcePools>, ngen::Error>`:
  what it is given outlives it.
- `createBuffer`, `writeBuffer`, `createShader`, `createTexture`, `createSampler` and `createBindGroup`, as
  `Device`'s, and `createPipeline(description, VkFormat swapChainFormat)`.
- `textureDescription(TextureHandle) const`, as `Device`'s.
- `checkTextureWrite(TextureHandle, size_t bytes) const → std::expected<void, ngen::Error>`: `writeTexture`'s
  refusals, and `writeTexture(TextureHandle, pixels)`: the upload, once that has passed and the GPU has finished
  every submitted frame.
- `retire(handle, uint64_t framesBegun)` for each kind of handle, and `freeRetired(uint64_t framesFinished)`. A
  shader is freed at once.
- `find(BufferHandle)`, `find(PipelineHandle)`, `find(BindGroupHandle)` and `find(TextureHandle)`: the resource,
  null for a null or stale handle.
- `framebuffer(TextureHandle color, TextureHandle depth) → std::expected<VkFramebuffer, ngen::Error>`: the
  framebuffer a pass to those textures draws through, `depth` being null for none.
- `framebufferCount() const`: those it holds, for tests.
- `uint32_t bufferOffsetAlignment(const VkPhysicalDeviceLimits&)`: the device's `bufferOffsetAlignment()`.
- It is the device's `ResourceLiveness`.

**Requirements:**
- A `VK_ERROR_DEVICE_LOST` from an upload is returned as `DeviceLost`; recording that the device is lost is the
  caller's.
- Destroying it frees every resource, live or retired, bind groups before the descriptor pools; the caller has
  waited for the GPU.

**Acceptance (smoke test, real Vulkan, validation on, `WindowSupport::None`):**
- Creating the device, a 1 KB vertex buffer, writing 36 bytes into it, a shader from the
  test's own Slang module (a vertex and a fragment entry point, `vertexMain` and
  `fragmentMain`, compiled by the build to SPIR-V 1.3), and a pipeline using both entries, then destroying them and the device, sends no `Warning` or `Error` message to the sink.
- `writeBuffer` of 2 KB into the 1 KB buffer returns `InvalidArgument`.
- Creating a 4 × 4 `R8G8B8A8Unorm` texture and a 4 × 4 `R8G8B8A8Srgb` texture, writing 64 bytes
  to each, creating a sampler of each filter and address mode, then destroying them all and the
  device, sends no `Warning` or `Error` message to the sink; a 63-byte `writeTexture` returns
  `InvalidArgument`.
- `attachWindow` returns `Unsupported`.
- After creating a pipeline, `pipelineCacheData()` is not empty. A second device created with those bytes
  sends one `Info` message beginning `pipeline cache: starting from`, and creates the same pipeline with no
  `Warning` or `Error` message. With the last byte changed, a device is still created, and sends one `Info`
  message beginning `pipeline cache: starting empty`.
- `bufferOffsetAlignment()` is a power of two and at most 256. `createBindGroup` returns `InvalidArgument`
  naming the binding for a range of a `Uniform` buffer at offset 1, for one ending past the buffer's end, and
  for a range of a buffer made with only `BufferUsage::Vertex`.
- Of a `Uniform` buffer larger than `maxUniformBufferRange`, a 16-byte range is accepted and the whole buffer
  is refused. This is skipped on a device whose limit is too large to make such a buffer for a test.
- Creating and destroying a render target of each format, with 1 and with 4 samples, sends no `Warning` or
  `Error` message to the sink.
- A pipeline whose `targets` are the swap chain and `R16G16B16A16Float` with 1 and with 4 samples is created and
  destroyed with no `Warning` or `Error` message to the sink.

**Acceptance (window test, real Vulkan, validation on, `WindowSupport::Expected`):**
- With a real `ngen::platform::SdlWindow` of 640 × 480 attached, the device presents 3 frames
  (each clearing the image and drawing the test pipeline); after `SDL_SetWindowSize` to
  800 × 600 and the resulting `onResized`, it presents 3 frames at that size in pixels
  (`swapChainSize()` is 800 × 600 times the window's pixel density); after `onSuspended`, `beginFrame` returns `nullptr`; after `onResumed`
  with the window's handles, it presents 3 more frames. No `Warning` or `Error` message reaches
  the sink. On the desktop test machine, `swapChainTransform()` is `Identity` and
  `swapChainWindowSize()` equals `swapChainSize()` at every size the test presents.
- Each `CommandList` and *Binding state* misuse case, those on textures included, run once on a `FakeDevice` and once on this
  device in a frame of the same recording, sends exactly one `Error` message to each sink, and
  the two messages are equal.
- A frame that records `barrier({SwapChainImage, Undefined, ColorAttachment})`, a `Clear` pass,
  `barrier({SwapChainImage, ColorAttachment, ColorAttachment})` and a `Load` pass that draws the
  test pipeline presents with no `Warning` or `Error` message; so does a frame that records
  `beginRendering` with no barrier first, one that records no pass, and, in a later frame than
  the first, a `Load` pass recorded while the image is `Undefined`.
- Two overlapping triangles drawn with depth test and write, the nearer one second and then
  first, render 3 frames each with no `Warning` or `Error` message to the sink; a resize between
  frames recreates the depth image with no message either.
- A pipeline drawing a quad from 4 vertices and 6 `Uint16` indices with `drawIndexed(6)` renders
  3 frames with no `Warning` or `Error` message to the sink.
- In a frame, `barrier({TestImage{1}, Undefined, ShaderRead})` sends one `Error` message naming
  the test-only target and records no pipeline barrier; a following
  `barrier({SwapChainImage, Undefined, ColorAttachment})` is accepted and records one.
- A pipeline made from the test shader with `BlendMode::Alpha` draws in a `Load` pass after a
  `Clear` pass with no `Warning` or `Error` message.
- `writeTexture` called between `beginFrame` and `endFrame` returns success, and the frame
  presents with no `Warning` or `Error` message.
- A test shader module with a `Frame` group holding a uniform buffer, a `Material` group of a
  texture and a sampler, and an 8-byte push constant draws a textured quad (a `TriangleStrip` of
  4 vertices) in 3 presented frames, and sends no `Warning` or `Error` message. The shader's
  vertex stage reads the uniform buffer and the push constants, its fragment stage samples the
  texture with the sampler, and the test binds and fills all of them before the draw.
- On a device created with `sampleCount` 4, each of these presents 3 frames with no `Warning` or `Error`
  message, before and after a resize: a `Clear` pass; a `Clear` pass with depth followed by a `Load` pass
  with depth; and a pass drawing a pipeline with `alphaToCoverage`. `sampleCount()` is 4, which every
  Vulkan device supports.
- While frame n is recorded, `framesBegun()` is n and `framesFinished()` is n − 1 or n − 2; after a
  `waitIdle()` in that frame, and after a `writeTexture` in it, it is n − 1. After `endFrame` and a
  `waitIdle()` both are n.
- A device drawing a depth-tested triangle into a 256 × 128 texture of 1 and then of 4 samples, with a `Depth`
  texture of its kind, and sampling it in a swap chain pass, presents 3 frames each with no `Warning` or `Error`
  message, before and after a resize. So does one that destroys the `Depth` texture between frames and draws with
  a new one.
- A frame that draws to a texture with a `Depth` one, then destroys both between `endRendering` and `endFrame`,
  and 4 more frames, send no `Warning` or `Error` message. Once those frames have finished and another has begun,
  `framebufferCount()` is what it was before the first.

**Acceptance (a `gpu` test that reads the image back):**
- Two bind groups over two ranges of one uniform buffer, each range holding its own colour, drawn side by
  side, give each half of the image its range's colour within 2 of 255, with no `Warning` or `Error` message.
- A shader whose group holds a uniform buffer, a storage buffer, a texel buffer, an array of 3 textures and a
  sampler, each holding its own known colour, and which picks the array's element by a push constant, draws
  the sum of what it reads within 2 of 255 for each of the three elements, with no `Warning` or `Error`
  message.
- For each `TextureDimension`, a texture whose every layer, slice or face holds its own colour, written with
  one `writeTexture` and sampled by a shader that takes its coordinate from a push constant, draws the colour
  of the layer, slice or face asked for within 2 of 255, with no `Warning` or `Error` message.
  `TextureCubeArray` is skipped where creating it returns `Unsupported`.
- A `Texture2DArray` in a group whose layout says `Texture2D` returns `InvalidArgument` naming the binding, on
  this device and on a `FakeDevice` alike.
- A 1 × 1 `R16G16B16A16Float` texture written with (4, 2, 1, 1), drawn by a shader that samples it and
  multiplies by 0.25, gives (1, 0.5, 0.25, 0.25) within 2 of 255. Drawn by the same shader, a colour render
  target just created gives (0, 0, 0, 0), with 1 and with 4 samples. No `Warning` or `Error` message is sent.
- A pass clearing an `R16G16B16A16Float` texture to (4, 2, 1, 1), then one that samples it and multiplies by
  0.25, gives (1, 0.5, 0.25, 0.25) within 2 of 255, with 1 and with 4 samples. A triangle drawn over the left
  half of a texture is on the left half of the image that samples it, and its top row is the image's top row.
- With two overlapping triangles at depths 0.75 and 0.25 drawn in either order with depth test and write, the
  texture shows the one at 0.75. The `Depth` texture, stored and sampled by a later pass, reads 0.75 where they
  overlap within 2 of 255.
- With a texture of 1 and then of 4 samples, one frame clears it to green, the next draws a red triangle over its
  left half in a pass that loads it, and a third samples it, none recording a `barrier` on it. Its left half is
  red and its right half green within 2 of 255.
- None of the three above sends a `Warning` or `Error` message.

**Acceptance (checked without a device):**
- The uses a texture's states map to are: for a colour one, `ColorAttachment` is `COLOR_ATTACHMENT_OPTIMAL`,
  `COLOR_ATTACHMENT_OUTPUT`, colour attachment read and write; for a `Depth` one, `DepthAttachment` is
  `DEPTH_STENCIL_ATTACHMENT_OPTIMAL`, `EARLY_FRAGMENT_TESTS | LATE_FRAGMENT_TESTS`, depth attachment read and
  write; for either, `ShaderRead` is `SHADER_READ_ONLY_OPTIMAL`, `VERTEX_SHADER | FRAGMENT_SHADER`, shader read.
  For the multisampled image, and for a multisampled `Depth` texture, `ShaderRead` is the same use as the
  attachment state.

## Pending changes

### Image state mappings in their own files  [ready]

**Blocked by:** none
**Milestone:** [Render to texture](../../README.md)

**Brief:** `ImageStateUse` and the four functions that map a `ResourceState` to an image's layout, stages and accesses move from the command
list's files into a header and source of their own. Uploads use them without including the command list. No behaviour changes.

**Changes:**
- **Replace** (DeviceResourcePools, the last acceptance heading, whose one item then ends the new module): "**Acceptance (checked without a
  device):**" with:

  "### Image state mappings  (ngen_rhi_vulkan/source/image_state.h)

  Says how an image is used in each `ResourceState`: the layout, pipeline stages and accesses that moving it into or out of that state names. It
  records nothing and holds no state.

  **Interface:**
  - `struct ImageStateUse { VkImageLayout layout; VkPipelineStageFlags stage; VkAccessFlags access; }`
  - `imageStateUse(ResourceState, bool presents) → ImageStateUse`: the swap chain image's, `presents` being whether the device can present.
  - `depthImageStateUse(ResourceState) → ImageStateUse`: the swap chain's depth image's.
  - `multisampledImageStateUse(ResourceState) → ImageStateUse`: a multisampled colour image's, the swap chain's or a texture's.
  - `textureStateUse(ResourceState, const TextureDescription&) → ImageStateUse`: that of the image a texture of that description is sampled from,
    or of a multisampled `Depth` texture's one image.

  **Requirements:**
  - Each gives the uses *Constraints and key decisions* states for its image.

  **Acceptance (checked without a device):**"

**Read first:** `ngen_rhi_vulkan/source/command_list.{h,cpp}`, `ngen_rhi_vulkan/source/texture.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi_vulkan/source/image_state.h`, `image_state.cpp` | create | code |
| `ngen_rhi_vulkan/source/command_list.h`, `command_list.cpp` | modify | code |
| `ngen_rhi_vulkan/source/texture.cpp` (its include) | modify | code |
| `ngen_rhi_vulkan/tests/choice_tests.cpp` (its includes) | modify | code |
| `ngen_rhi_vulkan/CMakeLists.txt` | modify | config |

**Fixed:** the two paths, and the names, signatures and namespace of what moves. Both created files open with
`// Spec: rhi-vulkan. Behaviour changes go through it.`
**Guardrails:**
- The function bodies and the comments that explain them move as they are.
- `passLoad` stays with the command list: it chooses a pass's load op and maps no image state.

**Done when:**
- *Agent-checkable:* `ImageStateUse` and the four functions are declared only in `image_state.h` and defined only in `image_state.cpp` ·
  `texture.cpp` does not include `command_list.h` · CLAUDE.md's checks pass for the machine in use, existing tests each checking what they
  checked.
- *Human check:* run `example_mesh`, and see that it looks as before and prints nothing.

**Delegation:** Sonnet implementer, light review: internal code moved unchanged, its results held by existing tests.
