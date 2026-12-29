# ngen_material_reload
Changes what a running game's materials draw when their Slang source is saved. `MaterialReloader` watches the files each
material is compiled from (the material, its helpers, its shading model and ngen's own modules), compiles a changed one in
process with Slang, and gives the result to the game's `MaterialStore`, whose handles stay the same. An edit that does not
compile, or that changes the parameter layout, is reported and the old look stays; a changed layout needs the game built
again.

It is for desktop development builds. A game ships without the Slang compiler by not linking this library, and Android and
iOS builds leave it out.

```cpp
#include "brick_layout.h" // ngen_compile_material's LAYOUT_HEADER, with LAYOUT_NAMESPACE brick_layout

auto reloader = ngen::renderer::MaterialReloader::create();
auto watched = reloader->watch(brick, brick_layout::kSource, brick_layout::kLayout);
// Before each frame:
for (const ngen::renderer::MaterialReload &reload : reloader->update(renderer.materials()))
{
    // reload.result holds the error of an edit that failed.
}
```

- **Building:** the CMake option `NGEN_BUILD_MATERIAL_RELOAD` (default ON, and OFF for Android and iOS). It needs the
  Slang library of the Vulkan SDK that `slangc` comes from, found through `VULKAN_SDK`.
- **Running:** on Windows, call `ngen_copy_slang_runtime(<target>)` for each program that links the library, which copies
  Slang's three DLLs beside it. Elsewhere the program finds Slang through its build's run path.
- **Paths:** a material's paths are UTF-8, as Slang takes them. A game built with MSVC whose folders have names outside
  ASCII compiles with `/utf-8`, so that the paths in its layout headers are too.
- **Spec:** [documents/specs/graphics/material_reload.md](../documents/specs/graphics/material_reload.md).
- **Target:** `ngen_material_reload` (alias `ngen::material_reload`). The public header is
  `include/ngen/renderer/material_reloader.h`.
- **Tests:** `ngen_material_reload_tests`, run with the root readme's `ctest` command.
