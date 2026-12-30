# audio

Music and sound effects: the output device, the mixer, sound banks and streaming. It needs `core/`. The root `CLAUDE.md`
holds the rules every module shares; this file adds what is this module's alone. Its specs are in `documents/specs/`.

## Checks before a commit

Run from this folder (`audio/`); it builds in its own `build/`, and needs no Vulkan SDK or SDL.

**Windows** (PowerShell):

```
cmake --preset windows
cmake --build --preset windows
ctest --test-dir build/windows -C Debug --output-on-failure
```

**macOS:**

```
cmake --preset macos
cmake --build --preset macos
ctest --test-dir build/macos --output-on-failure
```

## Real-time thread

The audio thread is real-time: code it runs never allocates, locks, waits or does file I/O. The game thread reaches it
only through a lock-free command queue.

## Tests

Tests that need a real output device are labelled `device`. A test that uses a device also asserts that no warning or
error reaches the message sink.
