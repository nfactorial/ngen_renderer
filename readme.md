# ngen
Infrastructure for smaller games, as a set of modules a game can use alone or together.

# Modules
Each module is a folder with a CMake project of its own, which holds its libraries:

- [`core/`](core/README.md): the error value and handle types the other modules share.
- [`platform/`](platform/readme.md): the window interface, its SDL3 implementation and a fake window for tests. It
  needs `core/`.
- [`audio/`](audio/README.md): music and sound effects: the output device, mixer, buses and streaming. It needs `core/`.
- [`graphics/`](graphics/readme.md): rendering with Vulkan, behind a graphics-API-neutral interface, with the renderer games
  draw through, material reloading and the examples. It needs `core/` and `platform/`.

# Dependencies
- **CMake 3.24 or later.**
- **SDL3**, for `platform/`. If CMake can find an installed SDL3 (through its CMake package, e.g. by adding the install
  folder to `CMAKE_PREFIX_PATH`), that is used. Otherwise SDL3 is downloaded and built automatically.
- **miniaudio**, for `audio/`, downloaded automatically.
- **Vulkan SDK**, for `graphics/`: see [its readme](graphics/readme.md#dependencies).

# Using ngen in a game
Every module works from a clone of this repository. Add the folder of the module you want, which adds the modules it
needs, and link its libraries:
```cmake
add_subdirectory(ngen/graphics)     # or ngen/platform, for the window alone
add_subdirectory(ngen/audio)        # for sound; it needs neither of the above
target_link_libraries(game PRIVATE ngen::platform_sdl ngen::rhi_vulkan ngen::renderer ngen::audio)
```
For the whole engine, add the root instead, with `add_subdirectory(ngen)`. ngen's tests and examples are not built unless
the game turns them on. A module that is already in the build is not added again, so the order matters only for the
tests: with `NGEN_BUILD_TESTS` on, a module that another module added first, because it needs it, gets no tests. To get
them, add that module yourself first.

# Building
From the root, for the whole engine, or from `core/`, `platform/`, `audio/` or `graphics/`, for that module and what it needs.
Each builds in its own `build` folder.
```
cmake --preset windows        # or: cmake --preset macos
cmake --build --preset windows
```

# Running the tests
```
ctest --test-dir build/windows -C Debug --output-on-failure     # macOS: ctest --test-dir build/macos
```
Run it from the folder that was built. The root's runs every module's tests; a module's runs its own, and not those of
the modules it needs.

Options (pass with `-D<option>=ON|OFF`):
- `NGEN_BUILD_TESTS` (default ON, and OFF in a game that adds ngen): the tests.
- `NGEN_BUILD_EXAMPLES` (default ON, and OFF in a game that adds ngen): the example applications.
- `NGEN_BUILD_GRAPHICS` (default ON; the root's only): `graphics/`, and `platform/`, which it needs.
- `NGEN_BUILD_AUDIO` (default ON; the root's only): `audio/`. `core/` is always added.

Each module's readme gives the options that are its own.

macOS support has not been tested yet: the build has only been run on Windows.

# Development
This project is planned and built with [Claude Code](https://claude.com/claude-code) and the
[nfx-workflow](https://github.com/nfactorial/nfx-workflow) plugin. Each module's design, technical documents and specs
live in its own `documents/` folder, the build's spec and an index of the modules' in
[documents/specs/](documents/specs/README.md), and each module's code names the spec it was built from.
