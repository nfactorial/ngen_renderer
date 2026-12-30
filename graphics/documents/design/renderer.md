# ngen renderer

Technical choices: [../technical/renderer.md](../technical/renderer.md)

## What it is

ngen is rendering infrastructure for smaller games that don't need a full engine such as Unreal.
It is part of the `ngen` package (a play on *n!*, nfactorial, and *engine*), built for fun and
experiment, and owned and designed by its author.

- **Platforms:** Windows and macOS desktops, Android and iOS.
- **Graphics API:** Vulkan only; Apple platforms run it through MoltenVK. Nothing may rule out
  adding a D3D12 backend later (e.g. for Xbox).
- **Shaders:** written in Slang, so the same source can compile to SPIR-V now and to DXIL for
  D3D12 later.
- **Minimum Vulkan version:** 1.1, the Android baseline. Newer features (dynamic rendering,
  synchronization2, descriptor indexing) are used where the device has them, with a 1.1 path
  behind each.

## What it is not

The renderer draws what a game tells it to. It holds no game state.

- **Scene management** is a separate module (`ngen_scene`), added later in this repository.
- **Asset management** (loading files, compiling shaders) is a separate, self-contained module
  (`ngen_assets`), designed and built later. The renderer accepts only in-memory data: pixels,
  vertices and compiled SPIR-V.
- **Resource ownership above the renderer** (who owns a game's meshes, textures and materials,
  and how they are released before the device) is designed with those modules, not yet.
- **Dependency rule:** modules above the renderer depend on it, never the reverse.
- A game, or the example application, ties the modules together.

## Built for agents and people alike

ngen aims to be easy to use with agentic coding from the start. Engines such as Unreal and Unity
are adding AI support to designs made without it. ngen is shaped so that an AI agent and a human
can both work in it well, and that matters most once the game framework above the renderer
exists. It is not meant to grow into an engine of their size.

What makes it so, and is kept as it grows:

- **Behaviour is written down before it is built.** Each thing has a spec that states what it
  does, and the code keeps that spec true, so an agent can work from the spec rather than
  guessing from the code.
- **Interfaces say what they do.** Types and functions are explicit, and dispatch is something
  go-to-definition can follow, so neither a reader nor an agent has to trace hidden behaviour.
- **Failures explain themselves.** An error names the call that failed and why, and diagnostics
  are reported rather than printed, so an agent can act on a failure without a debugger.
- **Logic is testable without a GPU.** The fake backend lets an agent check its own work,
  quickly and on any machine.

## Layers and modules

Each module is an `ngen_` library with a matching `ngen::` CMake target.

**The modules are reusable on their own.** They form a cohesive set someone can pick from to
build their own engine: the RHI and the renderer pieces, say, can be integrated into another
engine with nothing else. A default ngen 3D pipeline may configure the modules together, but
someone can assemble their own.

- The lower a module's layer, the fewer dependencies it has. Higher layers depend on lower ones
  by necessity (a scene module is tightly coupled to the rendering API).
- A module takes no dependency a user might not want, such as SDL, unless it is the module's
  purpose; an optional implementation lives in a target of its own.
- Where two modules genuinely can't be disentangled, coupling them is fine.

| Module | Target | Holds |
|---|---|---|
| `ngen_platform` | `ngen::platform` | The surface and lifecycle interface; its SDL implementation is the optional `ngen_platform_sdl` target (`ngen::platform_sdl`). |
| `ngen_rhi` | `ngen::rhi` | The backend-neutral rendering hardware interface. |
| `ngen_rhi_vulkan` | `ngen::rhi_vulkan` | The Vulkan backend of the RHI. |
| `ngen_renderer` | `ngen::renderer` | Stages, render graph, render list, materials, sprite and mesh paths. |
| `ngen_scene` (later) | `ngen::scene` | Scene management, built on the renderer. |
| `ngen_assets` (later) | `ngen::assets` | Asset management. |

- **Platform** owns nothing a game must use: games may still use SDL directly, e.g. for input.
- **RHI:** no Vulkan type is visible above it. The Vulkan backend is its only real
  implementation; tests use a fake backend.
- **Renderer** is what games use. It talks to the GPU only through the RHI.

## What the renderer draws

- **2D sprites and 3D meshes** from the start, sharing stages, passes and materials.
- **Lighting:** forward lighting first; deferred lighting later. Transparent objects use forward
  lighting on both paths.
- **Light in real units:** directional lights in lux, point lights in candela, and ambient and emitted light in nits.
  Each view has a camera exposure (EV100), which the renderer applies as it shades. A view with none set is not scaled.
- **Render resolution:** a game can draw its scene below the display's resolution (at 1080p on a 4K
  display, say) and have it upscaled, to save GPU cost on slower machines. UI is drawn at the
  display's own resolution. The game does this itself: it draws the scene into a texture of its own and stretches
  that over the window. The resolution a player picks is a maximum for each side: the scene keeps the display's shape
  and is never drawn above the display's resolution.
- **Multisampling:** a sample count the game chooses, 1 by default.
- **Post effects belong to the game:** bloom, tone mapping and the like are not features of the
  renderer. It gives a game what it needs to make them: high-dynamic-range textures to draw a view
  into, and full-screen draws, with the game's own shader, that sample them. ngen offers a
  default for an effect most games need, tone mapping, as a separate piece the game adds to its frame
  itself, so replacing it or leaving it out means not using it.

## Foundations

### Interfaces

- **Platform surface:** creates a presentable surface for a window, and reports to the renderer
  when the surface's size changes and when the application is suspended or resumed (on mobile
  the surface is destroyed while suspended).
- **RHI device:** creates and destroys resources (buffers, textures, samplers, shaders,
  pipelines) by handle, records commands into command lists, submits them and presents. A
  destroyed resource stays alive until the GPU has finished every frame that uses it.
- **Render list:** each frame the game fills a list of cameras and draw items for the main stage
  list, and one for each render-to-texture action, and hands them to the renderer, which sorts,
  batches and records them. Together they hold the frame's whole request; the renderer keeps no
  game state between frames.

### Data models

- **Handle:** a small typed value naming an RHI resource (e.g. a buffer handle), holding an index
  and a generation. Copying it is free; using a handle whose resource was destroyed is detected
  rather than undefined.
- **Draw item:** what to draw (a mesh or a sprite), its material, its transform, and the stage it
  belongs to.
- **Renderer configuration:** the lighting path, the main stage list and any stage lists for
  rendering to textures. It is fixed once the renderer is created.

### Terms

- **Stage:** an ordered group of render graph passes within a frame, optionally with its own
  camera or render target. The renderer provides a default set (Shadow, Opaque, Transparent,
  Post-process, UI), and a game can add, remove or reorder stages in the renderer
  configuration. Stages never change while the renderer is running; a stage with no draw items
  in a frame records no passes and costs nothing, so a game's one layout also serves screens that
  use only some of its stages (a front-end menu drawing only UI). Every draw item names one.
  A stage's own render target is an intermediate image within one view, owned by the renderer
  (deferred lighting's G-buffer, say); a stage without one draws to its stage list's target.
- **Stage list:** the ordered stages that draw one view, and the target they draw it to. The main
  stage list's target is the swap chain image; any other's is a texture.
- **Render-to-texture action:** one use of a stage list in a frame to draw a view (a minimap or a
  mirror, say) into a texture the game owns, with its own render list. A frame's actions run in
  the order the game submits them, before the main stage list, so a later action or the main list
  can sample what an earlier one drew.
- **Render graph:** the frame's passes, each declaring the attachments and resources it reads
  and writes, with how each attachment is loaded and stored. The renderer orders the passes and
  inserts every synchronisation barrier; nothing above the render graph writes barriers.
- **Lighting path:** forward or deferred, chosen in the renderer configuration (a project flag,
  or a setting when the renderer is created). It is never switched while running.
- **Material:** a Slang function that fills in a shading model's surface (albedo, normal,
  roughness and the like) for a point on an object; the shading model does the lighting. Both
  lighting paths light the same surface, so one material works on either, unless its shading
  model is forward-only. Designed in [materials](materials.md).
- **Built-in shading models** (Unlit and Standard) live in `ngen_renderer`, in a folder of their
  own, and are a starting set: a game adds shading models of its own through the same interface.
  The built-ins move to a module of their own only once something needs the renderer without
  them.

## Cross-cutting

- **Language:** C++23.
- **Threading:** one thread records and submits for now. Nothing in the API relies on global
  state, so command recording can later be spread across threads (one command pool per thread).
- **Errors:** functions that can fail return a `[[nodiscard]]` result holding either the value or
  an error code with a message. No exceptions.
- **Diagnostics:** when everything is fine, ngen prints nothing. Validation warnings and errors
  and failures are reported.
- **Testing:**
  - Renderer logic (render graph ordering and barriers, sorting, stage order) has unit tests
    against a fake RHI backend, written with GoogleTest and GoogleMock.
  - A small set of smoke tests runs on real Vulkan with validation on; any validation message
    fails the test.
  - The example application is the visual check.
