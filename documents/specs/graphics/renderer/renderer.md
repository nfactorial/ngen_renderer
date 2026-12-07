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

### Meshes and cameras  [draft]

**Blocked by:** [RHI](../rhi.md) › `Index buffers`, [Render graph](render_graph/render_graph.md) › `Depth attachments`
**Milestone:** [Lit meshes (forward)](../../README.md)

**Brief:** The render list carries cameras and mesh draw items. A mesh draw item is indexed,
has a world transform, and is drawn with depth through the camera of its stage; the renderer
supplies each draw's transform and the camera's view and projection to its shaders through the
binding slots (frame, pass, per-draw push constants). Draw items that name a pipeline and vertex
buffers directly keep working as now. Lighting and materials are the next change's.

**Changes:**
- **Add** (RenderList, Renderer): to be written once the questions below are answered. They will cover: the maths types and
their convention (handedness, clip-space depth range, row or column major); `Camera` (view and
projection, which stages it serves) and how the render list holds cameras; the mesh draw item
(index buffer and type, vertex buffers, transform, pipeline or material); what goes in the frame,
pass and push-constant blocks and their Slang declarations; depth use per stage; sorting within
a stage, if any; and acceptance on `FakeDevice` (recorded commands and uniform contents for a
known camera and transform) and a `gpu` test.

**Read first:** `ngen_renderer/include/ngen/renderer/render_list.h`, `renderer.h` and
`ngen_renderer/source/renderer.cpp`.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a
  test · the Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none of its own; the mesh example shows it at the milestone check.

**Delegation:** deep implementer, full review. The renderer's main public interface for 3D,
which materials, scenes and games build on.

**Unanswered questions:**
- **Maths library:** GLM (fetched, header-only, column-major, with `GLM_FORCE_DEPTH_ZERO_TO_ONE`),
  or a small `ngen` maths module of its own (vectors, quaternions, 4 × 4 matrices). Whichever it
  is appears in the renderer's public interface, so it is a dependency of every game.
- **Mesh data ownership:** the game creates the vertex and index buffers and names them in the
  draw item (as draw items do now), or the renderer provides a `Mesh` type that owns them,
  created from in-memory vertices and indices.
- **Cameras:** one camera per stage set for the frame in the render list, or a camera named by
  each draw item; and where its matrices live: the frame group (one camera a frame), or the
  `Pass` group (one per stage).
- **Per-draw data:** the world transform as a 64-byte push constant (inside the 128-byte limit,
  leaving 64 for the material), or in a per-frame buffer indexed by draw.
- **Projection:** the depth convention follows `RHI` › `Depth targets`' answer (standard or
  reversed-Z); and whether the pre-rotation for the swap chain's transform stays a separate
  rotation in the frame group or is folded into the projection matrix.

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
