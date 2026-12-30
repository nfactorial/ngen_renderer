# Android example — Spec

> - **Template:** v1 · **ID:** example-android
> - **Status:** built
> - **Blocked by:** [Example application](examples/example.md), [Triangle example](examples/triangle/triangle.md)
> - **Background (not needed to build):** Feature: [ngen](README.md) · Design: [renderer](../design/renderer.md) · Technical: none · Inputs: none

## Goal

The Android example is the Gradle project that builds the [triangle example](examples/triangle/triangle.md)
for Android and packages it, with its shader and, in debug builds, the Khronos validation layer, as
an APK hosted by SDL's activity.

## Scope

**In:** the Gradle project, its manifest and activity, fetching the validation layer, and the check of
the debug APK.

**Out (non-goals):** packaging any other example; ABIs other than `arm64-v8a`; a launcher icon.

## Constraints and key decisions

- `example_triangle` is built as the shared library `libmain.so`, the only example the APK packages,
  hosted by `org.ngen.example.ExampleActivity`, a subclass of SDL's `SDLActivity` whose `getLibraries()`
  returns only `main`, because SDL is linked statically into it.
- The Gradle project is `graphics/examples/android/`, built with its Gradle wrapper
  (`gradlew assembleDebug`). It pins NDK `30.0.16248370`, CMake `4.1.2`, `compileSdk` and
  `targetSdk` 37, `minSdk` 29 (the first Android release that requires Vulkan 1.1 on 64-bit
  devices), and the ABI `arm64-v8a` only. Its native build is the repository's root
  `CMakeLists.txt` with `NGEN_BUILD_TESTS` off and the static C++ runtime (`c++_static`). The
  application ID is `org.ngen.example`, its label "nGen Example", with no launcher icon. The
  manifest requires `android.hardware.vulkan.version` `0x401000` (Vulkan 1.1), so the APK is
  offered only to devices that can run it. The SDK is found through `local.properties`
  (`sdk.dir`) or `ANDROID_HOME`, and neither is committed. `assembleDebug` is finalized by a
  check of the debug APK against the acceptance below, which fails the build on a mismatch; the
  check takes the APK and the merged manifest from the debug variant's artifacts
  (`SingleArtifact.APK`, `SingleArtifact.MERGED_MANIFEST`), registered in
  `androidComponents.onVariants` for the debug build type.
- The validation layer is fetched by a typed task, `fetchValidationLayer`, whose output folder is
  added to the debug variant's native libraries with `variant.sources.jniLibs.addGeneratedSourceDirectory`,
  in `androidComponents.onVariants`, so packaging the debug libraries waits for it through that
  output. The output folder is the task's declared output, so deleting it runs the task again; the
  downloaded archive is a cache, not an input of the task. Each variant's asset merge waits for
  its own native build (`Debug` for debug, `RelWithDebInfo` for release), wired per variant in
  `onVariants`, because the native build writes the shaders into the assets folder and the Variant
  API exposes no native-build output. The release variant does not package the layer.
- SDL's Java sources (`org.libsdl.app`) are copied into `graphics/examples/android/` from SDL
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

### Android project  (graphics/examples/android/)

The Gradle project: builds the native library, packages it with its assets and validation layer, and
checks the debug APK.

**Acceptance:**
- `gradlew assembleDebug` in `graphics/examples/android/` produces an APK holding
  `lib/arm64-v8a/libmain.so`, `lib/arm64-v8a/libVkLayer_khronos_validation.so` and
  `assets/shaders/triangle.spv`, with `minSdkVersion` 29 and a required
  `android.hardware.vulkan.version` `0x401000` feature in its manifest.
- With the build folder's `generated/validationLayer` deleted, `gradlew assembleDebug` fetches the
  layer again and passes.

## Pending changes

### Modules as projects  (in [Build](build.md))
