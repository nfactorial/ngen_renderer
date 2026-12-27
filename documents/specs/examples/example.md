# Example application — Spec

> - **Template:** v1 · **ID:** example
> - **Status:** built
> - **Blocked by:** [Renderer](../graphics/renderer/renderer.md), [Materials](../graphics/renderer/material/material.md), [Material store](../graphics/renderer/material_store/material_store.md), [RHI Vulkan backend](../graphics/rhi_vulkan/rhi_vulkan.md), [RHI](../graphics/rhi/rhi.md), [Platform](../platform/platform.md)
> - **Background (not needed to build):** Feature: [Example application](README.md) · Design: [renderer](../../design/renderer.md) · Technical: none · Inputs: none

## Goal

The examples are ngen's visual checks: small executables, each a window that draws one scene
through ngen and keeps drawing it as the window is resized, minimised and restored. This spec is
what they share: the static library `example_support` in `example/support/`, which creates the SDL
window, the Vulkan device and the renderer and ties them to a scene, and the rules every example
keeps. It mounts six scenes, each with its own spec and executable: the
[triangle](triangle/triangle.md), the [sprites](sprites/sprites.md), the [mesh](mesh/mesh.md), the
[materials](materials/materials.md), the [instances](instances/instances.md) and the
[post effects](post_effects/post_effects.md).

## Scope

**In:**
- The shared start-up, frame loop, saved pipeline cache and shutdown, and the `Scene` interface.
- Forwarding the window's events to the device.
- The geometry, material parameter, texture, matrix and projection helpers scenes share.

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
    `struct SceneFrame { renderer::RenderList list; std::vector<renderer::RenderToTextureAction> actions; }`
    holds the main stage list's request and the frame's actions;
  - `void destroy() noexcept` destroys what `create` made, including what a failed `create` had
    made before it failed, and does nothing after a missing `create` or when called again. `run`
    calls it before destroying the renderer and device, because the scene is owned by the caller
    and its destructor runs too late; the destructor calls it as well.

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
  forwards `Resized` and `Resumed` events to the device, and its frame callback clears the frame,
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

## Modules and interfaces

### Example support  (example/support/)

Shared by every example: starts SDL, creates the window, device and renderer, runs the frame loop,
reports failures, loads shaders, saves and loads the pipeline cache, and shuts down in reverse order;
defines `Scene`, and holds the geometry, material parameter, texture, matrix and projection helpers the examples
share.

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
- `createFilledTexture(device, description, pixels)`, in `example/support/texture.h`: a texture of that
  description holding `pixels`; on failure nothing is left on the device.
- `parameterBytes(parameters)`, in `example/support/parameters.h`: the bytes of a trivially copyable struct or class
  (a `std::array` is one), as the `std::vector<std::byte>` a material's `parameters` takes; any other type, such as a
  scalar, a pointer, a C array, an enum or a union, fails to compile.
- `opaqueDepthConfiguration()`, in `example/support/scene.h`: the default `RendererConfiguration` with depth in
  the Opaque stage.
- `makeMessageSink(verbose)`, in `example/support/message_sink.h`: the sink `run` gives the device.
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

**Acceptance:**
- `frameStep` of `Presented` is `Continue`; of `Skipped` is `Wait`; of a `SurfaceLost` error is
  `Wait`; of a `DeviceLost` or `Internal` error is `Fail`.
- The projection for a size of 1280 × 720 has element 0 equal to f / (16 / 9) and element 5 equal
  to −f, f = 1 / tan(30°); for a size of 0 × 480 element 0 is f.
- `parameterBytes` of a struct of two `std::array<float, 4>` is 32 bytes, and copying them back into such a struct
  gives the same eight values.

## Pending changes

### One CMake function for scene tests  [ready]

**Blocked by:** none
**Milestone:** [Render to texture](../README.md)

**Brief:** `example/CMakeLists.txt` sets up each scene's test program through one function, and each test that runs an example with a
compiled file missing through another, in place of a block copied for each scene. The tests, their names and their labels stay the same.

**Changes:**
- **Add** (Constraints and key decisions, after the fixtures of the scenes' tests): "- `example/CMakeLists.txt` sets up every scene's test
  program with `example_add_scene_tests`, and every test that runs an example with a compiled file missing with
  `example_add_missing_file_test`. Each is given only what differs between scenes:
  - `example_add_scene_tests(<target> EXAMPLE <example> SOURCES <file>... DEFINITIONS <definition>... [GPU_TESTS <pattern>])`: a
    GoogleTest program of those sources, built after `<example>`, whose compiled files it reads, with the example's own folder
    and its material layout headers on its include path. The tests matching `GPU_TESTS` are labelled `gpu` and the others are
    not; without it, none is.
  - `example_add_missing_file_test(<name> EXAMPLE <example> MISSING <file> [PRESENT <file>])`: a test of that name that runs
    `<example>` in a folder of the test's own without `shaders/<MISSING>.spv`, holding `shaders/<PRESENT>.spv` when given, and
    passes when the example prints an error naming the missing file, prints nothing to `stdout` and exits with status 1."

**Read first:** `example/CMakeLists.txt` (from `if (NGEN_BUILD_TESTS)`), `example/tests/missing_shader.cmake`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `example/CMakeLists.txt`: the two functions; the test programs of the triangle, materials, mesh, instances and post effects scenes; the six missing-file tests | modify | config |

**Fixed:** the two functions' names and arguments; every test program's target name, sources and compile definitions; every test's name and
label.
**Free:** how a function finds the example's folder and layout headers, the folder each missing-file test runs in, and whether the post effects
example's two missing-file tests stay in a loop.
**Guardrails:**
- `example_support_tests`, `example_draw_frame_tests` and `example_triangle_gui_subsystem` have no scene of an example's or no missing file, and
  keep their own set-up.
- `example_missing_shader` stays outside the `if (NOT ANDROID)` block, where it is now, so its function is defined before that block.
- Two missing-file tests never share a folder, because `ctest` can run them at once.
- The triangle has no material, so no layout headers: its program is set up without them.
- An unknown or missing argument stops configure with a usage message, as `ngen_compile_slang` does.

**Done when:**
- *Agent-checkable:* `ctest --test-dir build/windows -C Debug -N` (`build/macos`, without `-C Debug`, on macOS) lists the same test names before
  and after the change, and so does the same command with `-L gpu` · in `example/CMakeLists.txt`, `missing_shader.cmake` is named once and
  `PROPERTIES LABELS gpu` appears once · CLAUDE.md's checks pass for the machine in use, existing tests each checking what they checked.
- *Human check:* none: only the build files of the tests change, and the test lists prove it.

**Delegation:** Sonnet implementer, light review: one build file, with the test lists to compare against.

### One cube buffer helper  [ready]

**Blocked by:** none
**Milestone:** [Render to texture](../README.md)

**Brief:** `example/support/geometry` gains `createCubeBuffers`, which makes the shared cube's vertex and index buffers. The instances and
post effects examples use it in place of the block each has a copy of. What the examples draw doesn't change.

**Changes:**
- **Add** (Interface, after `cubeVertices()` and `cubeIndices()`): "- `createCubeBuffers(device)`, in `example/support/geometry.h`: the shared
  cube in two buffers, a `CubeBuffers { rhi::BufferHandle vertices; rhi::BufferHandle indices; }`, which the caller destroys; on
  failure nothing is left on the device."
- **Add** (Acceptance): "- On a `FakeDevice`, `createCubeBuffers` makes a `Vertex` buffer of 1152 bytes holding `cubeVertices()` and an `Index` buffer
  of 144 bytes holding `cubeIndices()`, and nothing else. When creating or writing either buffer fails, it returns that error and
  `liveBuffers()` is what it was before the call."

**Read first:** `example/support/geometry.h`, `example/support/geometry.cpp`, `example/instances/instances.cpp` (`Instances::create`),
`example/post_effects/post_effects.cpp` (`PostEffects::create`), `ngen_renderer/tests/forwarding_device.h` (`buffersAllowed`, `writesAllowed`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `example/support/geometry.h`, `example/support/geometry.cpp` | modify | code |
| `example/instances/instances.cpp` `Instances::create` | modify | code |
| `example/post_effects/post_effects.cpp` `PostEffects::create` | modify | code |
| `example/tests/geometry_tests.cpp` | create | code |
| `example/CMakeLists.txt`: `geometry_tests.cpp` joins `example_draw_frame_tests`, which has the fake device and `example_support` | modify | config |

**Fixed:** `struct CubeBuffers` and
`[[nodiscard]] std::expected<CubeBuffers, ngen::Error> createCubeBuffers(ngen::rhi::Device &device)`, in namespace `example`;
`example/tests/geometry_tests.cpp` opens with `// Spec: example. Behaviour changes go through it.`
**Free:** whether a scene keeps its two buffer handles or a `CubeBuffers`.
**Guardrails:**
- `CubeBuffers` is plain data that owns nothing: each scene's `destroy` still destroys both buffers, in the order it does now.
- When the index buffer fails, `createCubeBuffers` destroys the vertex buffer itself, because the scene never receives its handle.
- The mesh example keeps its own block: its die has a second UV set, so its vertex buffer is another one.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a test · neither `example/instances/instances.cpp` nor
  `example/post_effects/post_effects.cpp` calls `cubeVertices`, `cubeIndices` or `createFilledBuffer` · CLAUDE.md's checks pass for the
  machine in use, the Android build included, existing tests each checking what they checked.
- *Human check:* run `example_instances` and `example_post_effects`: the grid of cubes, and the five cubes with their glow, look as before, and
  neither prints anything.

**Delegation:** Sonnet implementer, light review: a small helper in the examples' own library, used by two scenes whose tests stay.
