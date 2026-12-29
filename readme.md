# nGen Renderer
Rendering library for nGen game engine.

nGen uses the Vulkan graphics API for cross-platform rendering, behind a small graphics-API-neutral
interface (the RHI).

# Modules
- [`ngen_platform`](ngen_platform/readme.md): the `Window` interface, its SDL3 implementation `SdlWindow` and a `FakeWindow` for tests.
- [`ngen_rhi`](ngen_rhi/readme.md): the RHI (`Device`, `CommandList`, handles and descriptions) and a `FakeDevice` for tests.
- [`ngen_rhi_vulkan`](ngen_rhi_vulkan/readme.md): the Vulkan implementation of the RHI, `VulkanDevice`.
- [`ngen_renderer`](ngen_renderer/readme.md): the renderer games draw through, with its render graph, materials and tone mapper.
- [`ngen_material_reload`](ngen_material_reload/readme.md): for desktop development builds, reloads a running game's
  materials when their Slang source is saved.
- [`example`](example/readme.md): applications that draw a vertex-coloured triangle, textured sprites, a lit die with
  glowing spots, a tile of each material blend mode, a grid of cubes that are instances of one material, glowing cubes
  with bloom and tone mapping, and a die lit in real units, through the above.

See [documents/design/renderer.md](documents/design/renderer.md) for the planned structure.

# Dependencies
- **CMake 3.24 or later.**
- **Vulkan SDK** from [LunarG](https://vulkan.lunarg.com/sdk/home). The installer sets the `VULKAN_SDK`
  environment variable, which CMake uses to find Vulkan, the `slangc` shader compiler and the Slang library.
- **SDL3.** If CMake can find an installed SDL3 (through its CMake package, e.g. by adding the install
  folder to `CMAKE_PREFIX_PATH`), that is used. Otherwise SDL3 is downloaded and built automatically.

# Building
```
cmake --preset windows        # or: cmake --preset macos
cmake --build --preset windows
```
The examples (`example_triangle`, `example_sprites`, `example_mesh`, `example_materials`, `example_instances`,
`example_post_effects`, `example_photometric`) are written to `build/windows/example/Debug/`; all but `example_sprites` have their compiled
shaders in a `shaders` folder beside them. Run those
from that folder, as they load their shader by relative path.

# Running the tests
```
ctest --test-dir build/windows -C Debug --output-on-failure     # macOS: ctest --test-dir build/macos
```
This includes `example_missing_shader`, which runs `example_triangle` without its compiled shader and checks it
reports the missing file and exits with status 1, and the same for the materials of `example_mesh`,
`example_materials`, `example_instances` and `example_photometric`, and for the material and the shader of
`example_post_effects`.

Options (pass with `-D<option>=ON|OFF`):
- `NGEN_BUILD_EXAMPLE` (default ON): the example applications.
- `NGEN_BUILD_MATERIAL_RELOAD` (default ON, and OFF for Android and iOS): `ngen_material_reload`, which needs the Vulkan
  SDK's Slang library.

macOS support through MoltenVK has not been tested yet. The instance and device enable the Vulkan
portability extensions MoltenVK requires, but the build has only been run on Windows.

# Development
This project is planned and built with [Claude Code](https://claude.com/claude-code) and the
[nfx-workflow](https://github.com/nfactorial/nfx-workflow) plugin. The design, technical
documents and specs live under [documents/](documents/), and each module's code names the spec it
was built from.
