# RHI Vulkan backend — Spec

> - **Template:** v1 · **ID:** rhi-vulkan
> - **Status:** built
> - **Blocked by:** [RHI](rhi.md), [Platform](../platform/platform.md)
> - **Background (not needed to build):** Feature: [ngen](../README.md) · Design: [renderer](../../design/renderer.md) · Technical: [renderer](../../technical/renderer.md) · Inputs: none

## Goal

`ngen_rhi_vulkan` implements the RHI's `Device` and `CommandList` on Vulkan. It creates the
instance, device and swap chain from the platform's native window handles, allocates memory
through VMA, keeps the swap chain matching the window across resizes, minimising and
suspension, and reports validation messages through the device's message sink. A device can
also be created with no window, for tests.

## Scope

**In:**
- `VulkanDevice` and its command list, implementing every `Device` and `CommandList` contract.
- Instance, physical device and logical device setup on Vulkan 1.1, with portability (MoltenVK)
  and validation.
- Surface creation from `Win32Handles`, `AndroidHandles` and `AppleHandles`.
- Swap chain creation and recreation.
- VMA for buffer and texture memory. Textures, samplers and immediate texture uploads.
- Bind groups (descriptor sets) and push constants.
- A smoke test on a real device with validation on.

**Out (non-goals):**
- Dynamic rendering and synchronization2: this milestone uses the Vulkan 1.1 path only.
- Compute.
- Descriptor indexing.
- Choosing among several GPUs by any rule beyond the one in *Constraints*.

## Constraints and key decisions

- Every public type is in namespace `ngen::rhi::vulkan`. The one public header is
  `ngen_rhi_vulkan/include/ngen/rhi/vulkan/vulkan_device.h`; Vulkan types appear in no public
  header.
- The CMake target is `ngen_rhi_vulkan`, alias `ngen::rhi_vulkan`, depending on `ngen::rhi`,
  `ngen::platform` and Vulkan. It does not depend on SDL.
- The instance requests API version 1.1. Shaders are SPIR-V 1.3.
- Instance extensions: `VK_KHR_surface` and the one surface extension for the window kind the
  build's platform uses (`VK_KHR_win32_surface`, `VK_KHR_android_surface` or
  `VK_EXT_metal_surface`), only when a window may be attached (see `create`);
  `VK_KHR_portability_enumeration`, with the enumerate-portability flag, whenever the loader
  offers it; `VK_EXT_debug_utils` when validation is on.
- Device extensions: `VK_KHR_swapchain` when a window may be attached, and
  `VK_KHR_portability_subset` whenever the device offers it.
- With validation on, `VK_LAYER_KHRONOS_validation` is enabled and a debug messenger for
  warnings and errors (general, validation and performance types) is created, and also chained
  into instance creation; each message goes to the sink as `Warning` or `Error`.
- A physical device is suitable when it has a graphics queue family, supports Vulkan 1.1, and,
  when a window may be attached, has the swap chain extension and a graphics family that can
  present. A discrete GPU is preferred over
  any other suitable device; otherwise the first suitable device is used.
- The device has one queue, from one family used for both graphics and presentation, chosen at
  `create` because the surface arrives later. With `WindowSupport::Expected` it is the first
  graphics family the platform reports can present: on Windows,
  `vkGetPhysicalDeviceWin32PresentationSupportKHR`; on Android and Apple, any graphics family.
  `attachWindow` and `onResumed` confirm with `vkGetPhysicalDeviceSurfaceSupportKHR`.
- Memory for buffers comes from VMA (VulkanMemoryAllocator, fetched with `FetchContent`, pinned
  to tag `v3.3.0`), host-visible and coherent.
- A texture is a `VK_IMAGE_TYPE_2D` image with one mip level and one layer, optimal tiling,
  usage `SAMPLED | TRANSFER_DST`, in device-local memory from VMA, with one image view.
  `R8G8B8A8Unorm` is `VK_FORMAT_R8G8B8A8_UNORM` and `R8G8B8A8Srgb` is
  `VK_FORMAT_R8G8B8A8_SRGB`; both are mandatory sampled formats, so no format check is made.
  Between uploads a texture is in `SHADER_READ_ONLY_OPTIMAL`.
- **Uploads:** the device has its own upload command pool, command buffer and fence, apart from
  the frame slots. `createTexture` records `UNDEFINED → TRANSFER_DST_OPTIMAL`,
  `vkCmdClearColorImage` to zero, then `TRANSFER_DST_OPTIMAL → SHADER_READ_ONLY_OPTIMAL`.
  `writeTexture` first waits for every submitted frame, then copies the pixels into a staging
  buffer (host-visible, from VMA), and records `SHADER_READ_ONLY_OPTIMAL → TRANSFER_DST_OPTIMAL`
  (vertex and fragment shader read → transfer write), `vkCmdCopyBufferToImage`, and
  `TRANSFER_DST_OPTIMAL → SHADER_READ_ONLY_OPTIMAL` (transfer write → vertex and fragment shader
  read), because every binding is visible to the vertex stage too. Each submits to the device's
  one queue, waits on the upload fence, and frees the staging buffer before returning. A frame
  being recorded is not submitted yet, so the upload's submit comes first on the queue.
- A sampler uses the description's filters and address modes for U and V (W is clamp to edge),
  nearest mipmap mode, and no anisotropy or compare.
- Buffers, pipelines, textures, samplers and bind groups are each held in a `RetiringPool`, so a
  destroyed one is freed by the same rule.
- The command list checks every command with the RHI's `CommandState`; the `LoadOp` of a pass is
  chosen from the states `checkBeginRendering`'s transitions start from.
- `Opaque` disables blending on the colour attachment; `Alpha` enables it with colour factors
  `SRC_ALPHA`, `ONE_MINUS_SRC_ALPHA` and alpha factors `ONE`, `ONE_MINUS_SRC_ALPHA`, both with
  `ADD`. All four channels are written.
- Each `BindingSlot` is that descriptor set number. `UniformBuffer` is
  `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER`, `SampledTexture` is `SAMPLED_IMAGE` (layout
  `SHADER_READ_ONLY_OPTIMAL`), `Sampler` is `SAMPLER`; stages are vertex and fragment.
- A `VkDescriptorSetLayout` is made once per distinct `BindGroupLayout` and cached for the
  device's life; an empty layout is a set layout with no bindings. A pipeline's
  `VkPipelineLayout` has all three set layouts, empty ones included, so set numbers match
  `BindingSlot` whichever slots a pipeline uses, and one push-constant range of
  `pushConstantSize` bytes when that is above 0.
- A bind group's set is allocated from descriptor pools created with
  `FREE_DESCRIPTOR_SET_BIT`, each holding 256 sets and 256 descriptors of each kind. When
  allocation returns `VK_ERROR_OUT_OF_POOL_MEMORY` or `VK_ERROR_FRAGMENTED_POOL`, a new pool is
  added and the allocation tried once more. A destroyed group is retired, and its set freed to
  its pool, by the same rule as buffers: only after every frame begun before its `destroy` has
  finished.
- A uniform buffer entry covers the whole buffer, so `createBindGroup` returns
  `InvalidArgument` naming the binding for a buffer larger than the device's
  `maxUniformBufferRange`.
- Each frame slot has a command pool and buffer, an image-available semaphore and an in-flight
  fence; each swap chain image has its own render-finished semaphore.
- Rendering uses a `VkRenderPass` per distinct (colour format, colour `LoadOp`, `StoreOp`, and
  none or the depth `LoadOp` and `StoreOp`), created on first use and cached. A pass with depth
  uses the depth format as its second attachment, starting and ending in
  `DEPTH_STENCIL_ATTACHMENT_OPTIMAL` (the depth-only layouts are Vulkan 1.2). Each swap chain
  image has a colour-only framebuffer and a colour-and-depth framebuffer, both rebuilt at
  recreation.
- The depth format is the first of `D32_SFLOAT`, `X8_D24_UNORM_PACK32` and `D16_UNORM` the
  physical device supports as an optimal-tiling depth attachment; a device supporting none fails
  creation with `Unsupported`.
- The depth image is a device-local VMA image with `DEPTH_STENCIL_ATTACHMENT` usage and a
  depth-aspect view, made at `swapChainSize()` with the swap chain and destroyed with it
  (recreation, a 0-sized window, `onSuspended`).
- **Pipeline variants:** a pipeline handle holds one `VkPipeline` per colour format it has been
  used with, each created against a render pass of that format with load `Clear` and store
  `Store` (compatible with every cached pass of that format). The pipeline keeps its own copy of
  its shaders' bytecode and entry points, so destroying a shader handle never affects a pipeline
  made from it. `createPipeline` creates the variant for the swap chain's current format, or for
  `B8G8R8A8_UNORM` when there is no swap chain; after a recreation changes the format, binding a
  pipeline creates the new format's variant if it has none, and its handle stays valid. A
  variant for a pipeline that uses depth is created against a pass with depth; one that does
  not, against a pass without. `DepthState` maps to the pipeline's depth test, write and compare
  op.
- Primitive restart is enabled for `TriangleStrip` pipelines and disabled for list topologies:
  Metal cannot disable it (MoltenVK warns when asked to), and core Vulkan forbids it on lists.
- A buffer with `BufferUsage::Index` is created with `VK_BUFFER_USAGE_INDEX_BUFFER_BIT`.
  `bindIndexBuffer` is `vkCmdBindIndexBuffer` with `VK_INDEX_TYPE_UINT16` or
  `VK_INDEX_TYPE_UINT32`, and `drawIndexed` is `vkCmdDrawIndexed`.
- Viewport and scissor are dynamic pipeline state. Every `beginRendering` sets both to the full
  target image, so a `setViewport` or `setScissor` lasts until the end of its pass; one made
  outside a pass is recorded and overridden by the next `beginRendering`.
- A `Load` pass while the swap chain image's tracked state is `Undefined` uses the `DontCare`
  pass, because its contents are undefined; the image keeps no record of being rendered across
  frames. A `Load` depth target while the depth image's tracked state is `Undefined` likewise
  uses the `DontCare` pass.
- Every render pass starts and ends with its image in `COLOR_ATTACHMENT_OPTIMAL`. A pass whose
  load is `Load` keeps the image's contents, and any other load discards them. The image's
  layout changes only through barriers: those `barrier` records, the one `beginRendering` makes
  for itself, and `endFrame`'s transition. Each render pass keeps a subpass dependency from
  `VK_SUBPASS_EXTERNAL`, so a pass that follows another with no barrier between them is still
  ordered after it.
- Each barrier is one `vkCmdPipelineBarrier` with one image barrier, mapping each state to a
  layout, a stage and an access mask: `Undefined` → `UNDEFINED`, `COLOR_ATTACHMENT_OUTPUT`,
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
- A `barrier` on a `TestImage` records nothing and sends an `Error` message naming the
  test-only target.
- `VulkanDevice` and its command list are `final` and derive directly from `ngen::rhi::Device`
  and `ngen::rhi::CommandList`.
- The swap chain prefers `B8G8R8A8_UNORM` with sRGB non-linear colour space, else the first
  offered format; it prefers `FIFO` presentation (always available, so frame pacing follows the
  display). It applies the surface's current transform (`currentTransform`), and reports it
  through `swapChainTransform()`. The image extent is in native orientation: the
  window-orientation extent (the surface's `currentExtent`, or the window size when that is
  undefined) with width and height exchanged when the transform is a 90° or 270° rotation, by the
  RHI's `rotateSize`; when `currentExtent` is undefined, that native-orientation extent is then
  clamped to the surface's limits, because Vulkan checks the image extent against them. A defined
  `currentExtent` is taken as window orientation. Composite alpha is opaque when the surface
  supports it, else the first mode it offers.
- `VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR` maps to `Identity`, `ROTATE_90` to `Rotate90`,
  `ROTATE_180` to `Rotate180` and `ROTATE_270` to `Rotate270`; any other (mirrored) transform is
  applied as reported and maps to `Identity`.
- Vulkan results map to `ngen::ErrorCode`: incompatible driver, a missing layer, extension or
  feature, and an unsupported format are `Unsupported`; out-of-memory results are
  `OutOfMemory`; device and surface loss are `DeviceLost` and `SurfaceLost`; any other failure is
  `Internal`.
- ngen prints nothing itself; everything is reported through the message sink or returned.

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
- `create` with validation requested when `VK_LAYER_KHRONOS_validation` is not installed returns
  `Unsupported`, saying the layer is missing.
- `create` with no suitable physical device returns `Unsupported`, saying why devices were
  rejected. `create` with `WindowSupport::Expected` on a platform with no surface extension
  returns `Unsupported`.
- `createShader` with bytecode that is not SPIR-V (a size not a multiple of 4, or no SPIR-V
  magic number) returns `InvalidArgument`. Destroying a shader frees it at once.
- A pipeline with `PolygonMode::Line` enables `fillModeNonSolid` where the device has it, and
  returns `Unsupported` where it does not.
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
- While the window size is 0 in either dimension, no swap chain exists and `beginFrame` returns
  `nullptr`; the first non-zero size recreates it.
- `onSuspended` waits for the GPU, then destroys the swap chain and the surface; `onResumed`
  creates a new surface from the handles given (replacing any that remains) and a new swap
  chain. `onSuspended` while a frame is being recorded takes effect once `endFrame` has
  submitted; `onResumed` while recording sends an `Error` message and returns
  `InvalidArgument`.
- **Device loss:** `VK_ERROR_DEVICE_LOST` from any Vulkan call on the frame path (fence wait,
  acquire, submit, present) is returned as `DeviceLost`, and every later `beginFrame` returns
  `DeviceLost`. `VK_ERROR_DEVICE_LOST` during a texture upload is returned as `DeviceLost` too,
  and the device is then treated as lost.
- **Surface loss:** `VK_ERROR_SURFACE_LOST_KHR` from acquire or present destroys the swap chain
  and surface (after the GPU finishes its frames in flight) and is returned as `SurfaceLost`;
  `beginFrame` then returns `nullptr` until `onResumed` succeeds.
- The destructor waits for the GPU and destroys everything it created, including retired
  resources, in reverse order of creation, with no validation messages.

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

**Acceptance (window test, real Vulkan, validation on, `WindowSupport::Expected`):**
- With a real `ngen::platform::SdlWindow` of 640 × 480 attached, the device presents 3 frames
  (each clearing the image and drawing the test pipeline); after `SDL_SetWindowSize` to
  800 × 600 and the resulting `onResized`, it presents 3 frames at 800 × 600
  (`swapChainSize()`); after `onSuspended`, `beginFrame` returns `nullptr`; after `onResumed`
  with the window's handles, it presents 3 more frames. No `Warning` or `Error` message reaches
  the sink. On the desktop test machine, `swapChainTransform()` is `Identity` and
  `swapChainWindowSize()` equals `swapChainSize()` at every size the test presents.
- Each `CommandList` and *Binding state* misuse case, run once on a `FakeDevice` and once on this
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

## Pending changes

### Declared-order device teardown  [ready]

**Blocked by:** none
**Milestone:** [One RHI contract](../README.md)

**Brief:** `DeviceImpl` declares the members that own its resources in the order they are created, so their
destructors release them in reverse order of creation by themselves. Its destructor keeps only the steps no
member does: waiting for the GPU, and destroying the command list, the swap chain with its surface, and the
frame slots, which are raw Vulkan handles.

**Changes:**
- **Replace** (Constraints and key decisions, the destructor): "The destructor waits for the GPU and destroys
  everything it created, including retired resources, in reverse order of creation, with no validation
  messages." with "The destructor waits for the GPU, then destroys the command list, the swap chain and
  surface, and the frame slots; the members that own the rest (the resource pools with their retired
  resources, the uploader, the descriptor pools, the set-layout and render-pass caches, and the context) are
  declared in the order they are created, so they release them in reverse order of creation. No validation
  message is sent."

**Read first:** ngen_rhi_vulkan/source/device_impl.h (the member list), ngen_rhi_vulkan/source/device_impl.cpp
(`DeviceImpl::~DeviceImpl`, `create`, `destroyFrameSlots`, `destroySwapChainAndSurface`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_rhi_vulkan/source/device_impl.h `DeviceImpl` members | modify | code |
| ngen_rhi_vulkan/source/device_impl.cpp `DeviceImpl::~DeviceImpl` | modify | code |

**Fixed:** the destructor body is `waitForGpu`, then `commandList_.reset()`, `destroySwapChainAndSurface()`
and `destroyFrameSlots()`; it clears and resets no other member.
**Free:** the exact member order, as long as each owner is declared after everything it needs at its
destruction (the bind groups after the descriptor pools, every resource pool and the uploader after the
context), and the comments.
**Guardrails:** a member's destructor runs after the destructor body, so anything the body destroys is gone
before the members' own teardown; the members' order alone decides the rest.

**Done when:**
- *Agent-checkable:* tests and build pass, existing ones each checking what they checked, among them the
  `gpu` tests that destroy a device holding live and retired resources and expect no `Warning` or `Error`
  message · `~DeviceImpl` calls no member's `clear()` or `reset()` other than `commandList_.reset()`.
- *Human check:* none; the `gpu` destructor tests and the milestone check prove it.

**Delegation:** Sonnet implementer, full review. Device lifetime ordering, where a wrong order shows only as a
validation message.

