# RHI — Spec

> - **Template:** v1 · **ID:** rhi
> - **Status:** built
> - **Blocked by:** [Platform](../platform/platform.md)
> - **Background (not needed to build):** Feature: [ngen](../README.md) · Design: [renderer](../../design/renderer.md) · Technical: [renderer](../../technical/renderer.md) · Inputs: none

## Goal

`ngen_rhi` is ngen's rendering hardware interface: a backend-neutral API for creating GPU
resources, recording draw commands and presenting frames. Code above it sees only its own
types, never a graphics API's. A graphics backend implements its abstract `Device`; `ngen_rhi`
also provides `FakeDevice`, an implementation that records what it is asked to do, so code
built on the RHI can be tested without a GPU.

## Scope

**In:**
- Typed generational handles, and the handle pool that issues and checks them.
- Descriptions of buffers, textures, samplers, bind groups, shaders and graphics pipelines, and
  the value types they use.
- The abstract `Device`: resources, frames in flight, a swap chain for one window, and its
  surface events.
- The abstract `CommandList`: rendering to the swap chain image, binding, and drawing.
- The binding state both command lists share: bind groups and push constants, and the rules
  about them.
- `FakeDevice` and its recorded commands.
- The device's message sink, through which every backend reports diagnostics.
- Barriers on the swap chain image, and the resource states they move between.

**Out (non-goals):**
- Index buffers and compute (later milestones). Textures that are rendered to, mipmaps,
  texture arrays, 3D and cube textures, and uploads recorded inside a frame.
- Bindless binding, and bind groups that change after creation.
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
  `beginFrame`.
- ngen prints nothing when all is well. Diagnostics (validation warnings and errors, misuse such
  as a stale handle) go to the device's message sink, which by default writes errors and
  warnings to `stderr`.

## Modules and interfaces

### Handles  (ngen_rhi/include/ngen/rhi/handle.h)

Small, freely copied values naming a resource, and the pool that issues them and tells a live
handle from a stale one.

**Interface:**
- `template <typename Tag> struct Handle { uint32_t index; uint32_t generation; }`, comparable
  with `==`; `bool isNull() const`. A default-constructed handle is null.
- `using BufferHandle = Handle<struct BufferTag>`, `ShaderHandle`, `PipelineHandle`,
  `TextureHandle`, `SamplerHandle` and `BindGroupHandle` likewise.
- `template <typename Tag, typename T> class HandlePool`:
  - `Handle<Tag> insert(T value)`
  - `T *get(Handle<Tag>)`: the value, or `nullptr` for a null, stale or out-of-range handle.
  - `std::optional<T> remove(Handle<Tag>)`: removes and returns the value; empty for a handle
    `get` would reject.
  - `size_t size() const`: live values.

**Requirements:**
- The null handle is `{0, 0}`; issued handles have a generation of 1 or more.
- Removing a value increments its slot's generation; a later `insert` may reuse the slot, and
  the earlier handle stays stale.

**Acceptance:**
- Insert A then B, remove A, insert C: C reuses A's index with a higher generation; `get` on A's
  handle returns `nullptr`; `get` on C returns C; `size()` is 2.
- `remove` called twice on one handle returns the value the first time and empty the second.

### Descriptions  (ngen_rhi/include/ngen/rhi/descriptions.h)

The plain values that say what to create.

**Interface:**
- `enum class BufferUsage : uint32_t { Vertex = 1, Uniform = 2 }`, a flag set with `|` and `&`
- `struct BufferDescription { uint64_t size; BufferUsage usage; }`: buffers are host-visible in
  this milestone.
- `enum class ShaderStage { Vertex, Fragment }`
- `struct ShaderDescription { std::span<const std::byte> bytecode; }`: bytecode in the format the
  backend consumes (SPIR-V for Vulkan); the span is copied by `createShader`.
- `enum class Format { R32G32Float, R32G32B32Float, R32G32B32A32Float }` (vertex attributes)
- `struct VertexAttribute { uint32_t location; uint32_t binding; Format format; uint32_t offset; }`
- `struct VertexBinding { uint32_t binding; uint32_t stride; bool perInstance = false; }`
- `struct ShaderEntry { ShaderHandle shader; std::string entryPoint; }`
- `enum class Topology { TriangleList, TriangleStrip, LineList }`, `enum class CullMode { None, Front, Back }`,
  `enum class FrontFace { Clockwise, CounterClockwise }`, `enum class PolygonMode { Fill, Line }`
- `enum class BlendMode { Opaque, Alpha }`
- `enum class BindingSlot : uint32_t { Frame = 0, Pass = 1, Material = 2 }`, ordered by how often
  a slot's group changes, and `constexpr uint32_t kBindingSlotCount = 3`.
- `enum class BindingKind { UniformBuffer, SampledTexture, Sampler }`
- `struct LayoutBinding { uint32_t binding; BindingKind kind; }`, comparable with `==`. Every
  binding is visible to the vertex and fragment stages.
- `struct BindGroupLayout { std::vector<LayoutBinding> bindings; }`, comparable with `==`.
- `struct GraphicsPipelineDescription { ShaderEntry vertex; ShaderEntry fragment; std::vector<VertexBinding> bindings; std::vector<VertexAttribute> attributes; Topology topology = TriangleList; CullMode cull = Back; FrontFace frontFace = Clockwise; PolygonMode polygonMode = Fill; BlendMode blend = Opaque; std::array<BindGroupLayout, kBindingSlotCount> groups; uint32_t pushConstantSize = 0; }`:
  the pipeline renders to the swap chain's colour format; viewport and scissor are set while
  recording. `groups` is indexed by `BindingSlot`, every layout empty by default; push constants
  are visible to the vertex and fragment stages.
- `enum class TextureFormat { R8G8B8A8Unorm, R8G8B8A8Srgb }`: 4 bytes per pixel, rows top to
  bottom, tightly packed.
- `struct TextureDescription { uint32_t width; uint32_t height; TextureFormat format = R8G8B8A8Unorm; }`:
  a 2D texture with one mip level, sampled by shaders. `constexpr uint32_t kMaxTextureSize = 4096`.
- `enum class Filter { Nearest, Linear }`, `enum class AddressMode { ClampToEdge, Repeat }`
- `struct SamplerDescription { Filter minFilter = Linear; Filter magFilter = Linear; AddressMode addressU = ClampToEdge; AddressMode addressV = ClampToEdge; }`
- `struct BindGroupEntry { uint32_t binding; std::variant<BufferHandle, TextureHandle, SamplerHandle> resource; }`
- `struct BindGroupDescription { BindGroupLayout layout; std::vector<BindGroupEntry> entries; }`:
  an immutable set of resources matching one slot's layout.
- `std::expected<void, ngen::Error> validate(const BufferDescription&)`, and likewise for
  `ShaderDescription`, `GraphicsPipelineDescription`, `TextureDescription` and
  `BindGroupDescription`: checks the requirements below, for every backend to share. Whether a
  bind group's handles are live, and a uniform buffer's usage, are the device's to check.
- `ColorTarget` compares with `==`.
- `enum class LoadOp { Load, Clear, DontCare }`, `enum class StoreOp { Store, DontCare }`
- `struct ColorTarget { LoadOp load = Clear; StoreOp store = Store; std::array<float, 4> clearColor = {0, 0, 0, 1}; }`
- `enum class SurfaceTransform { Identity, Rotate90, Rotate180, Rotate270 }`: the clockwise
  rotation, as the viewer sees it, that content must be drawn with so that it appears upright
  once presented.
- `enum class ResourceState { Undefined, ColorAttachment, ShaderRead, Present }`: how a
  resource is used. `Undefined` means its contents may be discarded.
- `struct SwapChainImage {}`: names this frame's swap chain image, comparable with `==`.
- `struct TestImage { uint32_t id; }`: a test-only target, comparable with `==`, for code that
  only computes barriers (such as a render graph's `compile`). Shaders may read it.
- `using BarrierTarget = std::variant<SwapChainImage, TestImage>`: what a barrier applies to.
  Every place that visits it uses `std::visit` with one case per alternative, so a target
  added later fails to compile wherever it is unhandled.
- `struct Barrier { BarrierTarget target; ResourceState before; ResourceState after; }`,
  comparable with `==`.
- `std::expected<void, ngen::Error> validate(const Barrier&, ResourceState trackedState)`: the
  barrier rules below, for every backend to share. A barrier breaking several rules gets one
  error, checked in order: `ShaderRead` on the swap chain image, `after` of `Undefined`, then
  `before` not matching `trackedState`.

**Requirements:**
- A buffer `size` is above 0, and `usage` is non-empty with no unknown bits.
- Shader `bytecode` is non-empty.
- Every attribute's `binding` names a binding in `bindings`; binding numbers are unique;
  attribute locations are unique.
- The vertex and fragment `entryPoint`s are non-empty.
- `Opaque` writes the fragment's colour as it is. `Alpha` gives colour
  `src.rgb × src.a + dst.rgb × (1 − src.a)` and alpha `src.a + dst.a × (1 − src.a)`.
- A texture's `width` and `height` are each 1 to `kMaxTextureSize`, because 4096 is the 2D size
  every Vulkan 1.1 device supports.
- In a layout, binding numbers are unique.
- `pushConstantSize` is a multiple of 4 and at most 128, because 128 bytes is the size every
  Vulkan device supports.
- Across a pipeline's three layouts together there are at most 12 `UniformBuffer`, 16
  `SampledTexture` and 16 `Sampler` bindings, because those are Vulkan 1.1's guaranteed per-stage
  limits and every binding is visible to both stages. A breach returns `InvalidArgument` naming
  the kind. A single layout stays within the same counts.
- A bind group has exactly one entry for each layout binding and no other entry, and each
  entry's resource is of the binding's kind: a `BufferHandle` for `UniformBuffer`, a
  `TextureHandle` for `SampledTexture`, a `SamplerHandle` for `Sampler`.
- `validate(Barrier, trackedState)` applies its `after` and `before` rules to a `TestImage` as
  to any target, and accepts `ShaderRead` on it.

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
    no window attached, suspended, or a 0-sized window. The command list is valid until `endFrame`.
  - `std::expected<void, ngen::Error> endFrame()`: ends recording, submits, and presents. Called
    only after a `beginFrame` that returned a command list.
  - `ngen::platform::PixelSize swapChainSize() const`: the size of the images being presented,
    in the display's native orientation; viewports and scissors are in these image pixels;
    `{0, 0}` with no swap chain, which is the case while suspended or while the window is 0 in
    either dimension.
  - `SurfaceTransform swapChainTransform() const`: the swap chain's transform; `Identity` with
    no swap chain.
  - `ngen::platform::PixelSize swapChainWindowSize() const`: the swap chain's size in window
    orientation: `swapChainSize()` with width and height exchanged when the transform is
    `Rotate90` or `Rotate270`, else equal to it; `{0, 0}` with no swap chain.
  - `void waitIdle()`: blocks until the GPU has finished all submitted work.
  - `virtual ~Device()`: waits for the GPU, then frees every resource still alive. A `Device` is
    not copyable.

**Requirements:**
- Creating from a description that breaks a *Descriptions* requirement returns `InvalidArgument`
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
- A destroyed resource stays alive while a frame begun before `destroy` has not finished; it is
  freed by the first `beginFrame` (or the destructor) after that frame finishes, whether or not
  that `beginFrame` returns a command list.
- `swapChainTransform()` and `swapChainWindowSize()` change only when the swap chain is created
  or recreated, and a `CommandList` from `beginFrame` records for the values they return during
  that frame.

### CommandList  (ngen_rhi/include/ngen/rhi/command_list.h)

The abstract recorder for one frame's commands.

**Interface:**
- `void beginRendering(const ColorTarget&)`: starts rendering to this frame's swap chain image,
  with the full image as render area.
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
- `void barrier(const Barrier&)`: makes every earlier use of the target in `before` finish
  before any later use in `after`, and changes its state to `after`. A barrier whose `before`
  and `after` are both `ColorAttachment` orders one pass's colour writes before the next's.

**Requirements:**
- Misuse skips the command and sends an `Error` message to the sink:
  - any command called after `endFrame` (reported as called after `endFrame`, nothing else);
  - `draw`, `bindPipeline`, `bindVertexBuffer`, `bindGroup` or `pushConstants` outside
    `beginRendering`…`endRendering`;
  - `beginRendering` while rendering, or `endRendering` while not rendering;
  - `bindVertexBuffer` with a buffer lacking `BufferUsage::Vertex`, or an offset at or past the
    buffer's size;
  - the binding misuse of *Binding state* below;
  - `barrier` inside `beginRendering`…`endRendering`; `barrier` whose `before` is not the
    target's tracked state (the message names both states); `barrier` with `after` of
    `Undefined`; `barrier` on the swap chain image with `before` or `after` of `ShaderRead`,
    because the swap chain image is never read by shaders;
  - `barrier` on a `TestImage` (reported as a test-only target, nothing else), because a
    device has no image behind it. It is rejected before any state tracking, so the swap chain
    image's tracked state is unchanged by it.
- The command list tracks the swap chain image's state. It is `Undefined` at `beginFrame`, and
  each `barrier` on it leaves it in `after`.
- `beginRendering` on an image that is not in `ColorAttachment` first moves it there from its
  tracked state, as a barrier would; a `beginRendering` that fails makes no transition.
- `endFrame` moves the image from its tracked state to `Present`, unless it is already there.
- `setViewport` and `setScissor` may be called anywhere in a frame.
- `endFrame` with rendering still open sends an `Error` message and still submits.
- A null or stale handle passed to a command skips that command and sends an `Error` message
  naming it.
- In a GPU backend, each `beginRendering` sets the viewport and scissor to the full target
  image; a `setViewport` or `setScissor` lasts until the end of its pass.
- `bindGroup` and `pushConstants` are recorded only with a pipeline bound in that pass. A
  pipeline stays bound for the rest of the frame, but each `beginRendering` clears the bound
  groups and push constants, and so does each `bindPipeline`.

### Binding state  (ngen_rhi/include/ngen/rhi/binding_state.h)

The bind groups and push constants a command list has set, and the `CommandList` rules about
them, for every command list to share as `validate(Barrier, …)` is shared.

**Interface:**
- `class ResourceLiveness` (abstract): `bool isLive(BufferHandle) const`, and likewise for
  `TextureHandle` and `SamplerHandle`; a device implements it over its own handle pools. The
  free function `bool isLive(const ResourceLiveness&, const BindGroupEntry&)` answers for an
  entry's handle.
- `class BindingState`:
  - `void beginFrame()`: no pipeline is bound. `void beginPass()`: no pipeline is bound in the
    pass, and no group or push constants are set; the frame's pipeline stays bound.
  - `void bindPipeline(const GraphicsPipelineDescription&)`: binds the pipeline for the frame
    and in the pass, and clears every group and the push constants. It copies what the rules
    need of the pipeline, because the pipeline may be destroyed while bound.
  - `bool pipelineBound() const`: whether a pipeline has been bound in this frame.
  - `std::expected<void, ngen::Error> bindGroup(BindingSlot, const BindGroupDescription*, const ResourceLiveness&)`,
    `std::expected<void, ngen::Error> pushConstants(size_t size)` and
    `std::expected<void, ngen::Error> draw() const`: each checks its rules, and on success
    records what was set.

**Requirements:**
- A check that fails returns `InvalidArgument` with the message the command list sends to its
  sink, and changes nothing; the command list skips the command. Whether the command list is
  recording, and inside a pass, is the command list's to check first.
- `bindGroup` fails with no pipeline bound in the pass, for a slot that is not a `BindingSlot`,
  for a null group (the command list passes none for a null or stale handle), for a group one of
  whose resources has been destroyed (the message names the binding), and for a group whose
  layout differs from the bound pipeline's layout at that slot. Layouts are equal when their
  bindings are equal in order.
- `pushConstants` fails with no pipeline bound in the pass, or when `size` is not exactly the
  bound pipeline's `pushConstantSize`; a pipeline with `pushConstantSize` 0 accepts an empty
  `data`.
- `draw` fails while a slot whose layout in the bound pipeline is non-empty has no group bound in
  the pass, or while the pipeline's `pushConstantSize` is above 0 and no push constants were set
  in the pass since it was bound. With no pipeline bound it checks nothing.

### FakeDevice  (ngen_rhi/include/ngen/rhi/fake_device.h)

A `Device` that keeps resources in handle pools and records commands as values, for testing
code built on the RHI.

**Interface:**
- `explicit FakeDevice(DeviceDescription = {})`
- `using RecordedCommand = std::variant<…>`: one struct per `CommandList` call, holding its
  arguments, each comparable with `==`.
- `const std::vector<std::vector<RecordedCommand>> &frames() const`: the commands of each frame
  ended so far, in order.
- Recorded commands `BindGroupCommand { BindingSlot slot; BindGroupHandle group; }` and
  `PushConstantsCommand { std::vector<std::byte> data; }`.
- `size_t liveBuffers() const`, `liveShaders()`, `livePipelines()`, `liveTextures()`,
  `liveSamplers()`, `liveBindGroups()`: resources not yet freed.
- `void completeFrames()`: marks every submitted frame as finished on the "GPU". Until it is
  called, `FakeDevice` treats submitted frames as still executing, so deferred destruction can
  be tested; but a `beginFrame` that finds every frame slot busy finishes the oldest frame, as
  the GPU wait would. `waitIdle()` finishes every submitted frame.
- `void failNextBeginFrame(ngen::Error)`, `void failNextEndFrame(ngen::Error)`: the next call of
  that function returns the given error instead of doing its work. Each applies to one call and
  is then cleared.
- `void setSurfaceTransform(SurfaceTransform)`: the transform the fake surface reports,
  `Identity` until called. It takes effect at the next `beginFrame` that is not failed, while a
  window is attached and not suspended, as a resize does: from then `swapChainTransform()`
  returns it, and `swapChainSize()` is the window size with width and height exchanged for
  `Rotate90` and `Rotate270`.

**Requirements:**
- `FakeDevice` keeps every requirement of `Device` and `CommandList`, including the validation
  of descriptions, handles and call order.
- `attachWindow` accepts any `NativeWindow`; `beginFrame` returns `nullptr` before it.
- It records only the commands actually called (no default viewport or scissor), and keeps a
  buffer's size and usage but not its contents. It keeps a texture's description but not its
  pixels, a sampler's description, and a bind group's description (so the handles it was made
  from). `writeTexture` finishes every submitted frame, as the GPU wait would.
- Its command list checks bind groups and push constants with a `BindingState`.
- `barrier` is recorded as the `Barrier` it was given. The transition `beginRendering` makes for
  itself is recorded as a `Barrier` just before the `beginRendering` command. The transition
  `endFrame` makes is not recorded.
- A `beginFrame` failed through `failNextBeginFrame` begins no frame and returns no command
  list; it does none of its work, so it frees no finished resources and applies no pending
  resize. An `endFrame` failed through `failNextEndFrame` still ends the open frame, so the next
  `beginFrame` can begin one, but the frame is not added to `frames()`; it counts as submitted,
  so resources destroyed during it are freed once frames are completed. Neither sends a message
  to the sink. A pending failure is used by the next call even when that call is misuse (a
  `beginFrame` while recording, an `endFrame` with no open frame, which then ends nothing). A
  failure set again before it is used replaces the earlier one, and a pending failure affects no
  other call.
- `FakeDevice` and its command list derive from `Device` and `CommandList` directly; a backend
  adds its own classes beneath the same bases.

**Acceptance:**
- A buffer destroyed during frame 1 is still counted by `liveBuffers()` after `endFrame`; after
  `completeFrames()` and the next `beginFrame`, it is not.
- A frame that records `beginRendering`, `bindPipeline(p)`, `bindVertexBuffer(0, b)`, `draw(3)`,
  `endRendering` appears in `frames()` as exactly `Barrier{SwapChainImage, Undefined, ColorAttachment}`
  then those five commands, with those arguments.
- A frame recording `barrier({SwapChainImage, Undefined, ColorAttachment})`, a pass,
  `barrier({SwapChainImage, ColorAttachment, ColorAttachment})` and a second pass records both
  barriers and no other.
- `barrier({SwapChainImage, ColorAttachment, Present})` at the start of a frame records nothing
  and sends one `Error` message naming `Undefined` and `ColorAttachment`.
- `barrier({TestImage{1}, Undefined, ShaderRead})` records nothing and sends one `Error`
  message naming the test-only target.
- `draw(3)` before `beginRendering` records nothing and sends one `Error` message to the sink.
- After `onSuspended`, `beginFrame` returns `nullptr`; after `onResumed`, it returns a command list.
- `createPipeline` with an attribute naming binding 1 when only binding 0 exists returns
  `InvalidArgument`.
- A 4 × 2 texture accepts a 32-byte `writeTexture`; 31 or 33 bytes return `InvalidArgument`.
- A texture of width 0, or of width 4097, makes `createTexture` return `InvalidArgument` naming
  `width`.
- A texture and a sampler destroyed during frame 1 are still counted by `liveTextures()` and
  `liveSamplers()` after `endFrame`; after `completeFrames()` and the next `beginFrame`, they are
  not. A bind group destroyed during frame 1 is counted by `liveBindGroups()` likewise.
- With a pipeline whose `Material` layout is `{0: SampledTexture, 1: Sampler}` and
  `pushConstantSize` 8, a pass recording `bindPipeline`, `bindGroup(Material, g)`,
  `pushConstants(8 bytes)`, `draw(4)` records those four commands with those arguments.
- In that pass, `draw(4)` with no group bound records nothing and sends one `Error` message; so
  does `bindGroup(Material, g)` after the texture `g` was made from is destroyed.
- With that pipeline bound, `pushConstants` of 4 bytes records nothing and sends one `Error`
  message.
- `createBindGroup` with layout `{0: SampledTexture}` and an entry giving a `SamplerHandle` at
  binding 0 returns `InvalidArgument` naming binding 0.
- A bind group created after `beginFrame` is accepted by `bindGroup` in that frame's pass.
- A pipeline with 13 `UniformBuffer` bindings across its layouts makes `createPipeline` return
  `InvalidArgument`.
- With a window of 640 × 480 attached, after `setSurfaceTransform(Rotate90)` and a `beginFrame`,
  `swapChainTransform()` is `Rotate90`, `swapChainSize()` is 480 × 640 and
  `swapChainWindowSize()` is 640 × 480; before that `beginFrame` they are `Identity`, 640 × 480
  and 640 × 480. With no window attached, `swapChainTransform()` is `Identity` and both sizes are
  `{0, 0}`.


## Pending changes

### Index buffers  [ready]

**Blocked by:** [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [Lit meshes (forward)](../README.md)

**Brief:** Buffers can hold indices, and a command list can bind an index buffer and draw indexed,
so meshes can share vertices between triangles. Both `FakeDevice` and the Vulkan backend support it.

**Changes:**
- **Replace** (Scope, Out): "Index buffers and compute (later milestones)." with "Compute (a later
  milestone)."
- **Replace** (Descriptions, Interface): "`enum class BufferUsage : uint32_t { Vertex = 1, Uniform = 2 }`"
  with "`enum class BufferUsage : uint32_t { Vertex = 1, Uniform = 2, Index = 4 }`".
- **Add** (Descriptions, Interface): `enum class IndexType { Uint16, Uint32 }`: 2 and 4 bytes per
  index.
- **Add** (CommandList, Interface): `void bindIndexBuffer(BufferHandle, IndexType, uint64_t offset = 0)`:
  the index buffer for the indexed draws that follow in the pass.
- **Add** (CommandList, Interface): `void drawIndexed(uint32_t indexCount, uint32_t instanceCount = 1, uint32_t firstIndex = 0, int32_t vertexOffset = 0, uint32_t firstInstance = 0)`:
  draws `indexCount` vertices whose numbers are the bound indices from `firstIndex`, each plus
  `vertexOffset`.
- **Add** (CommandList, Requirements), to the misuse list: `bindIndexBuffer` or `drawIndexed`
  outside `beginRendering`…`endRendering`; `bindIndexBuffer` with a buffer lacking
  `BufferUsage::Index`, or an offset at or past the buffer's size or not a multiple of the index
  size; `drawIndexed` with no index buffer bound in the pass.
- **Replace** (CommandList, Requirements): "A pipeline stays bound for the rest of the frame, but
  each `beginRendering` clears the bound groups and push constants, and so does each
  `bindPipeline`." with "A pipeline stays bound for the rest of the frame, but each
  `beginRendering` clears the bound groups, push constants and index buffer, and each
  `bindPipeline` clears the bound groups and push constants."
- **Add** (Binding state, Requirements): `drawIndexed` is checked as `draw` is.
- **Add** (FakeDevice, Interface): recorded commands
  `BindIndexBufferCommand { BufferHandle buffer; IndexType type; uint64_t offset; }` and
  `DrawIndexedCommand { uint32_t indexCount; uint32_t instanceCount; uint32_t firstIndex; int32_t vertexOffset; uint32_t firstInstance; }`.
- **Add** (FakeDevice, Acceptance): a pass recording `bindPipeline(p)`, `bindVertexBuffer(0, v)`,
  `bindIndexBuffer(i, Uint16)`, `drawIndexed(6)` records those four commands with those
  arguments; `drawIndexed(6)` in a new pass with no `bindIndexBuffer` records nothing and sends one
  `Error` message; `bindIndexBuffer(i, Uint32, 2)` records nothing and sends one `Error` message;
  `bindIndexBuffer(v, Uint16)` on a buffer made with only `BufferUsage::Vertex` records nothing and
  sends one `Error` message naming the usage.
- **Add** (RHI Vulkan backend › Constraints and key decisions): a buffer with `BufferUsage::Index`
  is created with `VK_BUFFER_USAGE_INDEX_BUFFER_BIT`. `bindIndexBuffer` is `vkCmdBindIndexBuffer`
  with `VK_INDEX_TYPE_UINT16` or `VK_INDEX_TYPE_UINT32`, and `drawIndexed` is `vkCmdDrawIndexed`;
  `drawIndexed` with no pipeline bound, or a binding the pipeline reads unbound, is skipped with an
  `Error` message as `draw` is.
- **Add** (RHI Vulkan backend › VulkanDevice, Acceptance; a `gpu` test): a pipeline drawing a quad
  from 4 vertices and 6 `Uint16` indices with `drawIndexed(6)` renders 3 frames with no `Warning`
  or `Error` message to the sink.

**Read first:** `ngen_rhi/include/ngen/rhi/descriptions.h`, `command_list.h`, `binding_state.h`,
`fake_device.h` and their sources; `ngen_rhi_vulkan/source/` (the command list's `draw` and
`bindVertexBuffer`, and buffer creation).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_rhi/include/ngen/rhi/descriptions.h `BufferUsage`, `IndexType` | modify | code |
| ngen_rhi/include/ngen/rhi/command_list.h, ngen_rhi/source/ (command list, binding state, `FakeDevice`) | modify | code |
| ngen_rhi/include/ngen/rhi/fake_device.h (recorded commands) | modify | code |
| ngen_rhi_vulkan/source/ (buffer usage, command list) | modify | code |
| ngen_rhi/tests/, ngen_rhi_vulkan/tests/ | modify | code |

**Fixed:** the names and signatures above; `Index = 4`.
**Free:** how the index buffer's binding is tracked in each command list.
**Guardrails:** `vertexOffset` is signed and added to each index, as Vulkan's is.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a
  test · the Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none beyond the `gpu` test; the mesh example shows it at the milestone check.

**Delegation:** Sonnet implementer, full review. A public RHI interface the renderer builds on.

### Depth targets  [ready]

**Blocked by:** [RHI](rhi.md) › `Index buffers`, [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [Lit meshes (forward)](../README.md)

**Brief:** A pass can render with a depth buffer, and a pipeline can test and write depth, so
3D meshes draw with correct occlusion. The device owns one depth image matched to the swap
chain, in a format the backend chooses; `beginRendering` takes an optional depth target beside
the colour target; `GraphicsPipelineDescription` gains depth state; depth uses reversed-Z.
Both `FakeDevice` and the Vulkan backend support it.

**Changes:**
- **Replace** (Scope, In): "Barriers on the swap chain image, and the resource states they move
  between." with "Barriers on the swap chain image and the swap chain's depth image, and the
  resource states they move between."
- **Add** (Constraints and key decisions): depth is reversed-Z: a depth target clears to 0 and
  nearer fragments have greater depth, because it keeps precision at distance with a float
  format. A projection built for this RHI maps the near plane to 1 and the far plane to 0.
- **Add** (Descriptions, Interface):
  - `enum class DepthFormat { D32Float, X8D24Unorm, D16Unorm }`: the depth image's format,
    depth only, with no stencil.
  - `enum class CompareOp { Less, LessOrEqual, Greater, GreaterOrEqual, Always }`
  - `struct DepthState { bool test = false; bool write = false; CompareOp compare = Greater; }`:
    a pipeline *uses depth* when `test` is set. Comparable with `==`.
  - `struct DepthTarget { LoadOp load = Clear; StoreOp store = DontCare; float clearDepth = 0; }`,
    comparable with `==`.
  - `struct SwapChainDepth {}`: names the swap chain's depth image, comparable with `==`.
- **Replace** (Descriptions, Interface), in `GraphicsPipelineDescription`: "uint32_t pushConstantSize = 0; }"
  with "uint32_t pushConstantSize = 0; DepthState depth; }", so existing pipelines use no depth.
- **Replace** (Descriptions, Interface): "`enum class ResourceState { Undefined, ColorAttachment, ShaderRead, Present }`"
  with "`enum class ResourceState { Undefined, ColorAttachment, DepthAttachment, ShaderRead, Present }`".
- **Replace** (Descriptions, Interface): "`using BarrierTarget = std::variant<SwapChainImage, TestImage>`"
  with "`using BarrierTarget = std::variant<SwapChainImage, SwapChainDepth, TestImage>`".
- **Replace** (Descriptions, Interface), in `validate(Barrier, trackedState)`: "checked in order:
  `ShaderRead` on the swap chain image, `after` of `Undefined`, then `before` not matching
  `trackedState`." with "checked in order: a state the target never takes (`ShaderRead` or
  `DepthAttachment` on the swap chain image; `ColorAttachment`, `ShaderRead` or `Present` on the
  depth image), `after` of `Undefined`, then `before` not matching `trackedState`."
- **Add** (Descriptions, Requirements): a `DepthState` with `write` set and `test` unset is
  `InvalidArgument` from `createPipeline`, because depth is written only by fragments that pass
  the test. `clearDepth` is 0 to 1.
- **Add** (Device, Interface): `DepthFormat depthFormat() const`: the format of the depth
  image, chosen when the device is created and fixed for its life.
- **Add** (Device, Requirements): while a swap chain exists, the device owns one depth image of
  `swapChainSize()`, created, recreated and destroyed with the swap chain. It is the only depth
  image, used by every frame.
- **Replace** (CommandList, Interface): "`void beginRendering(const ColorTarget&)`: starts
  rendering to this frame's swap chain image, with the full image as render area." with
  "`void beginRendering(const ColorTarget&, const DepthTarget* depth = nullptr)`: starts
  rendering to this frame's swap chain image, and with `depth` to the depth image too, with the
  full image as render area. The pass *has depth* when `depth` is given."
- **Add** (CommandList, Requirements), to the misuse list: `bindPipeline` with a pipeline that
  uses depth in a pass without depth, or one that does not in a pass with depth (the message
  says which); the draws that follow record nothing until a matching pipeline is bound;
  `beginRendering` with `clearDepth` outside 0 to 1.
- **Replace** (CommandList, Requirements): "The command list tracks the swap chain image's
  state. It is `Undefined` at `beginFrame`, and each `barrier` on it leaves it in `after`." with
  "The command list tracks the state of the swap chain image and of the depth image. Each is
  `Undefined` at `beginFrame`, and each `barrier` on it leaves it in `after`."
- **Add** (CommandList, Requirements): `beginRendering` with a depth target moves the depth
  image to `DepthAttachment` from its tracked state, as it does the colour image, after the
  colour image's transition; a `beginRendering` that fails makes neither. `endFrame` leaves the
  depth image as it is.
- **Add** (FakeDevice, Interface): `depthFormat()` is `D32Float`.
- **Add** (FakeDevice, Requirements): the depth transition `beginRendering` makes is recorded
  as a `Barrier` just before the `beginRendering` command, after the colour image's. The
  recorded `beginRendering` command holds the `ColorTarget` and an `std::optional<DepthTarget>`.
- **Add** (FakeDevice, Acceptance):
  - A frame recording `beginRendering(color, &depth)` with a default `DepthTarget` records
    `Barrier{SwapChainImage, Undefined, ColorAttachment}`, `Barrier{SwapChainDepth, Undefined, DepthAttachment}`,
    then the `beginRendering` command with that depth target.
  - A second pass with depth in the same frame records no depth barrier.
  - A pipeline with `DepthState{true, true}` bound in a pass without depth, and a pipeline with
    the default `DepthState` bound in a pass with depth, each record nothing and send one
    `Error` message; a `draw(3)` after either records nothing.
  - `createPipeline` with `DepthState{false, true}` returns `InvalidArgument`.
  - `barrier({SwapChainDepth, Undefined, ColorAttachment})` and
    `barrier({SwapChainImage, Undefined, DepthAttachment})` each record nothing and send one
    `Error` message.
- **Add** (RHI Vulkan backend › Constraints and key decisions):
  - The depth format is the first of `D32_SFLOAT`, `X8_D24_UNORM_PACK32` and `D16_UNORM` the
    physical device supports as an optimal-tiling depth attachment.
  - The depth image is a device-local VMA image with `DEPTH_STENCIL_ATTACHMENT` usage and a
    depth-aspect view, made at `swapChainSize()` with the swap chain and destroyed with it
    (recreation, a 0-sized window, `onSuspended`).
  - Render passes are cached per (colour format, colour `LoadOp`, `StoreOp`, and none or the
    depth `LoadOp` and `StoreOp`); a pass with depth uses the depth format as its second
    attachment, starting and ending in `DEPTH_STENCIL_ATTACHMENT_OPTIMAL`. Each swap chain image
    has a colour-only framebuffer and a colour-and-depth framebuffer, both rebuilt at recreation.
  - A pipeline variant for a pipeline that uses depth is created against a pass with depth; one
    that does not, against a pass without. `DepthState` maps to the pipeline's depth test,
    write and compare op.
  - A `Load` depth pass while the depth image's tracked state is `Undefined` uses the
    `DontCare` pass, as the colour image does.
  - Barrier state mapping for the depth image: `Undefined` → `UNDEFINED`, `LATE_FRAGMENT_TESTS`,
    depth-attachment write; `DepthAttachment` → `DEPTH_STENCIL_ATTACHMENT_OPTIMAL`,
    `EARLY_FRAGMENT_TESTS | LATE_FRAGMENT_TESTS`, depth-attachment read and write; aspect
    `DEPTH`. `Undefined`'s stage and access order a frame's first depth use after every earlier
    frame's depth writes, because one depth image serves every frame in flight.
- **Add** (RHI Vulkan backend › VulkanDevice, Acceptance; a `gpu` test): two overlapping
  triangles drawn with depth test and write, the nearer one second and then first, render 3
  frames each with no `Warning` or `Error` message to the sink; a resize between frames
  recreates the depth image with no message either.

**Read first:** `ngen_rhi/include/ngen/rhi/descriptions.h`, `command_list.h`, `device.h`,
`fake_device.h` and their sources; `ngen_rhi_vulkan/source/` (render pass cache, pipeline
variants, barriers, swap chain recreation).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_rhi/include/ngen/rhi/descriptions.h | modify | code |
| ngen_rhi/include/ngen/rhi/command_list.h, device.h, ngen_rhi/source/ (barrier validation, command list) | modify | code |
| ngen_rhi/include/ngen/rhi/fake_device.h and its source | modify | code |
| ngen_rhi_vulkan/source/ (device, swap chain, render passes, pipelines, barriers) | modify | code |
| ngen_rhi/tests/, ngen_rhi_vulkan/tests/ | modify | code |

**Fixed:** the names, signatures and defaults above; reversed-Z (clear 0, `Greater`); the format
preference order; one depth image owned by the device.
**Free:** how the render pass and framebuffer caches are keyed internally; where the depth image
lives in the backend's classes.
**Guardrails:** existing `beginRendering(color)` calls and pipelines keep their behaviour and
record exactly what they recorded. The Vulkan 1.1 layout is `DEPTH_STENCIL_ATTACHMENT_OPTIMAL`
(the depth-only layouts are Vulkan 1.2).

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a
  test · the Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none beyond its `gpu` test; the mesh example shows it at the milestone check.

**Delegation:** Sonnet implementer, full review. A public RHI interface, with a Vulkan render pass
change the swap chain recreation path shares.
