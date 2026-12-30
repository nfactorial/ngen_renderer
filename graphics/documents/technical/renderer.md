# ngen renderer: technical choices

Design: [../design/renderer.md](../design/renderer.md)

Each choice records the option selected and why the others were not, where a future session
might plausibly propose them again.

## Synchronisation: a render graph

**Selected:** passes declare what they read and write, with load and store intent; the render
graph orders them and inserts barriers. On Vulkan 1.1 a pass maps to a `VkRenderPass`; where
dynamic rendering is available it is used instead. Transient memory aliasing is left out at first.

- **Explicit passes with hand-written barriers:** deemed unacceptable because barriers are the most
  error-prone part of Vulkan, and with a 1.1 path and a newer path they would be written twice.
- Declared load and store intent also lets tile-based mobile GPUs keep attachments in on-chip
  memory, which hand-written passes tend to get wrong.

## Lighting: forward first, deferred second, one material model

**Selected:** both paths share one material model (a Slang function producing a surface). Forward
is built first; deferred is a second set of passes added later. The path is chosen in the
renderer configuration.

- **Deferred only:** deemed unacceptable because G-buffer bandwidth is costly on tile-based mobile
  GPUs unless the G-buffer stays in tile memory, and transparency and MSAA are awkward. Keeping
  the G-buffer in tile memory on mobile is later work, once deferred exists.
- **Separate materials per path:** deemed unacceptable because every material would be written
  twice.
- **Switching the path while running:** not wanted; a configuration choice keeps pipelines and
  render targets fixed for the renderer's lifetime.

## Shader binding: descriptor sets by update frequency

**Selected:** fixed set slots by how often they change: per frame, per pass, per material, and per
draw (push constants). It maps cleanly to D3D12 root signatures.

- **Bindless only:** deemed unacceptable because many Vulkan 1.1 Android devices lack descriptor
  indexing, so a fallback would be needed anyway. Bindless may come later as an optional path.

## Resources: handles owned by the device

**Selected:** typed handles with generation counters; the device owns the objects and destroys
them once every frame in flight that uses them has finished.

- **RAII objects (as in the original wrappers):** deemed unacceptable because destroying a resource
  the GPU still uses becomes easy, so a deferred-delete queue is needed anyway, and objects are
  harder to pass across a backend-neutral API.

## GPU memory: VMA

**Selected:** the Vulkan Memory Allocator (VMA) inside the Vulkan backend.

- **One `vkAllocateMemory` per resource (as in the original `Buffer`):** deemed unacceptable because
  drivers limit the number of allocations, and sub-allocation, alignment and memory type choice
  are what VMA already does well.

## Shading language: Slang

**Selected:** Slang, compiled by `slangc` from the Vulkan SDK to SPIR-V 1.3 (the oldest SPIR-V Slang
produces, and what Vulkan 1.1 accepts).

- **GLSL (the original shaders):** deemed unacceptable because it does not compile to DXIL, which a
  D3D12 backend needs.
- **HLSL with DXC:** a sound alternative, rejected because it has no modules or generics, and
  Metal would need a separate cross-compile step. Slang's interfaces also suit the shared
  material model.

## Testing: GoogleTest with GoogleMock

**Selected:** GoogleTest, with GoogleMock for the fake RHI backend where a mock reads more clearly
than a hand-written fake.

- **Catch2 v3 and doctest:** both sound, rejected because neither is enough of an improvement to
  outweigh the author's existing familiarity with GoogleTest, and GoogleTest has the widest IDE
  and CMake support.

## Depth: one device-owned image, backend-chosen format, reversed-Z

**Selected:** the device owns one depth image matched to the swap chain, in the best depth
format the GPU supports, with reversed-Z (clear to 0, compare `Greater`).

- **The application creating the depth image it draws to the window with:** deemed unacceptable because
  the image follows the swap chain's size and sample count, which only the device knows as they change.
  Depth textures an application creates are for drawing to textures.
- **Formats the RHI names, chosen by the application:** deemed unacceptable because `D16Unorm` is
  the only depth format every Vulkan device supports, so every application would repeat the same
  fallback.
- **Standard depth (clear to 1, `Less`):** deemed unacceptable because a float depth buffer loses
  most of its precision at distance, and the convention is cheapest to set before any projection
  code exists. On the `D16Unorm` fallback reversed-Z gains little, but costs nothing.

## Rendering to textures: the game owns the textures, each action has its own lights

**Selected:** the game creates the colour and depth textures an action draws to and recreates them when
their size should change; each action's render list has its own ambient colour and lights; a material names
the stage lists it is drawn in, and gets a pipeline for the target of each when it is created.

- **The renderer making and resizing the textures:** deemed unacceptable because the bind groups that
  sample them are the game's, so the game would still have to follow every change of texture.
- **One light pool shared by the frame:** deemed unacceptable because lights belong to a render list, and a
  view of another scene has other lights. The cost is an upload of 8 KB for each action.
- **Every material made for every stage list:** deemed unacceptable because it multiplies pipelines, most of
  which are never drawn with.
- **Making a missing pipeline on first use:** deemed unacceptable because it stalls the frame that needs it.

## Upscaling: the game's own texture and a sprite

**Selected:** a game that draws its scene below the display's resolution draws it into a texture it owns, multisampled or not,
and shows that with a linear-filtered sprite over the whole window, under the UI. ngen adds nothing for it, and
`example_upscaled` shows how. The resolution is given as a maximum for each side, kept to the window's shape.

- **A render resolution set on the renderer:** deemed unacceptable because the renderer would own and resize the texture, which
  is the game's, and the main stage list's materials, sprites and pipelines would all need the smaller texture's target as well
  as the swap chain's.
- **An upscaler class beside `ToneMapper`:** not selected because it is worth having only for a better filter than the sampler's
  linear one. A game that wants one draws a full-screen item with its own shader.
- **A fraction of the window's resolution:** not selected because the cost then still grows with the display's size, which a
  maximum bounds.

## Combining a material with its shading model: at build time

**Selected:** `slangc` combines a material and its shading model at build time, into one SPIR-V per
pair, through Slang's link-time specialisation. The forward shader declares
`extern struct Material : IMaterial;` and `extern struct Model : IShadingModel;`. Each material
and each shading model is a module of its own that ends with
`export struct Material : IMaterial = <its type>;` (or `Model`). The renderer receives finished
bytecode.

- **Specialising when a pipeline is created** (Slang's API inside `ngen_renderer`): deemed
  unacceptable because it ships the Slang compiler in the renderer on every platform, Android and
  iOS included, while the design keeps shader compilation out of the renderer.

**Spike evidence (2026-12-09, `slangc` 2026.17 from Vulkan SDK 1.4.363.1, Windows):**
- **Separate modules are required.** Compiling the forward shader, the shading model and the
  material as source files in one `slangc` call fails with `E30200 conflicting declaration`,
  because they form one unit.
- **Linking from compiled modules works.** Each module was compiled on its own
  (`slangc x.slang -o x.slang-module`) and then linked. Both of these produced SPIR-V 1.3 that
  passes `spirv-val --target-env vulkan1.1`, holding both entry points and the shading model's
  and the material's code:
  - `slangc forward.slang pbr.slang-module red.slang-module -target spirv -profile spirv_1_3 -entry vertexMain -stage vertex -entry fragmentMain -stage fragment -o pair.spv`
  - The same with `forward.slang-module` in place of the source, and no `-entry` arguments, so
    the entry points come from their `[shader]` attributes.
- **Swapping the material module changes the output.** A second material gave different,
  equally valid SPIR-V.
- **A missing material is a build error.** Linking without a material module fails with
  `E45001 unresolved external symbol` naming `Material`, so a missing pin source fails at build
  time, not when the game runs.

## Material helper modules: found on the import path, tracked by depfiles

**Selected:** a material's helper modules are found by `slangc` on the import path and compiled
from source during the link, which works only when every `-I` precedes the module arguments.
Rebuilds are tracked by `slangc -depfile` given to CMake as `DEPFILE`, on each module rule and on
the link rule, which keeps its explicit `DEPENDS`.

- **Combining a material's sources into one file before `slangc`:** deemed unacceptable because
  it loses per-module compilation, which the link-time specialisation needs, and the error
  locations in the material's own files.
- **Compiling each helper to a `.slang-module` and linking those:** deemed unacceptable because
  slangc uses a `.slang-module` it finds without checking that it is current, and the depfile
  gives no order to link them in.

**Spike evidence (2026-12-18, slangc 2026.17; notes in
`documents/exploration/materials/research_notes/Material system deep research/slang_build.md`):**
- A depfile lists every source reached transitively (imports, `#include`, `__include`), as
  absolute paths, targeting the `-o` path as given.
- With `-I` after the module arguments the link fails to find a helper; with it before, the link
  compiles helpers, and their own imports, from source.
- Ninja and Visual Studio 17 2022 (build tree outside Temp) both re-run a rule after a transitive
  import or an included file is touched, and not when nothing changed. Under Temp, MSBuild re-runs
  every rule (`MSB8029`).
- slangc exits 0 without writing when the output folder is missing, so each rule creates it.

## Material hot reload: a library of its own, compiling in the frame

**Selected:** `ngen_material_reload`, a desktop library, holds Slang and the watching of files, and gives finished SPIR-V to
the material store, which swaps it in behind the same handles. A reload runs on the frame's thread when a watched file is
saved. Slang reads files through a file system of ours, which records every path it asks for. The layout is compared, names
included, with the one the build wrote in the material's layout header.

- **An option inside `ngen_renderer`:** deemed unacceptable because the renderer would have two builds, and a game would ship
  the compiler (about 31 MB of libraries on Windows) by forgetting to turn it off.
- **Compiling on a second thread:** deemed unacceptable because the pause is about 0.1 s after a save, in development only, and
  pipelines would still be made on the frame's thread.
- **The game watching each material and calling the reloader each frame:** deemed unacceptable as the way a game adds
  reloading, because ngen already knows which materials are live and when a frame starts. It stays available beneath the
  one call.
- **Finding a material's source by matching its SPIR-V to a list the build writes:** it would need no line for each
  material, but was deemed unacceptable because a game that packs or strips its shaders would stop reloading with no error.
- **An empty library where reloading is off, so the game needs no `#if`:** deemed unacceptable because the definition that
  comes with linking shows in the game's own code that reloading is optional.
- **The game asking for each reload:** deemed unacceptable because the examples take no input, and a save already says it.
- **Watching the files Slang lists as a module's dependencies:** deemed unacceptable because a module that fails to load gives
  no list, so mending a new, broken helper would not be noticed.
- **Refusing changed element types and changed blocks of ngen's own:** deemed unacceptable for now because the build accepts
  them, so a reload would be stricter than a build, and the layout header would have to record types.
- **Slang's own check that a compiled module is current** (`UseUpToDateBinaryModule`): deemed unacceptable because it rejects
  every module kept away from its source, as ngen's are.

**Spike evidence (2026-12-29, Slang 2026.17 from Vulkan SDK 1.4.363.1, Windows, a Debug C++ build, ngen's own shaders and
the mesh example's material):**
- Starting a global session took 120 ms. Each compile in a new session of it took 72 to 92 ms, and one that failed 24 to 35 ms.
- A new session saw an edit to a helper's helper. Restoring the file gave the first SPIR-V again, byte for byte. The SPIR-V
  passes `spirv-val` for Vulkan 1.1.
- Loading `forward.slang` and the material alone is enough: the model comes in through the material's import, a game's own
  included.
- Slang's reflection gives the block's size and each field's name, offset, binding, kind, count and shape, for every kind of
  resource a block may hold, and shows a resource declared outside it, one that no code reads included.
- The file system was asked for a `.slang-module` in every folder before each source, and for missing files by every path
  tried.
- A material loaded under the name `mesh` fails with `E38202`, because `forward.slang` has loaded ngen's module of that name.
- Slang's API takes matrices as row-major by default, and `slangc` as column-major: in a block of a `float3x4` then a
  `float4`, the second is at offset 48 from the API and 64 from the build. With the session's default set to column-major both
  give 64.
- It was not run on macOS, and no pipeline was made from the SPIR-V.

## Lighting: a frame light pool, with light sets the meshes name

**Selected:** each render list holds its own light pool (ambient is one colour for the list; directional
and point lights are pool entries), uploaded once a frame into its `Frame` group. It also holds
light sets, each a list of at most 8 pool indices. Each mesh item names a light set. When it
records a mesh, the renderer pushes its set's count and indices beside the world matrix, and the
shader loops over that count only, so a mesh with no lights pays one failed loop test.
Directional lights are indexed like any other light. Which lights a mesh's set holds is chosen
outside the renderer, by a scene or light-assignment module. The pool is what a later clustered
forward path (lights binned into screen clusters on the CPU and uploaded in uniform buffers,
needing no compute) and the deferred path read, replacing only the per-mesh indices.

- **One light set for the whole frame:** deemed unacceptable because a mesh with no lights would
  cost as much on the GPU as one with every light.
- **A light block uploaded and bound for each group of meshes** (a "lighting submission group" as
  GPU state): deemed unacceptable because it uploads and binds per group, duplicates a light
  shared by two groups, makes the group a sort key competing with pipeline, material and
  front-to-back order, and becomes a block per object when every object is lit differently. The
  light set keeps its grouping as an interface idea at no GPU cost.
- **A light block per object** (older mobile forward): the per-group block with groups of one,
  so more upload for no gain.
- **Shader variants by light count:** deemed unacceptable because pipelines multiply by
  materials times counts, and a loop over a count that is the same across a draw is nearly as
  fast on current GPUs.
- **One additive pass per light per object:** deemed unacceptable because draws and vertex work
  multiply by the light count, and the blending is costly on tile-based GPUs.
- **The renderer choosing each mesh's lights:** deemed unacceptable because the choice is scene
  policy, which would then be fixed inside the renderer.
- **Clustered forward now:** not rejected but deferred: it suits many lights, which this
  milestone doesn't have, and the pool keeps the way open.

## Photometric light: exposed as it is shaded, in the units other engines use

**Selected:** directional lights are in lux, point lights in candela, ambient and emitted light in nits. Each render list has an
exposure, from an EV100, that is multiplied into its lights as they are packed and into emitted light in the shader. Unlit
colours are nits too, and are exposed. The aim is that someone who knows another engine finds what they expect, unless
something else is clearly better.

- **Exposing in the tone mapping pass:** deemed unacceptable because sunlight, about 100,000 lux, gives values past 65504, the
  largest 16-bit float, so highlights would clip before they are exposed.
- **Point lights in lumens:** a sound alternative. Candela is Unreal's default and glTF's only unit, and is what the shader needs;
  Unity's HDRP and Frostbite offer both. `candelaOf` converts lumens.
- **A unit chosen for each light:** deemed unacceptable because every reader of a light would handle every unit, for a
  conversion a game can make once.
- **Unlit colours left unexposed:** deemed unacceptable because unlit materials are exposed in Unreal, by its users' accounts, and one rule
  for every material is simpler. A material divides by `exposure()` to opt out, as Unreal's divide by its eye adaptation.

## Tone mapping: an optional class with a fitted ACES curve

**Selected:** `ToneMapper`, apart from the renderer, gives a draw item the game adds to its frame. Its curve is Stephen Hill's fit of
the ACES output transform, with its input divided by 0.6 to keep mid-grey's brightness.

- **A setting in the renderer's configuration:** deemed unacceptable because the renderer would own and resize the texture the
  scene is drawn to, which is the game's.
- **Khronos PBR Neutral:** keeps authored colours truer, but was made for showing products. Engines disagree (Unreal's default is
  ACES, Unity offers ACES and Neutral, Frostbite has a neutral curve of its own), and none is clearly better, so the best known is
  used. ACES shifts the hue of very bright saturated colours; a game that minds draws its own pass.
- **The tone mapper keeping a bind group for each texture:** deemed unacceptable because the textures are the game's, so it
  could not know when one is remade.

## Materials: owned by the renderer, on a fixed set of vertex layouts

**Selected:** a material is created by the renderer from a description (its compiled
material–shading-model pair, a parameter block and a list of resources). It has a pipeline, which
its instances share, and a `Material` group of its own, and a mesh item names it by handle. Every
material uses one of two interleaved vertex layouts at binding 0: position, normal, tangent with sign
and one UV set, or the same with a second set. The material description names which, and the mesh item
names its own, so a pair that disagrees is refused. Other layouts come later the same way.

The material description is the entry point for configuring how a surface renders, so it stays
open to settings added later without changing its shape: transparency arrives as material
settings (its blend mode and the stage it draws in), not as a shading model, and foliage or
subsurface as further shading models.

- **A bind group and pipeline the game makes:** deemed unacceptable because every game would
  repeat pipeline setup, and the deferred path could not reuse a material.
- **Two UV sets in every vertex:** deemed unacceptable because every mesh would pay 8 bytes a vertex for
  a set few use.
- **The second UV set in a vertex buffer of its own:** deemed unacceptable because a mesh with two sets
  would need two buffers.
- **A free-form vertex layout in each material description:** deemed unacceptable for now because every
  material would repeat it with no present need. Unity matches each mesh's attributes to the
  shader's at bind time; the vertex factory is the simpler fit for a fixed set of mesh kinds.
- **Overriding a built-in shading model in place:** deemed unacceptable because it needs a
  name-keyed registry and rebuild rules; a game adds a shading model of its own instead.

**Spike evidence, a shading model owning its material interface (2026-12-09, same `slangc`):**
the forward shader declares `extern struct Model : IShadingModel;`; the `standard` module declares
`extern struct Material : IStandardMaterial;`, defines its model calling it, and exports `Model`;
the material module imports `standard` and exports `Material`. Compiling `standard` and the
material to modules and linking them with `forward.slang` gives SPIR-V that passes `spirv-val`
for Vulkan 1.1, holding both entry points and the material's and model's code. Linking without
the material fails with `E45001 unresolved external symbol` naming `Material`.

**Spike evidence, defaults for a shading model's pins (2026-12-26, `slangc` 2026.17, Windows):** pins added
to `StandardPins` with member initialisers (`public float ior = 1.5;`) were undefined in a material that
declares `StandardPins pins;` and does not set them, with no warning, `-warnings-as-errors all` included.
They took their defaults with `= {}`, or when the struct has a written `public __init()`. The written
`__init` is chosen because it needs nothing of each material.

## Android suspension: the surface is destroyed from SDL's event watch

SDL raises `SDL_EVENT_WILL_ENTER_BACKGROUND` and `SDL_EVENT_DID_ENTER_FOREGROUND` only to event
watches, in the call stack that raises them; it never queues them (`SDL_SendAppEvent`, SDL
`release-3.2.30`). On Android, Java's `surfaceDestroyed` queues a pause for SDL and releases SDL's
reference to the `ANativeWindow` at once; the application's thread handles the pause the next time
it pumps SDL's events, raising those events to the watches there, and then blocks until the app
returns. Chosen: `SdlWindow` takes the two events from an event watch of its own and, on entering
the background, calls the application's suspend handler before the watch returns, so the device
destroys its swap chain and `VkSurfaceKHR` on its own thread before that thread blocks. The surface
holds its own reference to the `ANativeWindow`, so destroying it after Java's release is valid.

- **Turning off `SDL_HINT_ANDROID_BLOCK_ON_PAUSE` and suspending from the frame loop:** deemed
  unacceptable because the events are never queued, so the loop needs a watch anyway, and an
  unblocked loop would keep drawing to a window that is gone.
- **Recreating the surface on resume, with no work on suspend:** deemed unacceptable because the
  device keeps a swap chain for an abandoned window for the whole time in the background, and
  learns of it only from failing calls on return.

**Spike evidence (2026-12-10, SDL `release-3.2.30`, Xiaomi 2201117TY (`spesn`), Adreno, the
example's debug APK logging every SDL event from an event watch and from the poll loop, with the
calling thread and the `ANativeWindow` pointer, and every non-success acquire and present result):**

- **Home, and lock, with the app in front** give the same sequence; only the gap differs
  (Home: `surfaceDestroyed` 1.1 s after `onPause`; lock: 17 ms). `onPause` →
  `SDL_EVENT_WINDOW_FOCUS_LOST` (polled normally) → `surfaceDestroyed` → `nativePause`; about 5 ms
  later, on the application's thread, the event watch receives `SDL_EVENT_WINDOW_MINIMIZED`,
  `SDL_EVENT_WILL_ENTER_BACKGROUND` and `SDL_EVENT_DID_ENTER_BACKGROUND`. That thread then stays
  blocked inside SDL's event pump until the app returns.
- **Returning:** `surfaceCreated` → `surfaceChanged` → `nativeResume`; on the application's thread
  the watch receives `SDL_EVENT_WILL_ENTER_FOREGROUND`, `SDL_EVENT_DID_ENTER_FOREGROUND`,
  `SDL_EVENT_WINDOW_FOCUS_GAINED` and `SDL_EVENT_WINDOW_RESTORED`, and
  `SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER` is already a new pointer. The poll loop then receives
  `MINIMIZED`, `FOCUS_GAINED` and `RESTORED`, but none of the four background and foreground
  events.
- With the event mapping in `handleEvent`, the device therefore never saw `onSuspended`; after
  returning it saw `onResized` 0 × 0 then 1080 × 2177, and the next frame failed with
  `VK_ERROR_SURFACE_LOST_KHR` from `vkGetPhysicalDeviceSurfacePresentModesKHR`.
- **Rotation by 90° (four times, through portrait):** the `ANativeWindow` is kept and no
  background event arrives. About 120 ms before SDL hears of it, `vkQueuePresentKHR` returns
  `VK_SUBOPTIMAL_KHR`; then, polled together, a display orientation event,
  `SDL_EVENT_WINDOW_RESIZED`, `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` (with the new size, e.g.
  2177 × 987) and a safe-area change. The device recreated its swap chain and kept drawing, with
  no validation message.
- **A direct 180° turn** (landscape to the other landscape) was not run. The size does not
  change, so SDL may send no resize; the device recreates the swap chain on `VK_SUBOPTIMAL_KHR`
  from present, which every observed rotation returned.

## Live resize: the event loop draws from an event watch on `EXPOSED`

On Windows, dragging a window's edge runs the system's modal size loop inside SDL's event pump
(`SDL_PollEvent`), which does not return until the drag ends, so a frame loop that draws between
pumps draws nothing during the drag. SDL sends `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` and
`SDL_EVENT_WINDOW_EXPOSED` to event watches from inside that loop, and documents `EXPOSED` as
redrawable directly from a watch. Chosen: the event loop helper in ngen's SDL target adds a watch
that, on `EXPOSED` while the loop is inside the pump, takes the window's events and draws a frame;
`SdlWindow` turns `PIXEL_SIZE_CHANGED` into `Resized` from its own watch, so the size is known
before that frame.

- **SDL's main callbacks (`SDL_AppIterate`):** deemed unacceptable because they take over `main`
  and the application's lifetime from the game, for a behaviour one watch gives.
- **Drawing from a timer or a second thread during the drag:** deemed unacceptable because the
  device, its command lists and the swap chain are used from one thread.

**Spike evidence (2026-12-18, SDL `release-3.2.30`, Windows 11, the triangle drawn by
`VulkanDevice` with validation on, from a watch on `EXPOSED` and `PIXEL_SIZE_CHANGED`):**

- During one drag the watch received 380 `PIXEL_SIZE_CHANGED` and 431 `EXPOSED`, each
  `PIXEL_SIZE_CHANGED` just before its `EXPOSED`, all inside the frame loop's `SDL_PollEvent`.
  `EXPOSED`'s `data1` (live resize) was 0 every time, so a redraw cannot rely on it.
- Forwarding each size to `onResized` and rendering on each `EXPOSED` presented all 431 frames,
  none skipped or failed, with no validation message; the triangle followed the window's size
  throughout the drag.
- A first run whose watch drew nothing while the loop was inside `SDL_PollEvent` showed the
  triangle at its old size until the drag ended: the drag's events arrive only inside the pump.
- macOS (Cocoa's live resize) was not run.

## Blend modes in the shader: specialization constants, not separate builds

**Selected:** the forward shader's alpha test, cutoff and fade are specialization constants, set when
a material's pipeline is made. One SPIR-V serves every blend mode, and opaque pipelines are compiled
with the discard removed.

- **A build of each material per blend mode:** deemed unacceptable because the blend mode is a
  setting of the C++ description, and the build would have to be told it a second time.
- **The cutoff in a uniform or push constant:** deemed unacceptable because the per-mesh push
  constants are frozen at 112 bytes, the material's block belongs to the material, and an opaque
  shader would still hold the discard.
- **The material premultiplying its own colours:** deemed unacceptable because forgetting it gives a
  wrong picture with no error, and one material could not serve opaque and transparent use.

D3D12 has no specialization constants, so a backend for it would compile a shader per combination.

**Spike evidence (2026-12-23, slangc 2026.17, Windows):** a shading model with separate `evaluate`,
`alphaOf` and `shade`, linked with a forward shader declaring a `bool`, a `float` and a `bool` constant,
gives SPIR-V 1.3 that passes `spirv-val` for Vulkan 1.1 and holds all three as `OpSpecConstant`s. The
reflection lists each as a global parameter of binding kind `specializationConstant`. It was not run on a
GPU.

## Parameter storage: fixed places in a few shared buffers

**Selected:** each material's block has a fixed place in a 64 KB uniform buffer shared with others, and
its own descriptor set, written once. Drawing with another instance changes one set.

- **A buffer for each material:** deemed unacceptable because a block is tens of bytes, and a scene of
  many instances would hold as many buffers.
- **One set with dynamic offsets:** deemed unacceptable because each instance has its own textures, so it
  needs a set of its own anyway.
- **Waiting for the GPU before a place is used again:** deemed unacceptable because destroying a material
  would stall the frame. The device counts the frames it has begun and finished instead, as its own
  deferred destruction does.

## Per-frame constants: a fixed budget the game states

**Selected:** the game states what a frame may use when it creates the renderer, in its own terms: bytes of push
constants, render lists, sprites and draws. The renderer allocates that once, so nothing can leak or fragment. A frame
that needs more is an error: the developer then looks at what the frame is doing, or raises the budget. The game can
read what the last frame used, and the most any has, to see how it is doing during development.

The budget is a healthy size with room to spare, not a match for the use seen in development: a released game meets
frames that testing did not, and one over its budget is not drawn. `render` returns the error and the renderer stays
usable, so a game can report it, go without that frame and carry on.

- Push constants are read while the frame is recorded, so they are in CPU memory until `render` returns. Each
  request takes the next free place, and all are given back together.
- Uniform data (a list's cameras and light pool) and sprite instances are read by the GPU later, so each frame in
  flight has a region of its own. Each render list has a fixed place in it.

- **A vector in each draw item:** deemed unacceptable because every item allocates and frees a small block
  every frame, which fragments the heap.
- **Growing when full:** deemed unacceptable because it hides a frame that needs more than was planned, and
  allocates in the middle of a frame.
- **One ring that wraps to its start:** deemed unacceptable because a wrap can overwrite data of the same
  frame, or of a frame the GPU is still reading, unless every request is checked against both.
- **A budget in bytes for the uniform data:** deemed unacceptable because only the renderer knows what a render
  list costs, and that changes with its layouts.
- **A pointer to the bytes in the draw item:** deemed unacceptable because it still reads as valid once its
  frame is over. An offset and size are held instead.
- **Dynamic offsets in the RHI:** not rejected but deferred: a fixed place for each list lets its bind groups
  be kept without them.

Material parameters outlive a frame, so they stay in the parameter storage above.

## Material resources: one list, read only

**Selected:** C++ gives a material's resources as one list, an entry for each field of its block in
order, and the build refuses a block with a resource shaders write, an unbounded array or a struct
holding resources.

- **Allowing read-write resources without barriers:** deemed unacceptable because a pass that writes one
  and a later pass that reads it would race, with no error.
- **Taking the list's kinds from the generated layout header:** a sound alternative, not selected because
  the header is optional; the macros check the list against it at compile time.

**Spike evidence (2026-12-25, slangc 2026.17, Windows):** a `ParameterBlock` holding each kind compiles to
SPIR-V that passes `spirv-val` for Vulkan 1.1.

- Each field takes one binding, a fixed-size array included, in declaration order after the values.
- Reflection gives a read-only buffer no `access`, a read-write one `readWrite`, and an unbounded array an
  `elementCount` of 0. An array of arrays compiles, but `spirv-val` refuses its SPIR-V.
- Indexing a texture array dynamically adds no SPIR-V capability, so nothing in the module says that the
  device feature is needed.
- It was not run on a GPU.
