# Renderer — Spec

> - **Template:** v1 · **ID:** renderer
> - **Status:** built
> - **Blocked by:** [Render graph](render_graph/render_graph.md), [RHI](../rhi/rhi.md), [Materials](material/material.md), [Forward lighting](lighting/lighting.md)
> - **Background (not needed to build):** Feature: [Renderer](README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

The renderer is what a game draws through. It is created once with a configuration: the
lighting path and the ordered stages. Each frame it takes a render list of draw items, mesh items,
cameras and sprites, builds that frame's render graph (one pass for each stage that has draw
items, mesh items or sprites),
records it and presents. It keeps no game state between frames.

## Scope

**In:**
- `RendererConfiguration`, its stages and the default stage set.
- `DrawItem`, `MeshItem`, `Camera`, `Sprite` and `RenderList`. Depth per stage. The sprite path: its built-in shader and pipeline,
  layer order and batching.
- `Renderer`: creation, and rendering a frame on an RHI `Device`.

**Out (non-goals):**
- A mesh type that owns its
  buffers: a mesh item names buffers the game created. Maths beyond the matrix layout: the game
  builds its matrices. A sprite placed other than in window pixels. Sprite rotation. A sprite path tuned for
  large sprite counts (persistent buffers, cached bind groups, sorting by texture).
- Sorting or batching of draw items or mesh items beyond keeping list order within a stage.
- A stage's own render target: every stage draws to the swap chain image, and a stage with
  depth to the swap chain's depth image.
- Deferred lighting.
- Forwarding window events: the application still forwards them to the device.

## Constraints and key decisions

- Every public type is in namespace `ngen::renderer`, in the `ngen_renderer` target beside the
  render graph. It reaches the GPU only through `ngen::rhi::Device`, `CommandList` and
  `RenderGraph`.
- The configuration is fixed once the renderer is created.
- The renderer uses the device it was created with and does not own it. It must be destroyed
  before that device.
- A stage with no draw items in a frame adds no pass.
- The renderer writes no barrier and chooses no load op: its render graph does both.
- The sprite path is simple, not tuned for performance; `sprite_path.cpp` opens, after its spec
  line, with a comment saying so and naming its per-frame buffer and bind groups and its
  neighbours-only batching, because a reader must not mistake it for the intended fast path.
- The sprite shader is `ngen_renderer/shaders/sprite.slang`, with entry points `vertexMain` and
  `fragmentMain`, compiled by the build with `slangc` to SPIR-V 1.3 (through the build's shared
  shader rule, as the example's shader is) and embedded in `ngen_renderer` as a byte array, so
  the renderer reads no file. It reads the vertex index as `SV_VulkanVertexID`, because
  `SV_VertexID` needs the `DrawParameters` capability, which a Vulkan 1.1 device has only with an
  optional feature.
- Every frame is drawn pre-rotated to the swap chain's transform: a vertex's clip position
  (x, y) is rotated to (a·x + b·y, c·x + d·y), where (a, b, c, d) is (1, 0, 0, 1) for `Identity`,
  (0, −1, 1, 0) for `Rotate90`, (−1, 0, 0, −1) for `Rotate180` and (0, 1, −1, 0) for `Rotate270`
  of the frame's `swapChainTransform()`. The rotation is applied after the pixel-to-clip
  mapping, so sprite positions and target sizes stay in window orientation.
- A `Matrix4` is 16 floats, column-major: the element in row r, column c is at index c × 4 + r,
  and a point is a column vector transformed as M × p. The renderer copies matrices into GPU
  memory as they are and multiplies none of them.
- A mesh's clip position is projection × view × world × position, then rotated by the frame's
  rotation as every draw is. Clip space is Vulkan's: x right, y down, and depth from 1 at the
  near plane to 0 at the far plane, because the RHI's depth is reversed-Z (cleared to 0,
  compared `Greater`). A camera's projection must produce it, built for the window's
  orientation (`swapChainWindowSize()`), since the frame's rotation is applied after it.
- In Slang, the camera block is `[[vk::binding(0, 1)]]` holding `column_major float4x4 view`,
  `column_major float4x4 projection`, then `float4 position`, and a mesh's push constants are
  `[[vk::push_constant]]` holding `column_major float4x4 world` then the
  [Forward lighting](lighting/lighting.md) spec's `LightSetData`, multiplied as `mul(M, p)`.
- A camera's world position is `−Rᵀ·t`, where R is the view's upper-left 3 × 3 and t its
  translation (elements 12, 13 and 14), because a view is a rigid transform; it is written with
  w = 1.

## Modules and interfaces

### Configuration  (ngen_renderer/include/ngen/renderer/configuration.h)

The fixed description of a renderer: its lighting path and its stages, in order.

**Interface:**
- `enum class LightingPath { Forward }`
- `struct StageDescription { std::string name; bool depth = false; }`: a stage with `depth`
  draws with the swap chain's depth image.
- `std::vector<StageDescription> defaultStages()`: Shadow, Opaque, Transparent, PostProcess
  and UI, in that order, none with depth.
- `struct RendererConfiguration { LightingPath lighting = LightingPath::Forward; std::vector<StageDescription> stages = defaultStages(); std::array<float, 4> clearColor = {0, 0, 0, 1}; }`
- `std::expected<void, ngen::Error> validate(const RendererConfiguration&)`

**Requirements:**
- There is at least one stage. Stage names are non-empty and unique. A breach returns
  `InvalidArgument` naming the stage, or saying there are none.

### RenderList  (ngen_renderer/include/ngen/renderer/render_list.h)

One frame's request: the draw items, mesh items and sprites, each in the order the game added
them, and a camera for each stage that has one.

**Interface:**
- `struct StageId { uint32_t index; }`, comparable with `==`.
- `struct VertexBufferBinding { uint32_t binding; rhi::BufferHandle buffer; uint64_t offset = 0; }`
- `struct DrawItem { StageId stage; rhi::PipelineHandle pipeline; std::vector<VertexBufferBinding> vertexBuffers; uint32_t vertexCount = 0; uint32_t instanceCount = 1; uint32_t firstVertex = 0; uint32_t firstInstance = 0; }`
- `using Matrix4 = std::array<float, 16>`
- `struct Camera { Matrix4 view{}; Matrix4 projection{}; }` and `struct StageCamera { StageId stage; Camera camera; }`
- A camera's `view` is rigid (a rotation and a translation only); `render` does not check this.
- `struct IndexBufferBinding { rhi::BufferHandle buffer; rhi::IndexType type = rhi::IndexType::Uint32; uint64_t offset = 0; }`
- `struct MeshItem { StageId stage; MaterialHandle material; std::vector<VertexBufferBinding> vertexBuffers; IndexBufferBinding indexBuffer; uint32_t indexCount = 0; uint32_t firstIndex = 0; int32_t vertexOffset = 0; Matrix4 world{}; LightSet lights{}; }`, `MaterialHandle` being the [Materials](material/material.md) spec's
  and `LightSet` the [Forward lighting](lighting/lighting.md) spec's: `lights` names the pool
  lights that light it, none by default.
- `struct Sprite { StageId stage; int32_t layer = 0; rhi::TextureHandle texture; rhi::SamplerHandle sampler; std::array<float, 2> position; std::array<float, 2> size; std::array<float, 4> uv = {0, 0, 1, 1}; std::array<float, 4> tint = {1, 1, 1, 1}; }`:
  `position` is the top-left corner in window pixels, from the window's top-left, y down; `size`
  is in pixels; `uv` is (u0, v0, u1, v1), mapped to the top-left and bottom-right corners; the
  texture's colour is multiplied by `tint`.
- `class RenderList`: `void add(DrawItem)`, `void add(MeshItem)`, `void add(Sprite)`,
  `void setCamera(StageId, const Camera&)` (setting a stage's camera again replaces it),
  `void clear()` (which removes mesh items, cameras and sprites too),
  `std::span<const DrawItem> items() const`, `std::span<const MeshItem> meshes() const` and
  `std::span<const Sprite> sprites() const`, each in the order added, and
  `std::span<const StageCamera> cameras() const`, one per stage, in the order each stage's camera was first set.
- `void setAmbient(const std::array<float, 3>&)` and `std::array<float, 3> ambient() const`
  (black until set); `uint32_t addLight(const Light&)`, returning the light's index in the pool,
  in the order added; `std::span<const Light> lights() const`. `clear()` also resets the ambient
  colour and removes every light.
- A mesh item's material is made with `depth` set exactly when its stage has depth.
- A draw item's pipeline declares the renderer's `frameGroupLayout()` at `BindingSlot::Frame`,
  and its depth use matches its stage's `depth`; its vertex shader applies the frame's rotation (set 0, binding 0, `[[vk::binding(0, 0)]]`
  in Slang) to its clip position.

### Renderer  (ngen_renderer/include/ngen/renderer/renderer.h)

Turns a render list into a frame on the device: one render graph pass per stage that has
items or sprites, in stage order.

**Interface:**
- `enum class FrameResult { Presented, Skipped }`
- `class Renderer`:
  - `static std::expected<std::unique_ptr<Renderer>, ngen::Error> create(rhi::Device&, RendererConfiguration)`:
    validates the configuration first. A `Renderer` is movable and not copyable.
  - `std::optional<StageId> stage(std::string_view name) const`: the stage of that name.
  - `std::expected<FrameResult, ngen::Error> render(const RenderList&)`
  - `const RendererConfiguration &configuration() const`
  - `static rhi::BindGroupLayout frameGroupLayout()`: the frame group's layout,
    `{0: UniformBuffer, 1: UniformBuffer}`. Binding 0's block is 16 bytes: `float4 rotation`
    holding (a, b, c, d); binding 1's is the light pool, `kLightPoolBytes` in `LightPoolData`'s
    layout.
  - `static rhi::BindGroupLayout passGroupLayout()`: the camera group's layout,
    `{0: UniformBuffer}`. Its uniform block is 144 bytes: `view` then `projection`, each 16 floats in `Matrix4` order,
    then the camera's world position as 4 floats.
  - `MaterialStore &materials()` and `const MaterialStore &materials() const`: the renderer's
    materials, made on its device with `frameGroupLayout()` and `passGroupLayout()` as their
    `Frame` and `Pass` layouts. They are destroyed with the renderer.

**Requirements:**
- `create` creates the sprite shader and pipeline on the device, and, when a configured stage
  has depth, a second sprite pipeline identical but for `DepthState{test = true, write = false,
  compare = Always}`, used in passes with depth. It returns any error from that (leaving no
  shader or pipeline it created live, whichever creation fails), and the renderer destroys them
  when it is destroyed.
- The sprite pipeline: `TriangleStrip`, no culling, `BlendMode::Alpha`; one per-instance vertex
  binding 0 of stride 48 with attributes `position`+`size` at location 0 (`R32G32B32A32Float`,
  offset 0), `uv` at location 1 (offset 16) and `tint` at location 2 (offset 32); a `Material`
  group `{0: SampledTexture, 1: Sampler}`; and an 8-byte push constant holding the target's
  width and height in pixels as two floats. It also declares a `Frame` group of
  `frameGroupLayout()`.
- The shader places corner `c` of a sprite (c = (0, 0), (1, 0), (0, 1), (1, 1) for vertices 0 to
  3) at pixel `position + c × size`, which maps to clip space as `pixel / targetSize × 2 − 1` in
  x and y, then is rotated by the frame's rotation; it samples at `uv0 + c × (uv1 − uv0)` and
  outputs the sample times `tint`.
- `render` first checks every item: its `StageId` names a configured stage and its
  `vertexCount` is above 0. A breach returns `InvalidArgument` naming the item's index in the
  list, and begins no frame. It then checks every camera: its stage is configured, or
  `InvalidArgument` naming the stage's index; then every mesh item: its stage is configured, its
  `indexCount` is above 0, its stage has a camera in the list, and its material is live in the renderer's store, and `packLightSet` accepts its `lights` against the
  list's light count, or `InvalidArgument` naming the mesh item's index in the list. Each begins no frame.
- `render` also checks every sprite before beginning a frame: its stage is configured and both
  `size` components are above 0 (a NaN component fails). A breach returns `InvalidArgument`
  naming the sprite's index in the list. Texture and sampler handles are checked by the device.
- `render` also packs the list's ambient colour and lights with `packLightPool` before beginning a
  frame; an error from it is returned as it is, and begins no frame.
- `render` then calls `beginFrame`. When it returns no command list, `render` returns
  `Skipped`, records nothing and does not call `endFrame`. An error from `beginFrame` or
  `endFrame` is returned as it is.
- The frame's graph imports the swap chain image as `Undefined`. Each stage with draw items, mesh items or sprites adds one
  pass named after the stage, with `order` equal to the stage's index, writing the swap chain
  image. The first such pass in stage order clears to `clearColor`; the others take what the
  graph decides. A list with no items and no sprites adds one pass named "Clear", clearing to
  `clearColor` and drawing nothing, so every presented frame is cleared. A stage with only sprites,
  or only mesh items, adds a pass as one with draw items does; a camera alone adds none. When a
  pass is added for a stage with `depth`, the graph imports `SwapChainDepth` as `Undefined`, once
  a frame, and each such pass writes it as depth with `clearDepth` 0; the graph decides which
  pass clears it. The "Clear" pass has no depth.
- Within a pass, items are drawn in list order. For each item the renderer binds its pipeline
  (skipping the bind when it is the pipeline already bound in that pass), binds each of its
  vertex buffers, then calls `draw(vertexCount, instanceCount, firstVertex, firstInstance)`.
  Then the stage's mesh items are drawn, in list order: for each, the renderer binds its
  material's pipeline (always for the pass's first mesh item, then skipping the bind when the
  previous mesh item had the same material), binds each of its vertex buffers, binds its index
  buffer with its type and offset, pushes its `world` then its packed `lights`, as 112 bytes, then calls
  `drawIndexed(indexCount, 1, firstIndex, vertexOffset, 0)`. Mesh items track their own bound
  material, so a pipeline a draw item bound is bound again for a mesh item and its groups follow it.
  Then the stage's sprites are drawn, with the depth sprite pipeline in a pass with depth. Sprites are sorted by `layer`, lowest first, keeping list
  order among equal layers. Each run of neighbouring sprites, in that order, with the same
  texture and sampler is one batch, drawn as `draw(4, n, 0, first)` where `n` is the run's length
  and `first` its first sprite's index in the frame's instance buffer.
- For each frame with at least one draw item, mesh item or sprite, after `beginFrame` returns a command
  list, `render` creates one 16-byte host-visible uniform buffer holding the frame's rotation, one
  `kLightPoolBytes` host-visible uniform buffer holding the packed pool, and one bind group of `frameGroupLayout()` over them, before the sprites' resources, and destroys them
  after `endFrame`. After every `bindPipeline` (a draw item's, or the sprite pipeline) it binds
  that group at `BindingSlot::Frame` before any draw, because binding a pipeline clears every
  group.
- For each stage whose pass draws mesh items, after `beginFrame` returns a command list and
  after the frame group is created, `render` creates one 144-byte host-visible uniform buffer holding the stage's camera and its world position and one bind group of `passGroupLayout()` over it, before the
  sprites' resources, and destroys both after `endFrame`. After every `bindPipeline` of a mesh
  item it binds the frame group at `BindingSlot::Frame`, then the stage's camera group at
  `BindingSlot::Pass`, then the material's group at `BindingSlot::Material` when it has one, before any draw. Draw item and sprite pipelines declare no `Pass` layout,
  so the camera group is bound only after a mesh item's pipeline.
- For each frame with sprites, after `beginFrame` returns a command list, `render` creates one
  host-visible vertex buffer holding every sprite's instance data, in draw order across the
  stages, and one bind group per distinct (texture, sampler) pair, shared by every stage; it
  destroys them after `endFrame`, so the device frees them once the frame has finished. The push
  constant is `swapChainWindowSize()` at that frame. In each pass with sprites, the renderer binds the
  sprite pipeline, the instance buffer at binding 0, and the push constants once, then a batch's
  group before its draw when it differs from the group bound.
- When creating or writing either of the frame's buffers (its rotation and its light pool) or its
  group, or a camera's buffer or
  group, or creating the sprites'
  buffer or a bind group, or writing that buffer, fails, `render` frees what it created for the
  frame, still calls `endFrame` and returns that error.
- After recording, `render` calls `endFrame` and returns `Presented`. When executing the graph
  fails, `render` still calls `endFrame`, so the device is never left recording, and returns
  the execution error.

**Acceptance (against `FakeDevice` with a window attached):**
- `stage("Opaque")` on the default configuration is `StageId{1}`; `stage("Missing")` is empty.
- A list holding a UI item (pipeline p, buffer b at binding 0, 3 vertices), then an Opaque item
  (pipeline q, buffer c, 6 vertices), records one frame:
  `Barrier{SwapChainImage, Undefined, ColorAttachment}`, `beginRendering(Clear (0, 0, 0, 1))`,
  `bindPipeline(q)`, `bindGroup(Frame, f)`, `bindVertexBuffer(0, c)`, `draw(6)`, `endRendering`,
  `Barrier{SwapChainImage, ColorAttachment, ColorAttachment}`, `beginRendering(Load)`,
  `bindPipeline(p)`, `bindGroup(Frame, f)`, `bindVertexBuffer(0, b)`, `draw(3)`,
  `endRendering`, where `f` is the frame's group. It returns `Presented`.
- An empty list records `Barrier{SwapChainImage, Undefined, ColorAttachment}`,
  `beginRendering(Clear)` and `endRendering`, and creates no uniform buffer and no bind group.
- With `setSurfaceTransform(Rotate90)` and a 640 × 480 window, a frame with one draw item and one
  sprite records, in the item's pass, `bindPipeline(item)`, `bindGroup(Frame, f)`, …,
  `bindPipeline(sprite)`, `bindGroup(Frame, f)`, with the same group `f` both times; the sprite's
  push constants are 640 and 480 as floats; the frame's buffers are created with `BufferUsage::Uniform`, one of 16 bytes holding (0, −1, 1, 0)
  and one of 8224 bytes. With `Identity` the push constants
  are the same and the rotation written is (1, 0, 0, 1). `Rotate90` takes clip (1, 0) to (0, 1).
- With Opaque given `depth`, Opaque's camera set to view V (elements 1 to 16 in order) and
  projection P (17 to 32), and one Opaque mesh item (material m, made through `materials()` from a test material with 16
  parameter bytes and `depth` true, vertex buffer v at binding 0,
  index buffer i `Uint16` at offset 0, 36 indices, world W with elements 33 to 48), the frame
  records: `Barrier{SwapChainImage, Undefined, ColorAttachment}`,
  `Barrier{SwapChainDepth, Undefined, DepthAttachment}`, `beginRendering(Clear (0, 0, 0, 1),
  depth Clear 0)`, `bindPipeline(m's pipeline)`, `bindGroup(Frame, f)`, `bindGroup(Pass, c)`,
  `bindGroup(Material, m's group)`,
  `bindVertexBuffer(0, v)`, `bindIndexBuffer(i, Uint16, 0)`, `pushConstants` of 112 bytes holding 33 to 48 as floats, then uints (0, 0, 0, 0) and eight 0s, `drawIndexed(36, 1, 0, 0, 0)`, `endRendering`. The camera's buffer is
  created with `BufferUsage::Uniform` and 144 bytes and holds 1 to 32 as floats, then (−86, −254,
  −422, 1). It returns
  `Presented`. Two such mesh items with the same material record one `bindPipeline` and one bind
  of each group; two with different materials record both, each followed by its three groups.
- A mesh item whose material has no parameters and no textures records no
  `bindGroup(Material)`, and nothing reaches the sink.
- A mesh item naming a destroyed material makes `render` return `InvalidArgument` naming mesh item 0, and begins no frame.
- A list with ambient (0.1, 0.2, 0.3), one point light, and an Opaque mesh item whose `lights`
  holds index 0 creates an 8224-byte frame buffer equal to `packLightPool` of them, and its mesh
  push constants end with uints (1, 0, 0, 0), (0, 0, 0, 0), (0, 0, 0, 0). A frame with no lights
  still uploads a pool of count 0.
- A mesh item whose `lights` names index 1 of a one-light pool makes `render` return
  `InvalidArgument` naming mesh item 0, and begins no frame.
- A list with a point light of range 0 makes `render` return `InvalidArgument` naming light 0, and
  a list with 257 lights makes it return `packLightPool`'s error; neither begins a frame.
- `clear()` leaves `ambient()` black and `lights()` empty; `addLight` returns 0, then 1.
- With Opaque given `depth`, a list with an Opaque mesh item and a UI sprite records one depth
  barrier; the UI pass's `beginRendering` has no depth, and its sprite is drawn with the sprite
  pipeline. An Opaque sprite in the same list is drawn in the Opaque pass with a different
  pipeline handle, and no `Warning` or `Error` reaches the message sink.
- A list holding only a camera records the "Clear" pass alone and creates no uniform buffer and
  no bind group, as an empty list does.
- A list with UI sprites A (texture t, layer 1), B (texture t, layer 0), C (texture u, layer 0)
  and D (texture u, layer 0), all with sampler s, records in the UI pass: `bindPipeline(sprite)`,
  `bindGroup(Frame, f)`, `bindVertexBuffer(0, instances)`, `pushConstants(width, height)`, `bindGroup(Material, t+s)`,
  `draw(4, 1, 0, 0)` (B), `bindGroup(Material, u+s)`, `draw(4, 2, 0, 1)` (C, D),
  `bindGroup(Material, t+s)`, `draw(4, 1, 0, 3)` (A). It returns `Presented`.
- An Opaque draw item and an Opaque sprite in one list give one Opaque pass: the draw item's
  commands, then the sprite's.
- A sprite of width 0 makes `render` return `InvalidArgument` naming sprite 0, and begins no
  frame.
- After a frame with sprites, `liveBuffers()` and `liveBindGroups()` return to their values
  before it once `completeFrames()` and the next `beginFrame` have run.
- Destroying the renderer leaves `liveShaders()` and `livePipelines()` as they were before it
  was created, after `completeFrames()` and a `beginFrame`; with two live materials,
  `liveBuffers()` and `liveBindGroups()` return to theirs too.

**Acceptance (a `gpu` test: real Vulkan device, validation on, a window attached):** creating a `Renderer` and
rendering a list holding one sprite for 3 frames returns `Presented` each time and sends no
`Warning` or `Error` message to the sink; this proves the sprite shader and pipeline are
accepted by Vulkan. Likewise, a draw item whose pipeline declares `frameGroupLayout()` at
`BindingSlot::Frame` and whose vertex shader reads it renders with no `Warning` or `Error`. With
Opaque given `depth`, a list holding a camera, an Opaque indexed mesh item whose material is a `Standard` test material made
with `depth` true, lit by a directional and a point light of the list's pool through its `lights`, and an Opaque sprite, renders 3 frames with no `Warning` or `Error`.

## Pending changes

### Forwarding device counts  [ready]

**Blocked by:** none
**Milestone:** [Tests that stand alone](../../README.md)

**Brief:** The renderer tests' `ForwardingDevice` counts what the device actually created: a
buffer is recorded only once `createBuffer` has succeeded, and `bindGroupsCreated` counts bind
groups created, not attempted. A test that limits creation (`buffersAllowed`,
`bindGroupsAllowed`) then reaches the call it means to fail, whatever failed before it.

**Changes:**
- **Add** (Constraints and key decisions): "The renderer's tests reach the device through a
  forwarding device over a `FakeDevice` that records each buffer and bind group the device
  created, and counts only those; a creation limit fails the call after that many have been
  created."

**Read first:** `ngen_renderer/tests/forwarding_device.h`; the tests in
`ngen_renderer/tests/renderer_tests.cpp` that set `buffersAllowed` or `bindGroupsAllowed`, or read
`bufferDescriptions`, `bindGroupsCreated` or `bindGroupDescriptions`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/tests/forwarding_device.h `ForwardingDevice::createBuffer`, `createBindGroup` | modify | code |
| ngen_renderer/tests/renderer_tests.cpp, tests whose counts change | modify | code |

**Fixed:** `ForwardingDevice`'s public members keep their names. `bufferDescriptions` holds the
description of each buffer created, in order; `bindGroupsCreated` is the number of bind groups
created; a failure switched on by the test (`failCreateBuffer`, a limit) records and counts
nothing. The limits compare against those counts.
**Free:** how a test that relied on counting attempts is reworded, as long as it checks what it
checked.
**Guardrails:** a call the inner `FakeDevice` refuses (an invalid description) is not recorded
either: record after the inner call returns a handle.

**Done when:**
- *Agent-checkable:* a test shows a buffer the inner device refuses is not in
  `bufferDescriptions` and a refused bind group is not counted · tests and build pass, existing
  ones each checking what it checked.
- *Human check:* none; ctest passing proves it.

**Delegation:** Sonnet implementer, light review. Test support only.

### GPU test cleanup  [ready]

**Blocked by:** none
**Milestone:** [Tests that stand alone](../../README.md)

**Brief:** The renderer's `gpu` tests destroy every device resource and renderer they create
before the device is destroyed, including when an assertion fails partway, so a failing test
leaves no validation leak report and the leak check is judged while the test still runs. The
sprite test destroys its texture and sampler, which it leaks today.

**Changes:**
- **Add** (Constraints and key decisions): "The renderer's `gpu` tests destroy every handle and
  renderer they create before the device, whether or not an assertion fails, through owners that
  release them at scope end."

**Read first:** `ngen_renderer/tests/vulkan_renderer_tests.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/tests/vulkan_renderer_tests.cpp | modify | code |

**Fixed:** each test still checks the same frames and expects no `Warning` or `Error` message;
the fixture keeps destroying the device before the window and both before `SDL_Quit`. A test's
resources and renderer are released before `TearDown` destroys the device.
**Free:** the owner's shape (a small RAII guard per handle, or one guard over a list of handles in
the fixture), local to the test file.
**Guardrails:** the "no message" expectation is checked after the test's resources are released,
so a leak or an error during release fails the test that caused it.

**Done when:**
- *Agent-checkable:* every handle each `gpu` test creates is destroyed by an owner rather than
  by a call at the test's end · the sprite test destroys its texture and sampler · tests and build
  pass on Windows, existing ones each checking what it checked.
- *Human check:* temporarily add `ASSERT_TRUE(false)` after the sprite test creates its renderer,
  run `ctest --test-dir build/windows -C Debug -L gpu --output-on-failure`: the test fails and the
  output holds no validation message about objects not destroyed. Remove the line.

**Delegation:** Sonnet implementer, light review. One test file.

### Renderer test fixtures  [ready]

**Blocked by:** [Renderer](renderer.md) › `Forwarding device counts`
**Milestone:** [Tests that stand alone](../../README.md)

**Brief:** `renderer_tests.cpp` (about 2,350 lines) splits by area. The `RendererTest` fixture
and the helpers several areas use move into a test header, and the tests move unchanged into one
file per area, so each file can be read and run on its own.

**Changes:**
- **Add** (Constraints and key decisions): "The renderer's `FakeDevice` tests share one fixture
  (a device, a renderer and a check that no unexpected message reached the sink) from a test
  header, and are grouped in one source file per area: configuration and stages, draw items,
  sprites, the frame group, mesh items and materials, lights, and failures."

**Read first:** `ngen_renderer/tests/renderer_tests.cpp`, `ngen_renderer/tests/CMakeLists.txt`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/tests/renderer_tests.cpp | remove (split) | code |
| ngen_renderer/tests/renderer_test_fixture.h | create | code |
| ngen_renderer/tests/renderer_*_tests.cpp, one per area | create | code |
| ngen_renderer/tests/CMakeLists.txt | modify | config |

**Fixed:** each new file opens with `// Spec: renderer. Behaviour changes go through it.`; every
test keeps its suite and name, so `ctest` lists the same tests; tests that need no fixture (the
`RendererConfigurationTest` ones) stay plain `TEST`s; the test target keeps its name.
**Free:** the file names, which helper goes in the header and which stays in one area's file,
and the area of a test that could sit in two.
**Guardrails:** the tests move as they are: no assertion is changed, merged or dropped; a helper
used by one area stays in that area's file, in an unnamed namespace.

**Done when:**
- *Agent-checkable:* `ctest -N` lists the same test names before and after · no test source in
  `ngen_renderer/tests/` is over about 700 lines · tests and build pass, existing ones each
  checking what it checked.
- *Human check:* none; ctest passing proves it.

**Delegation:** Sonnet implementer, light review. A mechanical move of test code.
