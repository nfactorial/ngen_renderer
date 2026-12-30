# ngen_audio

Music and sound effects for ngen games, on Windows, macOS, Android and iOS.

## Build and test

Run the [root readme's commands](../readme.md#building) from this folder. CMake fetches miniaudio, and GoogleTest for
the tests. Tests labelled `device` play through the system's output; a machine without one can leave them out with
`ctest -LE device`.

The example plays looping music and, on space, a sound effect:

```
build/windows/Debug/first_sounds <music.ogg> <effect.wav>     # macOS: build/macos/first_sounds
```

## Using it

`audio/` is a CMake project that needs `core/`, which it adds itself, and neither `platform/` nor `graphics/`. A game
that wants it alone adds it with `add_subdirectory(ngen/audio)` and links `ngen::audio`.
