# ngen_core

Shared types for the ngen modules: `ngen::Error` (`<ngen/error.h>`) and `ngen::Handle` /
`ngen::HandlePool` (`<ngen/handle.h>`).

## Build and test

Run the [root readme's commands](../readme.md#building) from this folder.

## Using it

`core/` is a CMake project that needs no other module. The modules that need it add it themselves; a game that wants it
alone adds it with `add_subdirectory(ngen/core)` and links `ngen::core`.

Its tests (`ngen_core_tests`) are built when `NGEN_BUILD_TESTS` applies to it: by default when `core/` or ngen's root is
the project configured, and not when another module adds it.
