# ngen

> - **Template:** v1
> - **Area:** the ngen rendering package: platform layer, RHI, Vulkan backend and renderer
> - **Design:** [renderer](../design/renderer.md) · **Technical:** [renderer](../technical/renderer.md)

ngen is rendering infrastructure for smaller games, layered as platform, RHI (with its Vulkan
backend) and renderer.

## Specs

- [Platform](platform/platform.md): the window interface (native handles, pixel size, resize and suspend events), its SDL3 implementation, and `ngen::Error`.
- [RHI](graphics/rhi.md): the backend-neutral device, handles, resource descriptions, command lists and the fake backend for tests.
- [RHI Vulkan backend](graphics/rhi_vulkan.md): the Vulkan implementation of the RHI.
- [Renderer](graphics/renderer/README.md): the renderer games draw through, with its stages, render list and render graph.
- [Example application](examples/example.md): the triangle, textured sprites and a lit, turning cube drawn through ngen, the visual checks.

## Not yet planned

### Milestone: Conventions sweep

Check: build and ctest pass on Windows and macOS, and every source and CMake file opens with its spec line.

- Const helpers (change to `rhi-vulkan`): the Vulkan command list's `requireRecording` and `requireRendering` are `const`.
- Const local pointers (change to `rhi` and `material`): pointers that are never reassigned, such as in `material.cpp` and `fake_device.cpp`, are declared `*const`.
- Const if-init locals (project convention): `if (auto x = …; !x)` locals are `const` wherever they are not moved from, as CLAUDE.md's const-locals rule already says.
- Triangle shader spec line (change to `example`): `example/shaders/triangle.slang` opens with `// Spec: example.`, as CLAUDE.md requires of every source file.
- CMake spec lines (concerns no spec; project convention): `cmake/shaders.cmake`, `cmake/dependencies.cmake` and `cmake/embed_binary.cmake` open with the `# Spec:` line CLAUDE.md requires of every source file (Materials item F1).
- Graph `[[nodiscard]]` (change to `render-graph`): `validatePass` in `render_graph.cpp` is `[[nodiscard]]`, as CLAUDE.md requires of every function returning `std::expected`.
- `Barrier` defaults (change to `rhi`): default member initialisers for `Barrier`'s `before` and `after`, as plain data has.
- `DrawItem` defaults (change to `renderer`): `DrawItem::vertexCount` gets a default member initialiser of 0, which `render` already rejects, as plain data has.
- Depth state use fall-through (change to `rhi-vulkan`): the colour image's `imageStateUse` handles `DepthAttachment` explicitly instead of falling through to the `Present` return.
- Depth read message (change to `render-graph`): a pass reading the swap chain's depth image fails with a message naming the depth image, not "the swap chain image".
- Scope guard convention (project convention): CLAUDE.md gains a rule that a scope guard, which undoes an action when its scope ends, declares its destructor and deletes its copies and moves; `SceneGuard` and `SuspendHandlerGuard` in `example/support/run.cpp` follow it.

### Milestone: One RHI contract

Check: ctest, `gpu` tests included, shows each misuse case rejected with the same error by the fake and the Vulkan backend, and the examples run with no validation message.

- Shared misuse checks (change to `rhi` and `rhi-vulkan`): one call-order and handle checker in `ngen_rhi` used by both `FakeCommandList` and the Vulkan command list, adopting the Vulkan backend's extra misuse rules (negative scissor offset, vertex binding past the device limit, draw with no pipeline, draw with a binding the pipeline reads unbound) in the RHI contract and `FakeDevice`.
- Shared vertex-buffer checks (change to `rhi`): `BindingState` checks `bindVertexBuffer`'s usage and offset, as it does `bindIndexBuffer`'s, in place of the copies in `FakeDevice` and the Vulkan command list.
- Fake draw checks (change to `rhi`): `FakeDevice` rejects `draw` and `drawIndexed` with no pipeline bound or a vertex binding the pipeline reads unbound, as the Vulkan backend does, by moving those checks into `BindingState`.
- Vulkan binding state (change to `rhi-vulkan`): the Vulkan command list tracks its vertex bindings through `BindingState` rather than its own `pipelineBindings_` and `boundBindings_`.
- Draw range checks (change to `rhi`): `draw` and `drawIndexed` are rejected with an `Error` when they would read past the bound vertex or index buffer.
- Shared target state lookup (change to `rhi` and `rhi-vulkan`): one lookup giving a barrier target's tracked state, used by `beginRendering`, `barrier` and `endFrame` in both `FakeCommandList` and the Vulkan command list, in place of their repeated swap-chain-only tracking.
- Shared pass-begin transitions (change to `rhi` and `rhi-vulkan`): one helper in `ngen_rhi`, beside `BindingState`, that validates `beginRendering`'s targets and makes its colour and depth transitions, in place of the copies in `FakeCommandList` and the Vulkan command list (Depth targets item F1; it overlaps *Shared target state lookup*).
- Shared resource retirement (change to `rhi` and `rhi-vulkan`): one `RetiringPool<Tag, T>` holding a handle pool and its retired list, in place of the per-resource pool, retired list, `destroy` overload and free-on-completion code repeated in `DeviceImpl` and `FakeDevice` (Sprites item 1.F2).
- Shared quarter-turn swap (change to `rhi` and `rhi-vulkan`): one helper exchanging width and height for `Rotate90` and `Rotate270`, in place of the copies in `FakeDevice` and the Vulkan swap chain.

### Milestone: Spec splits

Check: the ngen index lists the specs split from `rhi` and `rhi-vulkan`, and every spec lints clean.

- Split `rhi` (new specs, split from `rhi`): once its pending changes are folded, bring `rhi`'s body back toward the size guide by moving its separable modules into specs of their own: `FakeDevice` and its recorded commands, `BindingState`, and the barrier model (`ResourceState`, barrier targets and the shared `validate`); the rest stays as the device and command-list contract.
- Split `rhi-vulkan` (new specs, split from `rhi-vulkan`): once its pending changes are folded, bring its body back toward the size guide by moving the parts of *Constraints and key decisions* that stand alone into specs of their own: the swap chain and presentation (creation, recreation, suspend, surface and device loss), and rendering (render passes, framebuffers, pipeline variants, barriers); resources and descriptors stay with the device.

### Milestone: Tests that stand alone

Check: ctest passes, and a gpu test failed on purpose partway leaves no validation leak report.

- Renderer test fixtures (change to `renderer`): `renderer_tests.cpp` shares its device, renderer and frame-completion setup through fixtures or helpers, or splits by area (sprites, meshes, frame group, failures).
- GPU test cleanup (change to `renderer`): the renderer's gpu tests destroy what they created even when an assertion fails partway (RAII guards or `TearDown`), and the sprite test destroys its texture and sampler, so validation reports a leak while the test is still judged.
- Forwarding device counts (change to `renderer`): the tests' `ForwardingDevice` records a buffer only once it is created, and counts bind groups created rather than attempted (Materials item F4).
- Split `render` (change to `renderer`): move checking the list and building the graph out of `Renderer::render` into steps that can be tested on their own.
- Frame resource owner (change to `renderer`): one owner type for a frame's device handles, shared by the sprite frame and the frame group, in place of their two copies of release and move code.
- Testable frame step (change to `example`): `runScene` decides from each `render` result whether to draw on, wait for events or fail through a pure function, so a unit test covers it without SDL or a window.
- Testable event-watch failure (change to `platform`): `SdlWindow`'s event-watch registration goes through a seam a test can make fail, so `create`'s `Internal` path on an `SDL_AddEventWatch` failure has a test.

### Milestone: A smoother example

Check: on Windows the example opens with no console, keeps drawing while its window is drag-resized, and shows an edit to `triangle.slang` after a rebuild; the APK still builds.

- No console window on Windows (change to `example`): the examples open no console before their window on Windows (a `WIN32_EXECUTABLE` build with SDL's `SDL_main`), with failures still reported where a user and ctest can read them.
- Live resize redraw (change to `example`): keep drawing the triangle while the window is being dragged to a new size, not only once the drag ends.
- Shorter example run loop (change to `example`): `runScene` in `example/support/run.cpp` moves its frame loop into a function of its own, apart from creating the window, device and renderer.
- Viewport size for scenes (change to `example`): `Scene::draw` is given the window's size, so `Mesh` no longer keeps the device only to read `swapChainWindowSize()`.
- Event pump helper (change to `platform`): a shared helper that runs the SDL wait/poll loop and feeds `SdlWindow::handleEvent`, so each application need not own that loop.
- Shader copy follows the shader (change to `example`): copy the compiled `.spv` files as an output that depends on them, in place of the example's POST_BUILD step, so editing only `triangle.slang` leaves no stale copy beside the executable or in the APK's assets.
- SDL platform target (change to `platform`): move `SdlWindow` into its own target that links SDL3 publicly, so `ngen::platform` and the modules on it (`ngen_rhi_vulkan`) carry no SDL3 dependency, and code including `sdl_window.h` need not link SDL3 itself.
- APK check through the Variant API (change to `example`): `verifyDebugApk` takes the merged manifest and the task wiring from the Android Gradle plugin's Variant API, in place of the intermediates path and task-name matching.

### Milestone: Material builds

Check: a material importing a helper module of its own is rebuilt when the helper changes, and a misspelt `MODEL` stops configure with a message naming it.

- Shared Slang module build (change to `material`): one CMake helper compiles Slang modules and links them, used by `ngen_compile_material` and the lighting build test.
- Material build test sources (change to `material`): `material_build.cmake` copies ngen's whole `shaders/` folder, not a hand-kept list of module folders.
- Material model path check (change to `material`): `ngen_compile_material` stops configure with a clear message when a `MODEL` given by path does not exist, so a misspelt built-in name such as `Unlit` is not reported as a missing file at build time (Materials item F2).
- Material helper modules (change to `material`): a material or game model may import helper modules of its own, and the material is rebuilt when one changes; for example by a build step that combines the sources before `slangc` (Materials item F3).
- One import per image (change to `render-graph`): `compile` rejects a second import of the same `BarrierTarget`, so one image never has two independent state tracks that clear, barrier and store it apart (Depth attachments item F2).

### Milestone: Photometric lighting

Check: the example's lit cube, lit in physical units through a camera exposure and tone mapping, looks correctly exposed.

- Photometric lights and exposure (change to `lighting` and `renderer`): light values in lux, lumens or candela and nits, with a physical camera exposure (EV100) and tone mapping into an HDR target.

### Later

- Shared example CMake (change to `example`): `example_add_shader` and `example_configure` move from `example/CMakeLists.txt` into a shared CMake module once a third example uses them.
- Deferred lighting (change to `ngen_renderer`): the deferred path behind the same material model.
- On-tile deferred for mobile (change to `ngen_renderer`): keep the G-buffer in tile memory on tile-based GPUs.
- Vulkan 1.3 path (change to `rhi-vulkan`): dynamic rendering and synchronization2 where the device has them.
- iOS build (change to `platform` and `example`): the example on iOS through MoltenVK.
- Bindless (change to `rhi` and `rhi-vulkan`): an optional bindless binding path where descriptor indexing is available.
- Parallel recording (change to `rhi` and `ngen_renderer`): record command lists on several threads.
- `ngen_scene` (new spec): scene management built on the renderer.
- `ngen_assets` (new spec): asset management.
- `HandlePool` clear or iteration (change to `rhi`): let a pool be cleared or iterated, so a backend can free its live resources without resetting the pool.
- Barrier target traits (change to `rhi`): one description per `BarrierTarget` alternative (shader-readable, has a device image) in place of the per-alternative visits in the RHI, its backends and the render graph, once a third target exists.
- Performant sprite path (change to `renderer`): persistent per-frame-slot instance buffers, cached bind groups and batching across non-neighbouring sprites, in place of the simple sprite path's per-frame allocations.
- Clustered forward (change to `lighting`): lights binned into screen clusters on the CPU and uploaded in uniform buffers, reading the same light pool, for scenes past 8 lights per mesh.
- Light assignment (new spec, or part of `ngen_scene`): chooses each mesh's light set from the scene's lights.
