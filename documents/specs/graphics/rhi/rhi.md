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
  `sampleCount` is the samples per pixel asked for when rendering to the swap chain image, 1, 2, 4 or 8, and a
  device may refuse to be created with any other;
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
    no window attached, suspended, a 0-sized window, a surface already reported lost, or a swap chain that
    is out of date again as soon as it is recreated. The command list is valid until `endFrame`.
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
  - `uint32_t bufferOffsetAlignment() const`: what a `BufferRange`'s `offset` is a multiple of. It is a power of
    two, at most 256, fixed for the device's life, and serves every kind of binding.
  - `uint64_t framesBegun() const`: how many `beginFrame` calls have returned a command list.
  - `uint64_t framesFinished() const`: how many of those frames, counted from the first, the device knows the GPU has
    finished. A buffer range last used while `framesBegun()` was n has no reader left once this is at least n.
  - `virtual ~Device()`: waits for the GPU, then frees every resource still alive. A `Device` is
    not copyable.

**Requirements:**
- Creating from a description that breaks a requirement of the RHI descriptions returns `InvalidArgument`
  naming the field.
- `createPipeline` naming a null or stale shader returns `InvalidArgument`.
- `writeBuffer` past the end of the buffer, or to a stale handle, returns `InvalidArgument`.
- `writeTexture` whose `pixels` size is not the texture's `textureBytes`, or to a null or stale handle,
  returns `InvalidArgument` and changes nothing.
- `createBindGroup` returns `InvalidArgument` naming the binding when an entry names a null or
  stale handle, its buffer lacks the usage of the binding's kind (`Uniform`, `Storage` or `Texel`), a
  `StorageBuffer`'s range or whole buffer is above `kMaxStorageRange`, or a `BufferRange`'s `offset`, a
  texel buffer's included, is not a multiple of `bufferOffsetAlignment()` or the range ends past its
  buffer's end, computed so an overflow counts as past the end.
- A device may also refuse, with `InvalidArgument` naming the binding, a `UniformBuffer` range above a limit of
  its own, which is at least 16384 bytes.
- `createBindGroup` returns `InvalidArgument` naming the binding when a texture's `dimension` is not its
  layout binding's; the message names both.
- These `createBindGroup` errors, which take the device to find, name the binding alone, with no array
  element.
- A device without cube arrays returns `Unsupported` for a `TextureCubeArray` texture, and for a pipeline
  whose layouts have one.
- `createBindGroup` may be called while a frame is being recorded, and the group may be bound
  later in that frame.
- A bind group keeps the handles it was made from. Destroying one of those resources leaves the
  group alive; binding the group afterwards is misuse (see *CommandList*).
- `beginFrame` while a frame is being recorded, or `endFrame` without one, reports an `Error`
  message to the sink and returns `InvalidArgument`.
- The `beginFrame` or `endFrame` that finds the surface lost returns `SurfaceLost`; `beginFrame` then returns
  `nullptr` until `onResumed` succeeds. The one that finds the device lost returns `DeviceLost`, as a texture
  upload may, and so does every `beginFrame` after it.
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
- A device that compiles pipelines, given `pipelineCache` bytes it cannot use, is created with an empty cache, and sends one `Info`
  message saying why. One that uses them sends one `Info` message giving their size, and one given
  none sends neither. A device that compiles nothing sends neither.
- `framesFinished()` never counts the frame being recorded or one the GPU may still be executing, and it
  never decreases. It is brought up to date by each `beginFrame` and `waitIdle` at least, and between them
  may be behind the GPU. When `beginFrame` returns a command list it is at least `framesBegun()` −
  `kMaxFramesInFlight`, and after `waitIdle` on a device that is not lost it counts every frame that has
  ended. A frame whose `endFrame` failed is counted like any other: once the GPU has finished whatever of it
  was submitted, and every frame before it.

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

### Render target textures  (in [RHI descriptions](descriptions/descriptions.md))

### Pipelines for each target they draw to  (in [RHI descriptions](descriptions/descriptions.md))

### Rendering to textures  [ready]

**Blocked by:** [RHI descriptions](descriptions/descriptions.md) › `Pipelines for each target they draw to`, [RHI barriers](barriers/barriers.md) › `Barrier target traits`, [RHI descriptions](descriptions/descriptions.md), [RHI barriers](barriers/barriers.md), [RHI binding state](binding_state/binding_state.md), [RHI command state](../rhi_command_state.md), [RHI fake device](../rhi_fake.md), [RHI Vulkan backend](../rhi_vulkan/rhi_vulkan.md)
**Milestone:** [Render to texture](../../README.md)

**Brief:** A pass can draw to a render target texture, with a `Depth` texture beside it, in place of the swap chain's images, and a later
pass can sample either. A texture is a barrier target whose state the command list tracks. It is in `ShaderRead` when a frame begins, and
the end of the frame returns it there, so sampling one needs a barrier only in a frame that draws to it.

**Changes:**
- **Replace** (Scope, In): "rendering to the swap chain image, binding, drawing and barriers." with "rendering to the swap chain image or to
  textures, binding, drawing and barriers."
- **Replace** (CommandList, Interface): "starts rendering to this frame's swap chain image, and with `depth` to the depth image too, with the
  full image as render area." with "starts rendering to the target's `texture`, or to this frame's swap chain image when that is null, and
  with `depth` to its `texture`, or to the swap chain's depth image, too, with the full image as render area."
- **Add** (CommandList, Requirements, in the misuse list after `clearDepth`): "  - `beginRendering` with a `texture` that is stale, is not a
    `renderTarget`, or is a `Depth` one as colour or a colour one as depth; with one of the colour and depth targets a texture and the other
    the swap chain's; or with textures that differ in width, height or `sampleCount`;
    - `bindGroup` with a group naming a render target texture whose tracked state is not `ShaderRead` (the message names the binding);".
- **Replace** (CommandList, Requirements): "The command list tracks the state of the swap chain image and of the depth image. Each is
  `Undefined` at `beginFrame`, and each `barrier` on it leaves it in `after`." with "The command list tracks the state of the swap chain
  image, of the depth image and of each render target texture. The first two are `Undefined` at `beginFrame`, and a texture is in
  `ShaderRead`; each `barrier` on one leaves it in `after`. A texture's contents are kept from
  frame to frame, except that a pass whose `store` is `DontCare` leaves them undefined. A frame whose `endFrame` failed
  may or may not have drawn to it; it is in `ShaderRead` at the next `beginFrame` either way."
- **Replace** (CommandList, Requirements): "`beginRendering` with a depth target likewise moves the depth image to `DepthAttachment`, after the
  colour image's transition." with "`beginRendering` with a depth target likewise moves the depth image to `DepthAttachment`, after the colour
  image's transition. Textures drawn to are moved the same way."
- **Replace** (CommandList, Requirements): "`endFrame` moves the image from its tracked state to `Present`, unless it is already there." with
  "`endFrame` moves the image from its tracked state to `Present`, unless it is already there, and each live render target texture that is
  not in `ShaderRead` back to it."
- **Add** (CommandList, Requirements): "- A pass to a texture of more than one sample draws to its multisampled image, as one to the swap
  chain does: a pass whose `store` is `Store` also resolves it into the image shaders sample. The barrier target names the two together."
- **Replace** (CommandList, Requirements): "A null or stale handle passed to a command skips that command and sends an `Error` message naming it."
  with "A null or stale handle passed to a command skips that command and sends an `Error` message naming it, but for a null `texture` of a
  `ColorTarget` or `DepthTarget`, which names the swap chain's image."
- **Replace** (rhi-descriptions › Descriptions, Interface): "std::array<float, 4> clearColor = {0, 0, 0, 1}; }`," with
  "std::array<float, 4> clearColor = {0, 0, 0, 1}; TextureHandle texture = {}; }`: `texture` is the render target drawn to, null for the swap
  chain image,".
- **Replace** (rhi-descriptions › Descriptions, Interface): "StoreOp store = DontCare; float clearDepth = 0; }`," with
  "StoreOp store = DontCare; float clearDepth = 0; TextureHandle texture = {}; }`: `texture` is the `Depth` render target drawn to, null for
  the swap chain's depth image,".
- **Replace** (rhi-barriers › header, *Blocked by*): "[Platform](../../../platform/platform.md)" with "[RHI handles](../handles/handles.md),
  [Platform](../../../platform/platform.md)".
- **Replace** (rhi-barriers › Scope, Out): "Targets other than the swap chain image, its depth image and the test-only image." with "Targets
  other than the swap chain image, its depth image, render target textures and the test-only image."
- **Replace** (rhi-barriers › Barriers, Interface): "`using BarrierTarget = std::variant<SwapChainImage, SwapChainDepth, TestImage>`: what a
  barrier applies to." with "`using BarrierTarget = std::variant<SwapChainImage, SwapChainDepth, TextureHandle, TestImage>`: what a barrier
  applies to. A `TextureHandle` names a render target texture, with its multisampled image when it has one."
- **Add** (rhi-barriers › Barriers, Requirements, the traits table): the row
  "| `TextureHandle` | a render target texture | `Texture{<index>, <generation>}` | yes | yes | yes | yes | no |".
- **Add** (rhi-barriers › Barriers, Requirements): "- Traits hold for every render target texture. That a colour one never takes
  `DepthAttachment`, nor a `Depth` one `ColorAttachment`, is checked by the command state, which knows the texture's description."
- **Add** (rhi-binding-state › Binding state, Interface, in `ResourceLiveness`): "It also has
  `std::optional<TextureDescription> textureDescription(TextureHandle) const`, none for a null or stale handle."
- **Replace** (rhi-command-state › Command state, Interface): "`void beginFrame()`: recording, no pass open, every tracked target
  `Undefined`, and `bindings().beginFrame()`." with "`void beginFrame()`: recording, no pass open, the swap chain image and depth image
  `Undefined`, every texture in `ShaderRead`, and `bindings().beginFrame()`."
- **Replace** (rhi-command-state › Command state, Interface): "state(const BarrierTarget&) const`: the state tracked for the target;" with
  "state(const BarrierTarget&, const ResourceLiveness&) const`: the state tracked for the target; for a `TextureHandle`,
  `barrier: the texture handle is null or stale` or `barrier: the texture is not a render target` when it is;".
- **Replace** (rhi-command-state › Command state, Interface): "`std::expected<void, ngen::Error> barrier(const Barrier&)`: recording, no pass
  open (`barrier: called inside beginRendering and endRendering`), a tracked target, then `validate(Barrier, trackedState)`;" with
  "`std::expected<void, ngen::Error> barrier(const Barrier&, const ResourceLiveness&)`: recording, no pass open (`barrier: called inside
  beginRendering and endRendering`), a tracked target, for a texture a state its format takes, then `validate(Barrier, trackedState)`;".
- **Replace** (rhi-command-state › Command state, Interface): "`std::expected<PassBegin, ngen::Error> checkBeginRendering(const DepthTarget*) const`:
  recording, no pass open (`beginRendering: already rendering`), a valid depth target (`beginRendering: ` and `validate`'s message); returns
  the transitions without making them." with
  "`std::expected<PassBegin, ngen::Error> checkBeginRendering(const ColorTarget&, const DepthTarget*, const ResourceLiveness&) const`:
  recording, no pass open (`beginRendering: already rendering`), a valid depth target (`beginRendering: ` and `validate`'s message), then the
  textures' rules, colour first; returns the pass's `PassTarget` and its transitions without making them."
- **Add** (rhi-command-state › Command state, Interface): "- `std::expected<void, ngen::Error> bindGroup(BindingSlot, const BindGroupDescription*, const ResourceLiveness&)`:
  `bindings().bindGroup`'s checks, once every render target texture the group names is found in `ShaderRead`
  (`bindGroup: binding <n>'s texture is drawn to in this frame and not back in ShaderRead`)."
- **Replace** (rhi-command-state › Command state, Interface): "`struct FrameEnd { std::optional<ngen::Error> openPass; std::optional<Barrier> present; }`
  and `FrameEnd endFrame()`," with
  "`struct FrameEnd { std::optional<ngen::Error> openPass; std::optional<Barrier> present; std::vector<Barrier> textures; }` and
  `FrameEnd endFrame(const ResourceLiveness&)`,", and "giving that transition; recording ends." with "giving that transition, and each live
  texture not in `ShaderRead` back to it, giving those in the order each was first used; recording ends."
- **Replace** (rhi-command-state › Command state, Requirements): "Whether a handle names a live resource is each command list's own check,"
  with "Whether a pipeline, buffer or group handle names a live resource is each command list's own check,".
- **Replace** (rhi-fake › FakeDevice, Requirements): "The transition `endFrame` makes is not recorded." with "The transitions `endFrame` makes
  are not recorded."
- **Add** (rhi-fake › Acceptance): with t a 64 × 32 `R16G16B16A16Float` render target, d a `Depth` one of its size and g a group sampling t:

  "- A frame recording `beginRendering({Clear, texture t})`, `endRendering`, `barrier({t, ColorAttachment, ShaderRead})`, then a swap chain
    pass that binds g and draws, records `Barrier{t, ShaderRead, ColorAttachment}` before the first `beginRendering` and every command after it
    with its arguments. Without that `barrier`, `bindGroup(g)` records nothing and sends one `Error` message naming its binding. The next
    frame binds g with no barrier, whether the one before left t in `ShaderRead` or in `ColorAttachment`, or failed its `endFrame`.
  - `beginRendering({texture t}, {texture d})` records t's barrier, then `Barrier{d, ShaderRead, DepthAttachment}`, then the command.
  - Each of these `beginRendering` calls records nothing and sends one `Error` message: colour an ordinary texture; colour d; depth t; colour t
    with the swap chain's depth; the swap chain with depth d; colour t with a `Depth` texture of 64 × 64, or of 4 samples; a destroyed t.
  - `barrier({t, ShaderRead, DepthAttachment})`, `barrier({t, ShaderRead, Present})` and a barrier on an ordinary texture each record nothing
    and send one `Error` message.
  - A pipeline with the default `targets` bound in a pass drawing to t records nothing and sends one `Error` message."
- **Add** (rhi-vulkan › Constraints, after the item on `vkCmdPipelineBarrier`): "- A render target texture's states map as the swap chain image's and depth image's do, but for
  `ShaderRead`, which is `SHADER_READ_ONLY_OPTIMAL`, `VERTEX_SHADER | FRAGMENT_SHADER`, shader read, because every binding is visible to both
  stages. Its multisampled image, and a multisampled `Depth` texture, keep their attachment layout in every state, and `ShaderRead` maps for
  them to the attachment's stages and accesses. A frame's first barrier on a texture so waits for the draws of earlier frames that sample it,
  because one image serves every frame in flight."
- **Replace** (rhi-vulkan › DeviceResourcePools, Interface): "`find(BufferHandle)`, `find(PipelineHandle)` and `find(BindGroupHandle)`: the resource,"
  with "`find(BufferHandle)`, `find(PipelineHandle)`, `find(BindGroupHandle)` and `find(TextureHandle)`: the resource,".
- **Add** (rhi-vulkan › DeviceResourcePools, Interface): "- `framebuffer(TextureHandle color, TextureHandle depth) → std::expected<VkFramebuffer, ngen::Error>`:
  the framebuffer a pass to those textures draws through, `depth` being null for none.
  - `framebufferCount() const`: those it holds, for tests."
- **Add** (rhi-vulkan › Constraints): "- A pass to textures draws through a framebuffer of its colour and depth textures, made the first time the
  two are drawn to together and kept. It is freed when either texture is freed, so it follows their deferred destruction."
- **Replace** (rhi-vulkan › Constraints): "Every `beginRendering` sets the viewport and scissor to the full target image," with "Every
  `beginRendering` sets the viewport and scissor to the full target image, the swap chain's or the texture's,".
- **Add** (rhi-vulkan › Acceptance, window test): "- A device drawing a depth-tested triangle into a 256 × 128 texture of 1 and then of 4 samples,
  with a `Depth` texture of its kind, and sampling it in a swap chain pass, presents 3 frames each with no `Warning` or `Error` message,
  before and after a resize. So does one that destroys the `Depth` texture between frames and draws with a new one.
  - A frame that draws to a texture with a `Depth` one, then destroys both between `endRendering` and `endFrame`, and 4 more frames, send no `Warning` or
    `Error` message. Once those frames have finished and another has begun, `framebufferCount()` is what it was before the first."
- **Add** (rhi-vulkan › Acceptance, reading the image back): "- A pass clearing an `R16G16B16A16Float` texture to (4, 2, 1, 1), then one that
  samples it and multiplies by 0.25, gives (1, 0.5, 0.25, 0.25) within 2 of 255, with 1 and with 4 samples. A triangle drawn over the left
  half of a texture is on the left half of the image that samples it, and its top row is the image's top row.
  - With two overlapping triangles at depths 0.75 and 0.25 drawn in either order with depth test and write, the texture shows the one at 0.75.
    The `Depth` texture, stored and sampled by a later pass, reads 0.75 where they overlap within 2 of 255.
  - With a texture of 1 and then of 4 samples, one frame clears it to green, the next draws a red triangle over its left half in a pass that loads it, and a
    third samples it, none recording a `barrier` on it. Its left half is red and its right half green within 2 of 255.
  - None of these sends a `Warning` or `Error` message."
- **Add** (rhi-vulkan › Acceptance): "- Checked without a device, the uses a texture's states map to are: for a colour one, `ColorAttachment` is
  `COLOR_ATTACHMENT_OPTIMAL`, `COLOR_ATTACHMENT_OUTPUT`, colour attachment read and write; for a `Depth` one, `DepthAttachment` is
  `DEPTH_STENCIL_ATTACHMENT_OPTIMAL`, `EARLY_FRAGMENT_TESTS | LATE_FRAGMENT_TESTS`, depth attachment read and write; for either, `ShaderRead` is
  `SHADER_READ_ONLY_OPTIMAL`, `VERTEX_SHADER | FRAGMENT_SHADER`, shader read. For the multisampled image, and for a multisampled `Depth` texture, `ShaderRead`
  is the same use as the attachment state."
- **Replace** (rhi-vulkan › VulkanDevice, Acceptance): "Each `CommandList` and *Binding state* misuse case, run once on a `FakeDevice`" with
  "Each `CommandList` and *Binding state* misuse case, those on textures included, run once on a `FakeDevice`".

**Read first:** `ngen_rhi/include/ngen/rhi/command_state.h`, `ngen_rhi/source/command_state.cpp`, `ngen_rhi/source/fake_device.cpp`,
`ngen_rhi_vulkan/source/command_list.{h,cpp}`, `ngen_rhi_vulkan/source/device_resource_pools.{h,cpp}`, `ngen_rhi_vulkan/source/texture.h`,
`ngen_rhi_vulkan/source/swap_chain.cpp` (its framebuffers), `ngen_rhi_vulkan/tests/offscreen_test.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `command_state.h`, `binding_state.h`, `command_list.h`, `fake_device.h` | modify | code |
| `ngen_rhi/source/descriptions.cpp`, `command_state.cpp`, `fake_device.cpp` | modify | code |
| `ngen_rhi_vulkan/source/command_list.h`, `command_list.cpp`, `texture.h`, `texture.cpp` | modify | code |
| `ngen_rhi_vulkan/source/device_resource_pools.h`, `device_resource_pools.cpp` | modify | code |
| `ngen_rhi_vulkan/tests/offscreen_test.h` | modify | code |

**Fixed:** the public names above. The two `texture` fields go last in their structs, so existing passes draw to the swap chain.
**Free:** how the framebuffers are kept, and how `CommandState` stores the textures' states.
**Guardrails:**
- A texture destroyed while a frame is recorded gets no transition at `endFrame`: nothing can use it again.
- A check that fails leaves every tracked state as it was, a texture's included.
- `imageStateUse(ShaderRead)` is the swap chain image's, waits at the fragment stage only and is pinned by a kept test: a texture's `ShaderRead` has a
  mapping of its own.
- A texture's first barrier in a frame starts from `ShaderRead`'s layout, never `UNDEFINED`, so its contents are kept.
- The render graph compiles unchanged, because it asks `barrierTargetTraits`; it draws to textures only after `Texture targets`.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a test · CLAUDE.md's checks pass for the machine
  in use, existing tests each checking what they checked.
- *Human check:* run `example_mesh`, `example_materials` and `example_instances`, and see that they look as before and print nothing. No
  example draws to a texture yet: the `gpu` tests above prove it, and then the mesh example.

**Delegation:** deep implementer, full review: synchronisation and resource lifetimes in the interface everything above draws through.
