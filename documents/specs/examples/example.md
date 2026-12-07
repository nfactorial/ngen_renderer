# Example application — Spec

> - **Template:** v1 · **ID:** example
> - **Status:** built
> - **Blocked by:** [Renderer](../graphics/renderer/renderer.md), [RHI Vulkan backend](../graphics/rhi_vulkan.md), [RHI](../graphics/rhi.md), [Platform](../platform/platform.md)
> - **Background (not needed to build):** Feature: [ngen](../README.md) · Design: [renderer](../../design/renderer.md) · Technical: none · Inputs: none

## Goal

The example application is ngen's visual check: a window that draws a vertex-coloured
triangle and textured sprites through ngen, and keeps drawing them as the window is resized,
minimised and restored.
It is a composition root: it creates the SDL window, the Vulkan device and the renderer, and
ties them together. Its code is `example/`: `main.cpp` holds start-up, the frame loop and shutdown, and
`render.cpp` the shader loading and the triangle's and sprites' resources.

## Scope

**In:**
- The window, device, triangle and sprite resources and frame loop of the example.
- Forwarding the window's events to the device.

**Out (non-goals):**
- Input beyond closing the window.
- Any rendering feature beyond the triangle and the sprites. Loading images from files.

## Constraints and key decisions

- The example uses `ngen::platform::SdlWindow`, `ngen::rhi::vulkan::VulkanDevice` with
  validation on, and `ngen::renderer::Renderer` with the default configuration. It creates its
  resources through `ngen::rhi::Device` and draws only through `Renderer::render`.
- The window is 640 × 480, resizable, titled "nGen - Vulkan Test".
- The triangle's vertices are positions (`R32G32Float`, location 0) and colours
  (`R32G32B32Float`, location 1), interleaved and packed in binding 0 (position at offset 0,
  colour at offset 8, stride 20): (0, −0.5) red, (0.5, 0.5) green,
  (−0.5, 0.5) blue. Its shader is `example/shaders/triangle.slang`, with entry points
  `vertexMain` and `fragmentMain`; its pipeline declares `frameGroupLayout()` at
  `BindingSlot::Frame`, taken from the renderer when the triangle is created, and its vertex
  shader rotates its clip position by the frame's rotation, compiled to `shaders/triangle.spv` beside the executable (into
  the APK's assets on Android). The pipeline culls nothing, so the winding has no effect.
- Each frame submits a render list holding one draw item: the triangle's pipeline and vertex
  buffer at binding 0, 3 vertices, in the stage `stage("Opaque")` returns. The renderer clears
  to black and draws it over the whole window. The list also holds the sprites below.
- At start-up, after the triangle, the example creates two 8 × 8 `R8G8B8A8Unorm` textures,
  generated in code, so it loads no image file: a checkerboard of 1-pixel white and grey
  (128, 128, 128) squares, and vertical stripes alternating opaque red and transparent (alpha 0)
  columns, each 1 pixel wide. Both use one sampler with `Nearest` filters and `Repeat`
  addressing.
- Each frame adds, after the triangle, sprites in the stage `stage("UI")` returns, in this
  order: S1, stripes, layer 1, at (64, 64), 192 × 192, uv (0, 0, 2, 2); S2, checkerboard,
  layer 0, at (32, 32), 128 × 128; S3, checkerboard, layer 0, at (480, 32), 128 × 128, tint
  (1, 1, 1, 0.5). The renderer having no UI stage is a start-up failure like a missing Opaque
  stage.
- The compiled shader is read with `SDL_LoadFile`, which on Android reads the APK's assets,
  before the example calls `SDL_Init`, so a missing shader is reported before anything else is
  created.
- The example prints nothing when all is well, and exits with status 0 when the window is
  closed. Any failure, at start-up or after it (starting SDL, fetching the window's handles,
  creating the renderer, the renderer having no Opaque or UI stage, creating the triangle or
  sprite resources, `onResumed` or `render` returning an error), is printed once to `stderr`;
  the example then shuts down in the order below and exits with status 1. `render` returning `Skipped` is not a failure.
  On Android a failure message is written with `SDL_LogError` (to logcat) in place of `stderr`.
- The frame loop passes every SDL event, polled or returned by `SDL_WaitEventTimeout`, to
  `SdlWindow::handleEvent`, then drains the window's `pollEvents` and forwards its `Resized`,
  `Suspended` and `Resumed` events to the device, and stops on `CloseRequested`, drawing no further frame. On `Resumed` it
  fetches fresh handles with `nativeWindow()` before calling `onResumed`, because handles from
  before a suspension are invalid.
  While `render` returns `Skipped`, it waits for events (`SDL_WaitEventTimeout`, 100 ms)
  instead of spinning.
- Beyond the ngen modules, the example links SDL3 only.
- Shutdown runs in reverse order of creation: every handle the example creates (the textures
  and sampler with the triangle's resources), and the renderer, are destroyed before the device,
  the device before the window, and the window before `SDL_Quit`.
- On Android the example is the shared library `libmain.so`, entered through SDL's `SDL_main`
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

### Example  (example/main.cpp, example/render.cpp)

Starts SDL, creates the window, device and renderer, loads the triangle and the sprites' textures,
runs the frame loop, and shuts down in reverse order.

**Acceptance:**
- Started with the compiled shader missing, the example prints an error naming
  `shaders/triangle.spv` and exits with status 1.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.
- `gradlew assembleDebug` in `example/android/` produces an APK holding
  `lib/arm64-v8a/libmain.so`, `lib/arm64-v8a/libVkLayer_khronos_validation.so` and
  `assets/shaders/triangle.spv`, with `minSdkVersion` 29 and a required
  `android.hardware.vulkan.version` `0x401000` feature in its manifest.

## Pending changes

### Separate examples  [ready]

**Blocked by:** none
**Milestone:** [Lit meshes (forward)](../README.md)

**Brief:** The one example that draws everything becomes two small executables, `example_triangle`
and `example_sprites`, over a static library `example_support` that holds what they share: SDL
start-up, the window, device and renderer, the frame loop with its event forwarding, failure
reporting, shader loading, and shutdown. Each executable supplies only its scene: the resources it
creates and what it adds to the render list each frame. A later example (the mesh) is a third
executable over the same library. The Android APK packages one of them, `example_triangle`.

**Changes:**
- **Replace** (Goal): "The example application is ngen's visual check: a window that draws a
  vertex-coloured triangle and textured sprites through ngen, and keeps drawing them as the window
  is resized, minimised and restored." with "The examples are ngen's visual checks: small
  executables, each a window that draws one scene through ngen and keeps drawing it as the window
  is resized, minimised and restored. `example_triangle` draws a vertex-coloured triangle and
  `example_sprites` textured sprites."
- **Replace** (Goal): the rest of the Goal with "Each is a composition root: it creates the SDL
  window, the Vulkan device and the renderer through `example_support`, and ties them to its scene.
  The code is `example/`: `support/` holds the shared library, `triangle/` and `sprites/` one
  executable each."
- **Replace** (Scope, In): "The window, device, triangle and sprite resources and frame loop of the
  example." with "The shared start-up, frame loop and shutdown, and each example's scene: the
  triangle's and the sprites' resources and draw items."
- **Add** (Constraints and key decisions): `example_support` is a static library. Its
  `example::Scene` is an abstract class with deleted copies and a virtual destructor:
  `std::expected<void, ngen::Error> create(rhi::Device&, renderer::Renderer&)` creates the scene's
  resources, `void draw(renderer::RenderList&) const` adds its draw items and sprites to a cleared
  list, and its destructor destroys what `create` made. `int example::run(Scene&)` runs one
  example: it starts SDL, creates the window, device and renderer, calls `create`, runs the frame
  loop, shuts down, and returns the exit status. Each executable's `main` makes its scene and
  returns `run(scene)`. The triangle and the sprites are the two concrete scenes.
- **Replace** (Constraints and key decisions): "The window is 640 × 480, resizable, titled "nGen -
  Vulkan Test"." with "Every example's window is 640 × 480, resizable, titled "nGen - Vulkan Test"."
- **Replace** (Constraints and key decisions): the triangle constraint's "Each frame submits a
  render list holding one draw item" and the sprite constraints' "At start-up, after the triangle,"
  and "Each frame adds, after the triangle, sprites" with the triangle example's list holding its
  one draw item, and the sprites example creating its two textures and sampler at start-up and
  adding its three sprites each frame. The sprites example's first presented frame clears to black
  as the renderer does for every frame.
- **Replace** (Constraints and key decisions): "The compiled shader is read with `SDL_LoadFile`, …
  before the example calls `SDL_Init`" with the triangle scene's shader being read by
  `example_triangle`'s `main` with `example_support`'s `loadShader` before it calls `run`, so a
  missing shader is still reported before SDL is started. `example_sprites` reads no file.
- **Replace** (Constraints and key decisions): "Beyond the ngen modules, the example links SDL3
  only." with "Beyond the ngen modules, the examples and `example_support` link SDL3 only."
- **Replace** (Constraints and key decisions): "On Android the example is the shared library
  `libmain.so`" with "On Android `example_triangle` is built as the shared library `libmain.so`"; the
  APK packages that example only, and `example_sprites` is not built for Android.
- **Replace** (Modules and interfaces): the `Example` module with three: `Example support
  (example/support/)` (start-up, frame loop, failure reporting, shader loading and shutdown, and
  the `Scene` interface), `Triangle example (example/triangle/)` and `Sprites example
  (example/sprites/)`, each opening with its responsibility.
- **Replace** (Example, Acceptance): "Started with the compiled shader missing, the example prints
  an error naming `shaders/triangle.spv` and exits with status 1." with the same of
  `example_triangle`; and "Run normally and closed, it exits with status 0 and prints nothing to
  `stdout` or `stderr`." with the same of each example.

**Read first:** `example/main.cpp`, `example/render.h`, `example/render.cpp`,
`example/CMakeLists.txt`, `example/tests/missing_shader.cmake`, `example/android/app/build.gradle`
(its CMake arguments and native target).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/support/ (`example_support`: `run`, `Scene`, `loadShader`, failure reporting) | create | code |
| example/triangle/, example/sprites/ (each a `main` and its scene) | create | code |
| example/main.cpp, example/render.h, example/render.cpp | remove (moved into the above) | code |
| example/CMakeLists.txt, example/tests/missing_shader.cmake | modify | config |
| example/android/app/build.gradle (the native target it builds) | modify | config |
| example/readme.md, CLAUDE.md (where they name the example's executable) | modify | config |

**Fixed:** the target names `example_support`, `example_triangle`, `example_sprites`; `Scene` and
`run` as above; every behaviour the body states of the triangle, the sprites, the frame loop,
failures and shutdown; the APK's contents and its `verifyDebugApk` check; each new source file
opens with `// Spec: example. Behaviour changes go through it.`
**Free:** the support library's internal split and helpers; how each scene stores its handles.
**Guardrails:** shaders are compiled and copied beside the executable that loads them
(`example_triangle`), and into the APK's assets on Android, as now.

**Done when:**
- *Agent-checkable:* every acceptance criterion above is covered by a test (the missing-shader
  test runs `example_triangle`) · the Windows build and tests pass, existing ones each checking what
  it checked · `gradlew assembleDebug` succeeds with `verifyDebugApk`.
- *Human check:* run `example_triangle` and `example_sprites` on Windows: each draws its scene
  as the single example did, and keeps drawing through resize, minimise and restore.

**Delegation:** Sonnet implementer, light review. A restructuring of the example only; nothing
else relies on it.

### Mesh example  [draft]

**Blocked by:** [Example application](example.md) › `Separate examples`, [Renderer](../graphics/renderer/renderer.md) › `Materials and forward lighting`
**Milestone:** [Lit meshes (forward)](../README.md)

**Brief:** A third executable, `example_mesh`, over `example_support`: a 3D mesh generated in code
(the examples load no files beyond their compiled shaders) rotates in front of a camera, drawn with
depth and lit by the forward path with one of ngen's shading models, with the sprites example's
sprites drawn over it in the UI stage. It is the milestone check.

**Changes:**
- **Add** (Constraints and key decisions, Modules and interfaces): to be written once `Renderer` ›
  `Meshes and cameras` and `Materials and forward lighting` are planned: the mesh (a cube or
  sphere, its vertex layout), the camera and its placement, the rotation per frame, the light and
  the material, and the module `Mesh example (example/mesh/)`.

**Done when:**
- *Agent-checkable:* the Windows build and tests pass, existing ones each checking what it checked
  · `example_mesh` run and closed exits with status 0 and prints nothing.
- *Human check:* the milestone check: run `example_mesh`: a rotating, lit 3D mesh draws with depth
  beside the sprites, through resize, minimise and restore, with no validation message.

**Delegation:** Sonnet implementer, light review. An example; nothing relies on it.

**Unanswered questions:**
- Waits on `Renderer` › `Meshes and cameras` and `Materials and forward lighting`, whose answers
  fix its interfaces; it adds none of its own.
