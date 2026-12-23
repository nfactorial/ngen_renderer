# Example application — Spec

> - **Template:** v1 · **ID:** example
> - **Status:** built
> - **Blocked by:** [Renderer](../graphics/renderer/renderer.md), [Materials](../graphics/renderer/material/material.md), [Material build](../graphics/renderer/material_build/material_build.md), [Material store](../graphics/renderer/material_store/material_store.md), [Forward lighting](../graphics/renderer/lighting/lighting.md), [RHI Vulkan backend](../graphics/rhi_vulkan/rhi_vulkan.md), [RHI](../graphics/rhi/rhi.md), [Platform](../platform/platform.md)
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
  - `void draw(renderer::RenderList&, platform::PixelSize size) const` adds its draw items and
    sprites to a cleared list, `size` being the window's `pixelSize()` when the frame is drawn;
  - `void destroy() noexcept` destroys what `create` made, including what a failed `create` had
    made before it failed, and does nothing after a missing `create` or when called again. `run` calls it before destroying the renderer and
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
  `ngen_compile_material` to `shaders/mesh.spv` beside the executable. Its `ParameterBlock` at set 2 holds
  32 bytes of values: `float4 albedoAlpha` (rgb albedo, a alpha) then `float4 roughnessMetalness` (x
  roughness, y metalness, zw 0), holding the *Tunables*' albedo with alpha 1, and their
  roughness and metalness. `evaluate` returns those values, a flat normal (0, 0, 1) and no
  emissive. The description takes the material defaults (`Opaque`, back culling,
  counter-clockwise, `depth` true) with those 32 bytes and no textures; the material is made
  and destroyed through the renderer's `materials()` store. The scene's `destroy` destroys the
  sprites scene, then the material, then the two buffers.
- The camera is set on the Opaque stage each frame. Its `view` is the translation (0, 0, −3)
  (elements 12, 13, 14), so it sits at (0, 0, 3) looking down −Z with +Y up. Its `projection`
  is a perspective of vertical field of view 60° (f = 1 / tan(30°)), near n = 0.1 and far
  F = 100, with aspect = width / height of the size `draw` is given (1 when either is 0):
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
  On Windows it is written to `stderr` and, when the process has no standard error handle
  (`GetStdHandle(STD_ERROR_HANDLE)` is null or `INVALID_HANDLE_VALUE`), also shown with
  `SDL_ShowSimpleMessageBox` (an error box titled "nGen - Vulkan Test", no parent window), which
  returns once the user dismisses it.
- The frame loop is `ngen::platform::runEventLoop` on the example's window: its events callback
  forwards `Resized` and `Resumed` events to the device, and its frame callback clears the list,
  has the scene draw into it, renders it and returns `Wait` for `frameStep`'s `Wait`, `Continue`
  for `Continue`, and the render error for `Fail`; `Suspended` reaches the device through the window's suspend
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
- Beyond the ngen modules (`ngen::platform_sdl` among them), the examples and `example_support`
  link SDL3 only, through `ngen::platform_sdl`.
- `example_support_tests`, built when `NGEN_BUILD_TESTS` is on, tests the frame step and the mesh's
  projection with GoogleTest, without SDL or a device.
- Shutdown runs in reverse order of creation: every handle the example creates (the
  textures and sampler, the triangle's resources, the cube's buffers and material), and the renderer, are destroyed before the device,
  the device before the window, and the window before `SDL_Quit`.
- On Android `example_triangle` is built as the shared library `libmain.so`, the only example the
  APK packages (`example_sprites` and `example_mesh` are not built for Android), entered through SDL's `SDL_main`
  (`SDL_MAIN_HANDLED` is defined only on platforms other than Android and Windows), and hosted by
  `org.ngen.example.ExampleActivity`, a subclass of SDL's `SDLActivity` whose `getLibraries()`
  returns only `main`, because SDL is linked statically into it. `main` is declared
  `int main(int argc, char *argv[])` on every platform, its arguments unused, because SDL's
  Android entry point is `SDL_main(int, char *[])`.
- On Windows every example is a `WIN32_EXECUTABLE`, entered through SDL's `SDL_main`, so it opens
  no console.
- The copy of each compiled shader beside the executable (or into `NGEN_ANDROID_ASSETS_DIR/shaders/`)
  is a build output that depends on the compiled `.spv` and is part of the example's build, so it
  is remade exactly when the `.spv` changes.
- The Gradle project is `example/android/`, built with its Gradle wrapper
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
- With the build folder's `generated/validationLayer` deleted, `gradlew assembleDebug` fetches the
  layer again and passes.
- On Windows, `example_triangle`'s executable has the Windows GUI subsystem (`dumpbin /headers`
  reports `2 subsystem (Windows GUI)`).

### Sprites example  (example/sprites/)

`example_sprites`: creates the two textures and the sampler and draws the three sprites.

**Acceptance:**
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.

### Mesh example  (example/mesh/)

`example_mesh`: loads the cube's material, creates the cube's buffers and material, and draws the
turning, lit cube with the sprites over it. The sprites' code stays in `example/sprites/` and is
compiled into `example_mesh` too.

**Requirements:**
- The cube's values are a C++ struct
  `MeshParameters { std::array<float, 4> albedoAlpha; std::array<float, 4> roughnessMetalness; }`,
  checked with `NGEN_CHECK_MATERIAL_SIZE` and `NGEN_CHECK_MATERIAL_FIELD` for both fields against
  the layout header `ngen_compile_material` writes for `mesh_material.slang`; the description's
  `parameters` are its bytes.

**Acceptance:**
- Started with the compiled material missing, `example_mesh` prints an error naming
  `shaders/mesh.spv` and exits with status 1, printing nothing to `stdout`.
- Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.
- The projection for a size of 1280 × 720 has element 0 equal to f / (16 / 9) and element 5 equal
  to −f, f = 1 / tan(30°); for a size of 0 × 480 element 0 is f.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| Turn speed ω | 0 – 3 rad/s | 0.6 | 0.6 |
| Albedo | each 0 – 1 | (0.8, 0.35, 0.2) | (0.8, 0.35, 0.2) |
| Roughness / metalness | 0 – 1 | 0.4 / 0 | 0.4 / 0 |
| Light intensity | 0 – 10 | 3 | 3 |

## Pending changes

### Materials example  [ready]

**Blocked by:** [Material store](../graphics/renderer/material_store/material_store.md) › `Material description state`, [RHI](../graphics/rhi/rhi.md) › `Pipeline cache`, [RHI Vulkan backend](../graphics/rhi_vulkan/rhi_vulkan.md) › `Draw-time pipeline report`
**Milestone:** [Material pipelines](../README.md)

**Brief:** `example_materials` shows every way a material can meet what is behind it: eight tiles in front
of a checkered wall, all made from one SPIR-V, on a device with 4 samples per pixel. It also saves the
device's pipeline cache when it closes and starts from it the next time.

**Changes:**
- **Replace** (Goal): "`example_mesh` a lit, turning cube with the sprites over it." with "`example_mesh` a
  lit, turning cube with the sprites over it, and `example_materials` a tile of each material blend mode."
- **Replace** (Goal): "`triangle/`, `sprites/` and `mesh/` one executable each." with "`triangle/`,
  `sprites/`, `mesh/` and `materials/` one executable each."
- **Replace** (Scope, Out): "- Any rendering feature beyond the triangle, the sprites and the lit cube." with
  "- Any rendering feature beyond the triangle, the sprites, the lit cube and the material tiles."
- **Replace** (Constraints): "`int example::run(Scene&, const renderer::RendererConfiguration& = {})` runs one example: it
  starts SDL, creates the window, the device and the renderer with that configuration," with
  "`struct RunOptions { renderer::RendererConfiguration renderer; uint32_t sampleCount = 1; std::string pipelineCacheFile; bool verbose = false; }`
  and `int example::run(Scene&, const RunOptions& = {})`, which runs one example: it starts SDL, creates the
  window, the device (with that sample count) and the renderer with that configuration,"
- **Replace** (Constraints): "The triangle, the sprites and the
  mesh are the three concrete scenes." with "The triangle, the sprites, the mesh and the materials are the
  four concrete scenes."
- **Add** (Constraints, after the item beginning "`example_support` is a static library"): "- With a
  `pipelineCacheFile`, `run` creates the device with the bytes of that file in SDL's preference folder
  (`SDL_GetPrefPath("ngen", "example")`), or none when it does not exist, and writes the device's
  `pipelineCacheData()` to it once the frame loop has ended without an error. A file that exists and cannot be read, or cannot
  be written, is a failure as any other. With `verbose`, the device's `Info` messages are written to
  `stderr` as `info: <message>`; its warnings and errors are written as the default sink writes them,
  either way."
- **Replace** (Constraints): "- The example prints nothing when all is well," with "- The example prints nothing
  when all is well (without `verbose`),"
- **Replace** (Constraints): "(`example_sprites` and `example_mesh` are not built for Android)" with
  "(`example_sprites`, `example_mesh` and `example_materials` are not built for Android)"
- **Add** (Modules and interfaces, after Mesh example): "### Materials example  (example/materials/)

  `example_materials`: eight tiles in front of a checkered wall, one for each material setting to compare,
  drawn from one quad and one SPIR-V.

  **Requirements:**
  - It runs with 4 samples per pixel, `pipelineCacheFile` `materials_pipelines.bin`, `verbose` when its one
    argument is `--verbose`, and `defaultStages()` with Opaque's and Transparent's `depth` set.
  - The material is `example/materials/tile_material.slang`, for the Standard model, built to
    `shaders/tile.spv` beside the executable. Its block is
    `TileParameters { float4 albedoAlpha; float4 roughnessMetalness; float4 pattern; }`, 48 bytes, matched by a
    C++ struct checked against its layout header with every macro that applies. With r the distance of `uv`
    from (0.5, 0.5): alpha is `albedoAlpha.a`, times `0.5 + 0.5 × cos(2π × pattern.x × r)` when `pattern.x` is
    above 0; albedo is `albedoAlpha.rgb`, times 0.25 on every other square of a `pattern.y` ×
    `pattern.y` checkerboard over `uv` when `pattern.y` is above 0. The normal is flat, with no emissive.
  - Every tile is a unit quad in the XY plane facing +Z (tangent +X), in the materials' vertex layout with 6
    `Uint16` indices, drawn with a uniform scale of 1.1. The camera, set on the Opaque and Transparent
    stages, looks down −Z from (0, 0, 4) with `example_mesh`'s projection. Columns are at x = −2.1, −0.7, 0.7 and
    2.1, and rows at y = 0.75 and −0.75, at z = 0.
  - The wall is the same quad scaled to 7.2 × 5.4 at z = −0.5: `Opaque`, albedo (0.7, 0.7, 0.7), `pattern.y` 18.
  - The tiles, left to right, top row first. Those marked T are in the Transparent stage, the rest in Opaque:

    | Tile | Blend and state | Albedo, alpha | `pattern.x` | Turns |
    |---|---|---|---|---|
    | 1 | `Masked` | (0.2, 0.7, 0.3), 1 | 6 | about Z |
    | 2 | `Masked`, `alphaToCoverage` | (0.2, 0.7, 0.3), 1 | 6 | about Z |
    | 3 | `Opaque` | (0.2, 0.4, 0.9), 0.4 | 0 | no |
    | 4 T | `Premultiplied` | (0.2, 0.4, 0.9), 0.4 | 0 | no |
    | 5 T | `Additive` | (0.5, 0.2, 0.1), 1 | 0 | no |
    | 6 T | `Multiply` | (1, 0.5, 0.2), 1 | 0 | no |
    | 7 | `Opaque`, `CullMode::None` | (0.9, 0.6, 0.1), 1 | 0 | about Y |
    | 8 | `Opaque`, `CullMode::Back` | (0.9, 0.6, 0.1), 1 | 0 | about Y |

  - Every tile has the *Tunables*' tile roughness and metalness 0, and the wall roughness 1. The list's ambient
    colour is (0.3, 0.3, 0.3), and one directional light of direction (−0.3, −0.5, −1) and the *Tunables*'
    tile light intensity lights everything.

  **Acceptance:**
  - Started with the compiled material missing, `example_materials` prints an error naming `shaders/tile.spv`
    and exits with status 1, printing nothing to `stdout`.
  - Run normally and closed, it exits with status 0 and prints nothing to `stdout` or `stderr`.
  - Run and closed twice with `--verbose`, the second run prints
    `info: pipeline cache: starting from <n> bytes`, `<n>` being the size of `materials_pipelines.bin`."

**Read first:** `example/mesh/` (the scene to follow), `example/support/run.cpp`, `example/CMakeLists.txt`,
`example/tests/missing_shader.cmake`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `example/materials/main.cpp`, `materials.h`, `materials.cpp`, `tile_material.slang` | create | code |
| `example/support/scene.h`, `run.cpp` `example::run`, `RunOptions` | modify | code |
| `example/mesh/main.cpp`, `mesh.h`, `mesh.cpp` (the options; shared matrix helpers) | modify | code |
| `example/CMakeLists.txt` | modify | config |
| `example/readme.md` (the new target; it leaves out `example_mesh` too) | modify | code |

**Fixed:** the executable's, file and option names; each new source file opens with
`// Spec: example. Behaviour changes go through it.`; the look of the other examples.
**Free:** where matrix helpers shared with `example_mesh` live, the scene's structure, and the tests.
**Guardrails:**
- The cache is read before the device is created, and written after the device is idle and before it is
  destroyed.
- Transparent tiles don't overlap, so their order in the list has no effect.

**Tunables (added to the spec's table):**

| Knob | Range | Default |
|---|---|---|
| Tile turn about Z (tiles 1, 2) | 0 – 1 rad/s | 0.1 |
| Tile turn about Y (tiles 7, 8) | 0 – 3 rad/s | 0.8 |
| Tile roughness | 0 – 1 | 0.3 |
| Tile light intensity | 0 – 10 | 2.5 |

**Done when:**
- *Agent-checkable:* the missing-material criterion is covered by a test, as `example_mesh`'s is · the
  other examples still build and their tests pass · CLAUDE.md's checks pass for the machine in use, and the
  Android APK builds, existing tests each checking what they checked.
- *Human check:* run `example_materials --verbose` from its build folder, with `stderr` shown or sent to a
  file.
  - Tiles 1 and 2 show green rings with the wall visible between them; tile 1's edges are jagged and tile
    2's smooth.
  - Tile 3 is solid blue, and tile 4 the same blue with the wall showing through.
  - Tile 5 brightens the wall, and tile 6 tints it orange without lightening it.
  - Tile 7 is visible and lit from both sides as it turns; tile 8 vanishes while its back faces you.
  - Close it and run it again: the second run prints that it starts from the saved cache.

**Delegation:** Sonnet implementer, full review: the scene is fully stated and follows `example_mesh`;
the look is settled by tweaks at the human check.
