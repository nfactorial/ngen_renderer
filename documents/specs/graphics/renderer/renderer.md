# Renderer — Spec

> - **Template:** v1 · **ID:** renderer
> - **Status:** built
> - **Blocked by:** [Render graph](render_graph/render_graph.md), [RHI](../rhi.md)
> - **Background (not needed to build):** Feature: [Renderer](README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

The renderer is what a game draws through. It is created once with a configuration: the
lighting path and the ordered stages. Each frame it takes a render list of draw items and sprites,
builds that frame's render graph (one pass for each stage that has draw items or sprites),
records it and presents. It keeps no game state between frames.

## Scope

**In:**
- `RendererConfiguration`, its stages and the default stage set.
- `DrawItem`, `Sprite` and `RenderList`. The sprite path: its built-in shader and pipeline,
  layer order and batching.
- `Renderer`: creation, and rendering a frame on an RHI `Device`.

**Out (non-goals):**
- Meshes, materials, cameras and transforms: a draw item names a pipeline and vertex buffers
  directly, and a sprite is placed in window pixels. Sprite rotation. A sprite path tuned for
  large sprite counts (persistent buffers, cached bind groups, sorting by texture).
- Sorting or batching of draw items beyond keeping list order within a stage.
- A stage's own camera or render target: every stage draws to the swap chain image.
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

## Modules and interfaces

### Configuration  (ngen_renderer/include/ngen/renderer/configuration.h)

The fixed description of a renderer: its lighting path and its stages, in order.

**Interface:**
- `enum class LightingPath { Forward }`
- `struct StageDescription { std::string name; }`
- `std::vector<StageDescription> defaultStages()`: Shadow, Opaque, Transparent, PostProcess
  and UI, in that order.
- `struct RendererConfiguration { LightingPath lighting = LightingPath::Forward; std::vector<StageDescription> stages = defaultStages(); std::array<float, 4> clearColor = {0, 0, 0, 1}; }`
- `std::expected<void, ngen::Error> validate(const RendererConfiguration&)`

**Requirements:**
- There is at least one stage. Stage names are non-empty and unique. A breach returns
  `InvalidArgument` naming the stage, or saying there are none.

### RenderList  (ngen_renderer/include/ngen/renderer/render_list.h)

One frame's request: the draw items and the sprites, each in the order the game added them.

**Interface:**
- `struct StageId { uint32_t index; }`, comparable with `==`.
- `struct VertexBufferBinding { uint32_t binding; rhi::BufferHandle buffer; uint64_t offset = 0; }`
- `struct DrawItem { StageId stage; rhi::PipelineHandle pipeline; std::vector<VertexBufferBinding> vertexBuffers; uint32_t vertexCount; uint32_t instanceCount = 1; uint32_t firstVertex = 0; uint32_t firstInstance = 0; }`
- `struct Sprite { StageId stage; int32_t layer = 0; rhi::TextureHandle texture; rhi::SamplerHandle sampler; std::array<float, 2> position; std::array<float, 2> size; std::array<float, 4> uv = {0, 0, 1, 1}; std::array<float, 4> tint = {1, 1, 1, 1}; }`:
  `position` is the top-left corner in window pixels, from the window's top-left, y down; `size`
  is in pixels; `uv` is (u0, v0, u1, v1), mapped to the top-left and bottom-right corners; the
  texture's colour is multiplied by `tint`.
- `class RenderList`: `void add(DrawItem)`, `void add(Sprite)`, `void clear()` (which removes
  sprites too), `std::span<const DrawItem> items() const` and
  `std::span<const Sprite> sprites() const`, each in the order added.
- A draw item's pipeline declares the renderer's `frameGroupLayout()` at `BindingSlot::Frame`,
  and its vertex shader applies the frame's rotation (set 0, binding 0, `[[vk::binding(0, 0)]]`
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
    `{0: UniformBuffer}`. Its uniform block is 16 bytes: `float4 rotation` holding (a, b, c, d).

**Requirements:**
- `create` creates the sprite shader and pipeline on the device, returning any error from that
  (and leaving no shader live), and the renderer destroys them when it is destroyed.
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
  list, and begins no frame.
- `render` also checks every sprite before beginning a frame: its stage is configured and both
  `size` components are above 0 (a NaN component fails). A breach returns `InvalidArgument`
  naming the sprite's index in the list. Texture and sampler handles are checked by the device.
- `render` then calls `beginFrame`. When it returns no command list, `render` returns
  `Skipped`, records nothing and does not call `endFrame`. An error from `beginFrame` or
  `endFrame` is returned as it is.
- The frame's graph imports the swap chain image as `Undefined`. Each stage with items or sprites adds one
  pass named after the stage, with `order` equal to the stage's index, writing the swap chain
  image. The first such pass in stage order clears to `clearColor`; the others take what the
  graph decides. A list with no items and no sprites adds one pass named "Clear", clearing to
  `clearColor` and drawing nothing, so every presented frame is cleared. A stage with sprites and
  no draw items adds a pass as one with draw items does.
- Within a pass, items are drawn in list order. For each item the renderer binds its pipeline
  (skipping the bind when it is the pipeline already bound in that pass), binds each of its
  vertex buffers, then calls `draw(vertexCount, instanceCount, firstVertex, firstInstance)`.
  Then the stage's sprites are drawn. Sprites are sorted by `layer`, lowest first, keeping list
  order among equal layers. Each run of neighbouring sprites, in that order, with the same
  texture and sampler is one batch, drawn as `draw(4, n, 0, first)` where `n` is the run's length
  and `first` its first sprite's index in the frame's instance buffer.
- For each frame with at least one draw item or sprite, after `beginFrame` returns a command
  list, `render` creates one 16-byte host-visible uniform buffer holding the frame's rotation and
  one bind group of `frameGroupLayout()` over it, before the sprites' resources, and destroys both
  after `endFrame`. After every `bindPipeline` (a draw item's, or the sprite pipeline) it binds
  that group at `BindingSlot::Frame` before any draw, because binding a pipeline clears every
  group.
- For each frame with sprites, after `beginFrame` returns a command list, `render` creates one
  host-visible vertex buffer holding every sprite's instance data, in draw order across the
  stages, and one bind group per distinct (texture, sampler) pair, shared by every stage; it
  destroys them after `endFrame`, so the device frees them once the frame has finished. The push
  constant is `swapChainWindowSize()` at that frame. In each pass with sprites, the renderer binds the
  sprite pipeline, the instance buffer at binding 0, and the push constants once, then a batch's
  group before its draw when it differs from the group bound.
- When creating or writing the frame's uniform buffer or its group, or creating the sprites'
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
  push constants are 640 and 480 as floats; the frame's uniform buffer is created with
  `BufferUsage::Uniform` and 16 bytes and holds (0, −1, 1, 0). With `Identity` the push constants
  are the same and the rotation written is (1, 0, 0, 1). `Rotate90` takes clip (1, 0) to (0, 1).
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
  was created, after `completeFrames()` and a `beginFrame`.

**Acceptance (a `gpu` test: real Vulkan device, validation on, a window attached):** creating a `Renderer` and
rendering a list holding one sprite for 3 frames returns `Presented` each time and sends no
`Warning` or `Error` message to the sink; this proves the sprite shader and pipeline are
accepted by Vulkan. Likewise, a draw item whose pipeline declares `frameGroupLayout()` at
`BindingSlot::Frame` and whose vertex shader reads it renders with no `Warning` or `Error`.

## Pending changes

### Meshes and cameras  [ready]

**Blocked by:** [RHI](../rhi.md), [Render graph](render_graph/render_graph.md)
**Milestone:** [Lit meshes (forward)](../../README.md)

**Brief:** The render list carries cameras, one per stage, and mesh items. A mesh item is an
indexed draw from buffers the game created, with a world transform, drawn through its stage's
camera. A stage the configuration marks as having depth draws with the swap chain's depth image.
The renderer passes the camera's view and projection in the `Pass` group and each mesh's world
transform in its push constants. Draw items and sprites keep working as now. Lighting and
materials are the next change's.

**Changes:**
- **Replace** (Goal): "Each frame it takes a render list of draw items and sprites, builds that
  frame's render graph (one pass for each stage that has draw items or sprites)" → "Each frame it
  takes a render list of draw items, mesh items, cameras and sprites, builds that frame's render
  graph (one pass for each stage that has draw items, mesh items or sprites)".
- **Replace** (Scope › In): "`DrawItem`, `Sprite` and `RenderList`." → "`DrawItem`, `MeshItem`,
  `Camera`, `Sprite` and `RenderList`. Depth per stage."
- **Replace** (Scope › Out): "Meshes, materials, cameras and transforms: a draw item names a
  pipeline and vertex buffers directly, and a sprite is placed in window pixels." → "Materials
  and lighting: a mesh item names its pipeline directly. A mesh type that owns its buffers: a mesh
  item names buffers the game created. Maths beyond the matrix layout: the game builds its
  matrices. A sprite placed other than in window pixels."
- **Replace** (Scope › Out): "Sorting or batching of draw items beyond keeping list order within
  a stage." → "Sorting or batching of draw items or mesh items beyond keeping list order within a
  stage."
- **Replace** (Scope › Out): "A stage's own camera or render target: every stage draws to the
  swap chain image." → "A stage's own render target: every stage draws to the swap chain image,
  and a stage with depth to the swap chain's depth image."
- **Add** (Constraints and key decisions):
  - A `Matrix4` is 16 floats, column-major: the element in row r, column c is at index c × 4 + r,
    and a point is a column vector transformed as M × p. The renderer copies matrices into GPU
    memory as they are and multiplies none of them.
  - A mesh's clip position is projection × view × world × position, then rotated by the frame's
    rotation as every draw is. Clip space is Vulkan's: x right, y down, and depth from 1 at the
    near plane to 0 at the far plane, because the RHI's depth is reversed-Z (cleared to 0,
    compared `Greater`). A camera's projection must produce it, built for the window's
    orientation (`swapChainWindowSize()`), since the frame's rotation is applied after it.
  - In Slang, the camera block is `[[vk::binding(0, 1)]]` holding `column_major float4x4 view`
    then `column_major float4x4 projection`, and a mesh's push constants are
    `[[vk::push_constant]]` holding `column_major float4x4 world`, multiplied as
    `mul(M, p)`.
- **Replace** (Configuration › Interface): "`struct StageDescription { std::string name; }`" →
  "`struct StageDescription { std::string name; bool depth = false; }`: a stage with `depth`
  draws with the swap chain's depth image." The default stages keep `depth` false.
- **Add** (RenderList › Interface):
  - `using Matrix4 = std::array<float, 16>`
  - `struct Camera { Matrix4 view; Matrix4 projection; }`
  - `struct StageCamera { StageId stage; Camera camera; }`
  - `struct IndexBufferBinding { rhi::BufferHandle buffer; rhi::IndexType type = rhi::IndexType::Uint32; uint64_t offset = 0; }`
  - `struct MeshItem { StageId stage; rhi::PipelineHandle pipeline; std::vector<VertexBufferBinding> vertexBuffers; IndexBufferBinding indexBuffer; uint32_t indexCount; uint32_t firstIndex = 0; int32_t vertexOffset = 0; Matrix4 world; }`
  - `RenderList`: `void add(MeshItem)`, `void setCamera(StageId, const Camera&)` (setting a stage's
    camera again replaces it), `std::span<const MeshItem> meshes() const` in the order added, and
    `std::span<const StageCamera> cameras() const`, one per stage, in the order each stage's
    camera was first set. `clear()` removes mesh items and cameras too.
  - A mesh item's pipeline declares `frameGroupLayout()` at `BindingSlot::Frame`,
    `passGroupLayout()` at `BindingSlot::Pass`, and `pushConstantSize` 64; its depth use matches
    its stage's `depth`.
- **Replace** (RenderList › Interface): "A draw item's pipeline declares the renderer's
  `frameGroupLayout()` at `BindingSlot::Frame`" → "A draw item's pipeline declares the renderer's
  `frameGroupLayout()` at `BindingSlot::Frame`, and its depth use matches its stage's `depth`"
  (the rest of the sentence kept).
- **Replace** (RenderList's responsibility): "the draw items and the sprites, each in the order
  the game added them." → "the draw items, mesh items and sprites, each in the order the game
  added them, and a camera for each stage that has one."
- **Add** (Renderer › Interface): `static rhi::BindGroupLayout passGroupLayout()`: the camera
  group's layout, `{0: UniformBuffer}`. Its uniform block is 128 bytes: `view` then
  `projection`, each 16 floats in `Matrix4` order.
- **Replace** (Renderer › Requirements): "`create` creates the sprite shader and pipeline on the
  device" → "`create` creates the sprite shader and pipeline on the device, and, when a
  configured stage has depth, a second sprite pipeline identical but for `DepthState{test =
  true, write = false, compare = Always}`, used in passes with depth", and "(and leaving no shader live)" → "(and leaving no shader or
  pipeline it created live, whichever creation fails)".
- **Replace** (Renderer › Requirements): "`render` first checks every item: its `StageId` names
  a configured stage and its `vertexCount` is above 0. A breach returns `InvalidArgument` naming
  the item's index in the list, and begins no frame." → the same, followed by: "It then checks
  every camera: its stage is configured, or `InvalidArgument` naming the stage's index; then
  every mesh item: its stage is configured, its `indexCount` is above 0, and its stage has a
  camera in the list, or `InvalidArgument` naming the mesh item's index in the list. Each begins
  no frame."
- **Replace** (Renderer › Requirements, the frame's graph): "Each stage with items or sprites
  adds one pass" → "Each stage with draw items, mesh items or sprites adds one pass", and
  "A stage with sprites and no draw items adds a pass as one with draw items does." → "A stage
  with only sprites, or only mesh items, adds a pass as one with draw items does; a camera alone
  adds none. When a pass is added for a stage with `depth`, the graph imports `SwapChainDepth`
  as `Undefined`, once a frame, and each such pass writes it as depth with `clearDepth` 0; the
  graph decides which pass clears it. The \"Clear\" pass has no depth."
- **Replace** (Renderer › Requirements, within a pass): "Then the stage's sprites are drawn." →
  "Then the stage's mesh items are drawn, in list order: for each, the renderer binds its
  pipeline (always for the pass's first mesh item, then skipping the bind when it is the
  pipeline the previous mesh item bound), binds each of its vertex buffers, binds its index
  buffer with its type and offset, pushes its `world` as 64 bytes, then calls
  `drawIndexed(indexCount, 1, firstIndex, vertexOffset, 0)`. Then the stage's sprites are drawn,
  with the depth sprite pipeline in a pass with depth."
- **Replace** (Renderer › Requirements): "For each frame with at least one draw item or sprite"
  → "For each frame with at least one draw item, mesh item or sprite".
- **Add** (Renderer › Requirements): "For each stage whose pass draws mesh items, after
  `beginFrame` returns a command list and after the frame group is created, `render` creates one
  128-byte host-visible uniform buffer holding the stage's camera and one bind group of
  `passGroupLayout()` over it, before the sprites' resources, and destroys both after
  `endFrame`. After every `bindPipeline` of a mesh item it binds the frame group at
  `BindingSlot::Frame`, then the stage's camera group at `BindingSlot::Pass`, before any draw."
  The failure requirement (\"When creating or writing the frame's uniform buffer…\") gains these
  buffers and groups: `render` frees what it created for the frame, still calls `endFrame` and
  returns that error.
- **Add** (Renderer › Acceptance, against `FakeDevice`):
  - The default stages all have `depth` false, and existing tests still pass, each checking what
    it checked.
  - With Opaque given `depth`, Opaque's camera set to view V (elements 1 to 16 in order) and
    projection P (17 to 32), and one Opaque mesh item (pipeline m, vertex buffer v at binding 0,
    index buffer i `Uint16` at offset 0, 36 indices, world W with elements 33 to 48), the frame
    records: `Barrier{SwapChainImage, Undefined, ColorAttachment}`,
    `Barrier{SwapChainDepth, Undefined, DepthAttachment}`, `beginRendering(Clear (0, 0, 0, 1),
    depth Clear 0)`, `bindPipeline(m)`, `bindGroup(Frame, f)`, `bindGroup(Pass, c)`,
    `bindVertexBuffer(0, v)`, `bindIndexBuffer(i, Uint16, 0)`, `pushConstants` of 64 bytes holding
    33 to 48 as floats, `drawIndexed(36, 1, 0, 0, 0)`, `endRendering`. The camera's buffer is
    created with `BufferUsage::Uniform` and 128 bytes and holds 1 to 32 as floats. It returns
    `Presented`.
  - A list holding only an Opaque mesh item (Opaque with `depth`) creates the frame group and the
    camera group, binds both with non-null handles, and sends no `Warning` or `Error` to the sink.
  - With Opaque given `depth`, an Opaque draw item whose pipeline has `DepthState{true, true}`
    records its `bindPipeline` and `draw` in the Opaque pass with depth, and sends no `Warning` or
    `Error` to the sink.
  - Two Opaque mesh items with the same pipeline record one `bindPipeline`, one
    `bindGroup(Frame)` and one `bindGroup(Pass)`, and a `pushConstants` and `drawIndexed` for
    each.
  - With Opaque given `depth`, a list with an Opaque mesh item and a UI sprite records one depth
    barrier; the UI pass's `beginRendering` has no depth, and its sprite is drawn with the sprite
    pipeline. An Opaque sprite in the same list is drawn in the Opaque pass with a different
    pipeline handle, and no `Warning` or `Error` reaches the message sink.
  - A mesh item in a stage with no camera, a mesh item with `indexCount` 0 and a mesh item in an
    unconfigured stage each make `render` return `InvalidArgument` naming mesh item 0; a camera
    set for an unconfigured stage makes it return `InvalidArgument` naming that stage's index.
    Each begins no frame.
  - A list holding only a camera records the "Clear" pass alone and creates no uniform buffer and no
    bind group, as an empty list does.
  - Setting Opaque's camera twice keeps one entry in `cameras()`, holding the second; `clear()`
    empties `meshes()` and `cameras()`.
  - After a frame with mesh items, `liveBuffers()` and `liveBindGroups()` return to their values
    before it once `completeFrames()` and the next `beginFrame` have run.
  - A configuration with no depth stage creates one sprite pipeline; one with a depth stage
    creates two, and destroying the renderer leaves `livePipelines()` as it was.
- **Add** (Renderer › Acceptance, a `gpu` test): with Opaque given `depth`, rendering for 3
  frames a list holding a camera, an Opaque mesh item (an indexed cube through a test pipeline
  that declares the frame and camera groups, the 64-byte push constant and `DepthState{true,
  true}`) and an Opaque sprite returns `Presented` each time and sends no `Warning` or `Error` to
  the sink. It proves the pipelines and bindings are accepted; the order in which the matrices
  compose is proven by the milestone check's rotating mesh.

**Read first:** `ngen_renderer/include/ngen/renderer/render_list.h`, `configuration.h`,
`renderer.h`, `ngen_renderer/source/renderer.cpp`, `frame_group.cpp` and `sprite_path.cpp`,
`ngen_renderer/tests/shaders/test_frame.slang` and `ngen_renderer/tests/CMakeLists.txt` (how it is
compiled and its path given to the tests), and the [RHI](../rhi.md) and
[Render graph](render_graph/render_graph.md) specs as maps to depth, index buffers and push
constants.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/include/ngen/renderer/configuration.h `StageDescription` | modify | code |
| ngen_renderer/include/ngen/renderer/render_list.h | modify | code |
| ngen_renderer/include/ngen/renderer/renderer.h `Renderer::passGroupLayout` | modify | code |
| ngen_renderer/source/renderer.cpp, frame_group.*, sprite_path.* | modify | code |
| ngen_renderer/tests/renderer_tests.cpp, vulkan_renderer_tests.cpp | modify | code |
| ngen_renderer/tests/shaders/ (a test mesh shader) | create | code |
| ngen_renderer/tests/CMakeLists.txt (compile the test mesh shader) | modify | code |

**Fixed:** the public names and layouts above; `Matrix4`'s order; the camera block at set 1,
binding 0; the world at push-constant bytes 0 to 63; draw order in a pass (draw items, mesh
items, sprites); `StageDescription::depth` defaulting to false.
**Free:** how `RenderList` stores cameras; whether the camera group shares code with the frame
group; file split; the test mesh's data; the tests.
**Guardrails:**
- The camera group is bound only after a mesh item's `bindPipeline`: draw item and sprite
  pipelines declare no `Pass` layout, and the RHI refuses a group at a slot whose layout differs.
- Mesh items track their own bound pipeline, starting unbound in each pass, so a pipeline a draw
  item bound is bound again for a mesh item and its groups follow it.
- A failed `createPipeline` for either sprite pipeline is checked by review: `FakeDevice` cannot
  make it fail.
- Matrices are copied byte for byte; the renderer transposes, multiplies and inverts nothing.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a
  test · the Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none of its own; the mesh example shows it at the milestone check.

**Delegation:** deep implementer, full review. The renderer's main public interface for 3D,
which materials, scenes and games build on.

### Materials and forward lighting  [draft]

**Blocked by:** [Renderer](renderer.md) › `Meshes and cameras`
**Milestone:** [Lit meshes (forward)](../../README.md)

**Brief:** Mesh draw items are drawn with a material, and the forward lighting path lights them
with the frame's lights. Lighting is replaceable: each material chooses a **shading model**, and
each shading model declares its inputs (its "pins", e.g. albedo, normal, roughness and metalness
for a standard PBR model; others for unlit or toon). A material is a Slang function that outputs
exactly the pins its shading model takes, and the renderer combines the material with its shading
model to light the surface. Games add their own shading models and materials beside ngen's. The
same material and shading model will serve the deferred path later.

**Changes:**
- **Add** (RenderList, Renderer, Constraints and key decisions): to be written once the questions below are answered. They will cover: the Slang interfaces
for a shading model and a material, and the pins of ngen's built-in models; how a game registers
or selects a material and shading model, and its parameters (the `Material` binding slot); lights
in the render list and their uniform block; the forward pass's shader structure; and acceptance on
`FakeDevice` and a `gpu` test.

**Read first:** `ngen_renderer/include/ngen/renderer/render_list.h`, `renderer.h`,
`ngen_renderer/shaders/sprite.slang`, and how `ngen_renderer` compiles and embeds shaders.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a
  test · the Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none of its own; the mesh example shows it at the milestone check.

**Delegation:** deep implementer, full review. The material model both lighting paths share.

**Unanswered questions:**
- **Combining a material with its shading model:** at build time (`slangc` links the material's
  and the shading model's Slang modules into one SPIR-V per pair, so the renderer receives finished
  bytecode), or when a pipeline is created (Slang's API specialises a generic shader at run time,
  which puts the Slang compiler inside `ngen_renderer`). The design keeps shader compilation out
  of the renderer, which favours build time.
- **Replacing lighting:** besides a material choosing a shading model, can a game replace a
  built-in shading model wholesale (its own BRDF under the standard pins), and how does a shading
  model that does its own lighting fit the deferred path later (forward only, as now designed)?
- **Built-in shading models this milestone:** which ship with ngen (e.g. unlit and a standard PBR
  model), and their pins.
- **Lights this milestone:** which types (directional, point, spot), how many per frame, and
  whether ambient light is a light or a frame value.
- **Material parameters:** how a material's values and textures reach the `Material` slot (a
  material object the renderer owns, created from a description, or a bind group the game makes).
