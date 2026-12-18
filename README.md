# ngen_core

Shared types for the ngen modules: `ngen::Error` (`<ngen/error.h>`) and `ngen::Handle` /
`ngen::HandlePool` (`<ngen/handle.h>`).

## Build and test

```
cmake --preset windows        # or: macos
cmake --build --preset windows
ctest --test-dir build/windows -C Debug --output-on-failure
```

## Using it from another module

```cmake
include(FetchContent)
FetchContent_Declare(ngen_core
    GIT_REPOSITORY <this repo's URL>
    GIT_TAG        <tag>
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(ngen_core)
target_link_libraries(my_module PUBLIC ngen::core)
```

Its tests are built only when it is the top-level project. To work on it beside a module, point
that module at a local checkout with `-DFETCHCONTENT_SOURCE_DIR_NGEN_CORE=<path>`.
