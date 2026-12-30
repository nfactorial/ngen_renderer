# core

The small shared library every ngen module builds on: `ngen::Error` and the handle types. The root `CLAUDE.md` holds the
rules every module shares; this file adds what is this module's alone. Its spec is `documents/specs/core.md`.

It holds nothing backend-specific: no SDL, Vulkan or audio.

## Checks before a commit

Every module needs this one, so a change here also runs the root's checks (in the root `CLAUDE.md`) and every other
module's (in its `CLAUDE.md`), each from its own folder.

Run from this folder (`core/`); it builds in its own `build/`, and needs no Vulkan SDK.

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
