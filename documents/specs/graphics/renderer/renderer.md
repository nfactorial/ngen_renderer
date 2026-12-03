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

**Requirements:**
- `create` creates the sprite shader and pipeline on the device, returning any error from that
  (and leaving no shader live), and the renderer destroys them when it is destroyed.
- The sprite pipeline: `TriangleStrip`, no culling, `BlendMode::Alpha`; one per-instance vertex
  binding 0 of stride 48 with attributes `position`+`size` at location 0 (`R32G32B32A32Float`,
  offset 0), `uv` at location 1 (offset 16) and `tint` at location 2 (offset 32); a `Material`
  group `{0: SampledTexture, 1: Sampler}`; and an 8-byte push constant holding the target's
  width and height in pixels as two floats.
- The shader places corner `c` of a sprite (c = (0, 0), (1, 0), (0, 1), (1, 1) for vertices 0 to
  3) at pixel `position + c × size`, which maps to clip space as `pixel / targetSize × 2 − 1` in
  x and y; it samples at `uv0 + c × (uv1 − uv0)` and outputs the sample times `tint`.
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
- For each frame with sprites, after `beginFrame` returns a command list, `render` creates one
  host-visible vertex buffer holding every sprite's instance data, in draw order across the
  stages, and one bind group per distinct (texture, sampler) pair, shared by every stage; it
  destroys them after `endFrame`, so the device frees them once the frame has finished. The push
  constant is `swapChainSize()` at that frame. In each pass with sprites, the renderer binds the
  sprite pipeline, the instance buffer at binding 0, and the push constants once, then a batch's
  group before its draw when it differs from the group bound.
- When creating the frame's buffer or a bind group, or writing the buffer, fails, `render` still
  calls `endFrame` and returns that error.
- After recording, `render` calls `endFrame` and returns `Presented`. When executing the graph
  fails, `render` still calls `endFrame`, so the device is never left recording, and returns
  the execution error.

**Acceptance (against `FakeDevice` with a window attached):**
- `stage("Opaque")` on the default configuration is `StageId{1}`; `stage("Missing")` is empty.
- A list holding a UI item (pipeline p, buffer b at binding 0, 3 vertices), then an Opaque item
  (pipeline q, buffer c, 6 vertices), records one frame:
  `Barrier{SwapChainImage, Undefined, ColorAttachment}`, `beginRendering(Clear (0, 0, 0, 1))`,
  `bindPipeline(q)`, `bindVertexBuffer(0, c)`, `draw(6)`, `endRendering`,
  `Barrier{SwapChainImage, ColorAttachment, ColorAttachment}`, `beginRendering(Load)`,
  `bindPipeline(p)`, `bindVertexBuffer(0, b)`, `draw(3)`, `endRendering`. It returns
  `Presented`.
- An empty list records `Barrier{SwapChainImage, Undefined, ColorAttachment}`,
  `beginRendering(Clear)` and `endRendering`.
- A list with UI sprites A (texture t, layer 1), B (texture t, layer 0), C (texture u, layer 0)
  and D (texture u, layer 0), all with sampler s, records in the UI pass: `bindPipeline(sprite)`,
  `bindVertexBuffer(0, instances)`, `pushConstants(width, height)`, `bindGroup(Material, t+s)`,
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
accepted by Vulkan.

## Pending changes

### Pre-rotation  [ready]

**Blocked by:** [RHI](../rhi.md), [Example application](../../examples/example.md)
**Milestone:** [Android triangle](../../README.md)

**Brief:** The renderer draws every frame pre-rotated to the swap chain's transform. Each frame
it fills a frame group at `BindingSlot::Frame` holding the rotation, binds it for every draw
item and for the sprites, and the sprite shader applies it; draw items' pipelines declare the
frame group's layout and their shaders apply it too. Sprites stay placed in window pixels.

**Changes:**
- **Add** (Constraints and key decisions): every frame is drawn pre-rotated: a vertex's clip
  position (x, y) is rotated to (a·x + b·y, c·x + d·y), where (a, b, c, d) is (1, 0, 0, 1) for
  `Identity`, (0, −1, 1, 0) for `Rotate90`, (−1, 0, 0, −1) for `Rotate180` and (0, 1, −1, 0) for
  `Rotate270` of the frame's `swapChainTransform()`.
- **Add** (Renderer, Interface): `rhi::BindGroupLayout frameGroupLayout()`: the frame group's
  layout, `{0: UniformBuffer}`. The uniform block is 16 bytes: `float4 rotation` holding
  (a, b, c, d).
- **Add** (RenderList, Interface, after `DrawItem`): a draw item's pipeline declares
  `frameGroupLayout()` at `BindingSlot::Frame`, and its vertex shader applies the frame's
  rotation (set 0, binding 0) to its clip position.
- **Add** (Renderer, Requirements): for each frame that begins with at least one draw item or
  sprite, after `beginFrame` returns a command list, `render` creates one 16-byte host-visible uniform buffer holding the frame's
  rotation and one bind group of `frameGroupLayout()` over it, and destroys both after
  `endFrame`, as it does the sprites' buffer. After every `bindPipeline` (a draw item's, or the
  sprite pipeline) it binds that group at `BindingSlot::Frame` before any draw. A failure to
  create or write them is handled as a failure of the sprites' buffer is.
- **Add** (Renderer, Requirements): the sprite pipeline also declares a `Frame` group of
  `frameGroupLayout()`.
- **Replace** (Renderer, Requirements), "which maps to clip space as `pixel / targetSize × 2 − 1` in
  x and y;" with "which maps to clip space as `pixel / targetSize × 2 − 1` in x and y, then is
  rotated by the frame's rotation;"
- **Replace** (Renderer, Requirements), "The push constant is `swapChainSize()` at that frame." with
  "The push constant is `swapChainWindowSize()` at that frame."
- **Add** (Renderer, Acceptance): on a `FakeDevice` with `setSurfaceTransform(Rotate90)` and a
  640 × 480 window, a frame with one draw item and one sprite records, in the item's pass,
  `bindPipeline(item)`, `bindGroup(Frame, f)`, …, `bindPipeline(sprite)`, `bindGroup(Frame, f)`,
  with the same group `f` both times; the sprite's push constants are 640 and 480 as floats; and
  the frame's uniform buffer is created with `BufferUsage::Uniform` and 16 bytes. With `Identity`
  the push constants are the same and the rotation written is (1, 0, 0, 1).
- **Add** (Renderer, Acceptance): a gpu test draws a draw item whose pipeline declares
  `frameGroupLayout()` at `BindingSlot::Frame` and whose vertex shader reads it; no warning or
  error reaches the message sink.
- **Add** (Renderer, Acceptance): a frame with no items and no sprites creates no uniform buffer
  and no bind group.
- **Add** (Renderer, Acceptance): the rotation for each `SurfaceTransform` is as stated in
  *Constraints*; in particular `Rotate90` takes clip (1, 0) to (0, 1).
- **Replace** (Example application › Constraints and key decisions), "Its shader is
  `example/shaders/triangle.slang`, with entry points `vertexMain` and `fragmentMain`," with "Its
  shader is `example/shaders/triangle.slang`, with entry points `vertexMain` and `fragmentMain`;
  its pipeline declares `frameGroupLayout()` at `BindingSlot::Frame`, and its vertex shader
  rotates its clip position by the frame's rotation,"
- **Replace** (Example application, `Triangle::create`), `create(shaderBytes)` with
  `create(shaderBytes, frameGroupLayout)`: it takes the renderer's `frameGroupLayout()`, and
  `main` passes `renderer.frameGroupLayout()`.

**Read first:** `ngen_renderer/source/renderer.cpp`, `ngen_renderer/source/sprite_path.cpp`,
`ngen_renderer/shaders/sprite.slang`, `example/render.cpp`, `example/shaders/triangle.slang`, and
the RHI spec's *Binding state* as a map to the binding rules.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/include/ngen/renderer/renderer.h `frameGroupLayout` | modify | code |
| ngen_renderer/source/renderer.cpp, sprite_path.cpp | modify | code |
| ngen_renderer/shaders/sprite.slang | modify | code |
| ngen_renderer/tests (renderer and gpu tests) | modify | code |
| example/render.h `Triangle::create`, example/render.cpp, example/main.cpp, example/shaders/triangle.slang | modify | code |

**Fixed:** `frameGroupLayout()` and its 16-byte block; the frame group is set 0, binding 0 in
Slang (`[[vk::binding(0, 0)]]`); the rotation values above.
**Free:** where the frame-group code lives inside `ngen_renderer`; the tests.
**Guardrails:** the rotation is applied to the clip position after the pixel-to-clip mapping;
sprite positions and `targetSize` stay in window orientation. The frame group is bound again
after each `bindPipeline`, because binding a pipeline clears every group.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test ·
  the Windows build and tests pass, gpu tests included, existing ones each checking what it
  checked.
- *Human check:* run the example on Windows: the triangle and the three sprites draw as before.
  The rotated cases are proven on a phone at the milestone check.

**Delegation:** Sonnet implementer, full review. It changes the contract every draw item's
pipeline must meet.
