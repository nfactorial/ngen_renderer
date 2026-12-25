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
- `struct DeviceDescription { std::string applicationName; bool enableValidation = false; MessageSink messageSink; uint32_t sampleCount = 1; }`:
  `sampleCount` is the samples per pixel asked for when rendering to the swap chain image, 1, 2, 4 or 8;
  an empty `messageSink` means the default (warnings and errors to `stderr`, info dropped).
- `DeviceDescription` also has `std::vector<std::byte> pipelineCache`: what an earlier device's
  `pipelineCacheData()` returned, or empty to start with an empty cache.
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
  - `uint32_t sampleCount() const`: the samples per pixel the swap chain image is rendered with, chosen when the
    device is created and fixed for its life: the largest count the GPU supports that is not above the one
    asked for.
  - `std::expected<std::vector<std::byte>, ngen::Error> pipelineCacheData() const`: the device's pipeline
    cache, for a later device's `DeviceDescription`. The bytes are opaque, and are used only by a device
    on the same GPU and driver.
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
- With a `sampleCount()` above 1, the device also owns one multisampled colour image of the swap chain's
  size, and its depth image has the same sample count. A pass renders to the multisampled image; its load
  and store ops apply to that image, and a pass whose `store` is `Store` also resolves it into the swap
  chain image when the pass ends. The barrier target `SwapChainImage` names the two together, so commands
  and tracked states are the same at every sample count.
- A device given `pipelineCache` bytes it cannot use is created with an empty cache, and sends one `Info`
  message saying why. A device that uses them sends one `Info` message giving their size. One given none
  sends neither.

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

### Buffer ranges and frame counts  [ready]

**Blocked by:** [RHI descriptions](descriptions/descriptions.md), [RHI binding state](binding_state/binding_state.md), [RHI fake device](../rhi_fake.md), [RHI Vulkan backend](../rhi_vulkan/rhi_vulkan.md)
**Milestone:** [Material instances and parameter storage](../../README.md)

**Brief:** A bind group entry may name part of a buffer, so many groups can share one. The device says
what a range's offset must be a multiple of, and how many frames it has begun and finished, so a caller
can tell when a range it stopped using is free to write again.

**Changes:**
- **Add** (Device, Interface, after `waitIdle`):
  "- `uint32_t bufferOffsetAlignment() const`: what a `BufferRange`'s `offset` is a multiple of. It is a power of
  two, at most 256, fixed for the device's life, and serves every kind of binding.
  - `uint64_t framesBegun() const`: how many `beginFrame` calls have returned a command list.
  - `uint64_t framesFinished() const`: how many of those frames, counted from the first, the device knows the GPU has
  finished. A buffer range last used while `framesBegun()` was n has no reader left once this is at least n."
  (three items of the list)
- **Replace** (Device, Requirements): "`createBindGroup` returns `InvalidArgument` naming the binding when an entry
  names a null or stale handle, or a `UniformBuffer` buffer lacks `BufferUsage::Uniform`." with "`createBindGroup`
  returns `InvalidArgument` naming the binding when an entry names a null or stale handle, a `UniformBuffer` buffer
  lacks `BufferUsage::Uniform`, or a `BufferRange`'s `offset` is not a multiple of `bufferOffsetAlignment()` or the
  range ends past its buffer's end, computed so an overflow counts as past the end."
- **Add** (Device, Requirements, at the end): "- `framesFinished()` never counts the frame being recorded or one the
  GPU may still be executing, and it never decreases. It is brought up to date by each `beginFrame` and `waitIdle` at
  least, and between them may be behind the GPU. When `beginFrame` returns a command list it is at least `framesBegun()`
  − `kMaxFramesInFlight`, and after `waitIdle` on a device that is not lost it counts every frame that has ended. A frame
  whose `endFrame` failed is counted like any other: once the GPU has finished whatever of it was submitted, and every
  frame before it."
- **Add** (RHI descriptions › Descriptions, Interface, before `BindGroupEntry`): "- `struct BufferRange { BufferHandle
  buffer; uint64_t offset = 0; uint64_t size = 0; }`, comparable with `==`: `size` bytes of a buffer from `offset`.
  - `using BoundResource = std::variant<BufferHandle, BufferRange, TextureHandle, SamplerHandle>`: what a bind group
  entry binds; a `BufferHandle` is the whole buffer." (two items of the list)
- **Replace** (RHI descriptions › Descriptions, Interface): "`struct BindGroupEntry { uint32_t binding;
  std::variant<BufferHandle, TextureHandle, SamplerHandle> resource; }`" with "`struct BindGroupEntry { uint32_t
  binding; BoundResource resource; }`".
- **Replace** (RHI descriptions › Descriptions, Interface): "Whether a bind group's handles are live, and a uniform
  buffer's usage, are the device's to check." with "Whether a bind group's handles are live, a buffer's usage, and
  where a range lies in its buffer, are the device's to check."
- **Replace** (RHI descriptions › Descriptions, Requirements): "a `BufferHandle` for `UniformBuffer`," with "a
  `BufferHandle` or a `BufferRange` for `UniformBuffer`,".
- **Add** (RHI descriptions › Descriptions, Requirements, at the end): "- A `BufferRange` in a bind group has a `size`
  above 0; the error names its binding."
- **Replace** (RHI binding state › Binding state, Interface): "answers for an entry's handle." with "answers for the
  handle its resource names, a range's being its buffer."
- **Add** (RHI fake device › FakeDevice, Interface): "- `bufferOffsetAlignment()` is 256, the most any device asks for,
  so code that passes on the fake is aligned for every device."
- **Add** (RHI fake device › FakeDevice, Acceptance):
  "- `framesBegun()` and `framesFinished()` are 0 and 0 on a new device; 1 and 0 after a frame has ended; 1 and 1 after
  `completeFrames()`; and 2 and 1 while a second frame is recorded, before and after a `waitIdle()`.
  - With two frames ended and neither completed, a third `beginFrame` leaves them at 3 and 1. After a first frame whose
  `endFrame` failed they are 1 and 0, and after `completeFrames()` 1 and 1.
  - With a 1024-byte `Uniform` buffer b and layout `{0: UniformBuffer}`, `createBindGroup` accepts `{b, 256, 16}` and
  `{b, 768, 256}`, and returns `InvalidArgument` naming binding 0 for `{b, 16, 16}`, `{b, 768, 257}`, `{b, 1024, 16}`,
  `{b, 2⁶⁴ − 256, 512}` and `{b, 256, 0}`. A 16-byte range of a buffer made with only `BufferUsage::Vertex` is refused
  likewise. A group over a range of b is refused by `bindGroup` once b is destroyed."
  (three items of the list)
- **Replace** (RHI Vulkan backend › Constraints): "A uniform buffer entry covers the whole buffer, so `createBindGroup`
  returns `InvalidArgument` naming the binding for a buffer larger than the device's `maxUniformBufferRange`." with "A
  uniform buffer entry's descriptor covers its range, or the whole buffer for a `BufferHandle`; `createBindGroup`
  returns `InvalidArgument` naming the binding when that is larger than the device's `maxUniformBufferRange`.
  - `bufferOffsetAlignment()` is the largest of the device's `minUniformBufferOffsetAlignment`,
  `minStorageBufferOffsetAlignment` and `minTexelBufferOffsetAlignment`, each a power of two, so it is a multiple of all
  three." (two items of the list)
- **Add** (RHI Vulkan backend › VulkanDevice, Acceptance, a `gpu` test that reads the image back): "- Two bind groups
  over two ranges of one uniform buffer, each range holding its own colour, drawn side by side, give each half of the
  image its range's colour within 2 of 255, with no `Warning` or `Error` message."
- **Add** (RHI Vulkan backend › VulkanDevice, Acceptance, the smoke test):
  "- `bufferOffsetAlignment()` is a power of two and at most 256. `createBindGroup` returns `InvalidArgument` naming the
  binding for a range of a `Uniform` buffer at offset 1, for one ending past the buffer's end, and for a range of a buffer
  made with only `BufferUsage::Vertex`.
  - Of a `Uniform` buffer larger than `maxUniformBufferRange`, a 16-byte range is accepted and the whole buffer is refused.
  This is skipped on a device whose limit is too large to make such a buffer for a test." (two items of the list)
- **Add** (RHI Vulkan backend › VulkanDevice, Acceptance, the window test): "- While frame n is recorded, `framesBegun()` is
  n and `framesFinished()` is n − 1 or n − 2; after a `waitIdle()` in that frame, and after a `writeTexture` in it, it is
  n − 1. After `endFrame` and a `waitIdle()` both are n."

**Read first:** `ngen_rhi/include/ngen/rhi/device.h`, `ngen_rhi/source/descriptions.cpp`,
`ngen_rhi/include/ngen/rhi/binding_state.h`, `ngen_rhi/include/ngen/rhi/retiring_pool.h`, `ngen_rhi/source/fake_device.cpp`,
`ngen_rhi_vulkan/source/device_impl.cpp` (`createBindGroup`, `freeFinishedResources`, `beginFrame`),
`ngen_rhi_vulkan/tests/offscreen_test.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_rhi/include/ngen/rhi/device.h` `Device` | modify | code |
| `ngen_rhi/include/ngen/rhi/binding_state.h`, `ngen_rhi/source/binding_state.cpp` `isLive` | modify | code |
| `ngen_rhi/include/ngen/rhi/fake_device.h`, `ngen_rhi/source/fake_device.cpp` | modify | code |
| `ngen_rhi_vulkan/include/ngen/rhi/vulkan/vulkan_device.h`, `ngen_rhi_vulkan/source/vulkan_device.cpp` | modify | code |
| `ngen_rhi_vulkan/source/device_impl.{h,cpp}` | modify | code |
| `ngen_renderer/tests/forwarding_device.h` (forwards the three new members) | modify | code |
| tests in `ngen_rhi/tests/` and `ngen_rhi_vulkan/tests/` | modify | code |
| `ngen_rhi_vulkan/tests/shaders/` (a test shader drawing a uniform buffer's colour), `ngen_rhi_vulkan/tests/CMakeLists.txt` | create, modify | code |

**Fixed:** the names, types and member order above. An entry written as `{0, bufferHandle}` still compiles and
still means the whole buffer.
**Free:** where the range check shared by the two devices lives.
**Guardrails:**
- `framesFinished()` answers from what the device last learned and makes no graphics API call.
- The mark `destroy` gives a retired resource and `framesBegun()` are the same count.
- On Vulkan, `waitIdle` and `writeTexture` may run while a frame is recorded, and leave no slot executing: the frame being
  recorded is still unfinished.
- A `beginFrame` that fails after acquiring an image submits its slot again while the slot still holds the number of an
  earlier, finished frame: `framesFinished()` keeps its value.
- Usage is checked for a `BufferRange` as for a `BufferHandle`, and the size limit applies to the bytes the descriptor
  covers, so a small range of a large buffer passes.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test · CLAUDE.md's checks pass for the machine in
  use, and the Android APK builds, existing tests each checking what they checked.
- *Human check:* run `example_mesh` and `example_materials`: both look as they did and print nothing.

**Delegation:** Sonnet implementer, full review: stated requirements, but a public interface every backend
implements, and frame ordering.

### Read-only buffers and fixed-size arrays  (in [RHI descriptions](descriptions/descriptions.md))

### Texture dimensions  (in [RHI descriptions](descriptions/descriptions.md))
