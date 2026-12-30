# example
The examples: small applications that each draw one scene through ngen, as ngen's visual check.

- **Spec:** [documents/specs/examples/](../documents/specs/examples/README.md), what the examples share and each example's definition.
- **Targets**, built when `NGEN_BUILD_EXAMPLES` is on; run each from its build folder, as the [graphics readme](../readme.md) says:
  - `example_triangle` (`triangle/`): a vertex-coloured triangle. The Android APK packages this one.
  - `example_sprites` (`sprites/`): textured sprites. Not built for Android.
  - `example_mesh` (`mesh/`): a lit, turning die with glowing spots, the sprites over it, and a square showing the same
    die from another camera, drawn to a texture each frame. Not built for Android.
  - `example_materials` (`materials/`): a tile of each material blend mode in front of a wall. `--verbose` shows the
    device's info messages; it saves its pipeline cache when it closes and starts from it next time. Not built for
    Android.
  - `example_instances` (`instances/`): a grid of turning cubes, each an instance of one material with its own colour,
    roughness and texture. Not built for Android.
  - `example_post_effects` (`post_effects/`): turning cubes, two of them glowing brighter than the display shows,
    drawn to a high-dynamic-range texture, then bloomed and tone mapped by the example's own full-screen draws, with
    the sprites over the result. The pattern a game copies to make effects of its own. Not built for Android.
  - `example_photometric` (`photometric/`): one turning die drawn twice, side by side, in sunlight and in a dark room
    by a household bulb, the lights at their real values and each side with its own exposure and tone mapping, its
    spots glowing in nits. The pattern a game copies to light a scene in real units. Not built for Android.
  - `example_upscaled` (`upscaled/`): a turning die drawn at a resolution that can be lower than the window's, stretched
    to fill the window, with the sprites over it at the window's own. `--max-size <width>x<height>` gives the most the
    die's resolution may be and `--samples <n>` (1, 2, 4 or 8) its samples per pixel. The pattern a game copies to draw
    its scene below the display's resolution. Not built for Android.
  - `example_support` (`support/`): the static library they share (start-up, frame loop, shutdown, shader loading,
    the cube, the die, material parameters, textures, matrices, projection and the pipeline cache file, and turning
    material reloading on).
    Each executable supplies a `Scene`.
- **Material reloading:** on Windows and macOS, the examples that draw materials (mesh, materials, instances, post
  effects, photometric and upscaled) recompile a material while they run, when a file it is compiled from is saved: its
  Slang source or any of ngen's material and lighting shaders. To try it, run one from its build folder and edit its
  material, such as `mesh/mesh_material.slang`. On Windows the examples have no console, so pipe what they print to see the errors
  of an edit that does not compile, or changes the parameter layout; run this in PowerShell from
  `build/windows/graphics/examples/Debug` (`graphics/build/windows/examples/Debug` when built from `graphics/`):

  ```
  ./example_mesh 2>&1 | Out-Host
  ```

  On macOS, `./example_mesh` prints to the terminal. An edit that fails leaves the old look, and the example keeps
  running. `--verbose`, which only `example_materials` takes, also prints each reload that succeeded. A `Release` or
  `MinSizeRel` build, one configured with `-DNGEN_BUILD_MATERIAL_RELOAD=OFF`, and Android, run without it.
- **Shaders** are written in [Slang](https://shader-slang.org/): the triangle's and the post effects' are in
  `shaders/`, and the mesh's, materials', instances', post effects', photometric's and upscaled's materials are
  beside their examples. The build compiles them to SPIR-V with `slangc`
  (shipped with the Vulkan SDK) and copies them beside the executable that loads them.
- **Tests:** `example_missing_shader`, `example_mesh_missing_material`, `example_materials_missing_material`,
  `example_instances_missing_material`, `example_post_effects_missing_material`,
  `example_post_effects_missing_shader`, `example_photometric_missing_material` and
  `example_upscaled_missing_material` (`tests/missing_shader.cmake`), which run an example without its shader or
  material; `example_upscaled_wrong_argument` (the same script), which runs `example_upscaled` with a wrong argument;
  `example_support_tests` (the frame step, the projection and the parameter bytes);
  `example_draw_frame_tests` (one frame of the frame loop, the cube's buffers and the die's buffers and texture, on
  the fake device);
  `example_run_reload_tests` (that `run` reloads a scene's materials and prints what it reloads, on a real device;
  labelled `gpu`, built where `ngen_material_reload` is, and skipped in `Release` and `MinSizeRel`);
  `example_allocation_tests` (the heap allocations of a warmed-up frame of the instances, mesh and post effects scenes
  on a real device; Windows only, run in `RelWithDebInfo` only, labelled `gpu` and `allocation`);
  `example_triangle_tests` (the triangle scene on the fake device);
  `example_mesh_tests` (the mesh scene on the fake device and, labelled `gpu`, its material's output);
  `example_materials_tests` (the materials scene on the fake device, its cache file and messages, and, labelled `gpu`,
  its material's output); `example_instances_tests` (the instances scene on the fake device and, labelled
  `gpu`, its material's output); `example_post_effects_tests` (the post effects scene on the fake device and,
  labelled `gpu`, its effects' shaders' and its material's output); `example_photometric_tests` (the photometric
  scene on the fake device and, labelled `gpu`, its material's output); and `example_upscaled_tests` (the upscaled
  example's arguments, render size and scene on the fake device and, labelled `gpu`, its material's output).
