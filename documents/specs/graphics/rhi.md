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
- Barriers on the swap chain image and the swap chain's depth image, and the resource states
  they move between.

**Out (non-goals):**
- Compute (a later milestone). Textures that are rendered to, mipmaps,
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
- The RHI's depth convention is reversed-Z: nearer fragments have greater depth, because it
  keeps precision at distance with a float format. The defaults follow it (`clearDepth` 0,
  compare `Greater`), and a projection built for this RHI maps the near plane to 1 and the far
  plane to 0. Other clear values and compare ops are valid; the convention fixes only the
  defaults.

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
- `enum class BufferUsage : uint32_t { Vertex = 1, Uniform = 2, Index = 4 }`, a flag set with `|` and `&`
- `struct BufferDescription { uint64_t size; BufferUsage usage; }`: buffers are host-visible in
  this milestone.
- `enum class IndexType { Uint16, Uint32 }`: 2 and 4 bytes per index.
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
- `struct GraphicsPipelineDescription { ShaderEntry vertex; ShaderEntry fragment; std::vector<VertexBinding> bindings; std::vector<VertexAttribute> attributes; Topology topology = TriangleList; CullMode cull = Back; FrontFace frontFace = Clockwise; PolygonMode polygonMode = Fill; BlendMode blend = Opaque; std::array<BindGroupLayout, kBindingSlotCount> groups; uint32_t pushConstantSize = 0; DepthState depth; }`:
  the pipeline renders to the swap chain's colour format; viewport and scissor are set while
  recording. `groups` is indexed by `BindingSlot`, every layout empty by default; push constants
  are visible to the vertex and fragment stages. The default `depth` uses no depth.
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
  `ShaderDescription`, `GraphicsPipelineDescription`, `TextureDescription`, `DepthTarget` and
  `BindGroupDescription`: checks the requirements below, for every backend to share. Whether a
  bind group's handles are live, and a uniform buffer's usage, are the device's to check.
- `ColorTarget` compares with `==`.
- `enum class LoadOp { Load, Clear, DontCare }`, `enum class StoreOp { Store, DontCare }`
- `struct ColorTarget { LoadOp load = Clear; StoreOp store = Store; std::array<float, 4> clearColor = {0, 0, 0, 1}; }`
- `enum class DepthFormat { D32Float, X8D24Unorm, D16Unorm }`: the depth image's format, depth
  only, with no stencil.
- `enum class CompareOp { Less, LessOrEqual, Greater, GreaterOrEqual, Always }`
- `struct DepthState { bool test = false; bool write = false; CompareOp compare = Greater; }`: a
  pipeline *uses depth* when `test` is set. Comparable with `==`.
- `struct DepthTarget { LoadOp load = Clear; StoreOp store = DontCare; float clearDepth = 0; }`,
  comparable with `==`.
- `enum class SurfaceTransform { Identity, Rotate90, Rotate180, Rotate270 }`: the clockwise
  rotation, as the viewer sees it, that content must be drawn with so that it appears upright
  once presented.
- `enum class ResourceState { Undefined, ColorAttachment, DepthAttachment, ShaderRead, Present }`: how a
  resource is used. `Undefined` means its contents may be discarded.
- `struct SwapChainImage {}`: names this frame's swap chain image, comparable with `==`.
- `struct SwapChainDepth {}`: names the swap chain's depth image, comparable with `==`.
- `struct TestImage { uint32_t id; }`: a test-only target, comparable with `==`, for code that
  only computes barriers (such as a render graph's `compile`). Shaders may read it.
- `using BarrierTarget = std::variant<SwapChainImage, SwapChainDepth, TestImage>`: what a barrier applies to.
  Every place that visits it uses `std::visit` with one case per alternative, so a target
  added later fails to compile wherever it is unhandled.
- `struct Barrier { BarrierTarget target; ResourceState before = ResourceState::Undefined; ResourceState after = ResourceState::Undefined; }`,
  comparable with `==`.
- `std::expected<void, ngen::Error> validate(const Barrier&, ResourceState trackedState)`: the
  barrier rules below, for every backend to share. A barrier breaking several rules gets one
  error, checked in order: a state the target never takes (`ShaderRead` or `DepthAttachment` on
  the swap chain image; `ColorAttachment`, `ShaderRead` or `Present` on the depth image), `after`
  of `Undefined`, then `before` not matching `trackedState`.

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
  to any target, and accepts every state on it.
- A `DepthState` with `write` set and `test` unset is `InvalidArgument` from `createPipeline`,
  because depth is written only by fragments that pass the test.
- A `DepthTarget`'s `clearDepth` is finite and from 0 to 1.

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
  - `DepthFormat depthFormat() const`: the format of the depth image, chosen when the device is
    created and fixed for its life.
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
  - `bindVertexBuffer` with a buffer lacking `BufferUsage::Vertex`, or an offset at or past the
    buffer's size;
  - `bindIndexBuffer` or `drawIndexed` outside `beginRendering`…`endRendering`; `bindIndexBuffer`
    with a buffer lacking `BufferUsage::Index`, or an offset at or past the buffer's size or not a
    multiple of the index size; `drawIndexed` with no index buffer bound in the pass;
  - the binding misuse of *Binding state* below, including a `bindPipeline` whose depth use
    does not match the pass's, and the draws refused after it;
  - `beginRendering` with a `clearDepth` that is not finite or is outside 0 to 1;
  - `barrier` inside `beginRendering`…`endRendering`; `barrier` whose `before` is not the
    target's tracked state (the message names both states); `barrier` with `after` of
    `Undefined`; `barrier` on the swap chain image with `before` or `after` of `ShaderRead`,
    because the swap chain image is never read by shaders;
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

### Binding state  (ngen_rhi/include/ngen/rhi/binding_state.h)

The bind groups, push constants and index buffer a command list has set, and the `CommandList` rules about
them, for every command list to share as `validate(Barrier, …)` is shared.

**Interface:**
- `class ResourceLiveness` (abstract): `bool isLive(BufferHandle) const`, and likewise for
  `TextureHandle` and `SamplerHandle`; a device implements it over its own handle pools. The
  free function `bool isLive(const ResourceLiveness&, const BindGroupEntry&)` answers for an
  entry's handle.
- `class BindingState`:
  - `void beginFrame()`: no pipeline is bound. `void beginPass(bool hasDepth)`: no pipeline is
    bound in the pass, and no group, push constants or index buffer are set; the frame's
    pipeline stays bound. `hasDepth` says whether the pass has depth.
  - `std::expected<void, ngen::Error> bindPipeline(const GraphicsPipelineDescription&)`: binds
    the pipeline for the frame and in the pass, and clears every group and the push constants.
    It copies what the rules need of the pipeline, because the pipeline may be destroyed while
    bound.
  - `bool pipelineBound() const`: whether a pipeline has been bound in this frame.
  - `std::expected<void, ngen::Error> bindGroup(BindingSlot, const BindGroupDescription*, const ResourceLiveness&)`,
    `std::expected<void, ngen::Error> pushConstants(size_t size)` and
    `std::expected<void, ngen::Error> bindIndexBuffer(BufferUsage, uint64_t size, IndexType, uint64_t offset)`
    (given the buffer's usage and size; the command list checks the handle),
    `std::expected<void, ngen::Error> draw() const` and
    `std::expected<void, ngen::Error> drawIndexed() const`: each checks its rules, and on success
    records what was set.

**Requirements:**
- A check that fails returns `InvalidArgument` with the message the command list sends to its
  sink, and changes nothing; the command list skips the command. Whether the command list is
  recording, and inside a pass, is the command list's to check first.
- `bindPipeline` fails when the pipeline uses depth and the pass has none, or the pass has
  depth and the pipeline does not use it; the message says which. A failed `bindPipeline` still
  drops the pipeline bound before it, so the draws that follow fail until a matching pipeline is
  bound.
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
  in the pass since it was bound. It also fails while the bound pipeline's depth use does not
  match the pass's, which a pipeline bound in an earlier pass can cause, because a GPU cannot
  draw with a pipeline made for an incompatible pass; after a refused `bindPipeline` its
  message names that refusal when the pass's depth use matches the refused pipeline. With no
  pipeline bound it checks nothing.
- `drawIndexed` fails with no index buffer bound in the pass, and is otherwise checked as `draw`
  is.

### FakeDevice  (ngen_rhi/include/ngen/rhi/fake_device.h)

A `Device` that keeps resources in handle pools and records commands as values, for testing
code built on the RHI.

**Interface:**
- `explicit FakeDevice(DeviceDescription = {})`
- `using RecordedCommand = std::variant<…>`: one struct per `CommandList` call, holding its
  arguments, each comparable with `==`.
- `const std::vector<std::vector<RecordedCommand>> &frames() const`: the commands of each frame
  ended so far, in order.
- `depthFormat()` is `D32Float`.
- Recorded commands `BeginRenderingCommand { ColorTarget color; std::optional<DepthTarget> depth; }`,
  `BindIndexBufferCommand { BufferHandle buffer; IndexType type; uint64_t offset; }`,
  `DrawIndexedCommand { uint32_t indexCount; uint32_t instanceCount; uint32_t firstIndex; int32_t vertexOffset; uint32_t firstInstance; }`,
  `BindGroupCommand { BindingSlot slot; BindGroupHandle group; }` and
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
  itself is recorded as a `Barrier` just before the `beginRendering` command, the colour image's
  first and then the depth image's. The transition `endFrame` makes is not recorded.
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
- A pass recording `bindPipeline(p)`, `bindVertexBuffer(0, v)`, `bindIndexBuffer(i, Uint16)`,
  `drawIndexed(6)` records those four commands with those arguments; `drawIndexed(6)` in a new
  pass with no `bindIndexBuffer` records nothing and sends one `Error` message;
  `bindIndexBuffer(i, Uint32, 2)` records nothing and sends one `Error` message;
  `bindIndexBuffer(v, Uint16)` on a buffer made with only `BufferUsage::Vertex` records nothing and
  sends one `Error` message naming the usage.
- A frame recording `beginRendering(color, &depth)` with a default `DepthTarget` records
  `Barrier{SwapChainImage, Undefined, ColorAttachment}`, `Barrier{SwapChainDepth, Undefined, DepthAttachment}`,
  then the `beginRendering` command with that depth target. A second pass with depth in the same
  frame records no depth barrier.
- A pipeline with `DepthState{true, true}` bound in a pass without depth, and a pipeline with the
  default `DepthState` bound in a pass with depth, each record nothing and send one `Error`
  message; a `draw(3)` after either records nothing.
- `createPipeline` with `DepthState{false, true}` returns `InvalidArgument`.
- `barrier({SwapChainDepth, Undefined, ColorAttachment})` and
  `barrier({SwapChainImage, Undefined, DepthAttachment})` each record nothing and send one
  `Error` message.
- `beginRendering(color, &depth)` with a NaN `clearDepth` records nothing (no barrier and no
  `beginRendering` command) and sends one `Error` message.


## Pending changes

### Shared vertex-binding checks  [ready]

**Blocked by:** [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [One RHI contract](../README.md)

**Brief:** `BindingState` checks `bindVertexBuffer` and the vertex bindings a draw reads, so both
command lists apply the same rules with the same messages. Rules that only the Vulkan backend
applied (a binding limit, no draw without a pipeline, no draw with a binding the pipeline reads
left unbound) become part of the RHI contract.

**Changes:**
- **Add** (Descriptions › Interface): `constexpr uint32_t kMaxVertexBindings = 16`, the vertex
  binding numbers a pipeline and `bindVertexBuffer` may use, because 16 is the
  `maxVertexInputBindings` every Vulkan device supports.
- **Add** (Descriptions › Requirements): every `VertexBinding`'s `binding` is below
  `kMaxVertexBindings`.
- **Add** (Binding state › Interface): `std::expected<void, ngen::Error> bindVertexBuffer(uint32_t binding, BufferUsage, uint64_t size, uint64_t offset)`,
  given the buffer's usage and size (the command list checks the handle).
- **Replace** (Binding state › Goal sentence under the heading): "The bind groups, push constants and index buffer a command list has set" → "The bind groups, push constants, index buffer and vertex buffers a command list has set".
- **Add** (Binding state › Requirements): `bindVertexBuffer` fails for a buffer lacking
  `BufferUsage::Vertex`, an offset at or past the buffer's size, or a binding at or past
  `kMaxVertexBindings`, checked in that order. A bound vertex buffer stays bound for the rest of
  the frame, across passes and pipeline binds. `bindPipeline` keeps the binding numbers of the
  pipeline's `bindings`.
- **Replace** (Binding state › Requirements, the `draw` rule): "With no pipeline bound it checks
  nothing." → "`draw` fails with no pipeline bound in the frame (`draw: no pipeline is bound`).
  Its checks run in this order: no pipeline, depth use, a refused `bindPipeline`, then a binding
  of the pipeline's `bindings` with no vertex buffer bound in the frame (the message names the
  binding), then the groups, then the push constants."
- **Replace** (CommandList › Requirements): "`bindVertexBuffer` with a buffer lacking
  `BufferUsage::Vertex`, or an offset at or past the buffer's size;" → "the vertex-buffer misuse
  of *Binding state*: `bindVertexBuffer`'s usage, offset and binding, and `draw` or `drawIndexed`
  with no pipeline bound or with a binding the pipeline reads unbound;".
- **Replace** (FakeDevice › Requirements): "Its command list checks bind groups and push
  constants with a `BindingState`." → "Its command list checks bind groups, push constants,
  index buffers and vertex buffers with a `BindingState`."
- **Add** (FakeDevice › Acceptance): `draw(3)` in a pass with no pipeline bound in the frame
  records nothing and sends one `Error` message; with a pipeline reading bindings 0 and 1 and
  only binding 0 bound, `draw(3)` records nothing and sends one `Error` message naming binding
  1; `bindVertexBuffer(16, v)` records nothing and sends one `Error` message; a vertex buffer
  bound in one pass still satisfies a draw in the next pass of that frame.
- **Add** (Descriptions › Acceptance, under Requirements): `createPipeline` with a
  `VertexBinding` of binding 16 returns `InvalidArgument` naming `bindings`.
- **Replace** (RHI Vulkan backend › VulkanDevice › Requirements): "Beyond the RHI's misuse rules,
  the command list skips with an `Error` message: `setScissor` with a negative x or y,
  `bindVertexBuffer` at or past `maxVertexInputBindings`, `draw` with no pipeline bound, and
  `draw` while a binding the pipeline reads is unbound." → "Beyond the RHI's misuse rules, the
  command list skips with an `Error` message `setScissor` with a negative x or y."
- **Remove** (RHI Vulkan backend › Constraints): "`drawIndexed` with no pipeline bound, or a
  binding the pipeline reads unbound, is skipped with an `Error` message as `draw` is."

**Read first:** `ngen_rhi/source/binding_state.cpp`, `ngen_rhi/source/fake_device.cpp`
(`FakeCommandList`), `ngen_rhi_vulkan/source/command_list.cpp` (`requireVertexBuffers`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_rhi/include/ngen/rhi/binding_state.h`, `ngen_rhi/source/binding_state.cpp` | modify | code |
| `ngen_rhi/source/fake_device.cpp` `FakeCommandList` | modify | code |
| `ngen_rhi_vulkan/source/command_list.h/.cpp`: `pipelineBindings_`, `boundBindings_`, `requireVertexBuffers` removed | modify | code |
| `ngen_rhi/tests`, `ngen_rhi_vulkan/tests/window_tests.cpp` | modify | code |

**Fixed:** the messages come from `BindingState`, so both command lists send the same text.
**Free:** how `BindingState` stores the bound and read bindings; the tests.
**Guardrails:** the Vulkan command list calls `vkCmdBindVertexBuffers` only after
`BindingState::bindVertexBuffer` succeeds, and draws only after `BindingState::draw` does.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · build and
  tests pass on this machine, `gpu` included, existing tests each checking what they checked ·
  `grep maxVertexInputBindings ngen_rhi_vulkan/source/command_list.cpp` finds nothing.
- *Human check:* none beyond the milestone check, which proves the shared rules on both backends.

**Delegation:** Sonnet implementer, full review. Moves checks into shared code that both backends rely on.

### Shared command checker  [ready]

**Blocked by:** [RHI](rhi.md) › `Shared vertex-binding checks`, [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [One RHI contract](../README.md)

**Brief:** One class in `ngen_rhi`, `CommandState`, holds what both command lists track and
check apart from recording: whether a frame is recording and a pass is open, each barrier
target's tracked state, the transitions `beginRendering` and `endFrame` make, the scissor rule
and the `BindingState`. `FakeCommandList` and the Vulkan command list keep only their recording,
so every misuse case is rejected with the same message by both, and a `gpu` test proves it.

**Changes:**
- **Add** (Modules and interfaces, a new module after *Binding state*):

  > ### Command state  (ngen_rhi/include/ngen/rhi/command_state.h)
  >
  > What a command list tracks across one frame, and every `CommandList` rule about it, for
  > every command list to share: each method checks a command's rules and, on success, updates
  > the state; the command list then records the command, or skips it and sends the error's
  > message to its sink.
  >
  > **Interface:**
  > - `class CommandState`:
  >   - `void beginFrame()`: recording, no pass open, every tracked target `Undefined`, and
  >     `bindings().beginFrame()`.
  >   - `std::expected<void, ngen::Error> require(const char *command, bool inPass) const`:
  >     fails with `<command> called after endFrame` when not recording, then, with `inPass`,
  >     with `<command>: called outside beginRendering and endRendering` when no pass is open.
  >   - `std::expected<ResourceState, ngen::Error> state(const BarrierTarget&) const`: the
  >     state tracked for the target; for a `TestImage`, `barrier: a TestImage is a test-only
  >     target with no image behind it`. Tracked states change only through `CommandState`'s
  >     own methods.
  >   - `std::expected<void, ngen::Error> barrier(const Barrier&)`: recording, no pass open, a
  >     tracked target, then `validate(Barrier, trackedState)`; on success the target's state is
  >     `after`.
  >   - `struct PassBegin { std::optional<Barrier> color; std::optional<Barrier> depth; }`: the
  >     transitions a pass makes for itself, colour first.
  >   - `std::expected<PassBegin, ngen::Error> checkBeginRendering(const DepthTarget*) const`:
  >     recording, no pass open, a valid depth target (`beginRendering: ` and `validate`'s
  >     message); returns the transitions without making them.
  >   - `void beginRendering(const PassBegin&, bool hasDepth)`: makes them, opens the pass and
  >     calls `bindings().beginPass(hasDepth)`.
  >   - `std::expected<void, ngen::Error> endRendering()`: recording, then a pass open
  >     (`endRendering: not rendering`).
  >   - `std::expected<void, ngen::Error> setScissor(int32_t x, int32_t y) const`: recording,
  >     then x and y not negative.
  >   - `struct FrameEnd { std::optional<ngen::Error> openPass; std::optional<Barrier> present; }` and
  >     `FrameEnd endFrame()`: closes an open pass, giving `openPass` with the message
  >     `endFrame: beginRendering has no matching endRendering` (the command list sends it), and
  >     moves the swap chain image to `Present` unless it is there, giving that transition;
  >     recording ends.
  >   - `void abandonFrame()`: ends recording and closes any open pass, with no error and no
  >     transition, for a frame whose end fails.
  >   - `BindingState &bindings()`, and its `const` overload.
  >
  > **Requirements:**
  > - Every misuse message of *CommandList* that is not a backend's own failure comes from
  >   `CommandState` or its `BindingState`, so every command list sends the same text.
  > - `state` visits the target with one case per alternative, as *Descriptions*
  >   requires of every visit.
  > - A failed `checkBeginRendering` changes nothing; a command list that then cannot begin
  >   the pass for a reason of its own does not call `beginRendering`, so no transition is made.
- **Add** (CommandList › Requirements): `setScissor` with a negative x or y.
- **Replace** (FakeDevice › Requirements): "Its command list checks bind groups, push
  constants, index buffers and vertex buffers with a `BindingState`." → "Its command list
  checks every command with a `CommandState`."
- **Add** (FakeDevice › Acceptance): `setScissor(-1, 0, 4, 4)` records nothing and sends one
  `Error` message.
- **Remove** (RHI Vulkan backend › VulkanDevice › Requirements): the sentence beginning "Beyond
  the RHI's misuse rules", which after *Shared vertex-binding checks* names only `setScissor`.
- **Add** (RHI Vulkan backend › Constraints): "The command list checks every command with the
  RHI's `CommandState`; the `LoadOp` of a pass is chosen from the states `checkBeginRendering`'s
  transitions start from."
- **Add** (RHI Vulkan backend › VulkanDevice › Acceptance (window test)): "Each `CommandList` and
  *Binding state* misuse case, run once on a `FakeDevice` and once on this device in a frame of
  the same recording, sends exactly one `Error` message to each sink, and the two messages are
  equal."

**Read first:** `ngen_rhi/source/fake_device.cpp` (`FakeCommandList`),
`ngen_rhi_vulkan/source/command_list.cpp`, `ngen_rhi/source/binding_state.cpp`,
`ngen_rhi_vulkan/tests/window_tests.cpp` (the misuse tests).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/command_state.h`, `ngen_rhi/source/command_state.cpp` | create | code |
| `ngen_rhi/CMakeLists.txt` | modify | config |
| `ngen_rhi/source/fake_device.cpp` `FakeCommandList` | modify | code |
| `ngen_rhi_vulkan/source/command_list.h/.cpp`: `recording_`, `rendering_`, `imageState_`, `depthState_`, `tracked`, `requireRecording`, `requireRendering` replaced by a `CommandState` | modify | code |
| `ngen_rhi/tests`, `ngen_rhi_vulkan/tests` (the parity test) | create / modify | code |

**Fixed:** the interface above and its code pointer `// Spec: rhi. Behaviour changes go through
it.`; `BindingState` stays its own public class, held by `CommandState`.
**Free:** private helpers, whether the parity test is one test over a table of cases or several.
**Guardrails:** the Vulkan command list looks up its render pass between `checkBeginRendering`
and `beginRendering`, from the `before` states of the returned transitions (or the tracked
state when there is none), so a pass it cannot begin leaves every state as it was. An `endFrame` failed
through `failNextEndFrame` ends the fake's frame with `abandonFrame`, so it still sends no message. The parity
test labels itself `gpu` and uses the window test fixture, since `beginFrame` needs a window.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · build and
  tests pass, `gpu` included, existing tests each checking what they checked · `grep -n
  "called after endFrame" ngen_rhi_vulkan/source ngen_rhi/source/fake_device.cpp` finds nothing.
- *Human check:* none beyond the milestone check.

**Delegation:** deep implementer, full review. It moves both backends' recording onto shared state, so it has a high blast radius and an ordering between validation and transitions.

### Draw range checks  [ready]

**Blocked by:** [RHI](rhi.md) › `Shared command checker`, [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [One RHI contract](../README.md)

**Brief:** `draw` and `drawIndexed` are skipped with an `Error` message when they would read past
the end of a bound vertex buffer or the index buffer. The checks are arithmetic on the draw's
arguments, a few comparisons per bound binding per draw, and run whatever the validation setting.

**Changes:**
- **Add** (Descriptions › Interface): `uint32_t formatSize(Format)`: 8, 12 and 16 bytes for
  `R32G32Float`, `R32G32B32Float` and `R32G32B32A32Float`.
- **Replace** (Binding state › Interface): "`std::expected<void, ngen::Error> draw() const` and
  `std::expected<void, ngen::Error> drawIndexed() const`" → "`std::expected<void, ngen::Error> draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) const` and
  `std::expected<void, ngen::Error> drawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, uint32_t firstInstance) const`".
- **Add** (Binding state › Requirements): a binding's *extent* is the largest `offset +
  formatSize(format)` of the pipeline's attributes on it, 0 with none. A draw reads, from each of
  the pipeline's bindings with an extent above 0, `n` elements from element `f`: for a per-vertex
  binding `vertexCount` from `firstVertex`, for a per-instance one `instanceCount` from
  `firstInstance`. With `n` above 0 it fails, naming the binding, unless `bufferOffset + (f + n −
  1) × stride + extent` is at most the buffer's size, computed so an overflow counts as past
  the end. `drawIndexed` makes this check for per-instance bindings only, because which
  vertices it reads depends on the indices, and with `indexCount` above 0 fails unless
  `indexOffset + (firstIndex + indexCount) × indexSize` is at most the index buffer's size.
  These checks come after every other check of the draw.
- **Add** (CommandList › Requirements): `draw` or `drawIndexed` reading past the end of a bound
  vertex buffer or the index buffer, as *Binding state* states.
- **Add** (FakeDevice › Acceptance): with a pipeline of one per-vertex binding of stride 12 and
  one `R32G32B32Float` attribute at offset 0, and a 36-byte vertex buffer bound at offset 0,
  `draw(3)` is recorded, `draw(4)` and `draw(3, 1, 1)` each record nothing and send one `Error`
  message naming binding 0, and `draw(0)` is recorded; bound at offset 12, `draw(2)` is
  recorded and `draw(3)` is not. With a 12-byte `Uint16` index buffer, `drawIndexed(6)` is
  recorded and `drawIndexed(6, 1, 1)` and `drawIndexed(7)` each record nothing and send one
  `Error` message. A per-instance binding of stride 16 over a 32-byte buffer accepts
  `draw(3, 2)` and refuses `draw(3, 3)`.

**Read first:** `ngen_rhi/source/binding_state.cpp`, `ngen_rhi/include/ngen/rhi/command_state.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp` `formatSize` | modify | code |
| `ngen_rhi/include/ngen/rhi/binding_state.h`, `ngen_rhi/source/binding_state.cpp` | modify | code |
| `ngen_rhi/source/fake_device.cpp`, `ngen_rhi_vulkan/source/command_list.cpp`: pass the draw arguments | modify | code |
| `ngen_rhi/tests` | modify | code |

**Fixed:** the checks always run; `BindingState` keeps each bound vertex buffer's size and
offset, and the index buffer's size, offset and type.
**Free:** how the overflow-safe arithmetic is written; the tests.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · build and
  tests pass, `gpu` included, existing tests each checking what they checked.
- *Human check:* none beyond the milestone check, which runs the examples with no validation
  message.

**Delegation:** Sonnet implementer, full review. Shared checks on every draw of both backends.

### Retiring pool  [ready]

**Blocked by:** [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [One RHI contract](../README.md)

**Brief:** One `RetiringPool<Tag, T>` holds a handle pool and the values retired from it until
their frames finish, used for every retired resource kind in `FakeDevice` and `DeviceImpl` in
place of their pools, retired lists and freeing code.

**Changes:**
- **Add** (Handles › Interface): `template <typename Tag, typename T> class RetiringPool`
  (`ngen_rhi/include/ngen/rhi/retiring_pool.h`):
  - `Handle<Tag> insert(T)`, `T *get(Handle<Tag>)` and `const T *get(Handle<Tag>) const`, as
    `HandlePool`'s.
  - `void retire(Handle<Tag>, uint64_t framesBegun)`: removes the value from the pool and
    keeps it, marked with `framesBegun`; a handle `get` would reject is ignored.
  - `void freeFinished(uint64_t finishedThrough)`: destroys every kept value marked at or
    below `finishedThrough`.
  - `size_t live() const`: values in the pool; `size_t retired() const`: values kept.
  - `void clear()`: destroys the kept values, then the pool's.
- **Add** (Handles › Requirements): a retired value is destroyed only by `freeFinished`,
  `clear` or the pool's destructor; its handle is stale from `retire` on.
- **Add** (Handles › Acceptance): insert A and B, retire A at 1 and B at 2: `live()` is 0,
  `retired()` 2; `freeFinished(1)` leaves `retired()` 1; `freeFinished(2)` leaves 0.
- **Replace** (RHI Vulkan backend › Constraints): "Destroyed textures, samplers and bind groups
  are retired like buffers and freed by the same rule." → "Buffers, pipelines, textures,
  samplers and bind groups are each held in a `RetiringPool`, so a destroyed one is freed by the
  same rule."

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/retiring_pool.h` | create | code |
| `ngen_rhi/include/ngen/rhi/fake_device.h`, `ngen_rhi/source/fake_device.cpp` (`Retired`, `retire`, `freeFinishedResources`) | modify | code |
| `ngen_rhi_vulkan/source/device_impl.h/.cpp` (`Retired<T>`, `freeFinished`, the `destroy` overloads) | modify | code |
| `ngen_rhi/tests` | modify | code |

**Fixed:** its code pointer `// Spec: rhi. Behaviour changes go through it.`; Vulkan shaders
stay in a plain `HandlePool` and are freed at once; `DeviceImpl`'s destructor keeps its order,
calling `clear()` on each pool where it reset the pool and its retired list.
**Free:** storage of the kept values.

**Done when:**
- *Agent-checkable:* the criterion above is covered by a test · build and tests pass, `gpu`
  included, existing tests each checking what they checked (the fake's `live…()` counts and
  the destructor's no-validation-message tests among them) · `grep -n "Retired" ngen_rhi_vulkan/source ngen_rhi/include/ngen/rhi/fake_device.h` finds nothing.
- *Human check:* none beyond the milestone check.

**Delegation:** Sonnet implementer, full review. Resource lifetime on the GPU device.

### Quarter-turn size helper  [ready]

**Blocked by:** [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [One RHI contract](../README.md)

**Brief:** One function exchanges a size's width and height for `Rotate90` and `Rotate270`, used
by `FakeDevice` and the Vulkan swap chain in place of their own copies.

**Changes:**
- **Add** (Descriptions › Interface): `ngen::platform::PixelSize rotateSize(ngen::platform::PixelSize, SurfaceTransform)`:
  width and height exchanged for `Rotate90` and `Rotate270`, else unchanged; it is its own
  inverse.
- **Add** (Descriptions › Acceptance): `rotateSize({640, 480}, Rotate270)` is 480 × 640;
  with `Rotate180` it is 640 × 480.
- **Add** (RHI Vulkan backend › Constraints, the swap chain item): "Extents are rotated with the
  RHI's `rotateSize`."

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_rhi/source/fake_device.cpp` `FakeDevice::swapChainSize` | modify | code |
| `ngen_rhi_vulkan/source/swap_chain.h/.cpp` `rotateExtent` (removed), `device_impl.cpp` | modify | code |

**Done when:**
- *Agent-checkable:* the criterion is covered by a test · build and tests pass, `gpu` included,
  existing tests each checking what they checked · `grep rotateExtent ngen_rhi_vulkan` finds nothing.
- *Human check:* none beyond the milestone check.

**Delegation:** Sonnet implementer, light review. A pure function with two callers.
