# Example application — Spec

> - **Template:** v1 · **ID:** example
> - **Status:** built
> - **Blocked by:** [Renderer](../graphics/renderer/renderer.md), [Materials](../graphics/renderer/material/material.md), [Forward lighting](../graphics/renderer/lighting/lighting.md), [RHI Vulkan backend](../graphics/rhi_vulkan/rhi_vulkan.md), [RHI](../graphics/rhi/rhi.md), [Platform](../platform/platform.md)
> - **Background (not needed to build):** Feature: [ngen](../README.md) · Design: [renderer](../../design/renderer.md) · Technical: none · Inputs: none

## Goal

The examples are ngen's visual checks: small executables, each a window that draws one scene
through ngen and keeps drawing it as the window is resized, minimised and restored.
`example_triangle` draws a vertex-coloured triangle, `example_sprites` textured sprites, and
`example_mesh` a lit, turning cube with the sprites over it.
Each is a composition root: it creates the SDL window, the Vulkan device and the renderer through
`example_support`, and ties them to its scene. The code is `example/`: `support/` holds the shared
library, `triangle/`, `sprites/` and `mesh/` one executable each.

## Scope

**In:**
- The shared start-up, frame loop and shutdown, and each example's scene: the triangle's and the
  sprites' resources and draw items.
- Forwarding the window's events to the device.

**Out (non-goals):**
- Input beyond closing the window.
- Any rendering feature beyond the triangle, the sprites and the lit cube. Loading images from files.

## Constraints and key decisions

- `example_support` is a static library. Its `example::Scene` is an abstract class with deleted
  copies and a virtual destructor:
  - `std::expected<void, ngen::Error> create(rhi::Device&, renderer::Renderer&)` creates the
    scene's resources and looks up the renderer's stages it draws in;
  - `void draw(renderer::RenderList&) const` adds its draw items and sprites to a cleared list;
  - `void destroy() noexcept` destroys what `create` made, and does nothing after a failed or
    missing `create` or when called again. `run` calls it before destroying the renderer and
    device, because the scene is owned by the caller and its destructor runs too late; the
    destructor calls it as well.

  `int example::run(Scene&, const renderer::RendererConfiguration& = {})` runs one example: it
  starts SDL, creates the window, the device and the renderer with that configuration, calls `create`, runs the frame loop, shuts down, and returns the exit status. Each
  executable's `main` makes its scene and returns `run(scene)`. The triangle, the sprites and the
  mesh are the three concrete scenes.
- The example uses `ngen::platform::SdlWindow`, `ngen::rhi::vulkan::VulkanDevice` with
  validation on, and `ngen::renderer::Renderer`, with the default configuration
  except where an example below says otherwise. It creates its
  resources through `ngen::rhi::Device` and draws only through `Renderer::render`.
- Every example's window is 640 × 480, resizable, titled "nGen - Vulkan Test".
- The triangle's vertices are positions (`R32G32Float`, location 0) and colours
  (`R32G32B32Float`, location 1), interleaved and packed in binding 0 (position at offset 0,
  colour at offset 8, stride 20): (0, −0.5) red, (0.5, 0.5) green,
  (−0.5, 0.5) blue. Its shader is `example/shaders/triangle.slang`, with entry points
  `vertexMain` and `fragmentMain`; its pipeline declares `frameGroupLayout()` at
  `BindingSlot::Frame`, taken from the renderer when the triangle is created, and its vertex
  shader rotates its clip position by the frame's rotation, compiled to `shaders/triangle.spv` beside the executable (into
  the APK's assets on Android). The pipeline culls nothing, so the winding has no effect.
- Each frame the triangle example's list holds one draw item: the triangle's pipeline and vertex
  buffer at binding 0, 3 vertices, in the stage `stage("Opaque")` returns. The renderer clears
  to black and draws it over the whole window.
- At start-up the sprites example creates two 8 × 8 `R8G8B8A8Unorm` textures,
  generated in code, so it loads no image file: a checkerboard of 1-pixel white and grey
  (128, 128, 128) squares, and vertical stripes alternating opaque red and transparent (alpha 0)
  columns, each 1 pixel wide. Both use one sampler with `Nearest` filters and `Repeat`
  addressing.
- Each frame the sprites example adds sprites in the stage `stage("UI")` returns, in this
  order: S1, stripes, layer 1, at (64, 64), 192 × 192, uv (0, 0, 2, 2); S2, checkerboard,
  layer 0, at (32, 32), 128 × 128; S3, checkerboard, layer 0, at (480, 32), 128 × 128, tint
  (1, 1, 1, 0.5). Its frames clear to black, as the renderer does for every frame. The renderer
  having no UI stage is a start-up failure like a missing Opaque stage.
- `example_mesh` creates its renderer with `defaultStages()`, Opaque's `depth` set to true, and
  the default clear colour. Its scene owns a sprites scene, created after the cube's
  resources, drawn after the mesh item and destroyed first, so its UI stage holds exactly the
  sprites example's three sprites.
- The cube is centred on the origin with half-extent 0.5. It is 24 vertices in the materials'
  vertex layout (stride 48: position, normal, tangent, uv) in one `Vertex` buffer, and 36
  `Uint32` indices in one `Index` buffer, both written once at start-up. Each face has its
  own 4 vertices with the face's outward unit normal, a unit tangent along the face's +u
  direction with w = 1, and uv (0, 0), (1, 0), (1, 1), (0, 1) around it. Its two triangles are
  wound counter-clockwise seen from outside the cube, because with the projection below that
  is counter-clockwise on screen, which the material's `CullMode::Back` and
  `FrontFace::CounterClockwise` draw.
- The material is `example/mesh/mesh_material.slang`, for the Standard model, built with
  `ngen_compile_material` to `shaders/mesh.spv` beside the executable. Its parameter block is
  32 bytes: `float4 albedoAlpha` (rgb albedo, a alpha) then `float4 roughnessMetalness` (x
  roughness, y metalness, zw 0), holding the *Tunables*' albedo with alpha 1, and their
  roughness and metalness. `evaluate` returns those values, a flat normal (0, 0, 1) and no
  emissive. The description takes the material defaults (`Opaque`, back culling,
  counter-clockwise, `depth` true) with those 32 bytes and no textures; the material is made
  and destroyed through the renderer's `materials()` store. The scene's `destroy` destroys the
  sprites scene, then the material, then the two buffers.
- The camera is set on the Opaque stage each frame. Its `view` is the translation (0, 0, −3)
  (elements 12, 13, 14), so it sits at (0, 0, 3) looking down −Z with +Y up. Its `projection`
  is a perspective of vertical field of view 60° (f = 1 / tan(30°)), near n = 0.1 and far
  F = 100, with aspect = width / height of `swapChainWindowSize()` (1 when either is 0):
  element 0 is f / aspect, 5 is −f, 10 is n / (F − n), 11 is −1, 14 is n·F / (F − n), and the
  rest 0. A point at view depth −n then has depth 1 and one at −F depth 0. The −f at element 5
  is what puts +Y up in Vulkan's y-down clip space, and the cube's winding is correct only
  together with it.
- The mesh item's `world` is Rx(0.5 rad) × Ry(ω·t): a turn about Y at the *Tunables*' turn
  speed ω under a fixed tilt about X, t being the seconds since the scene's `create`, read from
  `SDL_GetTicksNS` when the frame is drawn. Its `lights` names light 0 alone.
- Each frame the list's ambient colour is (0.05, 0.05, 0.05), and its one light is a
  `DirectionalLight` of direction (−0.4, −1, −0.6), colour (1, 1, 1) and the *Tunables*'
  intensity.
- The cube's material is read by `example_mesh`'s `main` with `loadShader` before it calls
  `run`, as the triangle's shader is.
- The triangle's compiled shader is read by `example_triangle`'s `main` with `example_support`'s
  `loadShader` (`SDL_LoadFile`, which on Android reads the APK's assets) before it calls `run`,
  so a missing shader is reported before SDL is started. `example_sprites` reads no file.
- The example prints nothing when all is well, and exits with status 0 when the window is
  closed. Any failure, at start-up or after it (starting SDL, fetching the window's handles,
  creating the renderer, the renderer having no Opaque or UI stage, creating the triangle, sprite
  or cube resources or the cube's material, `onResumed` or `render` returning an error), is printed once to `stderr`;
  the example then shuts down in the order below and exits with status 1. `render` returning `Skipped`, or failing with `SurfaceLost`, is not a failure.
  On Android a failure message is written with `SDL_LogError` (to logcat) in place of `stderr`.
- The frame loop passes every SDL event, polled or returned by `SDL_WaitEventTimeout`, to
  `SdlWindow::handleEvent`, then drains the window's `pollEvents` and forwards its `Resized`
  and `Resumed` events to the device; `Suspended` reaches the device through the window's suspend
  handler, which calls `onSuspended`, so the queued `Suspended` event is not forwarded again. The
  suspend handler is set once the device has a window attached, and cleared before the device is
  destroyed. The handler logs `suspend handler: calling onSuspended` with `SDL_Log` before calling
  `onSuspended`. The loop stops on `CloseRequested`, drawing no further frame. On `Resumed` it
  fetches fresh handles with `nativeWindow()` before calling `onResumed`, because handles from
  before a suspension are invalid.
  While `render` returns `Skipped` or fails with `SurfaceLost`, it waits for events
  (`SDL_WaitEventTimeout`, 100 ms) instead of spinning.
- Beyond the ngen modules, the examples and `example_support` link SDL3 only.
- `example_support_tests`, built when `NGEN_BUILD_TESTS` is on, tests the frame step with
  GoogleTest, without SDL or a device.
- Shutdown runs in reverse order of creation: every handle the example creates (the
  textures and sampler, the triangle's resources, the cube's buffers and material), and the renderer, are destroyed before the device,
  the device before the window, and the window before `SDL_Quit`.
- On Android `example_triangle` is built as the shared library `libmain.so`, the only example the
  APK packages (`example_sprites` and `example_mesh` are not built for Android), entered through SDL's `SDL_main`
  (`SDL_MAIN_HANDLED` is defined on the other platforms only), and hosted by
  `org.ngen.example.ExampleActivity`, a subclass of SDL's `SDLActivity` whose `getLibraries()`
  returns only `main`, because SDL is linked statically into it. `main` is declared
  `int main(int argc, char *argv[])` on every platform, its arguments unused, because SDL's
  Android entry point is `SDL_main(int, char *[])`.
- The Gradle project is `example/android/`, built with its Gradle wrapper
  (`gradlew assembleDebug`). It pins NDK `30.0.16248370`, CMake `4.1.2`, `compileSdk` and
  `targetSdk` 37, `minSdk` 29 (the first Android release that requires Vulkan 1.1 on 64-bit
  devices), and the ABI `arm64-v8a` only. Its native build is the repository's root
  `CMakeLists.txt` with `NGEN_BUILD_TESTS` off and the static C++ runtime (`c++_static`). The
  application ID is `org.ngen.example`, its label "nGen Example", with no launcher icon. The
  manifest requires `android.hardware.vulkan.version` `0x401000` (Vulkan 1.1), so the APK is
  offered only to devices that can run it. The SDK is found through `local.properties`
  (`sdk.dir`) or `ANDROID_HOME`, and neither is committed. `assembleDebug` is finalized by a
  check of the debug APK against the acceptance below, which fails the build on a mismatch.
- SDL's Java sources (`org.libsdl.app`) are copied into `example/android/` from SDL
  `release-3.2.30`, the tag the native build fetches, unmodified, with SDL's licence beside them.
- The activity takes every orientation, respecting the user's rotation lock: the manifest asks
  for `fullSensor`, and SDL requests `fullUser` once the window exists. It declares the
  `configChanges` SDL's own Android project declares, so a rotation resizes the window rather
  than recreating the activity.
- The APK's assets hold `shaders/triangle.spv`, compiled by the native build's shader rule on
  the host. The debug APK's `lib/arm64-v8a/` holds `libVkLayer_khronos_validation.so` from the
  Android binaries of the Vulkan-ValidationLayers GitHub release `vulkan-sdk-1.4.363.0`,
  downloaded and checked against a pinned SHA-256 by the build, never committed.

## Modules and interfaces

### Example support  (example/support/)

Shared by every example: starts SDL, creates the window, device and renderer, runs the frame loop,
reports failures, loads shaders, and shuts down in reverse order; defines `Scene`.

**Interface:**
- `enum class FrameStep { Continue, Wait, Fail }` and
  `FrameStep frameStep(const std::expected<FrameResult, ngen::Error>&)`, in
  `example/support/frame_step.h`, in namespace `example`, including no SDL header: `Presented` is
  `Continue`; `Skipped` and a `SurfaceLost` error are `Wait`; any other error is `Fail`. The frame
  loop acts on it: on `Wait` it waits for events before the next frame, on `Fail` it stops and
  reports the error.

**Acceptance:**
- `frameStep` of `Presented` is `Continue`; of `Skipped` is `Wait`; of a `SurfaceLost` error is
  `Wait`; of a `DeviceLost` or `Internal` error is `Fail`.

### Triangle example  (example/triangle/)

`example_triangle`: loads the triangle's shader and draws the vertex-coloured triangle.

**Acceptance:**
- Started with the compiled shader missing, `example_triangle` prints an error naming
  `shaders/triangle.spv` and exits with status 1.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.
- `gradlew assembleDebug` in `example/android/` produces an APK holding
  `lib/arm64-v8a/libmain.so`, `lib/arm64-v8a/libVkLayer_khronos_validation.so` and
  `assets/shaders/triangle.spv`, with `minSdkVersion` 29 and a required
  `android.hardware.vulkan.version` `0x401000` feature in its manifest.

### Sprites example  (example/sprites/)

`example_sprites`: creates the two textures and the sampler and draws the three sprites.

**Acceptance:**
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

### Mesh example  (example/mesh/)

`example_mesh`: loads the cube's material, creates the cube's buffers and material, and draws the
turning, lit cube with the sprites over it. The sprites' code stays in `example/sprites/` and is
compiled into `example_mesh` too.

**Acceptance:**
- Started with the compiled material missing, `example_mesh` prints an error naming
  `shaders/mesh.spv` and exits with status 1, printing nothing to `stdout`.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| Turn speed ω | 0 – 3 rad/s | 0.6 | 0.6 |
| Albedo | each 0 – 1 | (0.8, 0.35, 0.2) | (0.8, 0.35, 0.2) |
| Roughness / metalness | 0 – 1 | 0.4 / 0 | 0.4 / 0 |
| Light intensity | 0 – 10 | 3 | 3 |

## Pending changes

### Frame loop through the event loop  [ready]

**Blocked by:** [Platform](../platform/platform.md) › `Event pump helper`
**Milestone:** [A smoother example](../README.md)

**Brief:** `example::run`'s frame loop moves into a function of its own and runs through the
platform's `runEventLoop`, apart from creating the window, device and renderer. Through that loop
the examples keep drawing while their window's edge is dragged, not only once the drag ends.

**Changes:**
- **Replace** (Constraints and key decisions): "The frame loop passes every SDL event, polled or
  returned by `SDL_WaitEventTimeout`, to `SdlWindow::handleEvent`, then drains the window's
  `pollEvents` and forwards its `Resized` and `Resumed` events to the device;" with "The frame
  loop is `ngen::platform::runEventLoop` on the example's window: its events callback forwards
  `Resized` and `Resumed` events to the device, and its frame callback clears the list, has the
  scene draw into it, renders it and returns `Wait` for `frameStep`'s `Wait`, `Continue` for
  `Continue`, and the render error for `Fail`;", and "While `render` returns `Skipped` or fails
  with `SurfaceLost`, it waits for events (`SDL_WaitEventTimeout`, 100 ms) instead of spinning."
  with "While `render` returns `Skipped` or fails with `SurfaceLost`, the loop waits for events
  instead of spinning. While the window's edge is dragged, frames keep being drawn at the
  window's changing size."
- **Replace** (Constraints and key decisions): "The loop stops on `CloseRequested`, drawing no
  further frame." with "The events callback stops the loop on `CloseRequested`, so no further
  frame is drawn."
- **Add** (Constraints and key decisions): "`run.cpp` creates SDL's window, the device and the
  renderer, and the scene, in one function, and runs the frame loop in another, which is given
  them and returns `std::expected<void, ngen::Error>`; the device waits idle after the loop
  ends, whether it ended by closing or by an error."
- **Replace** (Constraints and key decisions): "Beyond the ngen modules, the examples and
  `example_support` link SDL3 only." with "Beyond the ngen modules (`ngen::platform_sdl` among
  them), the examples and `example_support` link SDL3 only, through `ngen::platform_sdl`."

**Read first:** `example/support/run.cpp`; the [Platform](../platform/platform.md) spec's
SdlWindow and Event loop modules.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/support/run.cpp `runScene`, `forwardWindowEvents` | modify | code |

**Fixed:** `example::run`'s and `Scene`'s interfaces; `frameStep` and its tests; the suspend
handler and its guard as they are; the order of creation and shutdown.
**Free:** the new function's name and parameters; whether `forwardWindowEvents` keeps its name.
**Guardrails:** a render error returned from the frame callback is the error `run` reports, once;
`waitIdle` runs before the scene and device are destroyed on every path out of the loop.

**Done when:**
- Agent-checkable: the Windows build and ctest pass, existing tests each checking what they
  checked · `run.cpp` calls no `SDL_PollEvent` or `SDL_WaitEventTimeout` (grep).
- Human check: run `example_triangle` and drag its window's corner slowly: the triangle stays
  centred and keeps its proportions during the drag, not only after it. Minimise and restore it,
  then close it: it exits with no output.

**Delegation:** Sonnet implementer, light review: example code only, on a loop the platform spec
fixes.

### Viewport size for scenes  [ready]

**Blocked by:** [Example application](example.md) › `Frame loop through the event loop`
**Milestone:** [A smoother example](../README.md)

**Brief:** `Scene::draw` is given the window's pixel size, so the mesh example computes its
projection from it and no longer reads `swapChainWindowSize()` from the device.

**Changes:**
- **Replace** (Constraints and key decisions): "`void draw(renderer::RenderList&) const` adds its
  draw items and sprites to a cleared list;" with "`void draw(renderer::RenderList&,
  platform::PixelSize size) const` adds its draw items and sprites to a cleared list, `size`
  being the window's `pixelSize()` when the frame is drawn;"
- **Replace** (Constraints and key decisions): "with aspect = width / height of
  `swapChainWindowSize()` (1 when either is 0)" with "with aspect = width / height of the size
  `draw` is given (1 when either is 0)"
- **Add** (Modules and interfaces › Mesh example › Acceptance): "The projection for a size of
  1280 × 720 has element 0 equal to f / (16 / 9) and element 5 equal to −f, f = 1 / tan(30°); for
  a size of 0 × 480 element 0 is f."

**Read first:** `example/support/scene.h`, `example/mesh/mesh.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/support/scene.h `Scene::draw` | modify | code |
| example/support/run.cpp (the frame callback) | modify | code |
| example/triangle/, example/sprites/, example/mesh/ `draw` | modify | code |
| example/tests/ | create / modify | code |

**Fixed:** the projection's elements as the body gives them; `Mesh` keeps its device pointer for
`destroy`.
**Free:** whether the projection becomes a pure function of the size, which the acceptance
criterion's test needs, and where it lives; the test's place in `example_support_tests` or a
target of its own.
**Guardrails:** the triangle and the sprites ignore the size; the mesh's sprites draw as they do.

**Done when:**
- Agent-checkable: the acceptance criterion is covered by a test that needs no SDL or device ·
  the Windows build and ctest pass, existing tests each checking what they checked ·
  `example/mesh/` calls no `swapChainWindowSize` (grep).
- Human check: run `example_mesh` and drag its window from wide to tall: the cube stays a cube,
  never stretched.

**Delegation:** Sonnet implementer, light review: example code only.

### No console window on Windows  [ready]

**Blocked by:** none
**Milestone:** [A smoother example](../README.md)

**Brief:** on Windows the examples are GUI programs, which open no console before their window.
A failure is still written to `stderr`, where ctest reads it, and is also shown in a message box
when `stderr` goes nowhere, as when the example is started by double-clicking it.

**Changes:**
- **Add** (Constraints and key decisions): "On Windows every example is a `WIN32_EXECUTABLE`,
  entered through SDL's `SDL_main`, so it opens no console."
- **Replace** (Constraints and key decisions): "(`SDL_MAIN_HANDLED` is defined on the other
  platforms only)" with "(`SDL_MAIN_HANDLED` is defined on macOS and the other non-Windows
  platforms only)"
- **Replace** (Constraints and key decisions): "On Android a failure message is written with
  `SDL_LogError` (to logcat) in place of `stderr`." with "On Android a failure message is written
  with `SDL_LogError` (to logcat) in place of `stderr`. On Windows it is written to `stderr` and,
  when the process has no standard error handle (`GetStdHandle(STD_ERROR_HANDLE)` is null or
  `INVALID_HANDLE_VALUE`), also shown with `SDL_ShowSimpleMessageBox` (an error box titled
  "nGen - Vulkan Test", no parent window), which returns once the user dismisses it."
- **Add** (Modules and interfaces › Triangle example › Acceptance): "On Windows,
  `example_triangle`'s executable has the Windows GUI subsystem (`dumpbin /headers` reports
  `2 subsystem (Windows GUI)`)."

**Read first:** `example/CMakeLists.txt` `example_configure`, `example/support/failure.cpp`,
`example/*/main.cpp`, `example/tests/missing_shader.cmake`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/CMakeLists.txt `example_configure` | modify | config |
| example/support/failure.cpp `reportFailure` | modify | code |
| example/*/main.cpp (the `SDL_main.h` comment) | modify | code |

**Fixed:** the existing missing-shader and missing-material tests pass as they are: with
`stderr` redirected by ctest, no message box opens.
**Free:** how the GUI subsystem is checked (a ctest test, or a CMake property grep); the
`windows.h` include's defines.
**Guardrails:** the message box is shown in addition to `stderr`, never in place of it; it is
shown only when there is no standard error handle, so a run under ctest or with `2>file` never
blocks on a dialog.

**Done when:**
- Agent-checkable: the acceptance criterion is covered (a test or a build-time check) · the
  Windows build and ctest pass, existing tests each checking what they checked.
- Human check: double-click `build/windows/example/Debug/example_triangle.exe`: no console
  opens, only the window. Rename `shaders/triangle.spv` beside it, double-click it again: a
  message box names `shaders/triangle.spv`; restore the file.

**Delegation:** Sonnet implementer, light review: example build and failure reporting only.

### Shader copy follows the shader  [ready]

**Blocked by:** none
**Milestone:** [A smoother example](../README.md)

**Brief:** each example's compiled shaders are copied beside the executable (or into the APK's
assets folder) by a build rule whose output depends on the compiled `.spv`, so editing only a
`.slang` file and rebuilding updates the copy, and a build with nothing changed copies nothing.

**Changes:**
- **Add** (Constraints and key decisions): "The copy of each compiled shader beside the executable
  (or into `NGEN_ANDROID_ASSETS_DIR/shaders/`) is a build output that depends on the compiled
  `.spv` and is part of the example's build, so it is remade exactly when the `.spv` changes."

**Read first:** `example/CMakeLists.txt` `example_install_shader`, `cmake/shaders.cmake`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/CMakeLists.txt `example_install_shader` | modify | config |

**Fixed:** the copies' paths (`shaders/<name>.spv` beside the executable, and
`NGEN_ANDROID_ASSETS_DIR/shaders/<name>.spv` on Android); `example_add_shader` and
`example_add_material` keep their signatures.
**Free:** whether the copy's output path uses a generator expression or a per-configuration
path.
**Guardrails:** the copy uses `add_custom_command(OUTPUT …)` with the compiled `.spv` in its
`DEPENDS`, and the example target depends on the copy, so the Visual Studio generator's
multi-config build and Ninja both see the dependency.

**Done when:**
- Agent-checkable: no `POST_BUILD` command in `example/CMakeLists.txt` copies a shader (grep) ·
  after a build, touching `example/shaders/triangle.slang` and building again leaves
  `shaders/triangle.spv` beside `example_triangle` newer than before, and a third build with
  nothing changed leaves it untouched · the Windows build, ctest and `gradlew assembleDebug`
  pass.
- Human check: change `triangle.slang`'s fragment colour to one fixed colour, rebuild, and run
  `example_triangle`: the triangle shows the new colour; revert it.

**Delegation:** Sonnet implementer, light review: example build rule only.

### APK check through the Variant API  [ready]

**Blocked by:** none
**Milestone:** [A smoother example](../README.md)

**Brief:** `verifyDebugApk` reads the debug APK and its merged manifest from the Android Gradle
plugin's Variant API artifacts, in place of a fixed intermediates path, and is hooked to
`assembleDebug` by name rather than by matching every task.

**Changes:**
- **Replace** (Constraints and key decisions): "`assembleDebug` is finalized by a check of the
  debug APK against the acceptance below, which fails the build on a mismatch." with
  "`assembleDebug` is finalized by a check of the debug APK against the acceptance below, which
  fails the build on a mismatch; the check takes the APK and the merged manifest from the debug
  variant's artifacts (`SingleArtifact.APK`, `SingleArtifact.MERGED_MANIFEST`), registered in
  `androidComponents.onVariants` for the debug build type."

**Read first:** `example/android/app/build.gradle`, `example/android/build.gradle` (the Android
Gradle plugin version, 9.5.3).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/android/app/build.gradle `verifyDebugApk` | modify | config |

**Fixed:** what the check checks and its failure messages; `fetchValidationLayer` and the
asset and JNI task wiring stay as they are.
**Free:** whether the check is a typed task class in the build script or a registered task with
artifact inputs; how the APK file is found from the artifact folder (`BuiltArtifactsLoader`).
**Guardrails:** the task's inputs are the artifact providers, so Gradle orders it after the APK
and manifest are produced without a `dependsOn` by name.

**Done when:**
- Agent-checkable: `gradlew assembleDebug` passes and runs `verifyDebugApk` · `build.gradle`
  names no `intermediates/` path and no `tasks.configureEach` matching `assembleDebug` (grep) ·
  with `minSdk` set to 30 temporarily, `assembleDebug` fails naming `minSdkVersion`; restored, it
  passes.
- Human check: none beyond the build.

**Delegation:** Sonnet implementer, light review: one Gradle task, checked by the build itself.
