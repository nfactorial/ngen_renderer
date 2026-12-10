# Example application — Spec

> - **Template:** v1 · **ID:** example
> - **Status:** built
> - **Blocked by:** [Renderer](../graphics/renderer/renderer.md), [RHI Vulkan backend](../graphics/rhi_vulkan.md), [RHI](../graphics/rhi.md), [Platform](../platform/platform.md)
> - **Background (not needed to build):** Feature: [ngen](../README.md) · Design: [renderer](../../design/renderer.md) · Technical: none · Inputs: none

## Goal

The examples are ngen's visual checks: small executables, each a window that draws one scene
through ngen and keeps drawing it as the window is resized, minimised and restored.
`example_triangle` draws a vertex-coloured triangle and `example_sprites` textured sprites.
Each is a composition root: it creates the SDL window, the Vulkan device and the renderer through
`example_support`, and ties them to its scene. The code is `example/`: `support/` holds the shared
library, `triangle/` and `sprites/` one executable each.

## Scope

**In:**
- The shared start-up, frame loop and shutdown, and each example's scene: the triangle's and the
  sprites' resources and draw items.
- Forwarding the window's events to the device.

**Out (non-goals):**
- Input beyond closing the window.
- Any rendering feature beyond the triangle and the sprites. Loading images from files.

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

  `int example::run(Scene&)` runs one example: it starts SDL, creates the window, device and
  renderer, calls `create`, runs the frame loop, shuts down, and returns the exit status. Each
  executable's `main` makes its scene and returns `run(scene)`. The triangle and the sprites are
  the two concrete scenes.
- The example uses `ngen::platform::SdlWindow`, `ngen::rhi::vulkan::VulkanDevice` with
  validation on, and `ngen::renderer::Renderer` with the default configuration. It creates its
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
- The triangle's compiled shader is read by `example_triangle`'s `main` with `example_support`'s
  `loadShader` (`SDL_LoadFile`, which on Android reads the APK's assets) before it calls `run`,
  so a missing shader is reported before SDL is started. `example_sprites` reads no file.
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
- Beyond the ngen modules, the examples and `example_support` link SDL3 only.
- Shutdown runs in reverse order of creation: every handle the example creates (the textures
  and sampler with the triangle's resources), and the renderer, are destroyed before the device,
  the device before the window, and the window before `SDL_Quit`.
- On Android `example_triangle` is built as the shared library `libmain.so`, the only example the
  APK packages (`example_sprites` is not built for Android), entered through SDL's `SDL_main`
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

## Pending changes

### Mesh example  [ready]

**Blocked by:** [Renderer](../graphics/renderer/renderer.md), [Materials](../graphics/renderer/material/material.md), [Forward lighting](../graphics/renderer/lighting/lighting.md)
**Milestone:** [Lit meshes (forward)](../README.md)

**Brief:** A third executable, `example_mesh`, over `example_support`: a cube generated in code
turns in front of a fixed camera. It is drawn with depth in the Opaque stage with a Standard
material and lit by one directional light, with the sprites example's three sprites drawn over it
in the UI stage. `example::run` takes the renderer's configuration, so this example can give its
Opaque stage depth. It is the milestone check.

**Changes:**
- **Replace** (Goal): "`example_triangle` draws a vertex-coloured triangle and `example_sprites`
  textured sprites." with "`example_triangle` draws a vertex-coloured triangle, `example_sprites`
  textured sprites, and `example_mesh` a lit, turning cube with the sprites over it."; and
  "`triangle/` and `sprites/` one executable each" with "`triangle/`, `sprites/` and `mesh/` one
  executable each".
- **Replace** (Scope, Out): "Any rendering feature beyond the triangle and the sprites." with
  "Any rendering feature beyond the triangle, the sprites and the lit cube."
- **Replace** (Constraints and key decisions): "`int example::run(Scene&)` runs one example: it
  starts SDL, creates the window, device and renderer," with
  "`int example::run(Scene&, const renderer::RendererConfiguration& = {})` runs one example: it
  starts SDL, creates the window, the device and the renderer with that configuration,"; and "The
  triangle and the sprites are the two concrete scenes." with "The triangle, the sprites and the
  mesh are the three concrete scenes."
- **Replace** (Constraints and key decisions): "and `ngen::renderer::Renderer` with the default
  configuration." with "and `ngen::renderer::Renderer`, with the default configuration except
  where an example below says otherwise."
- **Add** (Constraints and key decisions), after the sprites' per-frame bullet:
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
    roughness, y metalness, zw 0). `evaluate` returns those values, a flat normal (0, 0, 1) and
    no emissive. The description takes the material defaults (`Opaque`, back culling,
    counter-clockwise, `depth` true) with those 32 bytes and no textures; the material is made
    and destroyed through the renderer's `materials()` store.
  - The camera is set on the Opaque stage each frame. Its `view` is the translation (0, 0, −3)
    (elements 12, 13, 14), so it sits at (0, 0, 3) looking down −Z with +Y up. Its `projection`
    is a perspective of vertical field of view 60° (f = 1 / tan(30°)), near n = 0.1 and far
    F = 100, with aspect = width / height of `swapChainWindowSize()` (1 when either is 0):
    element 0 is f / aspect, 5 is −f, 10 is n / (F − n), 11 is −1, 14 is n·F / (F − n), and the
    rest 0. A point at view depth −n then has depth 1 and one at −F depth 0, and +Y is up on
    screen.
  - The mesh item's `world` is Rx(0.5 rad) × Ry(ω·t): a turn about Y at ω rad/s under a fixed
    tilt about X, t being the seconds since the scene was created, read from `SDL_GetTicksNS`
    when the frame is drawn. Its `lights` names light 0 alone.
  - Each frame the list's ambient colour is (0.05, 0.05, 0.05), and its one light is a
    `DirectionalLight` of direction (−0.4, −1, −0.6), colour (1, 1, 1) and intensity 3.
  - The cube's material is read by `example_mesh`'s `main` with `loadShader` before it calls
    `run`, as the triangle's shader is.
- **Replace** (Constraints and key decisions): "creating the triangle or sprite resources," with
  "creating the triangle, sprite or cube resources or the cube's material,".
- **Replace** (Constraints and key decisions): "every handle the example creates (the textures
  and sampler with the triangle's resources)," with "every handle the example creates (the
  textures and sampler, the triangle's resources, the cube's buffers and material),".
- **Replace** (Constraints and key decisions): "(`example_sprites` is not built for Android)"
  with "(`example_sprites` and `example_mesh` are not built for Android)".
- **Add** (Modules and interfaces), after *Sprites example*: a module *Mesh example
  (example/mesh/)*, "`example_mesh`: loads the cube's material, creates the cube's buffers and
  material, and draws the turning, lit cube with the sprites over it.", with acceptance:
  - Started with the compiled material missing, `example_mesh` prints an error naming
    `shaders/mesh.spv` and exits with status 1, printing nothing to `stdout`.
  - Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

**Read first:** [Renderer](../graphics/renderer/renderer.md),
[Materials](../graphics/renderer/material/material.md) and
[Forward lighting](../graphics/renderer/lighting/lighting.md), as maps to
`ngen_renderer/include/ngen/renderer/` and `cmake/materials.cmake`; `example/sprites/` and
`example/triangle/` for a scene's shape.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| example/support/scene.h `example::run`, example/support/run.cpp | modify | code |
| example/mesh/main.cpp, mesh.h, mesh.cpp | create | code |
| example/mesh/mesh_material.slang | create | code |
| example/CMakeLists.txt | modify | config |
| example/tests/ (the missing-material test) | create or modify | config |

**Fixed:** `run`'s new signature, its configuration defaulting to `{}`, so `example_triangle` and
`example_sprites` keep the default configuration and are otherwise unchanged. Each new source
file opens with `// Spec: example. Behaviour changes go through it.` The cube, camera, light and
material values above.
**Free:** how the cube's vertices are generated; how the material's SPIR-V reaches the
executable's `shaders/` folder (a helper beside `example_add_shader`, or a call of its own); how
the missing-material test is written (a script of its own, or `missing_shader.cmake` taking the
example and the file name).
**Guardrails:** the mesh scene holds the sprites scene as a member and forwards to it; the
sprites' code stays in `example/sprites/` and is compiled into `example_mesh` too. The −f at
projection element 5 is what puts +Y up in Vulkan's y-down clip space, and the cube's winding is
correct only together with it.

**Tunables:**

| Knob | Range | Default |
|---|---|---|
| Turn speed ω | 0 – 3 rad/s | 0.6 |
| Albedo | each 0 – 1 | (0.8, 0.35, 0.2) |
| Roughness / metalness | 0 – 1 | 0.4 / 0 |
| Light intensity | 0 – 10 | 3 |

Settled by tweaks at the human check (`L-tweak`).

**Done when:**
- *Agent-checkable:* the Windows build and tests pass, existing ones each checking what it checked
  · a ctest runs `example_mesh` from a folder with no `shaders/mesh.spv` and checks that it names
  the file on `stderr`, prints nothing to `stdout` and exits with status 1 · `example_mesh` run
  and closed exits with status 0 and prints nothing.
- *Human check:* the milestone check: run `example_mesh`. A turning cube, lit from the upper left
  with its faces shaded differently and no face showing through another, draws under the three
  sprites, through resize, minimise and restore, with no validation message.

**Delegation:** Sonnet implementer, light review. An example; nothing relies on it.
