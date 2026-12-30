# ngen_platform
The window layer: the `Window` interface a graphics backend presents to, its SDL3 implementation
`SdlWindow`, a `FakeWindow` for tests, and `ngen::Error`.

- **Spec:** [documents/specs/platform/platform.md](../documents/specs/platform/platform.md), the module's definition.
- **Targets:** `ngen_platform` (alias `ngen::platform`) holds `Error`, `Window` and `FakeWindow` and links no SDL3;
  its public headers are in `include/ngen/platform/` and `include/ngen/error.h`. `ngen_platform_sdl` (alias
  `ngen::platform_sdl`), in `sdl/`, holds `SdlWindow` and links SDL3 publicly; link it to include `sdl_window.h`.
- **Tests:** `ngen_platform_tests`, run with the root readme's `ctest` command.
