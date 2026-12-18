# Platform — Spec

> - **Template:** v1 · **ID:** platform
> - **Status:** built
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [ngen](../README.md) · Design: [renderer](../../design/renderer.md) · Technical: [renderer](../../technical/renderer.md) · Inputs: none

## Goal

`ngen_platform` gives the rest of ngen a window to present to without knowing how the window
was made. It reports the window's native handles and pixel size, and the events that change
them: resizes, suspend and resume (on mobile the surface goes away while suspended), and close
requests. It ships one implementation, built on SDL3, and a fake window for tests. It also
holds `ngen::Error`, the error type every ngen module returns.

## Scope

**In:**
- `ngen::Error`, the shared error value.
- The `Window` interface, the `NativeWindow` and `PixelSize` values, and `WindowEvent`.
- `SdlWindow`, the SDL3 implementation, for Windows, macOS, Android and iOS.
- `FakeWindow`, a scriptable implementation for tests.
- The project-wide build settings the first ngen modules need: C++23, the Visual Studio 2022
  preset, SDL3, and GoogleTest with CTest.

**Out (non-goals):**
- Input (keyboard, mouse, touch, controllers): games use SDL directly.
- Creating graphics surfaces (`VkSurfaceKHR` and the like): a graphics backend does that from
  the native handles.
- More than one window.

## Constraints and key decisions

- No graphics API type or header appears in `ngen_platform`'s public headers, because the same
  native handles must serve Vulkan and a future D3D12 backend.
- Functions that can fail return `std::expected<T, ngen::Error>`, marked `[[nodiscard]]`. ngen
  code throws no exceptions.
- `ngen_platform` prints nothing; failures are returned as errors.
- Every public type is in namespace `ngen::platform`, except `ngen::Error`.
- Public headers live under `ngen_platform/include/ngen/platform/` (and
  `ngen_platform/include/ngen/error.h`), and are included as `<ngen/platform/…>`.
- The CMake target is `ngen_platform`, with the alias `ngen::platform`.
- The whole project builds as C++23 (`CMAKE_CXX_STANDARD 23`, required, no extensions).
- The Windows configure preset uses the "Visual Studio 17 2022" generator, x64; the macOS preset
  uses Ninja, Debug. Both platforms are supported.
- SDL3 is found as an installed CMake package, or else fetched and built statically; an Android
  build always fetches it, because SDL checks at launch that its Java and native code are the
  same release. The fetch is pinned to `release-3.2.30`, with SDL's test library off.
- The Android build uses the NDK's toolchain, the Vulkan headers and `libvulkan` of the NDK's
  sysroot, and the host's `slangc`; it builds no test target.
- Tests use GoogleTest and GoogleMock, fetched with `FetchContent` (tag `v1.17.0`), registered
  with `gtest_discover_tests`, and run by `ctest`. A test target is built only when the CMake
  option `NGEN_BUILD_TESTS` is on (default ON), beside `NGEN_BUILD_EXAMPLE`. The test target is
  `ngen_platform_tests`.

## Modules and interfaces

### Error  (ngen_platform/include/ngen/error.h)

The value every ngen operation returns on failure: what kind of failure, and a message saying
what failed and why.

**Interface:**
- `enum class ngen::ErrorCode { InvalidArgument, Unsupported, OutOfMemory, NotFound, SurfaceLost, DeviceLost, Internal }`
- `struct ngen::Error { ErrorCode code; std::string message; }`
- `ngen::Error ngen::makeError(ErrorCode, std::string message)`

**Requirements:**
- `message` is never empty: `makeError` with an empty message gives "unspecified <Code> error".

### Window  (ngen_platform/include/ngen/platform/window.h)

The interface a graphics backend and a game use to present to a window and follow its changes.

**Interface:**
- `struct PixelSize { uint32_t width; uint32_t height; }`: the drawable size in pixels (not
  points); either may be 0 while minimised.
- `struct Win32Handles { void *hwnd; void *hinstance; }`, `struct AndroidHandles { void *nativeWindow; }`
  (an `ANativeWindow*`), `struct AppleHandles { void *metalLayer; }` (a `CAMetalLayer*`).
- `using NativeWindow = std::variant<Win32Handles, AndroidHandles, AppleHandles>`
- `struct WindowEvent { enum class Kind { Resized, Suspended, Resumed, CloseRequested } kind; PixelSize size; }`:
  `size` holds the new pixel size for `Resized` and `Resumed`, and `{0, 0}` otherwise.
- `PixelSize`, `Win32Handles`, `AndroidHandles`, `AppleHandles` and `WindowEvent` have a defaulted
  `operator==`, so tests can compare them.
- `class Window` (abstract):
  - `std::expected<NativeWindow, ngen::Error> nativeWindow() const`: the current native handles;
    an error with code `SurfaceLost` while suspended.
  - `PixelSize pixelSize() const`: the current drawable size.
  - `void pollEvents(std::vector<WindowEvent> &events)`: appends every event since the last
    call, in the order they happened, and returns at once when there are none.
  - `virtual ~Window()`
- `SdlWindow` and `FakeWindow` derive from `Window` directly, and nothing derives from them.

**Requirements:**
- After a `Suspended` event and until the next `Resumed`, `nativeWindow()` returns `SurfaceLost`,
  and the handles from before the suspension must be treated as invalid.
- After `Resumed`, `nativeWindow()` returns the handles valid from then on, which may differ from
  those before the suspension.
- A `Resized` event is delivered whenever the drawable size changes, including to and from 0.

### SdlWindow  (ngen_platform/include/ngen/platform/sdl_window.h)

The SDL3 implementation of `Window`. It owns the SDL window; SDL itself stays initialised by
the application.

**Interface:**
- `struct WindowDescription { std::string title; uint32_t width; uint32_t height; bool resizable = true; }`
- `static std::expected<std::unique_ptr<SdlWindow>, ngen::Error> SdlWindow::create(const WindowDescription&)`:
  creates the window; requires `SDL_Init(SDL_INIT_VIDEO)` to have succeeded.
- `SDL_Window *SdlWindow::sdlWindow() const`: the SDL window, for games that use SDL directly.
- `void SdlWindow::handleEvent(const SDL_Event&)`: the application passes every SDL event it
  polls; the window turns those about itself into `WindowEvent`s for `pollEvents`.
- `void SdlWindow::setSuspendHandler(std::function<void()> handler)`: the function called when the
  application is about to lose its native window; an empty function (the default) calls nothing.
  It is called only from the thread pumping SDL's events.
- `createWith(const WindowDescription&, AddEventWatch)`, a free function in the internal header
  `ngen_platform/source/sdl_window_internal.h` and a friend of `SdlWindow`, so it reaches the private
  constructor: `create` with the given function in place of `SDL_AddEventWatch`. `AddEventWatch` is a
  function pointer of `SDL_AddEventWatch`'s type. `create` is `createWith` given `SDL_AddEventWatch`.

**Requirements:**
- `create` with a width or height of 0, or an empty title, returns `InvalidArgument`.
- `create` returns `Internal` with SDL's error text when SDL fails to create the window.
- The window is created with the flag each platform needs for its native handle (on Apple, a
  Metal view; elsewhere none), and is high-pixel-density aware.
- Native handles come from the SDL3 window properties (`SDL_PROP_WINDOW_WIN32_HWND_POINTER` and
  `SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER`, `SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER`) and, on
  Apple, the `CAMetalLayer` of a Metal view made with `SDL_Metal_CreateView`. A missing Win32
  handle gives `Internal`, a missing Android window gives `SurfaceLost`, and any other platform
  gives `Unsupported`.
- SDL's `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` becomes `Resized`;
  `SDL_EVENT_WINDOW_MINIMIZED` becomes `Resized` with size `{0, 0}` (some backends, Windows among
  them, send no size change on minimise); `SDL_EVENT_WINDOW_RESTORED` becomes `Resized` with the
  current pixel size; `SDL_EVENT_WINDOW_CLOSE_REQUESTED` and `SDL_EVENT_QUIT` become `CloseRequested`.
  Window events for other windows are ignored.
- `create` adds an SDL event watch (`SDL_AddEventWatch`) for the window; destroying the window
  removes it. The watch takes `SDL_EVENT_WILL_ENTER_BACKGROUND` and
  `SDL_EVENT_DID_ENTER_FOREGROUND`, because SDL delivers them only to event watches, on the
  thread pumping SDL's events; `handleEvent` ignores both.
- When `SDL_AddEventWatch` fails, `create` returns `Internal` with SDL's error text, having
  destroyed the Metal view (if any) and the SDL window it made.
- On `SDL_EVENT_WILL_ENTER_BACKGROUND`, when not already suspended, the window marks itself
  suspended, queues `Suspended`, then calls the suspend handler, if one is set, before the watch
  returns, because on Android SDL blocks that thread once the watch returns. When already
  suspended it does nothing.
- On `SDL_EVENT_DID_ENTER_FOREGROUND`, when suspended, the window clears its suspension and
  queues `Resumed` with the pixel size at that moment; otherwise it does nothing.
- `pixelSize()` returns `{0, 0}` while `SDL_WINDOW_MINIMIZED` is set.
- Destroying the `SdlWindow` destroys its Metal view (if any) and its SDL window.

**Acceptance** (an event pushed with `SDL_PushEvent` reaches the watch before `SDL_PushEvent` returns):
- Pushing `SDL_EVENT_WILL_ENTER_BACKGROUND` calls a set handler once before the push returns;
  inside the handler `nativeWindow()` returns `SurfaceLost`; the next `pollEvents` delivers one
  `Suspended`. Pushing it a second time calls the handler no more and queues nothing.
- Pushing `SDL_EVENT_DID_ENTER_FOREGROUND` then makes `pollEvents` deliver one `Resumed` carrying
  `pixelSize()`, and `nativeWindow()` returns handles again.
- Passing either event to `handleEvent` queues nothing and calls no handler.
- Once the window is destroyed, pushing `SDL_EVENT_WILL_ENTER_BACKGROUND` calls no handler.
- With a registration function that fails (setting SDL's error and returning false), `createWith`
  returns `Internal` with SDL's error text, and no SDL window is left: `SDL_GetWindows` lists as many
  windows as before the call.

### FakeWindow  (ngen_platform/include/ngen/platform/fake_window.h)

A `Window` whose state and events a test sets directly.

**Interface:**
- `FakeWindow(NativeWindow handles, PixelSize size)`
- `void resize(PixelSize)`: sets the size and queues a `Resized` event.
- `void suspend()`: queues `Suspended`; `nativeWindow()` returns `SurfaceLost` until `resume`.
- `void resume(NativeWindow handles)`: sets the handles and queues `Resumed` with the current size.
- `void requestClose()`: queues `CloseRequested`.

**Acceptance:**
- A `FakeWindow` of size 800 × 600, after `resize({0, 0})` then `resize({1024, 768})`, delivers two
  `Resized` events in that order through one `pollEvents` call, and `pixelSize()` is 1024 × 768.
- After `suspend()`, `nativeWindow()` returns `SurfaceLost`; after `resume(h)`, it returns `h`, and
  `pollEvents` delivers `Suspended` then `Resumed` carrying the current size.
- A second `pollEvents` call with nothing new appends nothing.

## Pending changes

### SDL platform target  [ready]

**Blocked by:** none
**Milestone:** [A smoother example](../README.md)

**Brief:** `SdlWindow` moves out of `ngen_platform` into a target of its own, `ngen_platform_sdl`,
which links SDL3 publicly. `ngen_platform` then holds the error, the window interface and the fake
window, with no SDL3 dependency, and code that includes `sdl_window.h` gets SDL3 by linking
`ngen::platform_sdl`.

**Changes:**
- **Replace** (Goal): "It ships one implementation, built on SDL3, and a fake window for tests."
  with "It ships one implementation, built on SDL3 in a target of its own, and a fake window for
  tests."
- **Replace** (Constraints and key decisions): "Public headers live under
  `ngen_platform/include/ngen/platform/` (and `ngen_platform/include/ngen/error.h`), and are
  included as `<ngen/platform/…>`." with "Public headers live under
  `ngen_platform/include/ngen/platform/` (and `ngen_platform/include/ngen/error.h`), and the SDL
  target's under `ngen_platform/sdl/include/ngen/platform/`; all are included as
  `<ngen/platform/…>`."
- **Replace** (Constraints and key decisions): "The CMake target is `ngen_platform`, with the
  alias `ngen::platform`." with "The CMake target `ngen_platform` (alias `ngen::platform`) holds
  `Error`, `Window` and `FakeWindow` and links no SDL3. `SdlWindow` is in `ngen_platform_sdl`
  (alias `ngen::platform_sdl`), in `ngen_platform/sdl/`, which links `ngen::platform` and SDL3
  publicly, because its public header includes SDL's."
- **Replace** (Modules and interfaces › SdlWindow): the heading's path
  `ngen_platform/include/ngen/platform/sdl_window.h` with
  `ngen_platform/sdl/include/ngen/platform/sdl_window.h`, and the internal header
  `ngen_platform/source/sdl_window_internal.h` with `ngen_platform/sdl/source/sdl_window_internal.h`.
- **Add** (Constraints and key decisions): "Building `ngen_platform` alone compiles no SDL source
  and needs no SDL3 include path."
- **Add** (Constraints and key decisions): "Every target that creates an `SdlWindow` (the platform, RHI Vulkan and renderer tests, the
  examples) links `ngen::platform_sdl`."

**Read first:** `ngen_platform/CMakeLists.txt`, `ngen_platform/tests/CMakeLists.txt`,
`ngen_rhi_vulkan/tests/CMakeLists.txt`, `ngen_renderer/tests/CMakeLists.txt`,
`example/CMakeLists.txt`, `cmake/dependencies.cmake`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_platform/CMakeLists.txt | modify | config |
| ngen_platform/sdl/CMakeLists.txt | create | config |
| ngen_platform/include/ngen/platform/sdl_window.h → ngen_platform/sdl/include/ngen/platform/sdl_window.h | move | code |
| ngen_platform/source/sdl_window.cpp, sdl_window_internal.h → ngen_platform/sdl/source/ | move | code |
| ngen_platform/tests/CMakeLists.txt | modify | config |
| ngen_rhi_vulkan/tests/CMakeLists.txt, ngen_renderer/tests/CMakeLists.txt | modify | config |
| example/CMakeLists.txt `example_support` | modify | config |

**Fixed:** the target names and aliases above; `<ngen/platform/sdl_window.h>` stays the include
path; the moved files keep their `// Spec: platform.` pointer; `ngen_platform` links nothing
beyond the standard library; the Android build is unchanged in what it packages.
**Free:** whether `NGEN_SDL3_TARGET` stays a variable the tests use; the order of
`add_subdirectory` calls.
**Guardrails:** a target that includes `sdl_window.h` links `ngen::platform_sdl` and gets SDL3
through it; `example_support` links `ngen::platform_sdl` in place of both `ngen::platform` and
`${NGEN_SDL3_TARGET}` where it needs `SdlWindow`, and SDL3 still reaches it (it calls SDL
directly).

**Done when:**
- Agent-checkable: the Windows build and ctest pass, existing tests each checking what they
  checked · `ngen_platform`'s link libraries name no SDL target, and no file under
  `ngen_platform/source/` or `ngen_platform/include/` includes an SDL header (grep) ·
  `ngen_rhi_vulkan`'s link libraries name no SDL target · `gradlew assembleDebug` passes.
- Human check: none beyond the build; the examples still open and draw.

**Delegation:** Sonnet implementer, full review: build wiring shared by every module and the APK.

### Event pump helper  [ready]

**Blocked by:** [Platform](platform.md) › `SDL platform target`
**Milestone:** [A smoother example](../README.md)

**Brief:** a function in `ngen_platform_sdl` that runs an application's event loop for one
`SdlWindow`: it pumps SDL's events into the window, hands the window's events and then a frame to
the application, waits for events when told to, and, during a live resize, draws from an event
watch so the window keeps drawing while its edge is dragged. `SdlWindow` takes pixel size changes
from its own watch, so the size is known when that frame is drawn.

**Changes:**
- **Add** (Scope › In): "`runEventLoop`, the SDL event loop for one `SdlWindow`, in the SDL
  target."
- **Replace** (Modules and interfaces › SdlWindow › Requirements): "SDL's
  `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` becomes `Resized`;" with "SDL's
  `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` for this window becomes `Resized` from the window's event
  watch, before the event is queued, because during a live resize SDL raises it only inside the
  pump, which does not return until the drag ends; `handleEvent` ignores it;"
- **Replace** (Modules and interfaces › SdlWindow › Requirements): "The watch takes
  `SDL_EVENT_WILL_ENTER_BACKGROUND` and `SDL_EVENT_DID_ENTER_FOREGROUND`" with "The watch takes
  `SDL_EVENT_WILL_ENTER_BACKGROUND`, `SDL_EVENT_DID_ENTER_FOREGROUND` and
  `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`", and "`handleEvent` ignores both" with "`handleEvent`
  ignores all three".
- **Add** (Modules and interfaces › SdlWindow › Acceptance): "Pushing
  `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` for the window with 800 × 600 makes the next `pollEvents`
  deliver one `Resized` of 800 × 600, with no `handleEvent` call; passing that event to
  `handleEvent` queues nothing. Pushed for another window ID, it queues nothing."
- **Add** (Modules and interfaces), a module after SdlWindow:

  > ### Event loop  (ngen_platform/sdl/include/ngen/platform/event_loop.h)
  >
  > Runs one window's event loop: pumps SDL's events into the `SdlWindow`, hands its window events
  > and then a frame to the application, and keeps frames coming during a live resize. It owns
  > the loop's pumping and pacing; what a frame draws and what an event does belong to the
  > callbacks.
  >
  > **Interface:**
  > - `enum class FramePace { Continue, Wait }`
  > - `std::expected<void, ngen::Error> runEventLoop(SdlWindow&,
  >   const std::function<std::expected<bool, ngen::Error>(std::span<const WindowEvent>)>& onEvents,
  >   const std::function<std::expected<FramePace, ngen::Error>()>& onFrame)`, in namespace
  >   `ngen::platform`. `onEvents` returns false to stop the loop.
  >
  > **Requirements:**
  > - Each round of the loop: when the last frame's pace was `Wait`, it waits for one event with
  >   `SDL_WaitEventTimeout`, 100 ms, and passes it to `handleEvent`; it passes every event
  >   `SDL_PollEvent` returns to `handleEvent`; it calls `onEvents` with the events the window's
  >   `pollEvents` gives (an empty span when there are none); then, unless `onEvents` returned
  >   false or an error, it calls `onFrame` and keeps its pace.
  > - `onEvents` returning false ends the loop with success, calling `onFrame` no more. An error
  >   from either callback ends the loop and is returned, calling neither again.
  > - While it runs, `runEventLoop` has an SDL event watch of its own, added on entry and removed
  >   before it returns on every path. On `SDL_EVENT_WINDOW_EXPOSED` for its window, while the
  >   loop is inside `SDL_WaitEventTimeout` or `SDL_PollEvent` (not inside a callback), and while
  >   `nativeWindow()` returns handles, the watch runs one round's `onEvents` and `onFrame`, in
  >   that order and with the same rules; a stop or error it meets ends the loop once the pump
  >   returns, with no further callback. Its frame's pace becomes the loop's. It acts on every
  >   `EXPOSED`, whatever the event's `data1`.
  > - Callbacks are called only on the thread that called `runEventLoop`, never inside one
  >   another.
  >
  > **Acceptance:**
  > - With `onEvents` returning false on its first call, `onFrame` is never called and the loop
  >   returns success.
  > - With `onFrame` returning an error on its third call, the loop returns that error, having
  >   called `onEvents` three times and `onFrame` three times.
  > - An `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` for the window pushed from inside `onFrame` reaches
  >   the next `onEvents` as one `Resized` with its size.
  > - An `SDL_EVENT_WINDOW_EXPOSED` for the window pushed from inside a callback runs no extra
  >   callback.
  > - Once `runEventLoop` has returned, pushing `SDL_EVENT_WINDOW_EXPOSED` for the window calls
  >   neither callback.

**Read first:** `ngen_platform/sdl/source/sdl_window.cpp` (after the SDL platform target change),
`example/support/run.cpp` (the frame loop this generalises).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_platform/sdl/include/ngen/platform/event_loop.h | create | code |
| ngen_platform/sdl/source/event_loop.cpp | create | code |
| ngen_platform/sdl/source/sdl_window.cpp `handleEvent`, `handleLifecycleEvent` | modify | code |
| ngen_platform/sdl/CMakeLists.txt | modify | config |
| ngen_platform/tests/ (event loop and window tests) | create / modify | code |

**Fixed:** the interface above; `event_loop.h` and `event_loop.cpp` open with
`// Spec: platform. Behaviour changes go through it.`; the 100 ms wait; the watch acts on
`EXPOSED` only.
**Free:** private helpers; how the watch knows the loop is inside the pump; the tests.
**Guardrails:** the watch's round and the loop's round are the same code, so a frame drawn during
a drag sees exactly the events a normal round would. `MINIMIZED` and `RESTORED` stay in
`handleEvent`, because on Android SDL raises `MINIMIZED` to watches just before
`WILL_ENTER_BACKGROUND` and queuing it there would order a `Resized` to 0 ahead of `Suspended`.

**Done when:**
- Agent-checkable: every acceptance criterion above is covered by a test · the Windows build and
  ctest pass, existing tests each checking what they checked.
- Human check: covered by the example's `Frame loop through the event loop` change, which is
  the first user of this loop; the milestone check drags the example's window.

**Delegation:** Sonnet implementer, full review: event ordering inside SDL's pump, shared by every
application.
