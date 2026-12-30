# Platform — Spec

> - **Template:** v1 · **ID:** platform
> - **Status:** built
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [ngen](../../../documents/specs/README.md) · Design: [renderer](../../../graphics/documents/design/renderer.md) · Technical: [renderer](../../../graphics/documents/technical/renderer.md) · Inputs: none

## Goal

`ngen_platform` gives the rest of ngen a window to present to without knowing how the window
was made. It reports the window's native handles and pixel size, and the events that change
them: resizes, suspend and resume (on mobile the surface goes away while suspended), and close
requests. It ships one implementation, built on SDL3 in a target of its own, and a fake window for
tests. It also holds `ngen::Error`, the error type every ngen module returns.

## Scope

**In:**
- `ngen::Error`, the shared error value.
- The `Window` interface, the `NativeWindow` and `PixelSize` values, and `WindowEvent`.
- `SdlWindow`, the SDL3 implementation, for Windows, macOS, Android and iOS.
- `runEventLoop`, the SDL event loop for one `SdlWindow`, in the SDL target.
- `FakeWindow`, a scriptable implementation for tests.
- Finding or fetching SDL3.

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
- Every public type is in namespace `ngen::platform`, except `ngen::Error` and
  `ngen::ErrorCode`.
- Public headers live under `platform/include/ngen/platform/` (and
  `platform/include/ngen/error.h`), and the SDL target's under
  `platform/sdl/include/ngen/platform/`; all are included as `<ngen/platform/…>`,
  except `error.h`, included as `<ngen/error.h>`.
- The CMake target `ngen_platform` (alias `ngen::platform`) holds `Error`, `Window` and `FakeWindow`
  and links no SDL3. `SdlWindow` and `runEventLoop` are in `ngen_platform_sdl` (alias
  `ngen::platform_sdl`), in `platform/sdl/`, which links `ngen::platform` and SDL3 publicly,
  because its public header includes SDL's.
- Building `ngen_platform` alone compiles no SDL source and needs no SDL3 include path.
- Every target that creates an `SdlWindow` (the platform, RHI Vulkan and renderer tests, the
  examples) links `ngen::platform_sdl`.
- SDL3 is found as an installed CMake package, or else fetched and built statically; an Android
  build always fetches it, because SDL checks at launch that its Java and native code are the
  same release. The fetch is pinned to `release-3.2.30`, with SDL's test library off.
- The test target is `ngen_platform_tests`.

## Modules and interfaces

### Error  (platform/include/ngen/error.h)

The value every ngen operation returns on failure: what kind of failure, and a message saying
what failed and why.

**Interface:**
- `enum class ngen::ErrorCode { InvalidArgument, Unsupported, OutOfMemory, NotFound, SurfaceLost, DeviceLost, Internal }`
- `struct ngen::Error { ErrorCode code; std::string message; }`
- `ngen::Error ngen::makeError(ErrorCode, std::string message)`

**Requirements:**
- `message` is never empty: `makeError` with an empty message gives "unspecified <Code> error".

### Window  (platform/include/ngen/platform/window.h)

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

### SdlWindow  (platform/sdl/include/ngen/platform/sdl_window.h)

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
  The handler is called on the thread pumping SDL's events, and `setSuspendHandler` itself is called
  only from that thread.
- `createWith(const WindowDescription&, AddEventWatch)`, a free function in the internal header
  `platform/sdl/source/sdl_window_internal.h` and a friend of `SdlWindow`, so it reaches the private
  constructor: `create` with the given function in place of `SDL_AddEventWatch`. `AddEventWatch` is a
  function pointer of `SDL_AddEventWatch`'s type. `create` is `createWith` given `SDL_AddEventWatch`.

**Requirements:**
- `create` with a width or height of 0, or an empty title, returns `InvalidArgument`.
- `create` returns `Internal` with SDL's error text when SDL fails to create the window or,
  on Apple, its Metal view, leaving no window behind.
- The window is created with the flag each platform needs for its native handle (on Apple, a
  Metal view; elsewhere none), and is high-pixel-density aware.
- Native handles come from the SDL3 window properties (`SDL_PROP_WINDOW_WIN32_HWND_POINTER` and
  `SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER`, `SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER`) and, on
  Apple, the `CAMetalLayer` of a Metal view made with `SDL_Metal_CreateView`. A missing Win32
  window handle gives `Internal`, a missing Metal layer gives `Internal` with SDL's error text, a missing Android window gives `SurfaceLost`, and any other platform
  gives `Unsupported`.
- SDL's `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` for this window becomes `Resized` from the window's
  event watch, before the event is queued, because during a live resize SDL raises it only inside the
  pump, which does not return until the drag ends; `handleEvent` ignores it;
  `SDL_EVENT_WINDOW_MINIMIZED` becomes `Resized` with size `{0, 0}` (some backends, Windows among
  them, send no size change on minimise); `SDL_EVENT_WINDOW_RESTORED` becomes `Resized` with the
  current pixel size; `SDL_EVENT_WINDOW_CLOSE_REQUESTED` and `SDL_EVENT_QUIT` become `CloseRequested`.
  Window events for other windows are ignored.
- `create` adds an SDL event watch (`SDL_AddEventWatch`) for the window; destroying the window
  removes it. The watch takes `SDL_EVENT_WILL_ENTER_BACKGROUND`,
  `SDL_EVENT_DID_ENTER_FOREGROUND` and `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`; SDL delivers the first
  two only to event watches, on the thread pumping SDL's events; `handleEvent` ignores all three.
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
- Pushing `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` for the window with 800 × 600 makes the next
  `pollEvents` deliver one `Resized` of 800 × 600, with no `handleEvent` call; passing that event to
  `handleEvent` queues nothing. Pushed for another window ID, it queues nothing.
- Once the window is destroyed, pushing `SDL_EVENT_WILL_ENTER_BACKGROUND` calls no handler.
- With a registration function that fails (setting SDL's error and returning false), `createWith`
  returns `Internal` with SDL's error text, and no SDL window is left: `SDL_GetWindows` lists as many
  windows as before the call.

### Event loop  (platform/sdl/include/ngen/platform/event_loop.h)

Runs one window's event loop: pumps SDL's events into the `SdlWindow`, hands its window events
and then a frame to the application, and keeps frames coming during a live resize. It owns
the loop's pumping and pacing; what a frame draws and what an event does belong to the
callbacks.

**Interface:**
- `enum class FramePace { Continue, Wait }`
- `std::expected<void, ngen::Error> runEventLoop(SdlWindow&,
  const std::function<std::expected<bool, ngen::Error>(std::span<const WindowEvent>)>& onEvents,
  const std::function<std::expected<FramePace, ngen::Error>()>& onFrame)`, in namespace
  `ngen::platform`. `onEvents` returns false to stop the loop.

**Requirements:**
- Each round of the loop: when the last frame's pace was `Wait`, it waits for one event with
  `SDL_WaitEventTimeout`, 100 ms, and passes it to `handleEvent`; it passes every event
  `SDL_PollEvent` returns to `handleEvent`; it calls `onEvents` with the events the window's
  `pollEvents` gives (an empty span when there are none); then, unless `onEvents` returned
  false or an error, it calls `onFrame` and keeps its pace.
- `onEvents` returning false ends the loop with success, calling `onFrame` no more. An error
  from either callback ends the loop and is returned, calling neither again.
- While it runs, `runEventLoop` has an SDL event watch of its own, added on entry and removed
  before it returns on every path. When `SDL_AddEventWatch` fails, it returns `Internal` with
  SDL's error text, calling neither callback. On `SDL_EVENT_WINDOW_EXPOSED` for its window, raised
  on the thread that called `runEventLoop` while the loop is inside `SDL_WaitEventTimeout` or
  `SDL_PollEvent` (not inside a callback), and while `nativeWindow()` returns handles, the watch
  runs one round's `onEvents` and `onFrame`, in that order and with the same rules; a stop or
  error it meets ends the loop once the pump returns, with no further callback. Its frame's pace
  becomes the loop's. It acts on every `EXPOSED`, whatever the event's `data1`, and ignores
  events pushed from other threads.
- Callbacks are called only on the thread that called `runEventLoop`, never inside one
  another.

**Acceptance:**
- With `onEvents` returning false on its first call, `onFrame` is never called and the loop
  returns success.
- With `onFrame` returning an error on its third call, the loop returns that error, having
  called `onEvents` three times and `onFrame` three times.
- An `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` for the window pushed from inside `onFrame` reaches
  the next `onEvents` as one `Resized` with its size.
- An `SDL_EVENT_WINDOW_EXPOSED` for the window pushed from inside a callback runs no extra
  callback.
- Once `runEventLoop` has returned, pushing `SDL_EVENT_WINDOW_EXPOSED` for the window calls
  neither callback.

### FakeWindow  (platform/include/ngen/platform/fake_window.h)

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

### Core in the repository  (in [Build](../../../documents/specs/build.md))

## Not yet planned

- iOS build (change to `platform` and `example`): the example on iOS through MoltenVK.
- One `invalid` helper (change to `platform`): the eight identical `invalid(std::string)` helpers in `ngen_rhi`, `ngen_renderer` and `ngen_rhi_vulkan` become one function beside `makeError`; decided keep by the answerer for Render to texture item 4.F1.
- Build folders for CLion and the command line (change to `platform`): the Windows configure preset and a CLion preset that uses CLion's own CMake get a build folder each, because both configure `build/windows` and two configures failed while SDL3 was being cloned again; that switching between the two CMakes causes the clone is not confirmed; decided keep by the answerer for Tone mapper item 2.F2.
