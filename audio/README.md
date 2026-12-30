# ngen_audio

Music and sound effects for ngen games, on Windows, macOS, Android and iOS.

## Build and test

Clone and configure; dependencies (ngen_core, GoogleTest) are fetched by CMake.

```
cmake --preset windows        # or: macos
cmake --build --preset windows
ctest --test-dir build/windows -C Debug --output-on-failure
```
