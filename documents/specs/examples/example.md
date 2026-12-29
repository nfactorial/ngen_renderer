# Example application — Spec

> - **Template:** v1 · **ID:** example
> - **Status:** built
> - **Blocked by:** [Renderer](../graphics/renderer/renderer.md), [Materials](../graphics/renderer/material/material.md), [Material store](../graphics/renderer/material_store/material_store.md), [RHI Vulkan backend](../graphics/rhi_vulkan/rhi_vulkan.md), [RHI](../graphics/rhi/rhi.md), [Platform](../platform/platform.md), [Material build](../graphics/renderer/material_build/material_build.md), [Material reload](../graphics/material_reload.md)
> - **Background (not needed to build):** Feature: [Example application](README.md) · Design: [renderer](../../design/renderer.md) · Technical: none · Inputs: none

## Goal

The examples are ngen's visual checks: small executables, each a window that draws one scene
through ngen and keeps drawing it as the window is resized, minimised and restored. This spec is
what they share: the static library `example_support` in `example/support/`, which creates the SDL
window, the Vulkan device and the renderer and ties them to a scene, and the rules every example
keeps. It mounts eight scenes, each with its own spec and executable: the
[triangle](triangle/triangle.md), the [sprites](sprites/sprites.md), the [mesh](mesh/mesh.md), the
[materials](materials/materials.md), the [instances](instances/instances.md), the
[post effects](post_effects/post_effects.md), the [photometric](photometric/photometric.md) and the
[upscaled](upscaled/upscaled.md).

## Scope

**In:**
- The shared start-up, frame loop, saved pipeline cache, material reloading and shutdown, and the `Scene`
  interface.
- Forwarding the window's events to the device.
- The geometry, die, material parameter, texture, matrix and projection helpers scenes share.
- The test of a warmed-up frame's heap allocations.

**Out (non-goals):**
- Input beyond closing the window.
- Any rendering feature beyond what the scenes draw. Loading images from files.

## Constraints and key decisions

- `example_support` is a static library. Its `example::Scene` is an abstract class with deleted
  copies and a virtual destructor:
  - `std::expected<void, ngen::Error> create(rhi::Device&, renderer::Renderer&)` creates the
    scene's resources and looks up the renderer's stages it draws in;
  - `std::expected<void, ngen::Error> draw(SceneFrame&, platform::PixelSize size)` adds its draw items
    and sprites to a cleared frame, `size` being the window's `pixelSize()` when the frame is drawn, and
    first remakes any resource of the scene that depends on `size` when it has changed;
    `class SceneFrame` holds the main stage list's request and the frame's actions: `renderer::RenderList list`;
    `renderer::RenderToTextureAction &addAction(renderer::StageListId, rhi::TextureHandle color, rhi::TextureHandle depth = {})`,
    which appends an action with an empty list for the scene to fill, the reference being valid until the next
    `addAction`; `std::span<const renderer::RenderToTextureAction> actions() const`, in the order added; and
    `void clear()`, which empties the list and removes the actions, keeping every list's storage for the actions added
    next;
  - `void destroy() noexcept` destroys what `create` made, including what a failed `create` had
    made before it failed, and does nothing after a missing `create` or when called again. `run`
    calls it before destroying the renderer and device, because the scene is owned by the caller
    and its destructor runs too late; the destructor calls it as well;
  - `std::vector<SceneMaterial> materials() const` gives one of each group of the scene's live materials that
    share a shader, with
    `struct SceneMaterial { renderer::MaterialHandle material; renderer::MaterialSource source; renderer::MaterialLayout layout; }`
    holding the `kSource` and `kLayout` of its layout header. It is empty for a scene with no materials, before
    `create` and after `destroy`. A scene that owns another gives that one's too. The instances and post effects
    scenes, whose cubes share one shader, list their entry only if cube 0's material exists.

  `struct RunOptions { renderer::RendererConfiguration renderer; uint32_t sampleCount = 1; std::string pipelineCacheFile; bool verbose = false; }`
  and `int example::run(Scene&, const RunOptions& = {})`, which runs one example: it starts SDL, creates
  the window, the device (with that sample count) and the renderer with that configuration, calls
  `create`, runs the frame loop, shuts down, and returns the exit status. Each executable's `main` makes
  its scene and returns what `run` returns for it, with options where they differ from the defaults.
- An example that loads a compiled shader or material reads it in `main` with `loadShader`
  (`SDL_LoadFile`, which on Android reads the APK's assets) before it calls `run`, so a missing one is
  reported before SDL is started.
- With a `pipelineCacheFile`, `run` creates the device with the bytes of that file in SDL's preference
  folder (`SDL_GetPrefPath("ngen", "example")`), or none when there is no file there (a path SDL can get
  no information on counts as none), and writes the device's `pipelineCacheData()` to it once the frame
  loop has ended without an error. A failed `SDL_GetPrefPath` is a start-up failure. A file that exists
  and cannot be read, or cannot be written, is a failure as any other. With `verbose`, the device's `Info`
  messages are written to `stderr` as `info: <message>`; its warnings and errors are written as the
  default sink writes them, either way.
- An example uses `ngen::platform::SdlWindow`, `ngen::rhi::vulkan::VulkanDevice` with
  validation on, and `ngen::renderer::Renderer`, with the default configuration
  except where its own spec says otherwise. It creates its
  resources through `ngen::rhi::Device`, and its materials through the renderer's `materials()` store,
  and draws only through `Renderer::render`. Every frame clears to the renderer configuration's
  default, black.
- Every example's window is 640 × 480, resizable, titled "nGen - Vulkan Test".
- An example prints nothing when all is well (without `verbose`), and exits with status 0 when the window is
  closed. Any failure, at start-up or after it (starting SDL, fetching the window's handles,
  creating the renderer, the renderer lacking a stage the scene draws in, creating a scene's
  resources or materials, a scene's `draw` returning an error, reading or writing the pipeline cache file, `onResumed`
  or `render` returning an error), is printed once to `stderr`;
  the example then shuts down in the order below and exits with status 1. `render` returning `Skipped`, or failing with `SurfaceLost`, is not a failure.
  On Android a failure message is written with `SDL_LogError` (to logcat) in place of `stderr`.
  On Windows it is written to `stderr` and, when the process has no standard error handle
  (`GetStdHandle(STD_ERROR_HANDLE)` is null or `INVALID_HANDLE_VALUE`), also shown with
  `SDL_ShowSimpleMessageBox` (an error box titled "nGen - Vulkan Test", no parent window), which
  returns once the user dismisses it.
- The frame loop is `ngen::platform::runEventLoop` on the example's window: its events callback
  forwards `Resized` and `Resumed` events to the device, and its frame callback calls the material
  reloader's `update`, where there is a reloader, then clears the frame,
  has the scene draw into it, renders its list and actions and returns `Wait` for `frameStep`'s `Wait`,
  `Continue` for `Continue`, and the render error for `Fail`, or the error of a `draw` that failed; `Suspended` reaches the device through the window's suspend
  handler, which calls `onSuspended`, so the queued `Suspended` event is not forwarded again. The
  suspend handler is set once the device has a window attached, and cleared before the device is
  destroyed. The handler logs `suspend handler: calling onSuspended` with `SDL_Log` before calling
  `onSuspended`. The events callback stops the loop on `CloseRequested`, so no further frame is
  drawn. On `Resumed` it fetches fresh handles with `nativeWindow()` before calling `onResumed`,
  because handles from before a suspension are invalid.
  While `render` returns `Skipped` or fails with `SurfaceLost`, the loop waits for events instead of
  spinning. While the window's edge is dragged, frames keep being drawn at the window's changing
  size.
- `run.cpp` creates SDL's window, the device and the renderer, and the scene, in one function, and
  runs the frame loop in another, which is given them and returns `std::expected<void, ngen::Error>`;
  it is reached only once the scene is created, and the device waits idle after the loop ends,
  whether it ended by closing or by an error.
- Where `ngen::material_reload` ([Material reload](../graphics/material_reload.md)) is built, `example_support`
  links it, and `run` makes a `MaterialReloader` once the scene is created and watches each of the scene's
  `materials()`. It makes none for a scene with no materials. The frame loop calls its `update` with the
  renderer's store before it draws each frame. Elsewhere, Android included, an example runs the same without it.
- Each entry `update` returns goes to the device's message sink, the sink function `run` hands the device and
  keeps a copy of: a failed one as an `Error` holding its message, so it is on `stderr` in every run, and one
  that succeeded as an `Info`, `reloaded <the material's path>`, so it is printed only with `verbose`. A failed
  reload is not a failure of the example, which goes on drawing. A reloader that cannot be made, or a `watch`
  that is refused, is a start-up failure as any other.
- The build copies Slang's libraries beside each example that links them, with `ngen_copy_slang_runtime`.
- Shutdown runs in reverse order of creation: every handle the scene creates, and the renderer, are
  destroyed before the device, the device before the window, and the window before `SDL_Quit`.
- Beyond the ngen modules (`ngen::platform_sdl` among them), the examples and `example_support`
  link SDL3 only, through `ngen::platform_sdl`.
- `main` is declared `int main(int argc, char *argv[])` on every platform, because SDL's Android entry
  point is `SDL_main(int, char *[])`. On Android and Windows it is entered through SDL's `SDL_main`;
  `SDL_MAIN_HANDLED` is defined only on the other platforms. On Windows every example is a
  `WIN32_EXECUTABLE`, so it opens no console.
- Each compiled shader or material is loaded from `shaders/` beside the executable. The copy there (or in
  `NGEN_ANDROID_ASSETS_DIR/shaders/` on Android) is a build output that depends on the compiled `.spv` and
  is part of the example's build, so it is remade exactly when the `.spv` changes.
- `ngen_compile_slang` and `example_add_shader` take the names of the module's fragment entries as
  `FRAGMENT_ENTRIES`, `fragmentMain` alone when not given; its vertex entry is always `vertexMain`. All are in the
  one `.spv`, under their own names. `FRAGMENT_ENTRIES` needs at least one name, and an argument
  `ngen_compile_slang` doesn't know stops configure with its usage message. An example can have any number of
  shaders and materials, each with a copy target of its own.
- `example_support_tests`, built when `NGEN_BUILD_TESTS` is on, tests the frame step, the shared
  projection and the parameter bytes with GoogleTest, without SDL or a device.
- The fixtures of the scenes' tests on the fake device share one base fixture, from a test header of the
  examples' own, which holds the [Renderer](../graphics/renderer/renderer.md) spec's fake-device test class, the renderer
  and the scene, and gives its tests the names that spec gives for a fixture that holds the class. The tests of a
  material's output, labelled `gpu`, draw it through that spec's `ngen_renderer_test_support`, with
  parameters made by `parameterBytes`.
- `example/CMakeLists.txt` sets up every scene's test program with `example_add_scene_tests`, and every test that runs
  an example with a compiled file missing with `example_add_missing_file_test`. Each is given only what differs between
  scenes:
  - `example_add_scene_tests(<target> EXAMPLE <example> SOURCES <file>... DEFINITIONS <definition>... [GPU_TESTS <pattern>])`:
    a GoogleTest program of those sources, built after `<example>`, whose compiled files it reads, with the example's own
    folder and its material layout headers on its include path. The tests matching `GPU_TESTS` are labelled `gpu` and the
    others are not; without it, none is.
  - `example_add_missing_file_test(<name> EXAMPLE <example> MISSING <file> [PRESENT <file>])`: a test of that name that
    runs `<example>` in a folder of the test's own without `shaders/<MISSING>.spv`, holding `shaders/<PRESENT>.spv` when
    given, and passes when the example prints an error naming the missing file, prints nothing to `stdout` and exits with
    status 1.
- `example_allocation_tests` draws the instances, mesh and post effects scenes, each with its example's options, in an SDL
  window on a `VulkanDevice` without validation. For each scene it draws 100 frames, then counts the allocations of each of
  20 more, made by the scene's `draw` and `Renderer::render` together, and fails when one of them is above the scene's
  limit, the message giving the scene, the highest count, the limit and where each allocation of the frame with that count
  was made (function, file and line).
  - The 100 and the 20 are presented frames. More than 100 frames not presented, the window closed before the count ends,
    or a warning or error from the device fails the test. A run that ends its count prints the scene's highest count and
    its limit.
  - It replaces the global `operator new`, in every form (sized, array, aligned and `nothrow`), and counts only on the
    test's thread and only while a counted frame is drawn.
  - It is built on Windows alone, because on macOS the driver's own allocations go through the same operator, and its
    tests run only in the `RelWithDebInfo` configuration, because MSVC's Debug containers allocate for themselves and the
    places need debug information. They are labelled `gpu` and `allocation`.
  - The build preset `windows-allocation` builds it, in that configuration, and what it needs.
- Every scene's limit is 0: a counted frame of the instances, mesh or post effects scene allocates nothing.

## Modules and interfaces

### Example support  (example/support/)

Shared by every example: starts SDL, creates the window, device and renderer, runs the frame loop,
reloads the scene's materials, reports failures, loads shaders, saves and loads the pipeline cache, and
shuts down in reverse order;
defines `Scene`, and holds the geometry, die, material parameter, texture, matrix and projection helpers the
examples share.

**Interface:**
- `enum class FrameStep { Continue, Wait, Fail }` and
  `FrameStep frameStep(const std::expected<FrameResult, ngen::Error>&)`, in
  `example/support/frame_step.h`, in namespace `example`, including no SDL header: `Presented` is
  `Continue`; `Skipped` and a `SurfaceLost` error are `Wait`; any other error is `Fail`. The frame
  loop acts on it: on `Wait` it waits for events before the next frame, on `Fail` it stops and
  reports the error.
- `drawFrame(Scene&, renderer::Renderer&, SceneFrame&, platform::PixelSize) → std::expected<FrameStep, ngen::Error>`,
  in `example/support/draw_frame.h`: one frame of the frame loop: it clears the frame, has the scene draw
  into it for a window of that size, and renders its list and actions. It returns `Continue` or `Wait`, as
  `frameStep` says of the render, and never `Fail`: the render's error is returned in its place, as is the
  scene's when its `draw` fails, and then nothing is rendered.
- `loadShader(path)`, in `example/support/shader.h`: a compiled shader's bytes, the path being relative to the
  working directory, or on Android to the APK's assets; `NotFound`, naming the path, when it cannot be read.
- `makeProjection(platform::PixelSize) → renderer::Matrix4`, in `example/support/projection.h`: the
  perspective projection scenes with a camera share.
- `multiply(a, b)` (b applied first), `translation`, `scaling`, `rotationX`, `rotationY` and `rotationZ`,
  in `example/support/matrix.h`: `renderer::Matrix4` transforms, angles in radians, counter-clockwise seen
  from the axis's positive end.
- `Vertex`, the materials' vertex layout with one UV set, `TwoUvVertex`, the layout with two (a `Vertex` then
  `uv1`, stride 56), and `createFilledBuffer(device, usage, data)`, in `example/support/geometry.h`: a buffer of
  that usage holding `data`; on failure nothing is left on the device.
- `cubeVertices()` and `cubeIndices()`, in `example/support/geometry.h`: the shared cube, 24
  `Vertex` values and 36 `uint32_t` indices.
- `createCubeBuffers(device)`, in `example/support/geometry.h`: the shared cube in two buffers, a
  `CubeBuffers { rhi::BufferHandle vertices; rhi::BufferHandle indices; }`, which the caller destroys; on failure
  nothing is left on the device.
- `createDieBuffers(device)`, in `example/support/die.h`: the shared die in two buffers, a `CubeBuffers`, which the
  caller destroys; on failure nothing is left on the device. `createDieSpots(device)`, there too: its spots'
  texture, which the caller destroys.
- `textureSize(window)`, in `example/support/texture.h`: the size of a texture that follows the window: the window's, each
  side at least 1 and at most `kMaxTextureSize`.
- `createFilledTexture(device, description, pixels)`, in `example/support/texture.h`: a texture of that
  description holding `pixels`; on failure nothing is left on the device.
- `parameterBytes(parameters)`, in `example/support/parameters.h`: the bytes of a trivially copyable struct or class
  (a `std::array` is one), as the `std::vector<std::byte>` a material's `parameters` takes; any other type, such as a
  scalar, a pointer, a C array, an enum or a union, fails to compile.
- `opaqueDepthConfiguration()`, in `example/support/scene.h`: the default `RendererConfiguration` with depth in
  the Opaque stage.
- `makeMessageSink(verbose)`, in `example/support/message_sink.h`: the sink `run` gives the device.
- `reportReloads(std::span<const renderer::MaterialReload>, const rhi::MessageSink &)`, in
  `example/support/material_reload.h`, built only where `ngen::material_reload` is: sends each entry to the
  sink, as an `Error` or an `Info` as the constraints above say.
- `readPipelineCacheFile(path)` and `writePipelineCacheFile(path, data)`, in
  `example/support/pipeline_cache_file.h`: the saved cache's bytes, none when there is no file; `Internal`,
  naming the path, when it cannot be read or written.

**Requirements:**
- The shared projection is a perspective of vertical field of view 60° (f = 1 / tan(30°)), near n = 0.1 and
  far F = 100, with aspect = width / height of the size it is given (1 when either is 0): element 0 is
  f / aspect, 5 is −f, 10 is n / (F − n), 11 is −1, 14 is n·F / (F − n), and the rest 0. A point at view
  depth −n then has depth 1 and one at −F depth 0. The −f at element 5 is what puts +Y up in Vulkan's y-down
  clip space, and the cube's winding is correct only together with it.
- The shared cube is centred on the origin with half-extent 0.5. Its vertices are in the materials' vertex
  layout with one UV set (stride 48: position, normal, tangent, uv0). Each face has its own 4 vertices with
  the face's outward unit normal, a unit tangent along the face's +u direction with w = 1, and uv0 (0, 0),
  (1, 0), (1, 1), (0, 1) around it. Its two triangles are wound counter-clockwise seen from outside the cube,
  because with the shared projection that is counter-clockwise on screen, which a material's `CullMode::Back`
  and `FrontFace::CounterClockwise` draw.
- The shared die is the shared cube with two UV sets, in one buffer of stride 56, each shared vertex, then its
  `uv1`. Its faces are numbered in the order +X 1, −X 6, +Y 2, −Y 5, +Z 3, −Z 4, so opposite faces add up to 7. The
  face numbered k has the cell at column (k − 1) mod 3 and row (k − 1) div 3 of a grid of 3 columns and 2 rows over
  the texture: `uv1` is ((column + uv0.x) / 3, (row + uv0.y) / 2).
- The spots' texture is 192 × 128 `R8G8B8A8Unorm`, generated in code, opaque: white where a texel's centre is within
  7 texels of a spot's centre, else black. Cell k is 64 × 64 texels and has k spots, laid out as on a die, at 16, 32
  and 48 texels across and down it: 1 the middle; 2 the opposite corners at (16, 16) and (48, 48); 3 those and the
  middle; 4 the corners; 5 those and the middle; 6 two columns of three.

**Acceptance:**
- `frameStep` of `Presented` is `Continue`; of `Skipped` is `Wait`; of a `SurfaceLost` error is
  `Wait`; of a `DeviceLost` or `Internal` error is `Fail`.
- The projection for a size of 1280 × 720 has element 0 equal to f / (16 / 9) and element 5 equal
  to −f, f = 1 / tan(30°); for a size of 0 × 480 element 0 is f.
- `parameterBytes` of a struct of two `std::array<float, 4>` is 32 bytes, and copying them back into such a struct
  gives the same eight values.
- On a forwarding device over a `FakeDevice`, `createCubeBuffers` makes a `Vertex` buffer of 1152 bytes holding
  `cubeVertices()` and an `Index` buffer of 144 bytes holding `cubeIndices()`, and nothing else. When creating or writing
  either buffer fails, it returns that error and, once the pending frames are finished, `liveBuffers()` is what it was
  before the call.
- `createDieBuffers` makes a `Vertex` buffer of 24 × 56 bytes and an `Index` buffer holding `cubeIndices()`. The +X
  face's `uv1` spans (0, 0) to (1/3, 1/2), and the −X face's (2/3, 1/2) to (1, 1). The spots' texture's cell k has
  k separate white spots. When creating or writing either buffer fails, `createDieBuffers` returns that error and
  leaves nothing live once the pending frames are finished.
- A frame given two actions with a mesh item each, cleared, then given one action has one action, whose list is empty
  until filled, with the textures and stage list it was added with.
- On a `FakeDevice`, for the mesh, materials, instances, post effects and photometric scenes: after `create`,
  every handle of `materials()` is live, every source names an existing file, and once `replaceShader` has been
  called for each, every mesh item of the next frame has a pipeline other than the one it had. After `destroy`,
  `materials()` is empty.
- The triangle and sprites scenes have no materials.
- `reportReloads` of a failed entry sends one `Error` with its message, of a good one one `Info`
  `reloaded <path>`, and of none sends nothing.

## Pending changes

### Examples reload with one call  [ready]

**Blocked by:** [Material reload](../graphics/material_reload.md) › `One-call material reload`, [Upscaled](upscaled/upscaled.md)
**Milestone:** [Simple material reload](../README.md)

**Brief:** The examples reload their materials as a game does: each scene gives its materials' `build`, and `run` makes the
one call. What they did by hand, listing materials and reporting reloads, goes.

**Changes:**
- **Remove** (Constraints and key decisions): the `Scene` item that begins "`std::vector<SceneMaterial> materials() const`
  gives one of each group of the scene's live materials", with `SceneMaterial`.
- **Add** (Constraints and key decisions): "Every material a scene creates is given `kBuild` of its layout header as its
  `build`."
- **Replace** (Constraints and key decisions): "its frame callback calls the material reloader's `update`, where there is a
  reloader, then clears the frame," becomes: "its frame callback clears the frame,".
- **Replace** (Constraints and key decisions): the item that begins "Where `ngen::material_reload`" becomes:
  "`example_support` and every example call `ngen_use_material_reload`. Where that defines `NGEN_MATERIAL_RELOAD`, `run`
  calls `enableMaterialReload` with the device's message sink, once the renderer is created. Elsewhere, in a `Release` build
  and on Android, an example runs the same without it."
- **Replace** (Constraints and key decisions): the item that begins "Each entry `update` returns goes to the device's
  message sink" becomes: "A failed reload is an `Error` in the sink, so it is on `stderr` in every run, and one that
  succeeded an `Info`, so it is printed only with `verbose`. A failed reload is not a failure of the example, which goes on
  drawing. An `enableMaterialReload` that fails is a start-up failure as any other."
- **Remove** (Constraints and key decisions): "The build copies Slang's libraries beside each example that links them, with
  `ngen_copy_slang_runtime`."
- **Remove** (Example support › Interface): the `reportReloads` item.
- **Remove** (Example support › Acceptance): the items that begin "The triangle and sprites scenes have no materials" and
  "`reportReloads` of a failed entry".
- **Replace** (Example support › Acceptance): the item that begins "On a `FakeDevice`, for the mesh, materials, instances,
  post effects and photometric scenes" becomes: "On a `FakeDevice`, for the mesh, materials, instances, post effects,
  photometric and upscaled scenes: after `create`, the store's `builtMaterials()` has an entry for each shader the scene's
  materials use, whose source, taken from the project's root folder, is an existing file, and once `replaceShader` has been
  called for each, every mesh item of the next frame has a pipeline other than the one it had. After `destroy` it is empty.
  For the triangle and sprites scenes it is always empty."
- **Remove** (Upscaled example › Acceptance): the item that begins "`materials()` has one entry once the scene is created",
  which the shared criterion covers.

**Read first:** `example/support/run.cpp`, `example/support/scene.h`, `example/tests/scene_fixture.h`,
`example/CMakeLists.txt`, `ngen_material_reload/include/ngen/renderer/material_reloader.h`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/support/run.cpp, example/support/scene.h | modify | code |
| example/support/material_reload.h, example/support/material_reload.cpp, example/tests/material_reload_tests.cpp | modify (deleted) | code |
| example/triangle/, example/sprites/, example/mesh/, example/materials/, example/instances/, example/post_effects/, example/photometric/, example/upscaled/ | modify | code |
| example/tests/ | modify | code |
| example/CMakeLists.txt, example/readme.md | modify | code |

**Fixed:** `run`'s and `Scene`'s other members.
**Free:** how the tests share the check of `builtMaterials()`.
**Guardrails:** `run.cpp` guards its include and its call with `NGEN_MATERIAL_RELOAD` alone.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in Changes is covered by a test · tests and build pass,
  existing ones each checking what it checked · the examples build in `Release` · `example/` names neither `SceneMaterial`
  nor `reportReloads`
- *Human check:* the milestone's check

**Delegation:** Sonnet implementer, full review. Mostly removal, across every scene.
