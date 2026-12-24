# example
The examples: small applications that each draw one scene through ngen, as ngen's visual check.

- **Spec:** [documents/specs/examples/example.md](../documents/specs/examples/example.md), the examples' definition.
- **Targets**, built when `NGEN_BUILD_EXAMPLE` is on; run each from its build folder, as the root readme says:
  - `example_triangle` (`triangle/`): a vertex-coloured triangle. The Android APK packages this one.
  - `example_sprites` (`sprites/`): textured sprites. Not built for Android.
  - `example_mesh` (`mesh/`): a lit, turning cube with the sprites over it. Not built for Android.
  - `example_materials` (`materials/`): a tile of each material blend mode in front of a wall. `--verbose` shows the
    device's info messages; it saves its pipeline cache when it closes and starts from it next time. Not built for
    Android.
  - `example_support` (`support/`): the static library they share (start-up, frame loop, shutdown, shader loading, matrices,
    projection and the pipeline cache file).
    Each executable supplies a `Scene`.
- **Shaders** are written in [Slang](https://shader-slang.org/): the triangle's is in `shaders/`, and the mesh's and
  materials' materials are beside their examples. The build compiles them to SPIR-V with `slangc` (shipped with the
  Vulkan SDK) and copies them beside the executable that loads them.
- **Tests:** `example_missing_shader`, `example_mesh_missing_material` and `example_materials_missing_material`
  (`tests/missing_shader.cmake`), which run an example without its shader or material; `example_support_tests` (the
  frame step and the projection); and `example_materials_tests` (the materials scene on the fake device, its cache file
  and messages, and, labelled `gpu`, its material's output).
