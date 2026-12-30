# graphics
ngen's graphics module. It draws with the Vulkan graphics API, behind a small graphics-API-neutral interface (the RHI),
and needs [`core/`](../core/README.md) and [`platform/`](../platform/readme.md), which it adds itself.

# Libraries
- [`ngen_rhi`](rhi/readme.md): the RHI (`Device`, `CommandList`, handles and descriptions) and a `FakeDevice` for tests.
- [`ngen_rhi_vulkan`](rhi_vulkan/readme.md): the Vulkan implementation of the RHI, `VulkanDevice`.
- [`ngen_renderer`](renderer/readme.md): the renderer games draw through, with its render graph, materials and tone mapper.
- [`ngen_material_reload`](material_reload/readme.md): for desktop development builds, reloads a running game's
  materials when their Slang source is saved.
- [`examples`](examples/readme.md): applications that draw a vertex-coloured triangle, textured sprites, a lit die with
  glowing spots, a tile of each material blend mode, a grid of cubes that are instances of one material, glowing cubes
  with bloom and tone mapping, a die lit in real units, and a die drawn below the window's resolution and upscaled,
  through the above.

See [documents/design/renderer.md](documents/design/renderer.md) for the planned structure, and
[documents/specs/](documents/specs/README.md) for the specs.

# Dependencies
On top of the [root readme's](../readme.md#dependencies):
- **Vulkan SDK**, from [LunarG](https://vulkan.lunarg.com/sdk/home). The installer sets the `VULKAN_SDK` environment
  variable, which CMake uses to find Vulkan, the `slangc` shader compiler and the Slang library.

# Using it in a game
```cmake
add_subdirectory(ngen/graphics)
target_link_libraries(game PRIVATE ngen::platform_sdl ngen::rhi_vulkan ngen::renderer)
```

# Building and testing
Run the [root readme's commands](../readme.md#building) from this folder.

The examples (`example_triangle`, `example_sprites`, `example_mesh`, `example_materials`, `example_instances`,
`example_post_effects`, `example_photometric`, `example_upscaled`) are written to `build/windows/examples/Debug/`, or
to `build/windows/graphics/examples/Debug/` under the root when built from there; all but `example_sprites` have their
compiled shaders in a `shaders` folder beside them. Run those from that folder, as they load their shader by relative
path.

The tests include `example_missing_shader`, which runs `example_triangle` without its compiled shader and checks it
reports the missing file and exits with status 1, and the same for the materials of `example_mesh`,
`example_materials`, `example_instances`, `example_photometric` and `example_upscaled`, and for the material and the
shader of `example_post_effects`.

Besides the root readme's options, `NGEN_BUILD_MATERIAL_RELOAD` (default ON, and OFF for Android and iOS) builds
`ngen_material_reload`, which needs the Vulkan SDK's Slang library.

On macOS, Vulkan runs through MoltenVK: the instance and device enable the Vulkan portability extensions it requires.

# Reloading materials while a game runs
In a desktop development build, a running game can pick up edits to its materials: save a material's Slang source, or a
file it imports, and everything drawn with it changes within about a second. An edit that doesn't compile, or that
changes the material's parameter layout, is reported with its error and the old look stays. A changed layout needs the
game built again.

**To try it**, run an example from `build/windows/examples/Debug` in PowerShell and, while it runs, edit
`examples/mesh/mesh_material.slang`. The pipe shows the errors, as the examples open no console on Windows:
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
[`ngen_material_reload` readme](material_reload/readme.md) for the details.
