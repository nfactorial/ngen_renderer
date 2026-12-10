# example
The examples: small applications that each draw one scene through ngen, as ngen's visual check.

- **Spec:** [documents/specs/examples/example.md](../documents/specs/examples/example.md), the examples' definition.
- **Targets**, built when `NGEN_BUILD_EXAMPLE` is on; run each from its build folder, as the root readme says:
  - `example_triangle` (`triangle/`): a vertex-coloured triangle. The Android APK packages this one.
  - `example_sprites` (`sprites/`): textured sprites. Not built for Android.
  - `example_support` (`support/`): the static library they share (start-up, frame loop, shutdown, shader loading).
    Each executable supplies a `Scene`.
- **Shaders** are written in [Slang](https://shader-slang.org/) and live in `shaders/`. The build compiles them to
  SPIR-V with `slangc` (shipped with the Vulkan SDK) and copies them beside the executable that loads them.
- **Tests:** `example_missing_shader` (`tests/missing_shader.cmake`), which runs `example_triangle`.
