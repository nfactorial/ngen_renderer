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
- Descriptions of buffers, shaders and graphics pipelines, and the value types they use.
- The abstract `Device`: resources, frames in flight, a swap chain for one window, and its
  surface events.
- The abstract `CommandList`: rendering to the swap chain image, binding, and drawing.
- `FakeDevice` and its recorded commands.
- The device's message sink, through which every backend reports diagnostics.
- Barriers on the swap chain image, and the resource states they move between.

**Out (non-goals):**
- Textures, samplers, descriptor sets, index buffers and compute (later milestones).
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
- `using BufferHandle = Handle<struct BufferTag>`, `ShaderHandle`, `PipelineHandle` likewise.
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
- `struct GraphicsPipelineDescription { ShaderEntry vertex; ShaderEntry fragment; std::vector<VertexBinding> bindings; std::vector<VertexAttribute> attributes; Topology topology = TriangleList; CullMode cull = Back; FrontFace frontFace = Clockwise; PolygonMode polygonMode = Fill; }`:
  the pipeline renders to the swap chain's colour format; viewport and scissor are set while
  recording.
- `std::expected<void, ngen::Error> validate(const BufferDescription&)`, and likewise for
  `ShaderDescription` and `GraphicsPipelineDescription`: checks the requirements below, for every
  backend to share.
- `ColorTarget` compares with `==`.
- `enum class LoadOp { Load, Clear, DontCare }`, `enum class StoreOp { Store, DontCare }`
- `struct ColorTarget { LoadOp load = Clear; StoreOp store = Store; std::array<float, 4> clearColor = {0, 0, 0, 1}; }`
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
  - `void destroy(BufferHandle)`, `void destroy(ShaderHandle)`, `void destroy(PipelineHandle)`:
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
  - `ngen::platform::PixelSize swapChainSize() const`: the size of the images being presented;
    `{0, 0}` with no swap chain, which is the case while suspended or while the window is 0 in
    either dimension.
  - `void waitIdle()`: blocks until the GPU has finished all submitted work.
  - `virtual ~Device()`: waits for the GPU, then frees every resource still alive. A `Device` is
    not copyable.

**Requirements:**
- Creating from a description that breaks a *Descriptions* requirement returns `InvalidArgument`
  naming the field.
- `createPipeline` naming a null or stale shader returns `InvalidArgument`.
- `writeBuffer` past the end of the buffer, or to a stale handle, returns `InvalidArgument`.
- `beginFrame` while a frame is being recorded, or `endFrame` without one, reports an `Error`
  message to the sink and returns `InvalidArgument`.
- After `onResized`, the next `beginFrame` presents at the new size (the resize applies there); after `onSuspended`,
  `beginFrame` returns `nullptr` until `onResumed` succeeds.
- A destroyed resource stays alive while a frame begun before `destroy` has not finished; it is
  freed by the first `beginFrame` (or the destructor) after that frame finishes, whether or not
  that `beginFrame` returns a command list.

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
- `void draw(uint32_t vertexCount, uint32_t instanceCount = 1, uint32_t firstVertex = 0, uint32_t firstInstance = 0)`
- `void barrier(const Barrier&)`: makes every earlier use of the target in `before` finish
  before any later use in `after`, and changes its state to `after`. A barrier whose `before`
  and `after` are both `ColorAttachment` orders one pass's colour writes before the next's.

**Requirements:**
- Misuse skips the command and sends an `Error` message to the sink:
  - any command called after `endFrame` (reported as called after `endFrame`, nothing else);
  - `draw`, `bindPipeline` or `bindVertexBuffer` outside `beginRendering`…`endRendering`;
  - `beginRendering` while rendering, or `endRendering` while not rendering;
  - `bindVertexBuffer` with a buffer lacking `BufferUsage::Vertex`, or an offset at or past the
    buffer's size;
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

### FakeDevice  (ngen_rhi/include/ngen/rhi/fake_device.h)

A `Device` that keeps resources in handle pools and records commands as values, for testing
code built on the RHI.

**Interface:**
- `explicit FakeDevice(DeviceDescription = {})`
- `using RecordedCommand = std::variant<…>`: one struct per `CommandList` call, holding its
  arguments, each comparable with `==`.
- `const std::vector<std::vector<RecordedCommand>> &frames() const`: the commands of each frame
  ended so far, in order.
- `size_t liveBuffers() const`, `liveShaders()`, `livePipelines()`: resources not yet freed.
- `void completeFrames()`: marks every submitted frame as finished on the "GPU". Until it is
  called, `FakeDevice` treats submitted frames as still executing, so deferred destruction can
  be tested; but a `beginFrame` that finds every frame slot busy finishes the oldest frame, as
  the GPU wait would. `waitIdle()` finishes every submitted frame.
- `void failNextBeginFrame(ngen::Error)`, `void failNextEndFrame(ngen::Error)`: the next call of
  that function returns the given error instead of doing its work. Each applies to one call and
  is then cleared.

**Requirements:**
- `FakeDevice` keeps every requirement of `Device` and `CommandList`, including the validation
  of descriptions, handles and call order.
- `attachWindow` accepts any `NativeWindow`; `beginFrame` returns `nullptr` before it.
- It records only the commands actually called (no default viewport or scissor), and keeps a
  buffer's size and usage but not its contents.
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


## Pending changes

### Textures and uploads  [ready]

**Blocked by:** [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [Sprites](../README.md)

**Brief:** Adds 2D textures and samplers to the RHI: creating them, uploading a texture's pixels
from memory, and destroying them by handle like every other resource. An upload is immediate:
`writeTexture` waits for the GPU, copies, and returns once the texture holds the pixels. Binding
textures to shaders is the *Descriptor sets* change; textures are never barrier targets or render
targets here.

**Changes:**
- **Replace** (Scope › In): "Descriptions of buffers, shaders and graphics pipelines, and the
  value types they use." → "Descriptions of buffers, textures, samplers, shaders and graphics
  pipelines, and the value types they use."
- **Replace** (Scope › Out): "Textures, samplers, descriptor sets, index buffers and compute
  (later milestones)." → "Index buffers and compute (later milestones). Textures that are
  rendered to, mipmaps, texture arrays, 3D and cube textures, and uploads
  recorded inside a frame."
- **Add** (Handles › Interface): `TextureHandle = Handle<struct TextureTag>`, `SamplerHandle`
  likewise.
- **Add** (Descriptions › Interface):
  - `enum class TextureFormat { R8G8B8A8Unorm, R8G8B8A8Srgb }`: 4 bytes per pixel, rows top to
    bottom, tightly packed.
  - `struct TextureDescription { uint32_t width; uint32_t height; TextureFormat format = TextureFormat::R8G8B8A8Unorm; }`:
    a 2D texture with one mip level, sampled by shaders.
  - `enum class Filter { Nearest, Linear }`, `enum class AddressMode { ClampToEdge, Repeat }`
  - `struct SamplerDescription { Filter minFilter = Filter::Linear; Filter magFilter = Filter::Linear; AddressMode addressU = AddressMode::ClampToEdge; AddressMode addressV = AddressMode::ClampToEdge; }`
  - `validate(const TextureDescription&)`, shared by every backend as the others are.
- **Add** (Descriptions › Requirements): a texture's `width` and `height` are each 1 to 4096,
  because 4096 is the 2D size every Vulkan 1.1 device supports.
- **Add** (Device › Interface):
  - `std::expected<TextureHandle, ngen::Error> createTexture(const TextureDescription&)`: the
    texture starts as transparent black (every byte 0), ready to be sampled.
  - `std::expected<void, ngen::Error> writeTexture(TextureHandle, std::span<const std::byte> pixels)`:
    replaces the whole texture's pixels. It waits until the GPU has finished every submitted
    frame, then copies, and returns once the texture holds the new pixels. It may be called
    whether or not a frame is being recorded; a frame being recorded that samples the texture
    sees the new pixels.
  - `std::expected<SamplerHandle, ngen::Error> createSampler(const SamplerDescription&)`
  - `void destroy(TextureHandle)`, `void destroy(SamplerHandle)`: deferred like the others.
- **Add** (Device › Requirements):
  - `writeTexture` whose `pixels` size is not `width × height × 4`, or to a null or stale
    handle, returns `InvalidArgument` and changes nothing.
  - `createTexture` from a description breaking a requirement returns `InvalidArgument` naming
    the field.
- **Add** (FakeDevice › Interface): `size_t liveTextures() const`, `liveSamplers()`.
- **Add** (FakeDevice › Requirements): it keeps a texture's description but not its pixels, and
  a sampler's description.
- **Add** (FakeDevice › Acceptance):
  - A 4 × 2 texture accepts a 32-byte `writeTexture`; 31 or 33 bytes return `InvalidArgument`.
  - A texture of width 0, or of width 4097, makes `createTexture` return `InvalidArgument`
    naming `width`.
  - A texture and a sampler destroyed during frame 1 are still counted by `liveTextures()` and
    `liveSamplers()` after `endFrame`; after `completeFrames()` and the next `beginFrame`, they
    are not.
- **Replace** (rhi-vulkan › Scope › In): "VMA for buffer memory." → "VMA for buffer and texture
  memory. Textures, samplers and immediate texture uploads."
- **Replace** (rhi-vulkan › Scope › Out): "Textures, descriptor sets, index buffers, compute." →
  "Index buffers, compute."
- **Add** (rhi-vulkan › Constraints):
  - A texture is a `VK_IMAGE_TYPE_2D` image with one mip level and one layer, optimal tiling,
    usage `SAMPLED | TRANSFER_DST`, in device-local memory from VMA, with one image view.
    `R8G8B8A8Unorm` is `VK_FORMAT_R8G8B8A8_UNORM` and `R8G8B8A8Srgb` is
    `VK_FORMAT_R8G8B8A8_SRGB`; both are mandatory sampled formats, so no format check is made.
  - Between uploads a texture is in `SHADER_READ_ONLY_OPTIMAL`.
  - **Uploads:** the device has its own upload command pool, command buffer and fence, apart
    from the frame slots. `createTexture` records `UNDEFINED → TRANSFER_DST_OPTIMAL`,
    `vkCmdClearColorImage` to zero, then `TRANSFER_DST_OPTIMAL → SHADER_READ_ONLY_OPTIMAL`.
    `writeTexture` first waits for every submitted frame, then copies the pixels into a staging
    buffer (host-visible, from VMA), and records `SHADER_READ_ONLY_OPTIMAL →
    TRANSFER_DST_OPTIMAL` (fragment shader read → transfer write), `vkCmdCopyBufferToImage`, and
    `TRANSFER_DST_OPTIMAL → SHADER_READ_ONLY_OPTIMAL` (transfer write → fragment shader read).
    Each submits to the device's one queue, waits on the upload fence, and frees the staging
    buffer before returning. A frame being recorded is not submitted yet, so the upload's
    submit comes first on the queue.
  - A sampler uses the description's filters and address modes for U and V (W is clamp to
    edge), nearest mipmap mode, and no anisotropy or compare.
  - Destroyed textures and samplers are retired like buffers and freed by the same rule.
- **Add** (rhi-vulkan › VulkanDevice › Requirements): `VK_ERROR_DEVICE_LOST` during an upload is
  returned as `DeviceLost`, and the device is then treated as lost as on the frame path.
- **Add** (rhi-vulkan › Acceptance (smoke test)): creating a 4 × 4 `R8G8B8A8Unorm` texture and
  a 4 × 4 `R8G8B8A8Srgb` texture, writing 64 bytes to each, creating a sampler of each filter
  and address mode, then destroying them all and the device, sends no `Warning` or `Error`
  message to the sink; a 63-byte `writeTexture` returns `InvalidArgument`.
- **Add** (rhi-vulkan › Acceptance (window test)): `writeTexture` called between `beginFrame`
  and `endFrame` returns success, and the frame presents with no `Warning` or `Error` message.

**Read first:** [RHI Vulkan backend](rhi_vulkan.md) as the map to `ngen_rhi_vulkan/source/`;
`ngen_rhi_vulkan/source/buffer.cpp` (a VMA-backed resource), `device_impl.cpp` (retirement and
the frame path), `ngen_rhi/source/fake_device.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_rhi/include/ngen/rhi/handle.h | modify | code |
| ngen_rhi/include/ngen/rhi/descriptions.h, ngen_rhi/source/descriptions.cpp | modify | code |
| ngen_rhi/include/ngen/rhi/device.h | modify | code |
| ngen_rhi/include/ngen/rhi/fake_device.h, ngen_rhi/source/fake_device.cpp | modify | code |
| ngen_rhi/tests/descriptions_tests.cpp, fake_device_tests.cpp | modify | code |
| ngen_rhi_vulkan/source/texture.h, texture.cpp | create | code |
| ngen_rhi_vulkan/source/device_impl.h, device_impl.cpp, vulkan_device.cpp | modify | code |
| ngen_rhi_vulkan/include/ngen/rhi/vulkan/vulkan_device.h | modify | code |
| ngen_rhi_vulkan/CMakeLists.txt | modify | config |
| ngen_rhi_vulkan/tests/smoke_tests.cpp, window_tests.cpp | modify | code |

**Fixed:** the names and signatures above; `texture.h` and `texture.cpp` open with
`// Spec: rhi-vulkan. Behaviour changes go through it.`; a texture's resource is a move-only class
like `Buffer`, owning its image, view and allocation.
**Free:** where samplers live (a class of their own or beside textures), how the upload command
buffer is wrapped, and the tests.
**Guardrails:** `writeTexture` waits for the submitted frames before it moves the texture out of
`SHADER_READ_ONLY_OPTIMAL`, so no frame in flight samples it mid-upload. The staging buffer is
freed only after the upload fence signals.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test ·
  the Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none beyond the tests: the textures show on screen in *Sprites in the example*,
  which the milestone check covers.

**Delegation:** Sonnet implementer, full review. It adds to the public RHI interface and the
Vulkan frame path's ordering.

### Blend modes  [ready]

**Blocked by:** [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [Sprites](../README.md)

**Brief:** A graphics pipeline chooses how its colour output combines with the target: replacing
it, as every pipeline does today, or straight alpha blending.

**Changes:**
- **Add** (Descriptions › Interface): `enum class BlendMode { Opaque, Alpha }`, and a field
  `BlendMode blend = BlendMode::Opaque` in `GraphicsPipelineDescription`, after `polygonMode`.
- **Add** (Descriptions › Requirements): `Opaque` writes the fragment's colour as it is.
  `Alpha` gives colour `src.rgb × src.a + dst.rgb × (1 − src.a)` and alpha
  `src.a + dst.a × (1 − src.a)`.
- **Add** (rhi-vulkan › Constraints): `Opaque` disables blending on the colour attachment;
  `Alpha` enables it with colour factors `SRC_ALPHA`, `ONE_MINUS_SRC_ALPHA` and alpha factors
  `ONE`, `ONE_MINUS_SRC_ALPHA`, both with `ADD`. All four channels are written.
- **Add** (rhi-vulkan › Acceptance (window test)): a pipeline made from the test shader with
  `BlendMode::Alpha` draws in a `Load` pass after a `Clear` pass with no `Warning` or `Error`
  message.

**Read first:** `ngen_rhi_vulkan/source/pipeline.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_rhi/include/ngen/rhi/descriptions.h | modify | code |
| ngen_rhi_vulkan/source/pipeline.cpp | modify | code |
| ngen_rhi_vulkan/tests/window_tests.cpp | modify | code |

**Fixed:** the default stays `Opaque`, so existing pipelines draw as they do.

**Done when:**
- *Agent-checkable:* the acceptance criterion is covered by a test · the Windows build and tests
  pass, existing ones each checking what it checked.
- *Human check:* none beyond the tests: blending shows in *Sprites in the example*.

**Delegation:** Sonnet implementer, light review. One field mapped to fixed Vulkan state.

### Descriptor sets  [ready]

**Blocked by:** [RHI](rhi.md) › `Textures and uploads`, [RHI Vulkan backend](rhi_vulkan.md)
**Milestone:** [Sprites](../README.md)

**Brief:** Shaders read uniform buffers, textures and samplers through bind groups. A pipeline
declares a layout for each of three slots, ordered by how often they change (frame, pass,
material), and a push-constant range for per-draw data. A bind group is an immutable set of
resources matching one slot's layout. A command list binds groups and sets push constants after
binding a pipeline.

**Changes:**
- **Add** (Scope › Out): "Bindless binding, and bind groups that change after creation."
- **Add** (Handles › Interface): `BindGroupHandle = Handle<struct BindGroupTag>`.
- **Add** (Descriptions › Interface):
  - `enum class BindingSlot : uint32_t { Frame = 0, Pass = 1, Material = 2 }`, and
    `constexpr uint32_t kBindingSlotCount = 3`.
  - `enum class BindingKind { UniformBuffer, SampledTexture, Sampler }`
  - `struct LayoutBinding { uint32_t binding; BindingKind kind; }`, comparable with `==`.
    Every binding is visible to the vertex and fragment stages.
  - `struct BindGroupLayout { std::vector<LayoutBinding> bindings; }`, comparable with `==`.
  - `GraphicsPipelineDescription` gains `std::array<BindGroupLayout, kBindingSlotCount> groups`
    (indexed by `BindingSlot`, every one empty by default) and `uint32_t pushConstantSize = 0`.
    Push constants are visible to the vertex and fragment stages.
  - `struct BindGroupEntry { uint32_t binding; std::variant<BufferHandle, TextureHandle, SamplerHandle> resource; }`
  - `struct BindGroupDescription { BindGroupLayout layout; std::vector<BindGroupEntry> entries; }`
  - `validate(const BindGroupDescription&)`.
- **Add** (Descriptions › Requirements):
  - In a layout, binding numbers are unique.
  - `pushConstantSize` is a multiple of 4 and at most 128, because 128 bytes is the size every
    Vulkan device supports.
  - Across a pipeline's three layouts together there are at most 12 `UniformBuffer`, 16
    `SampledTexture` and 16 `Sampler` bindings, because those are Vulkan 1.1's guaranteed
    per-stage limits and every binding is visible to both stages. A breach returns
    `InvalidArgument` naming the kind. A single layout stays within the same counts.
  - A bind group has exactly one entry for each layout binding and no other entry, and each
    entry's resource is of the binding's kind: a `BufferHandle` for `UniformBuffer`, a
    `TextureHandle` for `SampledTexture`, a `SamplerHandle` for `Sampler`.
- **Add** (Device › Interface): `std::expected<BindGroupHandle, ngen::Error> createBindGroup(const BindGroupDescription&)`,
  and `void destroy(BindGroupHandle)`, deferred like the others.
- **Add** (Device › Requirements):
  - `createBindGroup` returns `InvalidArgument` naming the binding when an entry names a null
    or stale handle, or a `UniformBuffer` buffer lacks `BufferUsage::Uniform`.
  - `createBindGroup` may be called while a frame is being recorded, and the group may be bound
    later in that frame.
  - A bind group keeps the handles it was made from. Destroying one of those resources leaves
    the group alive; binding the group afterwards is misuse (see *CommandList*).
- **Add** (CommandList › Interface):
  - `void bindGroup(BindingSlot, BindGroupHandle)`: binds the group at that slot for the draws
    that follow in the pass.
  - `void pushConstants(std::span<const std::byte> data)`: sets the push constants from offset
    0 for the draws that follow in the pass.
- **Add** (CommandList › Requirements):
  - `bindGroup` and `pushConstants` are recorded only inside `beginRendering`…`endRendering`,
    with a pipeline bound in that pass.
  - `bindPipeline` clears every bound group and the push constants.
  - Misuse skips the command and sends an `Error` message to the sink: `bindGroup` or
    `pushConstants` outside a pass or with no pipeline bound; `bindGroup` with a null or stale
    group, or a group one of whose resources has been destroyed (the message names the
    binding); `bindGroup` whose group layout differs from the bound pipeline's layout at that
    slot; `pushConstants` whose size is not exactly the bound pipeline's `pushConstantSize`;
    `draw` while a slot whose pipeline layout is non-empty has no group bound, or while the
    pipeline's `pushConstantSize` is above 0 and no push constants were set since it was bound.
- **Add** (FakeDevice › Interface): recorded commands `BindGroupCommand { BindingSlot slot; BindGroupHandle group; }`
  and `PushConstantsCommand { std::vector<std::byte> data; }`; `size_t liveBindGroups() const`.
- **Add** (FakeDevice › Acceptance):
  - With a pipeline whose `Material` layout is `{0: SampledTexture, 1: Sampler}` and
    `pushConstantSize` 8, a pass recording `bindPipeline`, `bindGroup(Material, g)`,
    `pushConstants(8 bytes)`, `draw(4)` records those four commands with those arguments.
  - In that pass, `draw(4)` with no group bound records nothing and sends one `Error` message;
    so does `bindGroup(Material, g)` after the texture `g` was made from is destroyed.
  - `createBindGroup` with layout `{0: SampledTexture}` and an entry giving a `SamplerHandle`
    at binding 0 returns `InvalidArgument` naming binding 0.
  - A bind group created after `beginFrame` is accepted by `bindGroup` in that frame's pass.
  - With that pipeline bound, `pushConstants` of 4 bytes records nothing and sends one `Error`
    message.
  - A pipeline with 13 `UniformBuffer` bindings across its layouts makes `createPipeline` return
    `InvalidArgument`.
  - A bind group destroyed during frame 1 is counted by `liveBindGroups()` until
    `completeFrames()` and the next `beginFrame`.
- **Add** (rhi-vulkan › Scope › Out): "Descriptor indexing."
- **Add** (rhi-vulkan › Constraints):
  - Each `BindingSlot` is that descriptor set number. `UniformBuffer` is
    `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER`, `SampledTexture` is `SAMPLED_IMAGE` (layout
    `SHADER_READ_ONLY_OPTIMAL`), `Sampler` is `SAMPLER`; stages are vertex and fragment.
  - A `VkDescriptorSetLayout` is made once per distinct `BindGroupLayout` and cached for the
    device's life; an empty layout is a set layout with no bindings. A pipeline's
    `VkPipelineLayout` has all three set layouts, and one push-constant range of
    `pushConstantSize` bytes when that is above 0.
  - A bind group's set is allocated from descriptor pools created with
    `FREE_DESCRIPTOR_SET_BIT`, each holding 256 sets and 256 descriptors of each kind. When
    allocation returns `VK_ERROR_OUT_OF_POOL_MEMORY` or `VK_ERROR_FRAGMENTED_POOL`, a new pool
    is added and the allocation tried once more. A destroyed group is retired, and its set freed
    to its pool, by the same rule as buffers.
  - A uniform buffer entry covers the whole buffer.
- **Add** (rhi-vulkan › Acceptance (window test)): a test shader module with a `Frame` group
  holding a uniform buffer, a `Material` group of a texture and a sampler, and an 8-byte push
  constant draws a textured quad (a `TriangleStrip` of 4 vertices) in 3 presented frames, and
  sends no `Warning` or `Error` message. The shader's vertex stage reads the uniform buffer and
  the push constants, and its fragment stage samples the texture with the sampler, and the test
  binds and fills all of them before the draw.

**Read first:** [RHI Vulkan backend](rhi_vulkan.md) as the map; `ngen_rhi_vulkan/source/pipeline.cpp`,
`command_list.cpp`, `device_impl.cpp`; `ngen_rhi/source/fake_device.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_rhi/include/ngen/rhi/handle.h, descriptions.h, device.h, command_list.h, fake_device.h | modify | code |
| ngen_rhi/source/descriptions.cpp, fake_device.cpp | modify | code |
| ngen_rhi/tests/descriptions_tests.cpp, fake_device_tests.cpp | modify | code |
| ngen_rhi_vulkan/source/bind_group.h, bind_group.cpp | create | code |
| ngen_rhi_vulkan/source/pipeline.h, pipeline.cpp, command_list.h, command_list.cpp | modify | code |
| ngen_rhi_vulkan/source/device_impl.h, device_impl.cpp, vulkan_device.cpp | modify | code |
| ngen_rhi_vulkan/include/ngen/rhi/vulkan/vulkan_device.h | modify | code |
| ngen_rhi_vulkan/CMakeLists.txt, ngen_rhi_vulkan/tests/CMakeLists.txt | modify | config |
| ngen_rhi_vulkan/tests/shaders/test_textured.slang | create | code |
| ngen_rhi_vulkan/tests/window_tests.cpp | modify | code |

**Fixed:** the names above; `bind_group.h` and `bind_group.cpp` open with
`// Spec: rhi-vulkan. Behaviour changes go through it.`; the set-layout cache and the descriptor
pools are owned by `DeviceImpl` (or a class it holds by value or `unique_ptr`).
**Free:** how the cache is keyed, how pools are tracked, and the tests.
**Guardrails:** a pipeline's layout always has three set layouts, empty ones included, so set
numbers match `BindingSlot` whichever slots a pipeline uses. A retired group's set is freed only
after every frame begun before its `destroy` has finished.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test ·
  the Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none beyond the tests: sampled textures show in *Sprites in the example*.

**Delegation:** deep implementer, full review. Descriptor lifetimes interact with frames in
flight, and the binding rules are shared by both backends.
