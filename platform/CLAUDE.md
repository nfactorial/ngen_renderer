# platform

The window interface, its SDL3 implementation and the fake window for tests. It needs `core/`. The root `CLAUDE.md` holds
the rules every module shares; this file adds what is this module's alone. Its spec is `documents/specs/platform.md`.

## Checks before a commit

`graphics/` needs this module, so a change here also runs the root's checks (in the root `CLAUDE.md`) and graphics'
(in `graphics/CLAUDE.md`), each from its own folder.

Run from this folder (`platform/`); it builds in its own `build/`, and needs no Vulkan SDK.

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
