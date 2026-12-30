# nGen Renderer
Rendering library for nGen game engine.

nGen uses the Vulkan graphics API for cross-platform rendering, behind a small graphics-API-neutral
interface (the RHI).

# Modules
Each module is a folder with a CMake project of its own, which holds its libraries. `platform/` holds the first library
below, and `graphics/`, which needs `platform/`, the others and the examples.

- [`ngen_platform`](platform/readme.md): the `Window` interface, its SDL3 implementation `SdlWindow` and a `FakeWindow` for tests.
- [`ngen_rhi`](graphics/rhi/readme.md): the RHI (`Device`, `CommandList`, handles and descriptions) and a `FakeDevice` for tests.
- [`ngen_rhi_vulkan`](graphics/rhi_vulkan/readme.md): the Vulkan implementation of the RHI, `VulkanDevice`.
- [`ngen_renderer`](graphics/renderer/readme.md): the renderer games draw through, with its render graph, materials and tone mapper.
- [`ngen_material_reload`](graphics/material_reload/readme.md): for desktop development builds, reloads a running game's
  materials when their Slang source is saved.
- [`graphics/examples`](graphics/examples/readme.md): applications that draw a vertex-coloured triangle, textured sprites, a lit die with
  glowing spots, a tile of each material blend mode, a grid of cubes that are instances of one material, glowing cubes
  with bloom and tone mapping, a die lit in real units, and a die drawn below the window's resolution and upscaled,
  through the above.

See [documents/design/renderer.md](documents/design/renderer.md) for the planned structure.

# Dependencies
- **CMake 3.24 or later.**
- **Vulkan SDK**, for `graphics/`, from [LunarG](https://vulkan.lunarg.com/sdk/home). The installer sets the `VULKAN_SDK`
  environment variable, which CMake uses to find Vulkan, the `slangc` shader compiler and the Slang library.
- **SDL3**, for `platform/`. If CMake can find an installed SDL3 (through its CMake package, e.g. by adding the install
  folder to `CMAKE_PREFIX_PATH`), that is used. Otherwise SDL3 is downloaded and built automatically.

# Using ngen in a game
Every module works from a clone of this repository. Add the folder of the module you want, which adds the modules it
needs, and link its libraries:
```cmake
add_subdirectory(ngen/graphics)     # or ngen/platform, for the window alone
target_link_libraries(game PRIVATE ngen::platform_sdl ngen::rhi_vulkan ngen::renderer)
```
For the whole engine, add the root instead, with `add_subdirectory(ngen)`. ngen's tests and examples are not built unless
the game turns them on. A module that is already in the build is not added again, so the order matters only for the
tests: with `NGEN_BUILD_TESTS` on, a game that adds `ngen/graphics` before `ngen/platform` or the root gets no platform
tests, and one that adds `ngen/platform` first gets them.

# Building
From the root, for the whole engine, or from `platform/` or `graphics/`, for that module and what it needs. Each builds
in its own `build` folder.
```
cmake --preset windows        # or: cmake --preset macos
cmake --build --preset windows
```
The examples (`example_triangle`, `example_sprites`, `example_mesh`, `example_materials`, `example_instances`,
`example_post_effects`, `example_photometric`, `example_upscaled`) are written to `build/windows/graphics/examples/Debug/`, or
to `graphics/build/windows/examples/Debug/` when built from `graphics/`; all but `example_sprites` have their compiled
shaders in a `shaders` folder beside them. Run those from that folder, as they load their shader by relative path.

# Running the tests
```
ctest --test-dir build/windows -C Debug --output-on-failure     # macOS: ctest --test-dir build/macos
```
Run it from the folder that was built. The root's runs every module's tests; a module's runs its own, and not those of
the modules it needs.

The tests include `example_missing_shader`, which runs `example_triangle` without its compiled shader and checks it
reports the missing file and exits with status 1, and the same for the materials of `example_mesh`,
`example_materials`, `example_instances`, `example_photometric` and `example_upscaled`, and for the material and the
shader of `example_post_effects`.

Options (pass with `-D<option>=ON|OFF`):
- `NGEN_BUILD_TESTS` (default ON, and OFF in a game that adds ngen): the tests.
- `NGEN_BUILD_EXAMPLES` (default ON, and OFF in a game that adds ngen): the example applications.
- `NGEN_BUILD_GRAPHICS` (default ON; the root's only): `graphics/`, and `platform/`, which it needs.
- `NGEN_BUILD_MATERIAL_RELOAD` (default ON, and OFF for Android and iOS): `ngen_material_reload`, which needs the Vulkan
  SDK's Slang library.

macOS support through MoltenVK has not been tested yet. The instance and device enable the Vulkan
portability extensions MoltenVK requires, but the build has only been run on Windows.

# Reloading materials while a game runs
In a desktop development build, a running game can pick up edits to its materials: save a material's Slang source, or a
file it imports, and everything drawn with it changes within about a second. An edit that doesn't compile, or that
changes the material's parameter layout, is reported with its error and the old look stays. A changed layout needs the
game built again.

**To try it**, run an example from `build/windows/graphics/examples/Debug` in PowerShell and, while it runs, edit
`graphics/examples/mesh/mesh_material.slang`. The pipe shows the errors, as the examples open no console on Windows:
```
./example_mesh 2>&1 | Out-Host
```

**To use it in a game:**
1. In CMake, have the material's build write its layout header, and give the game the reloader:
   ```cmake
   ngen_compile_material(brick.slang MODEL standard OUTPUT brick.spv
                         LAYOUT_HEADER brick_layout.h LAYOUT_NAMESPACE brick_layout)
   ngen_use_material_reload(game)
   ```
2. Say what each material was built from in the `MaterialDescription` you create it with:
   ```cpp
   #include "brick_layout.h"

   description.build = brick_layout::kBuild;
   ```
3. Turn reloading on, once, for the game's renderer:
   ```cpp
   #if defined(NGEN_MATERIAL_RELOAD)
   #include <ngen/renderer/material_reloader.h>
   #endif

   #if defined(NGEN_MATERIAL_RELOAD)
   if (const auto enabled = ngen::renderer::enableMaterialReload(*renderer); !enabled)
   {
       // enabled.error() says why the Slang compiler did not start. The game runs on without reloading.
   }
   #endif
   ```

Every `render` then looks for saved files, and reports an edit that fails on `stderr`, or to the message sink given as
`enableMaterialReload`'s second argument.

`ngen_use_material_reload` links the library, defines `NGEN_MATERIAL_RELOAD` and, on Windows, copies Slang's DLLs beside
the game, in every configuration but `Release` and `MinSizeRel`. So a shipped game leaves out the Slang compiler, and
Android and iOS builds do in every configuration. See the
[`ngen_material_reload` readme](graphics/material_reload/readme.md) for the details.

# Development
This project is planned and built with [Claude Code](https://claude.com/claude-code) and the
[nfx-workflow](https://github.com/nfactorial/nfx-workflow) plugin. The design, technical
documents and specs live under [documents/](documents/), and each module's code names the spec it
was built from.
