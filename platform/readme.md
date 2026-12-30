# ngen_platform
The window layer: the `Window` interface a graphics backend presents to, its SDL3 implementation
`SdlWindow`, and a `FakeWindow` for tests. It needs [`core/`](../core/), for `ngen::Error`, and adds it itself.

- **Spec:** [documents/specs/platform.md](documents/specs/platform.md), the module's definition.
- **Targets:** `ngen_platform` (alias `ngen::platform`) holds `Window` and `FakeWindow`, links `ngen::core` and
  no SDL3; its public headers are in `include/ngen/platform/`. `ngen_platform_sdl` (alias
  `ngen::platform_sdl`), in `sdl/`, holds `SdlWindow` and links SDL3 publicly; link it to include `sdl_window.h`.
- **Using it alone:** `platform/` is a CMake project. A game adds it with `add_subdirectory(ngen/platform)` and links
  `ngen::platform` or `ngen::platform_sdl`; it needs CMake 3.24 and no Vulkan SDK. An installed SDL3 is used when CMake
  can find it, and otherwise SDL3 is downloaded and built. To build and test it, run the root readme's commands from
  this folder. A game that adds [`graphics/`](../graphics/) or the root has it already.
- **Tests:** `ngen_platform_tests`, run with the root readme's `ctest` command, from this folder or the root. A game that
  adds the module builds them only with `NGEN_BUILD_TESTS` on, and gets none when it added
  `graphics/` first.
