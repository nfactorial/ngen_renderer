# ngen_material_reload
Changes what a running game's materials draw when their Slang source is saved. It watches the files each material is
compiled from (the material, its helpers, its shading model and ngen's own modules), compiles a changed one in process with
Slang, and gives the result to the renderer's `MaterialStore`, whose handles stay the same. An edit that does not compile,
or that changes the parameter layout, is reported and the old look stays; a changed layout needs the game built again.

It is for desktop development builds. `ngen_use_material_reload` links it in every configuration but `Release` and
`MinSizeRel`, so a game ships without the Slang compiler, and Android and iOS builds leave it out.

```cmake
ngen_compile_material(brick.slang MODEL standard OUTPUT brick.spv
                      LAYOUT_HEADER brick_layout.h LAYOUT_NAMESPACE brick_layout)
ngen_use_material_reload(game)
```

```cpp
#include "brick_layout.h"

description.build = brick_layout::kBuild; // of each MaterialDescription
```

```cpp
#if defined(NGEN_MATERIAL_RELOAD) // defined where the library is linked
const auto enabled = ngen::renderer::enableMaterialReload(*renderer); // once; checked before the game goes on
#endif
```

Each `render` then first looks at the files, at most every 250 ms. A reload, or an edit that fails, is a message to the
sink `enableMaterialReload` was given, or to `stderr` (failures alone) without one.

- **Building:** the CMake option `NGEN_BUILD_MATERIAL_RELOAD` (default ON, and OFF for Android and iOS). It needs the
  Slang library of the Vulkan SDK that `slangc` comes from, found through `VULKAN_SDK`.
- **Running:** on Windows, Slang's three DLLs are copied beside each program, shared library or module given to
  `ngen_use_material_reload`. Elsewhere the program finds Slang through its build's run path. Give it a static library
  too when the game's reloading code is in one.
- **Paths:** a material's paths are UTF-8, as Slang takes them. A game built with MSVC whose folders have names outside
  ASCII compiles with `/utf-8`, so that the paths in its layout headers are too.
- **Spec:** [documents/specs/graphics/material_reload.md](../../documents/specs/graphics/material_reload.md).
- **Target:** `ngen_material_reload` (alias `ngen::material_reload`). The public header is
  `include/ngen/renderer/material_reloader.h`.
- **Tests:** `ngen_material_reload_tests`, run with the root readme's `ctest` command.
