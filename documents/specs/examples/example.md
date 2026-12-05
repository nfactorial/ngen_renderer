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
  shader rotates its clip position by the frame's rotation, compiled to `shaders/triangle.spv` beside the executable as
  the build does today. The pipeline culls nothing, so the winding has no effect.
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
- The compiled shader is read before SDL is started, so a missing shader is reported before
  anything else is created.
- The example prints nothing when all is well, and exits with status 0 when the window is
  closed. Any failure, at start-up or after it (starting SDL, fetching the window's handles,
  creating the renderer, the renderer having no Opaque or UI stage, creating the triangle or
  sprite resources, `onResumed` or `render` returning an error), is printed once to `stderr`;
  the example then shuts down in the order below and exits with status 1. `render` returning `Skipped` is not a failure.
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

## Modules and interfaces

### Example  (example/main.cpp, example/render.cpp)

Starts SDL, creates the window, device and renderer, loads the triangle and the sprites' textures,
runs the frame loop, and shuts down in reverse order.

**Acceptance:**
- Started with the compiled shader missing, the example prints an error naming
  `shaders/triangle.spv` and exits with status 1.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

## Pending changes

### Android packaging  [ready]

**Blocked by:** [Renderer](../graphics/renderer/renderer.md), [Platform](../platform/platform.md)
**Milestone:** [Android triangle](../README.md)

**Brief:** The example builds as an Android APK for arm64 phones: a Gradle project drives the
NDK's CMake build of the whole project, SDL's Java activity hosts it, the compiled shader ships
in the APK's assets, and the Khronos validation layer ships in its native libraries so the
example runs with validation on as it does on desktop. The window is not locked to an
orientation. CLAUDE.md gains the Android setup and checks.

**Changes:**
- **Add** (Constraints and key decisions): on Android the example is the shared library
  `libmain.so`, entered through SDL's `SDL_main` (`SDL_MAIN_HANDLED` is defined on the other
  platforms only), and hosted by `org.ngen.example.ExampleActivity`, a subclass of SDL's
  `SDLActivity` whose `getLibraries()` returns only `main`, because SDL is linked statically into
  it. `main` is declared `int main(int argc, char *argv[])` on every platform, its arguments
  unused, because SDL's Android entry point is `SDL_main(int, char *[])`.
- **Add** (Constraints and key decisions): the Gradle project is `example/android/`, built with
  its Gradle wrapper (`gradlew assembleDebug`). It pins NDK `30.0.16248370`, CMake `4.1.2`,
  `compileSdk` and `targetSdk` 37, `minSdk` 29 (the first Android release that requires Vulkan
  1.1 on 64-bit devices), and the ABI `arm64-v8a` only. Its native build is the repository's root `CMakeLists.txt`
  with `NGEN_BUILD_TESTS` off. The application ID is `org.ngen.example`, its label "nGen
  Example". The manifest requires `android.hardware.vulkan.version` `0x401000` (Vulkan 1.1), so
  the APK is offered only to devices that can run it. The SDK is found through `local.properties` (`sdk.dir`) or `ANDROID_HOME`, and neither
  is committed.
- **Add** (Constraints and key decisions): SDL's Java sources (`org.libsdl.app`) are copied into
  `example/android/` from SDL `release-3.2.30`, the tag the native build fetches, unmodified.
- **Replace** (Platform › Constraints and key decisions), "SDL3 is found as an installed CMake
  package, or else fetched and built statically." with "SDL3 is found as an installed CMake
  package, or else fetched and built statically; an Android build always fetches it, because
  SDL checks at launch that its Java and native code are the same release."
- **Add** (Constraints and key decisions): the activity takes every orientation the sensor
  reports (`android:screenOrientation="fullSensor"`), and declares the `configChanges` SDL's own
  Android project declares, so a rotation resizes the window rather than recreating the
  activity.
- **Add** (Constraints and key decisions): the APK's assets hold `shaders/triangle.spv`, compiled
  by the native build's shader rule on the host. The debug APK's `lib/arm64-v8a/` holds
  `libVkLayer_khronos_validation.so` from the Android binaries of the Vulkan-ValidationLayers
  GitHub release `vulkan-sdk-1.4.363.0`, downloaded and checked against a pinned SHA-256 by the
  build, never committed.
- **Replace** (Constraints and key decisions), "The compiled shader is read before SDL is started,"
  with "The compiled shader is read with `SDL_LoadFile`, which on Android reads the APK's assets,
  before the example calls `SDL_Init`,"
- **Add** (Constraints and key decisions): on Android a failure message is written with
  `SDL_LogError` (to logcat) in place of `stderr`.
- **Add** (Platform › Constraints and key decisions): the Android build uses the NDK's toolchain,
  the Vulkan headers and `libvulkan` of the NDK's sysroot, and the host's `slangc`; it builds no
  test target.
- **Add** (Example, Acceptance): `gradlew assembleDebug` in `example/android/` produces an APK
  holding `lib/arm64-v8a/libmain.so`, `lib/arm64-v8a/libVkLayer_khronos_validation.so` and
  `assets/shaders/triangle.spv`, with `minSdkVersion` 29 and a required `android.hardware.vulkan.version` `0x401000` feature in
  its manifest.

**Read first:** `example/CMakeLists.txt`, `example/main.cpp`, `example/render.cpp` (`loadShader`),
`cmake/dependencies.cmake`, `cmake/shaders.cmake`, the root `CMakeLists.txt`, and SDL's
`android-project/` at `release-3.2.30` (its manifest and `SDLActivity.getLibraries`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/android/ (Gradle wrapper, settings, app module, manifest, `ExampleActivity`, SDL Java sources) | create | code, config |
| example/CMakeLists.txt | modify | config |
| example/main.cpp, example/render.cpp `loadShader` | modify | code |
| CMakeLists.txt, cmake/dependencies.cmake, cmake/shaders.cmake | modify | config |
| CLAUDE.md (an *Android* part of *Checks before a commit*, and the setup: Android Studio with the pinned NDK and CMake, `sdk.dir`, and `adb install -r` of the debug APK) | modify | config |
| .gitignore (Gradle and native build output, `local.properties`) | modify | config |

**Fixed:** the paths, IDs, versions and names above; the Windows and macOS builds behave as
they do now.
**Free:** the Android Gradle plugin and Gradle versions (the newest stable that support
`compileSdk` 37, pinned); how the layer is downloaded; how the shader reaches the assets.
**Guardrails:** on Android, `find_package(Vulkan)` resolves to the NDK's sysroot, never the
desktop Vulkan SDK's libraries, while `slangc` comes from the desktop SDK on the host.

**Done when:**
- *Agent-checkable:* the APK acceptance above · the Windows build and tests pass, existing ones
  each checking what it checked · `git ls-files` lists no `.so`, `local.properties` or build
  output.
- *Human check:* `adb install -r` the debug APK on your phone and start it: the triangle and the
  sprites draw, upright, in the orientation you start it in, and `adb logcat` shows no
  validation message. Rotation and backgrounding are the next change's and the milestone
  check's.

**Delegation:** Sonnet implementer, full review. Build plumbing across CMake and Gradle that
the desktop builds share.
