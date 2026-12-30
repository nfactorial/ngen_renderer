# graphics

The RHI, its Vulkan backend, the renderer, material reload and the examples. The root `CLAUDE.md` holds the rules every
module shares; this file adds what is this module's alone. Its specs are in `documents/specs/`.

macOS runs Vulkan through MoltenVK, drawing into the `CAMetalLayer` from SDL's Metal view; it has been verified on a Mac
(Apple Silicon) with the LunarG SDK.

## Checks before a commit

Run from this folder (`graphics/`); it builds in its own `build/`.

**Windows** (PowerShell):

```
cmake --preset windows
cmake --build --preset windows
ctest --test-dir build/windows -C Debug --output-on-failure
cmake --build --preset windows-allocation
ctest --test-dir build/windows -C RelWithDebInfo -L allocation --output-on-failure
```

The last two check that a warmed-up frame of the instances, mesh and post effects scenes makes no more heap allocations
than its limit. They need an optimised build, because MSVC's Debug containers allocate for themselves.

**macOS:**

```
cmake --preset macos
cmake --build --preset macos
ctest --test-dir build/macos --output-on-failure
```

**Android** (the example APK; builds on Windows and macOS, and needs no test run):

```
cd examples/android
./gradlew assembleDebug        # gradlew.bat on Windows
```

`assembleDebug` is finalized by `verifyDebugApk`, which fails the build unless the APK holds `libmain.so`, the validation
layer and `shaders/triangle.spv`, and its manifest has `minSdkVersion` 29 and the required Vulkan 1.1 feature.

Setup, once per machine: install Android Studio (or the command-line SDK) with the SDK platform 37, NDK
`30.0.16248370` and CMake `4.1.2`, and a JDK that has `jlink` (Android Studio's bundled JDK does). Point Gradle at
the SDK with `sdk.dir=<path>` in `examples/android/local.properties` or the `ANDROID_HOME` environment variable;
neither is committed. The build needs the Vulkan SDK on the host too, for `slangc` (`VULKAN_SDK`), and downloads
the Khronos validation layer once. The APK is `examples/android/app/build/outputs/apk/debug/app-debug.apk`;
install it on a connected phone with `adb install -r` of that path, and read validation messages with `adb logcat`.

## Allocation

- A normal frame allocates nothing on the heap: once the first frames have grown the storage, drawing the same amount
  again makes no allocation in the renderer, the RHI or its backend. Creating resources, resizing and failing may
  allocate.
- Storage a frame needs is kept by its owner and reused (`clear()`, not a new container). GPU buffers and bind groups
  that a frame needs are kept for each frame in flight, not created and destroyed.
- Text for an error is built only once the error has happened.
- `example_allocation_tests` counts the allocations of a warmed-up frame of three examples, and its limits are 0.

## Tests

Tests that need a real device are labelled `gpu`. A test that uses a device also asserts that no warning or error reaches
the message sink.

## Code health

`/nfx:health` runs with `--exclude '*/org/libsdl/*'`: those Java files in the Android example are SDL's own, kept
unmodified.
