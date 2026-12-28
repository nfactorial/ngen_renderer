# Renderer — Spec

> - **Template:** v1 · **ID:** renderer
> - **Status:** built
> - **Blocked by:** [Render graph](render_graph/render_graph.md), [RHI](../rhi/rhi.md), [Materials](material/material.md), [Material store](material_store/material_store.md), [Forward lighting](lighting/lighting.md), [Device resources](device_resources/device_resources.md), [RHI descriptions](../rhi/descriptions/descriptions.md), [Frame constants](frame_constants/frame_constants.md)
> - **Background (not needed to build):** Feature: [Renderer](README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

The renderer is what a game draws through. It is created once with a configuration: the
lighting path, the ordered stages of its main stage list, which draws to the window, and any stage
lists that draw to textures. Each frame it takes a render list of draw items, mesh items, cameras
and sprites for the main stage list, and one for each render-to-texture action, builds that frame's
render graph (one pass for each stage that has draw items, mesh items or sprites), records it and
presents. It keeps no game state between frames.

## Scope

**In:**
- `RendererConfiguration`, its stages, the default stage set, the stage lists that draw to textures and the budget of
  what one frame may use.
- `DrawItem`, `MeshItem`, `Camera`, `Sprite`, `RenderList` and `RenderToTextureAction`. Depth per stage. The sprite path: its
  built-in shader and pipeline, layer order and batching.
- `Renderer`: creation, and rendering a frame on an RHI `Device`.

**Out (non-goals):**
- A mesh type that owns its
  buffers: a mesh item names buffers the game created. Maths beyond the matrix layout: the game
  builds its matrices. A sprite placed other than in its target's pixels. Sprite rotation. A sprite path tuned for large
  sprite counts: ngen's sprites are for a game's modest needs, and the budget and order rules here bind nothing else. A
  game with thousands (a bullet hell's bullets, say) draws them as draw items with its own pipeline and instance buffers
  and an `instanceCount`, batched as it likes.
- Sorting or batching of draw items or mesh items beyond keeping list order within a stage.
- A stage's own render target: every stage draws to its stage list's target. Making, resizing or
  keeping the textures an action draws to: they are the game's. Sampling an action's depth texture:
  its contents are undefined after the action.
- Deferred lighting.
- Forwarding window events: the application still forwards them to the device.

## Constraints and key decisions

- Every public type is in namespace `ngen::renderer`, in the `ngen_renderer` target beside the
  render graph. It reaches the GPU only through `ngen::rhi::Device`, `CommandList` and
  `RenderGraph`.
- The configuration is fixed once the renderer is created.
- What a frame may need is a budget the game states in the configuration. The renderer allocates it when it is created
  and never exceeds or grows it: a request over it is an error naming the amounts.
- The renderer uses the device it was created with and does not own it. It must be destroyed
  before that device.
- A stage with no draw items, mesh items or sprites in a frame adds no pass.
- The renderer writes no barrier and chooses no load op: its render graph does both.
- The sprite path is simple, not tuned for performance; `sprite_path.cpp` opens, after its spec
  line, with a comment saying so and naming its fixed budget and its neighbours-only batching,
  because a reader must not mistake it for the intended fast path.
- The sprite shader is `ngen_renderer/shaders/sprite.slang`, with entry points `vertexMain` and
  `fragmentMain`, compiled by the build with `slangc` to SPIR-V 1.3 (through the build's shared
  shader rule, as the example's shader is) and embedded in `ngen_renderer` as a byte array, so
  the renderer reads no file. It reads the vertex index as `SV_VulkanVertexID`, because
  `SV_VertexID` needs the `DrawParameters` capability, which a Vulkan 1.1 device has only with an
  optional feature.
- The main stage list is drawn pre-rotated to the swap chain's transform, and an action is drawn
  unrotated, as for `Identity`: a vertex's clip position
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
  compared `Greater`). A camera's projection must produce it, built for its target's size, the
  window's being in its own orientation (`swapChainWindowSize()`), since the frame's rotation is
  applied after it.
- In Slang, the camera block is `[[vk::binding(0, 1)]]` holding `column_major float4x4 view`,
  `column_major float4x4 projection`, then `float4 position`, and a mesh's push constants are
  `[[vk::push_constant]]` holding `column_major float4x4 world` then the
  [Forward lighting](lighting/lighting.md) spec's `LightSetData`, multiplied as `mul(M, p)`.
- A camera's world position is `−Rᵀ·t`, where R is the view's upper-left 3 × 3 and t its
  translation (elements 12, 13 and 14), because a view is a rigid transform; it is written with
  w = 1.
- The renderer's buffers, bind groups, shader and pipelines are owned through the
  [Device resources](device_resources/device_resources.md) spec's `DeviceResources`. The frame uniforms own their buffer
  and groups through one made at creation, and each sprite pair's group has one of its own. The sprite path owns its
  shader, pipelines and instance buffers through one made at creation, released with the renderer, and keeps its device
  pointer and pipeline handles as plain values beside it. A creation that fails part-way frees what was created before it.
- `render`'s steps are internal functions declared in `ngen_renderer/source/frame_steps.h`, in
  namespace `ngen::renderer`; the renderer's test target has `ngen_renderer/source` on its include
  path to test them on their own. The public headers declare none of them.
- The renderer's `FakeDevice` tests share one fixture (a device, a renderer and a check that no
  unexpected message reached the sink) from a test header, with the helpers more than one area
  uses in namespace `ngen::renderer::tests`, and are grouped in one source file per area:
  configuration and stages, draw items, sprites, the frame group, the device resources, the frame
  steps, mesh items, materials, lights, texture actions, and failures. A helper one area uses stays
  in that area's file. The groups a frame bound at a slot are listed, in the order bound, by one
  helper of that header, which every area uses.
- The `FakeDevice` fixtures of `Renderer`, `MaterialStore` and the store's parameter storage each
  hold one test class, from a test header of its own: a `FakeDevice` with a 640 × 480 window
  attached, the text of every `Warning` and `Error` it has sent, and functions that run one frame
  and that finish every frame. Each fixture checks that text when its test ends. A target that
  links `ngen_renderer_test_support` can include the header too. A fixture that holds the class
  gives its tests, under the same names, those of these that they use: `device` for the
  `FakeDevice`, `forwarding` for a forwarding device over it, `problems`, `runFrame` and
  `finishFrames`. A test that finishes every frame and then runs an empty one does both with
  `finishFrames`. A frame that fails inside `finishFrames` fails the test without stopping it.
- Where a test of `Renderer` or `MaterialStore` needs to see or fail the device's calls, it reaches
  the device through a forwarding device over a `FakeDevice` that records each buffer, bind group and
  pipeline the `FakeDevice` created, and counts only those, and each destroy call, in order; a
  creation limit fails the call after that many have been created.
- The `gpu` tests of `Renderer` and `MaterialStore` on a `VulkanDevice`, the material pixel tests
  aside, destroy every device handle and renderer they create before the device, whether or not an
  assertion fails: the fixture destroys the handles a test creates when the test ends, and a
  renderer is a local of the test body. The material pixel tests draw on the `VulkanDevice` of the
  Vulkan backend's offscreen test fixture: a `MaterialStore` they make is destroyed before that
  device, and the other handles they create are left to its destructor.
- What more than one test program needs to draw a material into an image and read it back is in one
  library target, `ngen_renderer_test_support` (`ngen_renderer/tests/`), made only when
  `NGEN_BUILD_TESTS` is on: making filled buffers and uniform-buffer groups, and drawing with a
  given pipeline and material group under given lights, with the frame, pass and mesh data bound.
  It carries the include paths and libraries its headers need, so a target that links it names no
  other module's `tests` or `source` folder.
- A pixel test of a material made by `MaterialStore` draws with the pipeline and group `find`
  gives. A test of the forward shader describes its pipeline itself, because it gives the shader
  constants no `MaterialDescription` leads to.

## Modules and interfaces

### Configuration  (ngen_renderer/include/ngen/renderer/configuration.h)

The fixed description of a renderer: its lighting path, its main stages, in order, and its stage
lists that draw to textures.

**Interface:**
- `enum class LightingPath { Forward }`
- `struct StageListId { uint32_t index = 0; }`, comparable with `==`: a stage list of the configuration; 0 is the
  main one, `stages`.
- `struct StageDescription { std::string name; bool depth = false; }`: a stage with `depth`
  draws with its target's depth image.
- `std::vector<StageDescription> defaultStages()`: Shadow, Opaque, Transparent, PostProcess
  and UI, in that order, none with depth.
- `struct TextureStageList { std::string name; rhi::TextureTarget target; std::vector<StageDescription> stages = defaultStages(); std::array<float, 4> clearColor = {0, 0, 0, 1}; }`:
  a stage list that draws to textures of `target`'s format and sample count.
- `struct FrameBudget { uint32_t pushConstantBytes = 65536; uint32_t renderLists = 16; uint32_t sprites = 1024; }`,
  comparable with `==`: what one frame may use. `renderLists` counts the render lists of a frame, the main one and one for
  each action, drawn or empty; `sprites` the sprites of a frame, over all its render lists, 0 being a game that draws none.
- `struct RendererConfiguration { LightingPath lighting = LightingPath::Forward; std::vector<StageDescription> stages = defaultStages(); std::array<float, 4> clearColor = {0, 0, 0, 1}; std::vector<TextureStageList> textureLists; FrameBudget budget; }`:
  `stages` and `clearColor` are the main stage list's, and `textureLists[i]` is `StageListId{i + 1}`.
- `std::expected<void, ngen::Error> validate(const RendererConfiguration&)`

**Requirements:**
- Each stage list has at least one stage. Stage names are non-empty and unique in their list, and
  texture stage list names are non-empty and unique. A texture stage list's `target` has a colour
  format and a `sampleCount` of 1, 2, 4 or 8. A breach returns `InvalidArgument` naming the stage
  or the list, or saying which list has no stage.
- `budget.renderLists` is at least 1, or `InvalidArgument` naming it. It has no upper limit: an absurd one fails as a
  device error or a failed allocation.

### RenderList  (ngen_renderer/include/ngen/renderer/render_list.h)

One stage list's request for a frame: the draw items, mesh items and sprites, each in the order the game added
them, and a camera for each stage that has one.

**Interface:**
- `struct StageId { uint32_t index; StageListId list = {}; }`, comparable with `==`: a stage by its place in its
  stage list.
- `struct VertexBufferBinding { rhi::BufferHandle buffer; uint64_t offset = 0; }`, and
  `constexpr uint32_t kMaxItemVertexBuffers = 4`
- `struct DrawItem { StageId stage; rhi::PipelineHandle pipeline; std::array<VertexBufferBinding, kMaxItemVertexBuffers> vertexBuffers; uint32_t vertexCount = 0; uint32_t instanceCount = 1; uint32_t firstVertex = 0; uint32_t firstInstance = 0; rhi::BindGroupHandle group; ConstantsRef pushConstants; }`,
  `ConstantsRef` being the [Frame constants](frame_constants/frame_constants.md) spec's:
  `group` is bound at `BindingSlot::Material`, null for none, and `pushConstants`, made by the renderer's
  `frameConstants()` since the last `render`, names the bytes pushed, none when its size is 0. The index in
  `vertexBuffers` is the vertex binding, and a null `buffer` binds nothing there, so a draw item's pipeline uses vertex
  bindings 0 to 3 only.
- `using Matrix4 = std::array<float, 16>`
- `struct Camera { Matrix4 view{}; Matrix4 projection{}; }` and `struct StageCamera { StageId stage; Camera camera; }`
- A camera's `view` is rigid (a rotation and a translation only); `render` does not check this.
- `struct IndexBufferBinding { rhi::BufferHandle buffer; rhi::IndexType type = rhi::IndexType::Uint32; uint64_t offset = 0; }`
- `struct MeshItem { StageId stage; MaterialHandle material; VertexBufferBinding vertexBuffer; IndexBufferBinding indexBuffer; uint32_t indexCount = 0; uint32_t firstIndex = 0; int32_t vertexOffset = 0; Matrix4 world{}; LightSet lights{}; VertexLayout vertexLayout = VertexLayout::OneUvSet; }`, `MaterialHandle` and `VertexLayout` being the [Material store](material_store/material_store.md) spec's
  and `LightSet` the [Forward lighting](lighting/lighting.md) spec's: `lights` names the pool
  lights that light it, none by default. `vertexLayout` is the layout of the vertices in its buffer.
  `vertexBuffer` is bound at binding 0, the only one a material's vertex layout reads.
- `struct Sprite { StageId stage; int32_t layer = 0; rhi::TextureHandle texture; rhi::SamplerHandle sampler; std::array<float, 2> position; std::array<float, 2> size; std::array<float, 4> uv = {0, 0, 1, 1}; std::array<float, 4> tint = {1, 1, 1, 1}; }`:
  `position` is the top-left corner in the target's pixels, the window's for the main stage list,
  from its top-left, y down; `size`
  is in pixels; `uv` is (u0, v0, u1, v1), mapped to the top-left and bottom-right corners; the
  texture's colour is multiplied by `tint`.
- `class RenderList`: `void add(const DrawItem&)`, `void add(const MeshItem&)`, `void add(const Sprite&)`,
  `void setCamera(StageId, const Camera&)` (setting a stage's camera again replaces it),
  `void clear()` (which removes mesh items, cameras and sprites too, and keeps the list's storage, so filling it again
  with as much allocates nothing),
  `std::span<const DrawItem> items() const`, `std::span<const MeshItem> meshes() const` and
  `std::span<const Sprite> sprites() const`, each in the order added, and
  `std::span<const StageCamera> cameras() const`, one per stage, in the order each stage's camera was first set.
- `void setAmbient(const std::array<float, 3>&)` and `std::array<float, 3> ambient() const`
  (black until set); `uint32_t addLight(const Light&)`, returning the light's index in the pool,
  in the order added; `std::span<const Light> lights() const`. `clear()` also resets the ambient
  colour and removes every light.
- `struct RenderToTextureAction { StageListId stageList; rhi::TextureHandle color; rhi::TextureHandle depth; RenderList list; }`:
  one use of a texture stage list in a frame. `color` is drawn to; `depth` is the depth its stages with `depth` use,
  null when it has none. Both are the game's. The list's items sample only textures that are not drawn to by the
  action itself.
- A mesh item's material names its stage's list, and is made with `depth` set exactly when its stage has depth.
- A draw item's pipeline declares the renderer's `frameGroupLayout()` at `BindingSlot::Frame`,
  its depth use matches its stage's `depth`, and its `targets` hold its stage list's; its vertex shader applies the frame's rotation (set 0, binding 0, `[[vk::binding(0, 0)]]`
  in Slang) to its clip position.
- A draw item gives a `group` exactly when its pipeline declares a `Material` layout, and `pushConstants` of
  exactly its pipeline's `pushConstantSize`. The pipeline declares no `Pass` layout. The device checks what it is
  given; of what is asked here, the renderer checks only that `pushConstants` is of this frame.

### Renderer  (ngen_renderer/include/ngen/renderer/renderer.h)

Turns render lists into a frame on the device: one render graph pass per stage that has
draw items, mesh items or sprites, in stage order, each action's before the main stage list's.

**Interface:**
- `enum class FrameResult { Presented, Skipped }`
- `class Renderer`:
  - `static std::expected<std::unique_ptr<Renderer>, ngen::Error> create(rhi::Device&, RendererConfiguration)`:
    validates the configuration first. A `Renderer` is movable and not copyable.
  - `std::optional<StageListId> stageList(std::string_view name) const`: the texture stage list of that name.
  - `std::optional<StageId> stage(std::string_view name, StageListId = {}) const`: the stage of that name in that
    list, the main one unless given; empty when the list has no such stage or is not configured.
  - `std::expected<FrameResult, ngen::Error> render(const RenderList&, std::span<const RenderToTextureAction> = {})`:
    the main stage list's request, and the frame's actions in the order they are drawn.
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
    `Frame` and `Pass` layouts, and each stage list's target. They are destroyed with the renderer.
  - `FrameConstants &frameConstants()` and `const FrameConstants &frameConstants() const`: the memory for draw items'
    push constants, of `budget.pushConstantBytes`, a [Frame constants](frame_constants/frame_constants.md). The game adds
    to it while it fills the frame's lists. `render` gives it all back when it returns, whatever it returns, so a
    reference lasts for one `render`.
  - `struct FrameUsage { FrameBudget last; FrameBudget most; }` and `FrameUsage usage() const`: what the last `render`
    call was given, whether or not it drew, a refused call included, and the most of each amount any call was given; all
    0 before the first. `pushConstantBytes` is the bytes held when the call returned, so a refused `add` counts for
    nothing.
- The steps `render` runs, internal, in `frame_steps.h`:
  - `std::expected<void, ngen::Error> checkActions(std::span<const RenderToTextureAction>, const RendererConfiguration&, const MaterialStore&, const FrameConstants&, const rhi::Device&)`:
    the checks `render` makes of the actions, their lights aside; it asks the device only for `textureDescription`.
  - `std::expected<void, ngen::Error> checkList(const RenderList&, const RendererConfiguration&, const MaterialStore&, const FrameConstants&, StageListId = {})`:
    the checks `render` makes of the list for that stage list, before beginning a frame, in the order and with the
    errors the requirements give (items, cameras, mesh items, sprites). It calls nothing on a device.
  - `struct StageDraws { std::vector<const DrawItem*> items; std::vector<const MeshItem*> meshes; rhi::BindGroupHandle cameraGroup; }`
    and `std::vector<StageDraws> stageDraws(const RenderList&, size_t stageCount)`: one entry per stage, holding that
    stage's draw items and mesh items in list order, with a null camera group. The list must have passed `checkList`.
  - `const Camera *cameraOf(const RenderList&, StageId)`: the camera the stage has in the list, or null when it has
    none.
  - `std::array<float, 36> cameraBlock(const Camera&)`: the camera group's uniform block: `view`, then `projection`,
    each as its 16 floats in `Matrix4` order, then the camera's world position as 4 floats. It calls nothing on a
    device.
  - `struct ListDraws { StageListId stageList; rhi::TextureHandle color; rhi::TextureHandle depth; std::vector<StageDraws> stages; const SpriteFrame *sprites; rhi::BindGroupHandle frameGroup; size_t lightCount; }`:
    what one stage list draws in the frame; the textures are null for the main one. `sprites` is never null: a list
    with no sprites has an empty one.
  - `RenderGraph buildFrameGraph(const RendererConfiguration&, std::span<const ListDraws>, const MaterialStore&, const FrameConstants&)`:
    the lists in the order drawn; the frame's graph as the requirements' pass rules give it (the imports, for each
    list one pass per stage with draw items, mesh items or sprites, the first clearing, depth for stages with
    `depth`, or the list's lone "Clear" pass). Each pass records its stage's draws as the requirements give them, its
    draw items' push constants being read from the `FrameConstants`, which holds them all. It
    calls nothing on a device; what it is given, and what that points to, must outlive the graph's execution.

**Requirements:**
- `create` creates the sprite shader and pipeline on the device, its `targets` being each
  distinct target of the stage lists, and, when a configured stage has depth, a second sprite
  pipeline, for the targets of the lists with such a stage, otherwise identical but for
  `DepthState{test = true, write = false, compare = Always}`, used in passes with depth. It returns any error from that (leaving no
  shader or pipeline it created live, whichever creation fails), and the renderer destroys them
  when it is destroyed.
- `create` then makes, when `budget.sprites` is above 0, one host-visible `Vertex` buffer for each of
  `kMaxFramesInFlight` frames, of 48 bytes for each sprite of the budget, used by the frames as the frame uniforms'
  regions are. A failure is returned with nothing of the sprite path live.
- `create` then makes the frame uniforms: one host-visible `Uniform` buffer with a region for each of
  `kMaxFramesInFlight` frames, each region holding a place for each of `budget.renderLists` lists. A place has a 16-byte
  rotation, a `kLightPoolBytes` light pool, and a 144-byte camera block for each stage of the configuration's longest stage
  list, each starting at a multiple of `bufferOffsetAlignment()`. Over each place it makes one group of
  `frameGroupLayout()` and, for each of those camera blocks, one of `passGroupLayout()`, their entries `BufferRange`s. A
  failure is returned, with every handle already made destroyed, and the renderer destroys them all when it is destroyed.
  Because they are made after the sprite path's resources, an error from those is the one reported.
- The sprite pipeline: `TriangleStrip`, no culling, `BlendMode::Alpha`; one per-instance vertex
  binding 0 of stride 48 with attributes `position`+`size` at location 0 (`R32G32B32A32Float`,
  offset 0), `uv` at location 1 (offset 16) and `tint` at location 2 (offset 32); a `Material`
  group `{0: SampledTexture, 1: Sampler}`; and an 8-byte push constant holding the width and
  height in pixels of the target, or of the window for the main stage list, as two floats. It also declares a `Frame` group of
  `frameGroupLayout()`.
- The shader places corner `c` of a sprite (c = (0, 0), (1, 0), (0, 1), (1, 1) for vertices 0 to
  3) at pixel `position + c × size`, which maps to clip space as `pixel / targetSize × 2 − 1` in
  x and y, then is rotated by the frame's rotation; it samples at `uv0 + c × (uv1 − uv0)` and
  outputs the sample times `tint`.
- `render` checks a render list with `checkList`: every item: its `StageId` names a configured stage of the
  list's stage list, its `vertexCount` is above 0, and its `pushConstants` are of this frame (`frameConstants().bytes`
  has a value for them, so a size of 0 passes whatever its frame). A breach returns `InvalidArgument` naming the item's
  index in the list, and begins no frame; for `pushConstants` it says they are from an earlier frame, which a reference
  ending past what is in use is told too. It then checks every camera: its stage is a configured stage of that stage list,
  or `InvalidArgument` naming the stage's index; then every mesh item: its stage is a configured stage of that stage
  list, its `indexCount` is above 0, its stage has a camera in the list, its material is live in the renderer's
  store, names the stage list and has the item's `vertexLayout`, and `packLightSet` accepts its `lights` against the
  list's light count, or `InvalidArgument` naming the mesh item's index in the list. Each begins no frame.
- `render` also checks every sprite before beginning a frame: its stage is a configured stage of its list's stage
  list and both `size` components are above 0 (a NaN component fails). A breach returns `InvalidArgument`
  naming the sprite's index in the list. Texture and sampler handles are checked by the device: a pair with no kept group
  makes `render` return the device's error for a dead handle, and so does a pair whose texture was destroyed, because its
  group is destroyed first; a kept pair whose sampler was destroyed is refused when it is bound.
- A message about a stage that is not a configured stage of the list's stage list names that stage's index and its
  stage list.
- `render` first checks that the actions and the main list are at most `budget.renderLists` lists, or returns
  `InvalidArgument` naming both numbers, and begins no frame. It then checks that the frame's lists hold at most
  `budget.sprites` sprites together, or returns `InvalidArgument` naming both numbers, and begins no frame.
- `render` checks the actions, in order, before the main list. For each: its `stageList` is a configured texture
  stage list; `color` is a live render target texture of its target's format and sample count; `depth` is null when
  no stage of the list has depth, and otherwise a live `Depth` render target of `color`'s width, height and sample
  count; then its list, as the main one is checked. A breach, or an error packing its lights, returns
  `InvalidArgument` whose message starts `render: action <i>: `, and begins no frame.
- `render` also packs each list's ambient colour and lights with `packLightPool` before beginning a
  frame; an error from the main list's is returned as it is, and begins no frame.
- `render` then calls `beginFrame`. When it returns no command list, `render` returns
  `Skipped`, records nothing and does not call `endFrame`. An error from `beginFrame` or
  `endFrame` is returned as it is.
- `render` runs, in order: the budget's checks, `checkActions`, `checkList`, `packLightPool` for each list,
  `beginFrame`; then, in a frame with sprites, destroys the groups of destroyed textures; then for each action's list and
  then the main one, the frame's uniforms, `stageDraws` and each stage's camera block, from `cameraBlock`, and the list's
  sprites; then `buildFrameGraph`, the graph's `execute`, then `endFrame`.
- A frame uses the frame uniforms' region `framesBegun() mod kMaxFramesInFlight`, read after `beginFrame` returned a
  command list, because the device has then finished the last frame that used it. The frame's lists take its places in
  the order they are drawn.
- The frame's graph imports the swap chain image as `Undefined`. Each stage with draw items, mesh items or sprites adds one
  pass named after the stage, with `order` equal to the stage's index, writing the swap chain
  image. The first such pass in stage order clears to `clearColor`; the others take what the
  graph decides. A list with no draw items, mesh items or sprites adds one pass named "Clear", clearing to
  `clearColor` and drawing nothing, so every presented frame is cleared. A stage with only sprites,
  or only mesh items, adds a pass as one with draw items does; a camera alone adds none. When a
  pass is added for a stage with `depth`, the graph imports `SwapChainDepth` as `Undefined`, once
  a frame, and each such pass writes it as depth with `clearDepth` 0; the graph decides which
  pass clears it. The "Clear" pass has no depth.
- An action's passes follow the same rules, with these differences. They write `color`, and `depth` in stages with
  depth, each imported as `ShaderRead` once a frame. They clear to their stage list's `clearColor`, and the action's
  first pass with depth clears it whatever drew to it before. They are named `action <i>: <stage>`, or
  `action <i>: Clear` when the action's list draws nothing, so its texture is always cleared. Their `order` puts
  every action's passes in the order of the actions, and before the main stage list's.
  - Every pass, a "Clear" pass and the main stage list's included, reads each earlier action's `color`, but for its
    own target, so what it samples is ready.
  - A pass name that repeats another's, as a main stage named like an action's pass would, is refused by the graph,
    whose error names it.
- Within a pass, items are drawn in list order. For each item the renderer binds its pipeline
  (skipping the bind when it is the pipeline already bound in that pass), binds its `group` when it has one
  that is not already bound since that pipeline's bind, binds each of its vertex buffers that is not null, in binding
  order, pushes its `pushConstants` when it has any, then calls
  `draw(vertexCount, instanceCount, firstVertex, firstInstance)`.
  Then the stage's mesh items are drawn, in list order: for each, the renderer binds its
  material's pipeline for the stage list drawn (always for the pass's first mesh item, then skipping the bind when the
  previous mesh item's material had the same pipeline), binds its material's group when it has one
  that is not already bound, binds its vertex buffer at binding 0, binds its index
  buffer with its type and offset, pushes its `world` then its packed `lights`, as 112 bytes, then calls
  `drawIndexed(indexCount, 1, firstIndex, vertexOffset, 0)`. Mesh items track their own bound
  pipeline and material group, so a pipeline a draw item bound is bound again for a mesh item and its
  groups follow it.
  Then the stage's sprites are drawn, with the depth sprite pipeline in a pass with depth. Sprites are sorted by `layer`, lowest first, keeping list
  order among equal layers. Each run of neighbouring sprites, in that order, with the same
  texture and sampler is one batch, drawn as `draw(4, n, 0, first)` where `n` is the run's length
  and `first` its first sprite's index among the list's.
- For each render list drawn in a frame, each action's and the main one, with at least one draw item, mesh item or
  sprite, after `beginFrame` returns a command list, `render` writes the frame's rotation and the packed pool to the
  list's place, before the list's sprites. A list that draws nothing takes its place and writes nothing to it. After every
  `bindPipeline` (a draw item's, or the sprite pipeline) it binds that place's frame group at `BindingSlot::Frame` before
  any draw, because binding a pipeline clears every group.
- For each stage whose pass draws mesh items, after `beginFrame` returns a command list, `render` writes the stage's
  camera and its world position to that stage's camera block of the list's place, before the list's sprites. After every
  `bindPipeline` of a mesh item it binds the frame group at `BindingSlot::Frame`, then the stage's camera group at
  `BindingSlot::Pass`, then the material's group at `BindingSlot::Material` when it has one, before any draw. Draw item
  and sprite pipelines declare no `Pass` layout, so the camera group is bound only after a mesh item's pipeline.
- For each render list drawn with sprites, after `beginFrame` returns a command list, `render` writes the instance data
  of every sprite of the list, in draw order across the stages, to the frame's instance buffer, after the lists before
  it, and draws with one bind group for each distinct (texture, sampler) pair. A pair's group is made the first time it
  is drawn and kept for every later frame and list, until its texture is destroyed: the next frame with sprites destroys
  the group, even when that frame then fails, and a group made in a frame that then fails is kept. The rest are destroyed
  with the renderer. A game should keep its samplers rather than remake them, because a kept group goes only with its
  texture. The push constant is `swapChainWindowSize()` at that frame, or the size of an action's `color`. In each pass
  with sprites, the renderer binds the sprite pipeline, the instance buffer at binding 0, at the offset of the list's
  first sprite, and the push constants once, then a batch's group before its draw when it differs from the group bound.
- When writing a list's place, or making a sprite pair's group, or writing the instance buffer, fails, `render` still
  calls `endFrame` and returns that error.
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
  push constants are 640 and 480 as floats; `f`'s ranges, of a `Uniform` buffer, are 16 bytes holding (0, −1, 1, 0)
  and 8224 bytes. With `Identity` the push constants
  are the same and the rotation written is (1, 0, 0, 1). `Rotate90` takes clip (1, 0) to (0, 1).
- With Opaque given `depth`, Opaque's camera set to view V (elements 1 to 16 in order) and
  projection P (17 to 32), and one Opaque mesh item (material m, made through `materials()` from a test material with 16
  parameter bytes and `depth` true, vertex buffer v at binding 0,
  index buffer i `Uint16` at offset 0, 36 indices, world W with elements 33 to 48), the frame
  records: `Barrier{SwapChainImage, Undefined, ColorAttachment}`,
  `Barrier{SwapChainDepth, Undefined, DepthAttachment}`, `beginRendering(Clear (0, 0, 0, 1),
  depth Clear 0)`, `bindPipeline(m's pipeline)`, `bindGroup(Frame, f)`, `bindGroup(Pass, c)`,
  `bindGroup(Material, m's group)`,
  `bindVertexBuffer(0, v)`, `bindIndexBuffer(i, Uint16, 0)`, `pushConstants` of 112 bytes holding 33 to 48 as floats, then uints (0, 0, 0, 0) and eight 0s, `drawIndexed(36, 1, 0, 0, 0)`, `endRendering`. `c`'s range is
  144 bytes and holds 1 to 32 as floats, then (−86, −254, −422, 1). It returns
  `Presented`. Two such mesh items with the same material record one `bindPipeline` and one bind
  of each group; two with different materials, neither an instance, record both, each followed by its
  three groups.
- Three Opaque mesh items whose materials are m, an instance i of m, and i again record one
  `bindPipeline`, one `bindGroup(Frame)`, one `bindGroup(Pass)`, and two `bindGroup(Material)`, m's
  before the first `drawIndexed` and i's before the second. With m, i and m, there are three of the last.
- A mesh item whose material has no parameters and no resources records no
  `bindGroup(Material)`, and nothing reaches the sink.
- A mesh item naming a destroyed material makes `render` return `InvalidArgument` naming mesh item 0, and begins no frame.
- A mesh item of `TwoUvSets` whose material has `OneUvSet`, and the reverse, each make `render` return
  `InvalidArgument` naming mesh item 0 and `vertexLayout`, and begin no frame. A pair of `TwoUvSets` is drawn, with one
  `bindVertexBuffer`.
- A list with ambient (0.1, 0.2, 0.3), one point light, and an Opaque mesh item whose `lights`
  holds index 0 has a frame group whose light pool range equals `packLightPool` of them, and its mesh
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
- A second frame with the same sprites creates no buffer and no bind group. After the texture of one of its pairs is
  destroyed, the next frame with sprites of the other pairs leaves `liveBindGroups()` one lower once frames complete.
- A draw item with buffers b at binding 0, offset 16, and c at binding 2, offset 8, records
  `bindVertexBuffer(0, b, 16)` then `bindVertexBuffer(2, c, 8)` and no other.
- With a budget of 32 push constant bytes, two draw items of 16 bytes each are drawn with their own bytes, a third
  `frameConstants().add` of 16 before `render` is an error, and after `render` `usage()` gives 32 push constant bytes as
  the last and the most. After a further frame that uses 16, it gives 16 and 32. A list still holding the first frame's
  item makes `render` return `InvalidArgument` naming draw item 0, and begins no frame.
- After a `render` that fails its checks, and after one that returns `Skipped`, `frameConstants().used()` is 0.
- Four frames of one mesh item each, alike but for their cameras, create no uniform buffer and no bind group. The first
  and third bind the same frame and camera groups, the second and fourth another two, and each frame's camera range holds
  that frame's camera when it is recorded.
- With a budget of 2 lists, two actions and the main list make `render` return `InvalidArgument` naming 3 and 2, and
  begin no frame; one action is drawn. `usage()` gives 3 lists as the most.
- For each creation of the frame uniforms, a device that fails it makes `create` return that error, and the device's live
  counts return to their values before `create` once `completeFrames()` and the next `beginFrame` have run. A device that
  fails to write a list's place makes `render` return that error, record no pass and end the frame, and the next frame is
  drawn.
- A frame of one mesh item, then a frame the test begins and ends on the device itself, then another frame of that item:
  the renderer's two frames bind the same frame and camera groups.
- An action's list with 2 sprites and a main list with 3 bind the same instance buffer at offsets 0 and 96, and each
  list's first draw has `first` 0.
- With a budget of 2 sprites, an action's sprite and two of the main list make `render` return `InvalidArgument` naming 3
  and 2, and begin no frame. With a budget of 0, a renderer makes no `Vertex` buffer and draws a frame without sprites.
- 100 sprites of one stage with layers alternating 1 and 0 are drawn layer 0 first, each layer in list order.
- Two UI draw items with pipeline p, groups g and h, 16 bytes of push constants each, no vertex buffer and 3
  vertices record: `bindPipeline(p)`, `bindGroup(Frame, f)`, `bindGroup(Material, g)`, `pushConstants` of the
  first's bytes, `draw(3)`, `bindGroup(Material, h)`, `pushConstants` of the second's, `draw(3)`. With g both times
  there is one `bindGroup(Material)`. With another pipeline q for the second and g both times there are two. No
  `Warning` or `Error` is sent.
- Destroying the renderer leaves `liveShaders()` and `livePipelines()` as they were before it
  was created, after `completeFrames()` and a `beginFrame`; with two live materials,
  `liveBuffers()` and `liveBindGroups()` return to theirs too.
- Each of the following runs through the steps alone, with no frame begun:
  - `checkList` on the default configuration returns `InvalidArgument` naming draw item 0 for a draw
    item of stage 9, naming mesh item 0 for an Opaque mesh item with no Opaque camera, and naming
    sprite 0 for a sprite of width 0; on a list with one valid draw item it succeeds. The device
    records no command and creates nothing.
  - `buildFrameGraph`, on the default configuration with a UI draw item then an Opaque draw item,
    compiles to two passes, `Opaque` then `UI`; Opaque's colour target clears to (0, 0, 0, 1) and
    UI's loads.
  - `buildFrameGraph` with no draws and no sprites compiles to one pass named `Clear`, clearing to
    the configuration's `clearColor`, with no depth target.
  - With Opaque given `depth` and an Opaque mesh item, `buildFrameGraph` compiles to one `Opaque`
    pass whose depth target clears to 0, and its barriers take `SwapChainDepth` from `Undefined`
    to `DepthAttachment`.
  - `stageDraws` of a list with Opaque items A, B and a UI item C, on the default configuration,
    gives five entries: Opaque's holds A then B, UI's holds C, the others are empty.
  - `cameraBlock` of a camera with view elements 1 to 16 and projection elements 17 to 32 gives 1 to 32 in order,
    then (−86, −254, −422, 1).
- With a configuration of default stages and a texture list "View" (`{R16G16B16A16Float, 1}`, stages Opaque with
  depth and UI, clear (0, 0, 1, 1)), t a 64 × 32 colour texture of that target and d its `Depth` texture:
  - `stageList("View")` is `StageListId{1}`, `stage("UI", StageListId{1})` is `StageId{1, {1}}`, and
    `stageList("Missing")` is empty.
  - An action on t and d with an Opaque mesh item whose material names "View" alone and a UI sprite of texture u, and
    a main list with a UI sprite of texture t, records: `Barrier{t, ShaderRead, ColorAttachment}`,
    `Barrier{d, ShaderRead, DepthAttachment}`, `beginRendering(Clear (0, 0, 1, 1) of t, depth Clear 0 of d)`, the
    mesh item's commands, `endRendering`, `Barrier{t, ColorAttachment, ColorAttachment}`, `beginRendering(Load of t)`,
    the sprite's commands with push constants 64 and 32, `endRendering`,
    `Barrier{SwapChainImage, Undefined, ColorAttachment}`, `Barrier{t, ColorAttachment, ShaderRead}`,
    `beginRendering(Clear (0, 0, 0, 1))`, the main sprite's commands with push constants 640 and 480,
    `endRendering`. No `Warning` or `Error` is sent.
  - With `setSurfaceTransform(Rotate90)`, that action's rotation range holds (1, 0, 0, 1) and the main list's
    (0, −1, 1, 0). An ambient colour and a light set in the action's list alone are in its light pool and not in the
    main one's.
  - Two actions on t and d, each with an Opaque mesh item, both clear d. An action whose list is empty clears t and
    draws nothing.
  - A second action drawing to v and sampling t has `Barrier{t, ColorAttachment, ShaderRead}` before its pass, and
    the main list, sampling both, only v's.
  - Each of these makes `render` return `InvalidArgument` naming action 0, and begins no frame: `stageList` 0 or 2; a
    `color` that is destroyed, no render target, `R8G8B8A8Unorm`, or of 4 samples; no `depth`; a `depth` of 64 × 64; a
    draw item, a camera, a mesh item and a sprite, each of the main list's Opaque stage; a mesh item whose material
    names only the main list, the message saying the material does not name the stage list. A `depth` given to a list
    with no depth stage does too. A main list with a sprite of "View"'s UI stage returns it naming sprite 0.
  - A configuration with two lists named "View", one with no stages, and one whose target is `Depth`, are each
    `InvalidArgument` naming the list.
  - Two actions of "View" with ambient (1, 0, 0) and (0, 1, 0) bind two different frame groups, each over its own
    pool.
  - On a device of 4 samples, with the main Opaque given `depth` too, a `Masked` material with `alphaToCoverage` that
    names both lists is drawn in each with the pipeline `find` gives for it there, two different handles.
  - Creating the renderer makes two sprite pipelines: one without depth, of `targets`
    `{SwapChainTarget, {R16G16B16A16Float, 1}}`, and one with, of `{{R16G16B16A16Float, 1}}`. A second texture list of
    the same target and stages changes neither. A sprite in the action's Opaque stage is drawn with the second, with
    no `Warning` or `Error`.
  - A second such frame creates no buffer and no bind group.

**Acceptance (a `gpu` test: real Vulkan device, validation on, a window attached):** creating a `Renderer` and
rendering a list holding one sprite for 3 frames returns `Presented` each time and sends no
`Warning` or `Error` message to the sink; this proves the sprite shader and pipeline are
accepted by Vulkan. Likewise, a draw item whose pipeline declares `frameGroupLayout()` at
`BindingSlot::Frame` and whose vertex shader reads it renders with no `Warning` or `Error`. With
Opaque given `depth`, a list holding a camera, an Opaque indexed mesh item whose material is a `Standard` test material made
with `depth` true, lit by a directional and a point light of the list's pool through its `lights`, and an Opaque sprite, renders 3 frames with no `Warning` or `Error`. A draw item of 3 vertices whose group holds a texture and a sampler, and whose
fragment shader multiplies the sample by its push constants, renders 3 frames with no `Warning` or `Error`. On a
device of 4 samples, an action drawing a depth-tested `Standard` mesh item, a draw item and a sprite in its stage with
depth into an `R16G16B16A16Float` texture of 1 and then of 4 samples, shown by a main list sprite, renders 3 frames with
no `Warning` or `Error`.

## Pending changes

### Fixed graph storage  (in [Render graph](render_graph/render_graph.md))

### Draw budget  [ready]

**Blocked by:** [Renderer](renderer.md)
**Milestone:** [Zero-allocation frames](../../README.md)

**Brief:** The game's budget states how many draws a frame may have, as it does sprites, and a frame with more is an error.

**Changes:**
- **Replace** (Configuration, Interface): "`struct FrameBudget { uint32_t pushConstantBytes = 65536; uint32_t renderLists = 16; uint32_t sprites = 1024; }`"
  with "`struct FrameBudget { uint32_t pushConstantBytes = 65536; uint32_t renderLists = 16; uint32_t sprites = 1024; uint32_t draws = 4096; }`"
- **Replace** (Configuration, Interface): "`sprites` the sprites of a frame, over all its render lists, 0 being a
  game that draws none." with "`sprites` the sprites of a frame, over all its render lists, 0 being a game that draws none;
  `draws` its draw items and mesh items together, over all its render lists, 0 being a game that draws only sprites."
- **Replace** (Renderer, Requirements): "It then checks that the frame's lists hold at most `budget.sprites` sprites
  together, or returns `InvalidArgument` naming both numbers, and begins no frame." with "It then checks that the frame's
  lists hold at most `budget.sprites` sprites together, and then at most `budget.draws` draw items and mesh items together,
  or returns `InvalidArgument` naming both numbers, and begins no frame."
- **Add** (Configuration, Requirements): A budget is a healthy size with room to spare, not the most a game was seen to use,
  because players reach frames that testing did not. The defaults are such a size for a smaller game; `usage()` shows how
  much of it is left over.
- **Add** (Renderer, Requirements): A `render` refused for its budget leaves the renderer as usable as before, so a game can
  report the error, go without that frame and draw the next.
- **Add** (Renderer, Acceptance): After a `render` refused for each of the budget's lists, sprites and draws, one within the
  budget returns `Presented`.
- **Add** (Renderer, Acceptance): With a budget of 2 draws, an action's mesh item and two draw items of the main list make
  `render` return `InvalidArgument` naming 3 and 2, and begin no frame; with one of the draw items gone, the frame is drawn.
  `usage()` gives 3 draws as the most and 2 as the last. A frame over both budgets reports its sprites. With a budget of 0,
  a frame of sprites alone is drawn.

**Read first:** `ngen_renderer/include/ngen/renderer/configuration.h`, `ngen_renderer/source/renderer.cpp` (`RenderScope`,
`Renderer::render`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/configuration.h` `FrameBudget` | modify | code |
| `ngen_renderer/include/ngen/renderer/renderer.h` `FrameUsage` | modify | code |
| `ngen_renderer/source/renderer.cpp` | modify | code |
| `ngen_renderer/tests/` (the draw item, sprite and texture action tests) | modify | code |

**Fixed:** the message is worded as the sprites' is, saying `draw items and mesh items` and `the budget's draws`.
**Free:** private helpers, and the tests.
**Guardrails:**
- A draw item counts once whatever its `instanceCount`.
- `FrameBudget`'s comment gives a game's author the advice on its size, where they set it.
- `FrameUsage` starts with `draws` 0, not the budget's default.

**Done when:**
- *Agent-checkable:* every acceptance criterion in Changes is covered by a test · tests, build and the Android APK pass,
  existing tests each checking what it checked
- *Human check:* none beyond the test run: no example comes near 4096 draws.

**Delegation:** Sonnet implementer, full review. It follows the sprites' budget, but it is a public interface.

### Reused frame storage  [ready]

**Blocked by:** [Renderer](renderer.md), [Forward lighting](lighting/lighting.md), [Render graph](render_graph/render_graph.md) › `Fixed graph storage`, [Renderer](renderer.md) › `Draw budget`, [RHI barriers](../rhi/barriers/barriers.md) › `Separate barrier target spelling`, [Example application](../../examples/example.md)
**Milestone:** [Zero-allocation frames](../../README.md)

**Brief:** Everything `render` works in is allocated once, when the renderer is created, at the size its budget and stages
allow, and used again every frame. It never grows, so a frame allocates nothing in the renderer, whatever its shape.

**Changes:**
- **Replace** (Constraints and key decisions): "The renderer allocates it when it is created and never exceeds or grows it:
  a request over it is an error naming the amounts." with "The renderer allocates it when it is created and never exceeds
  or grows it: a request over it is an error naming the amounts, and the game then draws less or states a larger budget. So
  a `render` allocates nothing on the heap in the renderer, whatever its lists hold and from the first frame on, unless it
  returns an error or makes a sprite pair's group. What the device allocates is the device's."
- **Replace** (Renderer, Interface): "`struct StageDraws { std::vector<const DrawItem*> items; std::vector<const MeshItem*> meshes; rhi::BindGroupHandle cameraGroup; }`
  and `std::vector<StageDraws> stageDraws(const RenderList&, size_t stageCount)`: one entry per stage, holding that stage's
  draw items and mesh items in list order, with a null camera group. The list must have passed `checkList`." with
  "`struct StageDraws { std::span<const uint32_t> items; std::span<const uint32_t> meshes; rhi::BindGroupHandle cameraGroup; }`
  and `size_t stageDraws(const RenderList&, std::span<uint32_t> places, std::span<StageDraws> stages)`: fills `stages`, one
  entry per stage, with the places in the list of that stage's draw items and of its mesh items, each in list order, and a
  null camera group. The places are written to the front of `places`, which has room for one for each draw item and mesh
  item of the list, and it returns how many it wrote. The list must have passed `checkList`."
- **Replace** (Renderer, Interface): "`struct ListDraws { StageListId stageList; rhi::TextureHandle color; rhi::TextureHandle depth; std::vector<StageDraws> stages; const SpriteFrame *sprites; rhi::BindGroupHandle frameGroup; size_t lightCount; }`"
  with "`struct ListDraws { StageListId stageList; rhi::TextureHandle color; rhi::TextureHandle depth; const RenderList *list; std::span<const StageDraws> stages; const SpriteFrame *sprites; rhi::BindGroupHandle frameGroup; size_t lightCount; }`", and after "the textures
  are null for the main one." add "`list` is the render list the places in `stages` are of."
- **Replace** (Renderer, Interface): "`RenderGraph buildFrameGraph(const RendererConfiguration&, std::span<const ListDraws>, const MaterialStore&, const FrameConstants&)`"
  with "`class FrameGraph`, made from a `RendererConfiguration`, neither copied nor moved, holding a `RenderGraph` of its
  `graphLimits` and all that filling it needs, allocated when it is made; and
  `RenderGraph &buildFrameGraph(const RendererConfiguration&, std::span<const ListDraws>, const MaterialStore&, const FrameConstants&, FrameGraph&)`,
  which clears the frame graph's `RenderGraph`, fills it and returns it"
- **Replace** (Forward lighting › Lights, Interface): "`std::expected<std::vector<std::byte>, ngen::Error> packLightPool(const std::array<float, 3> &ambient, std::span<const Light> lights)`:
  `kLightPoolBytes` bytes in `LightPoolData`'s layout, lights in the order given." with
  "`std::expected<void, ngen::Error> packLightPool(const std::array<float, 3> &ambient, std::span<const Light> lights, std::span<std::byte, kLightPoolBytes> pool)`:
  writes all of `pool` in `LightPoolData`'s layout, lights in the order given; on an error `pool` is left as it was."
- **Replace** (Renderer, Requirements): "A pair's group is made the first time it is drawn and kept for every later frame and
  list, until its texture is destroyed:" with "A pair's group is made the first time it is drawn and kept for later frames
  and lists, until its texture is destroyed or another pair takes its place. The renderer keeps at most `budget.sprites`
  groups: when that many are kept, a new pair's group takes the place of the one drawn least recently, which is destroyed
  once the new one is made. One drawn in the frame being recorded is never replaced, because a frame has no more pairs than
  sprites. When a texture is destroyed,"
- **Replace** (Renderer, Requirements): "A game should keep its samplers rather than remake them, because a kept group goes
  only with its texture." with "A game should keep its samplers rather than remake them, because a destroyed sampler's group
  keeps its place until its texture is destroyed or another pair takes it."
- **Add** (Renderer, Acceptance): With a budget of 2 sprites and pairs A, B and C of three textures, frames of A and B, then
  A, then C, then A create groups in the first (two) and third (one) alone, and leave `liveBindGroups()` as it was after the
  first once frames complete; a frame of B then creates one. A frame with C in an action's list and A in the main one, when
  A and B are kept, draws both with no `Warning` or `Error`. A device that fails to make C's group leaves A's and B's kept.
- **Replace** (Example application › Constraints and key decisions): "The limits are 31 for the instances scene, 48 for the
  mesh scene and 105 for the post effects scene." with the same sentence giving the counts this change measures.
- **Add** (Forward lighting › Lights, Acceptance): Packing no lights into a pool that held 256 gives the same bytes as
  packing them into a zeroed one. A failed packing leaves the pool's bytes as they were.
- **Add** (Renderer, Acceptance): A frame of an action with a mesh item and a sprite and a main list with a draw item, then
  a frame of the main list alone with a mesh item in another stage, records for the second what a new renderer records for
  it.
- **Add** (Renderer, Acceptance): With a budget of 3 lists, 8 sprites and 8 draws, and not counting what is allocated
  inside a call to the device or its command list, these frames, one after another from a new renderer's first, allocate
  nothing: the main list with one draw item; then two actions and the main list, holding 8 draws, most of them in one stage
  of one action; then the main list alone with 8 draws in another stage. A frame of one sprite of each of two textures, then
  one of 8 sprites alternating between the two, allocates nothing in the second.

**Read first:** `ngen_renderer/source/{renderer,frame_steps,sprite_path,lighting}.cpp`, `ngen_renderer/source/frame_steps.h`,
`ngen_renderer/source/sprite_path.h`, `ngen_renderer/include/ngen/renderer/render_graph.h`,
`ngen_renderer/tests/forwarding_device.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/source/{renderer,frame_steps}.cpp`, `ngen_renderer/source/frame_steps.h`, `ngen_renderer/include/ngen/renderer/renderer.h` | modify | code |
| `ngen_renderer/source/sprite_path.h`, `ngen_renderer/source/sprite_path.cpp` | modify | code |
| `ngen_renderer/include/ngen/renderer/lighting.h`, `ngen_renderer/source/lighting.cpp` | modify | code |
| `ngen_renderer/tests/` (`material_draw.h`, and the lighting, light, frame step, sprite and texture action tests) | modify | code |
| `example/tests/allocation_tests.cpp` | modify | code |

**Fixed:** every message and pass name. The renderer's storage is internal: no public header shows its type but by a
forward declaration. Sizes: one block of `budget.draws` places, shared by every stage of every list; a `StageDraws` for
each stage of the longest stage list, for each of `budget.renderLists` lists; a light pool for each list; and one block
each of `budget.sprites` sort places, instances and batches, shared by every list; and room for `budget.sprites` kept pair
groups.
**Free:** how the storage is grouped, private helpers, and the tests, which count with `ngen_allocation_counter`
(`ngen_rhi/tests/allocation_counter.h`).
**Guardrails:**
- Nothing is sized by what a frame holds: no container is resized past, or added to beyond, the room made at creation. The
  budget's checks come first, so all that follows fits.
- A list's batches start at its first sprite's place in the batches' block: it has at most one for each sprite, so lists
  never overlap.
- A pair counts as drawn in a frame from when a list of that frame is prepared with it, also when its group was just made,
  and also in a frame that then fails.
- A pass's `record` captures one pointer, to an entry for the pass that holds what it draws, because the standard
  libraries differ in how much a `std::function` holds without allocating, and one pointer fits all of them. The entries
  don't move while the graph refers to them, also when the `Renderer` is moved.
- An error's text, an action's name included, is made in the error's own `return`: the checks take the action's index. A
  pass's name is written into room made at creation.
- The counting test holds in MSVC's Debug build too, where making any container or `std::string` allocates, so a frame
  makes none.
- The storage refers to the lists of the frame drawn: nothing reads through it after `render` returns.
- The storage is allocated after the device's resources, so an absurd `renderLists` still fails as a device error first.

**Done when:**
- *Agent-checkable:* every acceptance criterion in Changes is covered by a test · the allocation test counts nothing made
  inside `Renderer::render` for any of the three scenes, and its limits are lowered to the counts it measures · tests,
  build and the Android APK pass, existing tests each checking what it checked
- *Human check:* run `example_mesh` and `example_post_effects`, resizing the window: each looks as it did.

**Delegation:** deep implementer, full review. State carried between frames is where stale draws come from.
