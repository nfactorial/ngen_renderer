# RHI — Spec

> - **Template:** v1 · **ID:** rhi
> - **Status:** built
> - **Blocked by:** [RHI handles](handles/handles.md), [RHI descriptions](descriptions/descriptions.md), [RHI barriers](barriers/barriers.md), [RHI binding state](binding_state/binding_state.md), [Platform](../../platform/platform.md)
> - **Background (not needed to build):** Feature: [RHI](README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

`ngen_rhi` is ngen's rendering hardware interface: a backend-neutral API for creating GPU
resources, recording draw commands and presenting frames. Code above it sees only its own
types, never a graphics API's. This spec is its contract: the abstract `Device` a graphics
backend implements, and the abstract `CommandList` it records a frame with. The handles,
descriptions, barrier model and binding rules the contract is written in are its parts.

## Scope

**In:**
- The abstract `Device`: resources, frames in flight, a swap chain for one window, and its
  surface events.
- The abstract `CommandList`: rendering to the swap chain image, binding, drawing and barriers.
- The device's message sink, through which every backend reports diagnostics.
- The library's own rules: target, namespace, errors, threading, deferred destruction.

**Out (non-goals):**
- Compute. Uploads recorded inside a frame.
- Recording on more than one thread.
- Choosing which backend to create: the application constructs the backend it wants.

## Constraints and key decisions

- No graphics API type or header appears in `ngen_rhi`'s public headers.
- Every public type is in namespace `ngen::rhi`. Public headers live under
  `ngen_rhi/include/ngen/rhi/` and are included as `<ngen/rhi/…>`.
- The CMake target is `ngen_rhi`, with the alias `ngen::rhi`; it depends on `ngen::platform` for
  `ngen::Error`, `NativeWindow` and `PixelSize`.
- Functions that can fail return `std::expected<T, ngen::Error>` (or `std::expected<void, ngen::Error>`),
  marked `[[nodiscard]]`. No exceptions.
- All rendering happens on the thread that created the device. The API holds no global or
  static mutable state, so devices are independent of each other.
- The test target is `ngen_rhi_tests`.
- Up to `kMaxFramesInFlight = 2` frames are recorded or executing at once.
- A resource is destroyed only once no frame in flight uses it: `destroy` retires the handle at
  once and frees the resource after every frame begun before the call has finished. Destruction
  counts frames, not calls: a resource destroyed while no frame is in flight is freed by the next
  `beginFrame`. A shader may be freed at once, because no frame uses its bytecode.
- ngen prints nothing when all is well. Diagnostics (validation warnings and errors, misuse such
  as a stale handle) go to the device's message sink, which by default writes errors and
  warnings to `stderr`.

## Modules and interfaces

### Device  (ngen_rhi/include/ngen/rhi/device.h)

The abstract interface a backend implements: creating and destroying resources, and running
frames that end by presenting to the swap chain.

**Interface:**
- `enum class Severity { Info, Warning, Error }`
- `using MessageSink = std::function<void(Severity, std::string_view)>`
- `struct DeviceDescription { std::string applicationName; bool enableValidation = false; MessageSink messageSink; }`:
  an empty `messageSink` means the default (warnings and errors to `stderr`, info dropped).
- `MessageSink makeDefaultMessageSink()`: that default sink.
- `class Device` (abstract):
  - `std::expected<BufferHandle, ngen::Error> createBuffer(const BufferDescription&)`
  - `std::expected<void, ngen::Error> writeBuffer(BufferHandle, uint64_t offset, std::span<const std::byte>)`:
    copies into the buffer at once; the caller must not write a range a frame in flight is reading.
  - `std::expected<ShaderHandle, ngen::Error> createShader(const ShaderDescription&)`
  - `std::expected<PipelineHandle, ngen::Error> createPipeline(const GraphicsPipelineDescription&)`
  - `std::expected<TextureHandle, ngen::Error> createTexture(const TextureDescription&)`: the
    texture starts as transparent black (every byte 0), ready to be sampled.
  - `std::expected<void, ngen::Error> writeTexture(TextureHandle, std::span<const std::byte> pixels)`:
    replaces the whole texture's pixels. It waits until the GPU has finished every submitted
    frame, then copies, and returns once the texture holds the new pixels. It may be called
    whether or not a frame is being recorded; a frame being recorded that samples the texture
    sees the new pixels.
  - `std::expected<SamplerHandle, ngen::Error> createSampler(const SamplerDescription&)`
  - `std::expected<BindGroupHandle, ngen::Error> createBindGroup(const BindGroupDescription&)`
  - `void destroy(BufferHandle)`, `void destroy(ShaderHandle)`, `void destroy(PipelineHandle)`,
    `void destroy(TextureHandle)`, `void destroy(SamplerHandle)`, `void destroy(BindGroupHandle)`:
    retire the handle (see *Constraints*); a null or stale handle is ignored.
  - `std::expected<void, ngen::Error> attachWindow(const ngen::platform::NativeWindow&, ngen::platform::PixelSize)`:
    creates the swap chain; a device holds at most one, and a second call returns
    `InvalidArgument`.
  - `void onResized(ngen::platform::PixelSize)`, `void onSuspended()`,
    `std::expected<void, ngen::Error> onResumed(const ngen::platform::NativeWindow&, ngen::platform::PixelSize)`:
    the application forwards the window's events. With no window attached, `onResized` and
    `onSuspended` are ignored and `onResumed` returns `InvalidArgument`.
  - `std::expected<CommandList*, ngen::Error> beginFrame()`: waits until a frame slot is free and
    returns its command list, recording; `nullptr` (no error) when there is nothing to present to:
    no window attached, suspended, a 0-sized window or a lost surface. The command list is valid until `endFrame`.
  - `std::expected<void, ngen::Error> endFrame()`: ends recording, submits, and presents. Called
    only after a `beginFrame` that returned a command list.
  - `ngen::platform::PixelSize swapChainSize() const`: the size of the images being presented,
    in the display's native orientation; viewports and scissors are in these image pixels;
    `{0, 0}` with no swap chain, which is the case while suspended, or once a window size of 0 in
    either dimension has applied (after `onResized`, at the next `beginFrame`).
  - `SurfaceTransform swapChainTransform() const`: the swap chain's transform; `Identity` with
    no swap chain.
  - `ngen::platform::PixelSize swapChainWindowSize() const`: the swap chain's size in window
    orientation: `swapChainSize()` with width and height exchanged when the transform is
    `Rotate90` or `Rotate270`, else equal to it; `{0, 0}` with no swap chain.
  - `DepthFormat depthFormat() const`: the format of the depth image, chosen when the device is
    created and fixed for its life.
  - `void waitIdle()`: blocks until the GPU has finished all submitted work.
  - `virtual ~Device()`: waits for the GPU, then frees every resource still alive. A `Device` is
    not copyable.

**Requirements:**
- Creating from a description that breaks a requirement of the RHI descriptions returns `InvalidArgument`
  naming the field.
- `createPipeline` naming a null or stale shader returns `InvalidArgument`.
- `writeBuffer` past the end of the buffer, or to a stale handle, returns `InvalidArgument`.
- `writeTexture` whose `pixels` size is not `width × height × 4`, or to a null or stale handle,
  returns `InvalidArgument` and changes nothing.
- `createBindGroup` returns `InvalidArgument` naming the binding when an entry names a null or
  stale handle, or a `UniformBuffer` buffer lacks `BufferUsage::Uniform`.
- `createBindGroup` may be called while a frame is being recorded, and the group may be bound
  later in that frame.
- A bind group keeps the handles it was made from. Destroying one of those resources leaves the
  group alive; binding the group afterwards is misuse (see *CommandList*).
- `beginFrame` while a frame is being recorded, or `endFrame` without one, reports an `Error`
  message to the sink and returns `InvalidArgument`.
- After `onResized`, the next `beginFrame` presents at the new size (the resize applies there); after `onSuspended`,
  `beginFrame` returns `nullptr` until `onResumed` succeeds.
- `onSuspended` while a frame is being recorded takes effect once `endFrame` has ended that frame, so
  the frame's command list and the swap chain's sizes and transform stay as they are until then.
  `onResumed` while a frame is being recorded sends an `Error` message to the sink, returns
  `InvalidArgument` and changes nothing.
- A destroyed resource other than a shader stays alive while a frame begun before `destroy` has not finished; it is
  freed by the first `beginFrame` (or the destructor) after that frame finishes, whether or not
  that `beginFrame` returns a command list.
- `swapChainTransform()` and `swapChainWindowSize()` change only when the swap chain is created,
  recreated or destroyed, and a `CommandList` from `beginFrame` records for the values they return during
  that frame.
- While a swap chain exists, the device owns one depth image of `swapChainSize()`, created,
  recreated and destroyed with the swap chain. It is the only depth image, used by every frame.

### CommandList  (ngen_rhi/include/ngen/rhi/command_list.h)

The abstract recorder for one frame's commands.

**Interface:**
- `void beginRendering(const ColorTarget&, const DepthTarget* depth = nullptr)`: starts
  rendering to this frame's swap chain image, and with `depth` to the depth image too, with the
  full image as render area. The pass *has depth* when `depth` is given.
- `void endRendering()`
- `void setViewport(float x, float y, float width, float height, float minDepth = 0, float maxDepth = 1)`
- `void setScissor(int32_t x, int32_t y, uint32_t width, uint32_t height)`
- `void bindPipeline(PipelineHandle)`
- `void bindVertexBuffer(uint32_t binding, BufferHandle, uint64_t offset = 0)`
- `void bindGroup(BindingSlot, BindGroupHandle)`: binds the group at that slot for the draws that
  follow in the pass.
- `void pushConstants(std::span<const std::byte> data)`: sets the push constants from offset 0
  for the draws that follow in the pass.
- `void draw(uint32_t vertexCount, uint32_t instanceCount = 1, uint32_t firstVertex = 0, uint32_t firstInstance = 0)`
- `void bindIndexBuffer(BufferHandle, IndexType, uint64_t offset = 0)`: the index buffer for the
  indexed draws that follow in the pass.
- `void drawIndexed(uint32_t indexCount, uint32_t instanceCount = 1, uint32_t firstIndex = 0, int32_t vertexOffset = 0, uint32_t firstInstance = 0)`:
  draws `indexCount` vertices whose numbers are the bound indices from `firstIndex`, each plus
  `vertexOffset`.
- `void barrier(const Barrier&)`: makes every earlier use of the target in `before` finish
  before any later use in `after`, and changes its state to `after`. A barrier whose `before`
  and `after` are both `ColorAttachment` orders one pass's colour writes before the next's.

**Requirements:**
- Misuse skips the command and sends an `Error` message to the sink:
  - any command called after `endFrame` (reported as called after `endFrame`, nothing else);
  - `draw`, `bindPipeline`, `bindVertexBuffer`, `bindGroup` or `pushConstants` outside
    `beginRendering`…`endRendering`;
  - `beginRendering` while rendering, or `endRendering` while not rendering;
  - `setScissor` with a negative x or y;
  - the vertex-buffer misuse of the RHI binding state: `bindVertexBuffer`'s usage, offset and binding,
    and `draw` or `drawIndexed` with no pipeline bound or with a binding the pipeline reads
    unbound; `draw` or `drawIndexed` reading past the end of a bound vertex buffer or the index
    buffer, as the binding state states;
  - `bindIndexBuffer` or `drawIndexed` outside `beginRendering`…`endRendering`; `bindIndexBuffer`
    with a buffer lacking `BufferUsage::Index`, or an offset at or past the buffer's size or not a
    multiple of the index size; `drawIndexed` with no index buffer bound in the pass;
  - the binding misuse of the RHI binding state, including a `bindPipeline` whose depth use
    does not match the pass's, and the draws refused after it;
  - `beginRendering` with a `clearDepth` that is not finite or is outside 0 to 1;
  - `barrier` inside `beginRendering`…`endRendering`; `barrier` whose `before` is not the
    target's tracked state (the message names both states); `barrier` with `after` of
    `Undefined`; `barrier` with a `before` or `after` its target never takes, as the
    RHI barriers state;
  - `barrier` on a `TestImage` (reported as a test-only target, nothing else), because a
    device has no image behind it. It is rejected before any state tracking, so the swap chain
    image's tracked state is unchanged by it.
- The command list tracks the state of the swap chain image and of the depth image. Each is
  `Undefined` at `beginFrame`, and each `barrier` on it leaves it in `after`.
- `beginRendering` on an image that is not in `ColorAttachment` first moves it there from its
  tracked state, as a barrier would. `beginRendering` with a depth target likewise moves the
  depth image to `DepthAttachment`, after the colour image's transition. A `beginRendering` that
  fails makes neither transition, and `endFrame` leaves the depth image as it is.
- `endFrame` moves the image from its tracked state to `Present`, unless it is already there.
- `setViewport` and `setScissor` may be called anywhere in a frame.
- `endFrame` with rendering still open sends an `Error` message and still submits.
- A null or stale handle passed to a command skips that command and sends an `Error` message
  naming it.
- In a GPU backend, each `beginRendering` sets the viewport and scissor to the full target
  image; a `setViewport` or `setScissor` lasts until the end of its pass.
- `bindGroup` and `pushConstants` are recorded only with a pipeline bound in that pass. A
  pipeline stays bound for the rest of the frame, but each `beginRendering` clears the bound
  groups, push constants and index buffer, and each `bindPipeline` clears the bound groups and
  push constants.

## Pending changes

### Multisampling and alpha-to-coverage  [ready]

**Blocked by:** [RHI descriptions](descriptions/descriptions.md), [RHI fake device](../rhi_fake.md), [RHI Vulkan backend](../rhi_vulkan/rhi_vulkan.md), [RHI Vulkan context](../rhi_vulkan/context/context.md), [RHI Vulkan swap chain](../rhi_vulkan/swap_chain/swap_chain.md), [RHI Vulkan rendering](../rhi_vulkan/rendering/rendering.md)
**Milestone:** [Material pipelines](../../README.md)

**Brief:** A device can render with several samples per pixel. The count is asked for when the device
is created, 1 by default, and applies to everything drawn to the swap chain image. The backend owns the multisampled
images and resolves each pass into the swap chain image, so code that records passes, barriers and
load ops stays as it is. A pipeline can turn its fragment's alpha into sample coverage.

**Changes:**
- **Replace** (Device, Interface): "`struct DeviceDescription { std::string applicationName; bool enableValidation = false; MessageSink messageSink; }`:"
  with "`struct DeviceDescription { std::string applicationName; bool enableValidation = false; MessageSink messageSink; uint32_t sampleCount = 1; }`:
  `sampleCount` is the samples per pixel asked for when rendering to the swap chain image, 1, 2, 4 or 8;"
- **Add** (Device, Interface, after the item beginning "`DepthFormat depthFormat() const`"):
  "- `uint32_t sampleCount() const`: the samples per pixel the swap chain image is rendered with, chosen when the
  device is created and fixed for its life: the largest count the GPU supports that is not above the one
  asked for."
- **Add** (Device, Requirements, after the item beginning "While a swap chain exists, the device owns one
  depth image"): "- With a `sampleCount()` above 1, the device also owns one multisampled colour image of
  the swap chain's size, and its depth image has the same sample count. A pass renders to the
  multisampled image; its load and store ops apply to that image, and a pass whose `store` is `Store`
  also resolves it into the swap chain image when the pass ends. The barrier target `SwapChainImage`
  names the two together, so commands and tracked states are the same at every sample count."
- **Replace** (RHI descriptions › Descriptions, Interface): "BlendMode blend = Opaque; std::array<BindGroupLayout, kBindingSlotCount> groups;"
  with "BlendMode blend = Opaque; bool alphaToCoverage = false; std::array<BindGroupLayout, kBindingSlotCount> groups;"
- **Add** (RHI descriptions › Descriptions, Requirements, after the item beginning "`Opaque` writes the
  fragment's colour"): "- With `alphaToCoverage`, the fragment's alpha is the share of the pixel's samples
  it covers. Where the target has one sample per pixel it has no effect."
- **Add** (RHI fake device › FakeDevice, Interface, after the item "`depthFormat()` is `D32Float`."):
  "- `sampleCount()` is the description's `sampleCount`, as given."
- **Replace** (RHI Vulkan context › VulkanContext, Interface): "`static create(applicationName, enableValidation, windowExpected, MessageSink, validationLayer = VK_LAYER_KHRONOS_validation)"
  with "`static create(applicationName, enableValidation, windowExpected, MessageSink, sampleCount = 1, validationLayer = VK_LAYER_KHRONOS_validation)"
- **Replace** (RHI Vulkan context › VulkanContext, Interface): "limits, whether a window is expected, the depth format and whether"
  with "limits, whether a window is expected, the depth format, the sample count and whether"
- **Add** (RHI Vulkan context › Constraints, after the item beginning "The depth format is the first of"):
  "- The sample count is the largest that is not above the one asked for and is in both
  `framebufferColorSampleCounts` and `framebufferDepthSampleCounts`, fixed for the context's life."
- **Add** (RHI Vulkan context › Device selection, Interface): "- `chooseSampleCount(requested, supported) → uint32_t`:
  the largest count in `supported` (a `VkSampleCountFlags`) that is not above `requested`; 1 when there is
  none."
- **Add** (RHI Vulkan context › Device selection, Acceptance): "- With 1 and 4 supported, 8 and 4 choose 4,
  and 2 and 1 choose 1."
- **Add** (RHI Vulkan swap chain › SwapChain, Requirements, at the end): "- With a context sample count above
  1, the depth image has that count, and the swap chain owns one multisampled colour image of its format
  and extent: device-local, from VMA, with `COLOR_ATTACHMENT` usage and a view, made and destroyed with
  it. Each framebuffer's attachments are then the multisampled image, the depth image when it has depth,
  and the swap chain image last. `multisampledImage()` gives the image, null with one sample."
- **Replace** (RHI Vulkan rendering › RenderPassCache, Interface): "- `RenderPassCache(VkDevice, VkFormat depthFormat)`"
  with "- `RenderPassCache(VkDevice, VkFormat depthFormat, uint32_t sampleCount)`, and `sampleCount()`: the
  samples of every pass it makes."
- **Add** (RHI Vulkan rendering › RenderPassCache, Requirements, at the end): "- With a sample count above 1,
  the colour and depth attachments have that count, and the subpass resolves the colour into a last,
  single-sampled attachment of the same format, whose load op is `DONT_CARE`, whose store op is the
  pass's colour store op, and whose layout is `COLOR_ATTACHMENT_OPTIMAL` throughout."
- **Add** (RHI Vulkan rendering › Pipeline, Requirements, after the item beginning "`DepthState` maps to"):
  "- Each variant has the cache's sample count. `alphaToCoverage` enables alpha-to-coverage when that count
  is above 1, and is left off otherwise."
- **Add** (RHI Vulkan backend › VulkanDevice, Requirements, after the item beginning "`create` returns the
  context's creation errors"): "- `create` with a `sampleCount` other than 1, 2, 4 or 8 returns
  `InvalidArgument` naming it."
- **Add** (RHI Vulkan backend › Constraints, after the item beginning "Each barrier is one
  `vkCmdPipelineBarrier`"): "- With more than one sample, a transition of the swap chain image carries a
  second image barrier in the same call, for the multisampled colour image. There `Undefined` maps to
  `UNDEFINED`, `COLOR_ATTACHMENT_OUTPUT`, colour attachment write, because one multisampled image serves
  every frame in flight; `ColorAttachment` and `Present` both map to `COLOR_ATTACHMENT_OPTIMAL`,
  `COLOR_ATTACHMENT_OUTPUT`, colour attachment read and write, because it is never presented."
- **Add** (RHI Vulkan backend › VulkanDevice, window-test Acceptance, at the end): "- On a device created with
  `sampleCount` 4, each of these presents 3 frames with no `Warning` or `Error` message, before and after a
  resize: a `Clear` pass; a `Clear` pass with depth followed by a `Load` pass with depth; and a pass drawing
  a pipeline with `alphaToCoverage`. `sampleCount()` is 4, which every Vulkan device supports."

**Read first:** `ngen_rhi_vulkan/source/render_pass_cache.cpp`, `swap_chain.cpp` (`create`,
`createDepthImage`), `command_list.cpp` (`transition`, `beginRendering`), `pipeline.cpp`
(`Pipeline::variant`), `vulkan_context.cpp` (`selectPhysicalDevice`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/device.h` `DeviceDescription`, `Device::sampleCount` | modify | code |
| `ngen_rhi/include/ngen/rhi/descriptions.h` `GraphicsPipelineDescription` | modify | code |
| `ngen_rhi/include/ngen/rhi/fake_device.h`, `ngen_rhi/source/fake_device.cpp`, `ngen_rhi/tests/fake_device_tests.cpp` | modify | code |
| `ngen_rhi_vulkan/include/ngen/rhi/vulkan/vulkan_device.h`, `source/vulkan_device.cpp`, `source/device_impl.h`, `source/device_impl.cpp` | modify | code |
| `ngen_rhi_vulkan/source/vulkan_context.*`, `device_selection.*`, `render_pass_cache.*`, `swap_chain.*`, `command_list.*`, `pipeline.*` | modify | code |
| `ngen_rhi_vulkan/tests/` (choice, smoke and window tests) | modify | code |
| `ngen_renderer/tests/forwarding_device.h` `ForwardingDevice` (forwards `sampleCount`) | modify | code |

**Fixed:** the public names above.
**Free:** private helpers, how the multisampled image reaches the command list, and the tests.
**Guardrails:**
- With one sample, the render passes, framebuffers, images and barriers are exactly those made without
  this change.
- A `Load` pass loads the multisampled image, never the resolved one.
- Clear values are indexed by attachment: colour 0, depth 1, and none for the resolve attachment.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · CLAUDE.md's checks
  pass for the machine in use, and the Android APK builds, existing tests each checking what they
  checked.
- *Human check:* run `example_mesh`, `example_sprites` and `example_triangle`: each looks as it did,
  since they use one sample. The milestone's example shows multisampling itself.

**Delegation:** deep implementer, full review: it crosses every part of the Vulkan backend, and
synchronisation mistakes there show only on some GPUs.

### Pipeline cache  [ready]

**Blocked by:** [RHI fake device](../rhi_fake.md), [RHI Vulkan backend](../rhi_vulkan/rhi_vulkan.md), [RHI Vulkan rendering](../rhi_vulkan/rendering/rendering.md)
**Milestone:** [Material pipelines](../../README.md)

**Brief:** A device can start from the pipelines an earlier run compiled. It gives its pipeline cache as
bytes, and takes such bytes when it is created. The application saves and loads them, because ngen
reads and writes no file. Bytes from another GPU, another driver or a damaged file are never an error:
the device starts with an empty cache and says so.

**Changes:**
- **Add** (Device, Interface, after the item beginning "`struct DeviceDescription {`"):
  "- `DeviceDescription` also has `std::vector<std::byte> pipelineCache`: what an earlier device's
  `pipelineCacheData()` returned, or empty to start with an empty cache."
- **Add** (Device, Interface, before the item beginning "`void waitIdle()`"):
  "- `std::expected<std::vector<std::byte>, ngen::Error> pipelineCacheData() const`: the device's pipeline
  cache, for a later device's `DeviceDescription`. The bytes are opaque, and are used only by a device
  on the same GPU and driver."
- **Add** (Device, Requirements, at the end): "- A device given `pipelineCache` bytes it cannot use is
  created with an empty cache, and sends one `Info` message saying why. A device that uses them sends one
  `Info` message giving their size. One given none sends neither."
- **Add** (RHI fake device › FakeDevice, Interface, after the item "`depthFormat()` is `D32Float`."):
  "- `pipelineCacheData()` returns the description's `pipelineCache`, as given; the fake compiles nothing,
  so it sends no message about it."
- **Add** (RHI Vulkan rendering › Modules and interfaces, a new module after Pipeline):
  "### PipelineCache  (ngen_rhi_vulkan/source/pipeline_cache.h)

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
    of this GPU's vendor ID, device ID and pipeline cache UUID.
  - The messages are `pipeline cache: starting from <n> bytes`, `<n>` being the size of `saved`, and
    `pipeline cache: starting empty, because <why>`.

  **Acceptance:**
  - Driver data with a matching Vulkan header, packed then unpacked, is the same bytes. It is refused, with
    a different reason each, when one byte of the driver data is changed, when its last byte is missing,
    and when the device ID differs.
  - 3 bytes are refused."
- **Replace** (RHI Vulkan rendering › Pipeline, Interface): "three set layouts, initialFormat) →" with
  "three set layouts, VkPipelineCache, initialFormat) →"
- **Add** (RHI Vulkan rendering › Pipeline, Requirements, at the end): "- Every variant is made with the
  `VkPipelineCache` given to `create`, which outlives the pipeline."
- **Add** (RHI Vulkan backend › Constraints, after the item beginning "`createPipeline` creates the variant"):
  "- The device owns one `PipelineCache`, made from the description's `pipelineCache`; every pipeline it
  makes uses it, and `pipelineCacheData()` returns its `data()`."
- **Add** (RHI Vulkan backend › VulkanDevice, smoke-test Acceptance, at the end): "- After creating a pipeline,
  `pipelineCacheData()` is not empty. A second device created with those bytes sends one `Info` message
  beginning `pipeline cache: starting from`, and creates the same pipeline with no `Warning` or `Error`
  message. With the last byte changed, a device is still created, and sends one `Info` message beginning
  `pipeline cache: starting empty`."

**Read first:** `ngen_rhi_vulkan/source/pipeline.cpp` (`Pipeline::create`, `variant`),
`ngen_rhi_vulkan/source/device_impl.h` (the member order), `ngen_rhi/include/ngen/rhi/device.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/device.h` `DeviceDescription`, `Device::pipelineCacheData` | modify | code |
| `ngen_rhi/include/ngen/rhi/fake_device.h`, `ngen_rhi/source/fake_device.cpp`, `ngen_rhi/tests/fake_device_tests.cpp` | modify | code |
| `ngen_rhi_vulkan/source/pipeline_cache.h`, `pipeline_cache.cpp` | create | code |
| `ngen_rhi_vulkan/source/pipeline.*`, `device_impl.*`, `vulkan_device.cpp`, `include/ngen/rhi/vulkan/vulkan_device.h` | modify | code |
| `ngen_rhi_vulkan/CMakeLists.txt` | modify | config |
| `ngen_rhi_vulkan/tests/` | modify | code |
| `ngen_renderer/tests/forwarding_device.h` `ForwardingDevice` (forwards `pipelineCacheData`) | modify | code |

**Fixed:** the public names and messages above; `PipelineCache` is move-only and frees its
`VkPipelineCache`; `pipeline_cache.h` and `.cpp` open with
`// Spec: rhi-vulkan-rendering. Behaviour changes go through it.`
**Free:** the magic number, the byte packing, private helpers and the tests.
**Guardrails:**
- The cache is declared in `DeviceImpl` before the pipelines, so it is destroyed after them.
- A failure of `vkCreatePipelineCache` itself is an error `create` returns; only unusable bytes start
  empty.
- `Info` messages reach a game's own sink; the default sink drops them, so nothing is printed.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · CLAUDE.md's checks
  pass for the machine in use, and the Android APK builds, existing tests each checking what they
  checked.
- *Human check:* none by eye. The milestone's example saves the cache and reports starting from it.

**Delegation:** deep implementer, full review: it adds to the RHI's contract and hands outside bytes to
the driver.
