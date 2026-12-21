# Material build — Spec

> - **Template:** v1 · **ID:** material-build
> - **Status:** built
> - **Blocked by:** [Materials](../material/material.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

A game builds each of its materials, with the shading model it names, into one SPIR-V at build
time, through a CMake function that also checks the material declares its resources where ngen
binds them.

## Scope

**In:**
- `ngen_compile_slang_module`, the CMake function that compiles one Slang source to a
  `.slang-module`.
- `ngen_compile_material`, the CMake function that links a material, its shading model and ngen's
  forward shader (the [Materials](../material/material.md) spec's modules) into one SPIR-V, and
  its reflection check.

**Out (non-goals):**
- Compiling Slang at run time: the output is finished SPIR-V.

## Constraints and key decisions

- Modules are linked by Slang's link-time specialisation, as the [Materials](../material/material.md)
  spec's constraints describe: each module is compiled to a `.slang-module` on its own, then
  linked with the forward shader.

## Modules and interfaces

### ngen_compile_slang_module  (cmake/materials.cmake)

Compiles one Slang source to a `.slang-module`, rebuilt whenever the source or any file it
reaches through imports or includes changes.

**Interface:**
- `ngen_compile_slang_module(<source.slang> OUTPUT <file.slang-module> [IMPORT_PATH <dir>...])`

**Requirements:**
- It adds one rule that creates the output's folder, then runs
  `slangc <source> -I <dir>... -o <output> -depfile <output>.d`, with the import path in the
  order given, and gives CMake that depfile (`DEPFILE`) as well as `DEPENDS` on the source, so
  the output is rebuilt when the source or any file slangc read for it changes, directly or
  through other imports, and is not rebuilt when none has. The folder is created first, because
  slangc reports success without writing when it is missing, and the same absolute path is given
  to `-o`, `OUTPUT` and `DEPFILE`, because slangc names the `-o` path as the depfile's target.
  The rule's comment is `Compiling Slang module <output file name>`.
- Relative `source` paths resolve from the calling folder's source directory, a relative
  `OUTPUT` from its binary directory. A missing `OUTPUT`, or an extra argument, stops configure
  with the function's usage. Relative `IMPORT_PATH` folders resolve from the calling folder's
  source directory, as `source` does.
- It is available to every project that adds ngen with `add_subdirectory`.

**Acceptance (build):**
- A module built with it is compiled again (its own rule runs, seen apart from any link) after
  its source is touched, after a module it imports indirectly is touched, and after a file it
  `#include`s is touched, and its rule does not run when nothing has changed.

### ngen_compile_material  (cmake/materials.cmake, cmake/material_reflection_check.cmake)

Builds a material and its shading model into one SPIR-V at build time.

**Interface:**
- `ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv>)`

**Requirements:**
- ngen's `lighting`, `mesh`, `shading`, `unlit` and `standard` modules are each compiled once per build
  tree, through `ngen_compile_slang_module`, into the `ngen_shader_modules` folder of the binary
  directory of the folder that includes `materials.cmake`, one folder shared by every material,
  with ngen's material and lighting shader folders on the import path. Their rules are defined
  once however many times the file is included, and every material, in whatever directory, is
  linked after them, because it depends on the target that owns them as well as on the module
  files.
- A game's shading model given by path, and the material, are each compiled through
  `ngen_compile_slang_module` into a folder beside the material's output, with ngen's material
  and lighting shader folders and the material's folder on the import path, and, for a game's
  model, the model's folder too (a built-in model's folder is ngen's material folder).
- The link takes `forward.slang`, the shared `lighting`, `mesh` and `shading` modules, the one model the
  material names (the shared `unlit` or `standard` module, or the game's model module) and the
  material's module, with the same import path as the material's module, given ahead of
  `forward.slang` and every module argument. It links them to SPIR-V 1.3, as `ngen_compile_slang`
  compiles (`-target spirv -profile spirv_1_3 -fvk-use-entrypoint-name`, both entry points).
- The output is rebuilt when `forward.slang`, the source of any module it links, or a helper
  module (below) or a helper's own import changes, and not when none has: the link rule depends
  explicitly on `forward.slang` and every module it names, and also writes a depfile and gives it
  to CMake (`DEPFILE`). A material that names no export fails the build. A material that imports
  another shading model by name links without error, with the model it imports in place of the
  one `MODEL` names, because that model is found on the import path and compiled from source at
  the link.
- The link also writes the program's reflection (`-reflection-json <output>.json`), and the rule
  then checks it with a CMake script (`cmake -P`): every global parameter other than ngen's own
  (`frame` at set 0 binding 0, `lightPool` at set 0 binding 1, `camera` at set 1 binding 0, and
  `mesh`'s push constants, `meshConstants`) must be one `ParameterBlock` at set 2. Any other
  parameter, a loose resource in any set or a second block, fails the build with a message naming
  the output, the parameter and where it is: `ngen_compile_material: <output name>: '<parameter>'
  <where>; a material's resources belong in its ParameterBlock at set 2`, where `<where>` is `is
  at set <s> binding <b>` for a loose resource, `is a loose value in the global uniform buffer` for
  a loose value, `is a ParameterBlock at set <s>` for a block, `is a push constant` for a push
  constant, and `is bound as <kind>` for a binding of any other kind. The check identifies ngen's
  parameters by name and binding together, so a material resource placed at an engine binding
  still fails. It reads a parameter's set and binding from slangc 2026.17's reflection: a
  `ParameterBlock`'s binding is kind `subElementRegisterSpace` with its set as the index, a loose
  resource's is `descriptorTableSlot` with its binding as the index and its set as `space` (absent
  for set 0), and a push constant has its own kind. It reports the first violation only, and the first `ParameterBlock` it meets is the
  material's, so a second one fails even at set 2. A parameter with no descriptor-slot binding is a
  loose value. A failing check, or an error in the check itself, leaves no SPIR-V output, so the
  next build runs the rule again. The check runs inside the link's rule, so it runs for every
  material in every project that uses `ngen_compile_material`.
- A relative material or model path is resolved from the calling folder's source directory,
  and a relative `OUTPUT` from its binary directory. A `MODEL` other than `unlit` or `standard`
  is a path to the game's model module, whose folder is added to the import path so its
  material imports it by name; a path that does not exist stops configure with a message
  naming the `MODEL` value as given, its resolved path, and the built-in names `unlit` and
  `standard`. A missing `MODEL` or `OUTPUT`, or an extra argument, stops configure with the
  function's usage.
- A material or game model may import helper modules found on the import path: the material's
  folder and the model's folder, besides ngen's shader folders. A helper in a subfolder is
  imported by its dotted path (`import helpers.noise;` for `helpers/noise.slang`). The link
  compiles each helper from source, because the import path comes ahead of every module argument
  in the link's `slangc` call. Helpers are neither listed by the function nor compiled to modules
  of their own, because slangc uses a `.slang-module` it finds without checking it is current.
- The function is available to every project that adds ngen with `add_subdirectory`.

**Acceptance (build):**
- A test material for each built-in model, and a test-only shading model given by path with a
  material for it, each compiled through `ngen_compile_material`, are valid SPIR-V 1.3 for
  Vulkan 1.1 with entry points `vertexMain` and `fragmentMain`.
- Two materials in one project link one shared `lighting.slang-module` file, and building the
  second compiles none of ngen's modules again. Touching a shared module no linked model uses
  (`standard.slang` for an Unlit material) rebuilds that module and links no material again.
- A project that adds ngen with `add_subdirectory` and has two sibling subdirectories, each
  calling `ngen_compile_material`, builds both materials from a clean tree, compiles each shared
  module exactly once, and links both after it.
- A material importing a helper module in a subfolder of its own folder, which imports a second
  helper, builds to valid SPIR-V 1.3 for Vulkan 1.1; touching the second helper rebuilds the
  output, and building again with nothing changed does not.
- A game shading model given by path that imports a helper kept in a subfolder of its own folder
  builds, with a material for it, to valid SPIR-V 1.3 for Vulkan 1.1, and touching that helper
  rebuilds the output.
- Configuring a project that calls `ngen_compile_material` with `MODEL Unlit` fails, and the
  output names `Unlit`, `unlit` and `standard`.
- A material declaring, beside its block, `[[vk::binding(1, 0)]] Texture2D` fails the build, and
  the output names the texture, set 0 and binding 1; so does one with an undecorated loose texture
  (which Slang places in set 0), and one with a second `ParameterBlock` at set 3, whose message
  says `is a ParameterBlock at set 3`; and one with a loose value global (`uniform float4 tint;`
  outside its block), named in the message. Each leaves no SPIR-V output. The project's own test
  materials and the example's pass the check.

## Pending changes

### Loose-value wording  [ready]

**Blocked by:** none
**Milestone:** [Material shape](../../../README.md)

**Brief:** The reflection check's message for a value declared outside the material's block says
`is a loose value`, with no buffer named, since reflection gives such a value no set or binding.

**Changes:**
- **Replace** (ngen_compile_material › Requirements): "`is a loose value in the global uniform buffer` for
  a loose value" → "`is a loose value` for a loose value"
- **Replace** (ngen_compile_material › Acceptance (build)): "and one with a loose value global
  (`uniform float4 tint;` outside its block), named in the message." → "and one with a loose value
  global (`uniform float4 tint;` outside its block), whose message ends `'tint' is a loose value; a
  material's resources belong in its ParameterBlock at set 2`."

**Read first:** `cmake/material_reflection_check.cmake` (its uniform branch),
`ngen_renderer/tests/material_build.cmake` (the `resource_set` check).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| cmake/material_reflection_check.cmake | modify | config |
| ngen_renderer/tests/material_build.cmake, its loose-value test material | modify | code |

**Fixed:** the message format `ngen_compile_material: <output name>: '<parameter>' <where>; a
material's resources belong in its ParameterBlock at set 2`; every other `<where>` stays as it is.
**Free:** the test material's names.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · the build and
  all tests pass, existing tests each checking what it checked · `in the global uniform buffer`
  appears nowhere in `cmake/`.
- *Human check:* add `uniform float4 tint;` outside the block in `example/mesh/mesh_material.slang`,
  use it in `evaluate`, build, and see the message end `'tint' is a loose value; a material's
  resources belong in its ParameterBlock at set 2`; remove it.

**Delegation:** Sonnet implementer, light review: one message string in a build script.

### Material layout check  [ready]

**Blocked by:** [Material build](material_build.md) › `Loose-value wording`, [Material store](../material_store/material_store.md), [Example application](../../../examples/example.md)
**Milestone:** [Material shape](../../../README.md)

**Brief:** `ngen_compile_material` can write a C++ header of a material's layout from its
reflection, and a game checks its C++ parameter struct and texture order against it with ngen's
`static_assert` macros, so a disagreement fails the build. The example's cube uses it.

**Changes:**
- **Replace** (ngen_compile_material › Interface): "`ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv>)`" →
  "`ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv> [LAYOUT_HEADER <file.h> LAYOUT_NAMESPACE <name>])`"
- **Add** (ngen_compile_material › Requirements): "With `LAYOUT_HEADER`, the rule also writes that
  C++ header (relative paths from the calling folder's binary directory) from the reflection the
  check reads, after the check passes; it is an output of the rule, rewritten whenever the
  SPIR-V is. `LAYOUT_HEADER` without `LAYOUT_NAMESPACE`, or the reverse, stops configure with the
  function's usage. The header includes `ngen/renderer/material_layout.h` and declares, in
  `namespace <name>`: `inline constexpr std::size_t kParameterSize`, the byte size of the block's
  values (0 with none); in `namespace fields`, for each top-level value field of the block, an
  `inline constexpr ngen::renderer::MaterialField <field>{offset, size}`; and in `namespace
  resources`, for each resource field, an `inline constexpr ngen::renderer::MaterialResource
  <field>{binding, kind}`. A `Texture2D` is `SampledTexture` and a `SamplerState` is `Sampler`; a
  resource of any other kind fails the build, naming the field and its kind, because the store
  binds only these. Only top-level, non-array resource fields are accepted: a texture or sampler
  in an array or a nested struct fails the build, naming the field, because the store binds
  texture i and its sampler as single fields."
- **Add** (Modules and interfaces, a module after *ngen_compile_material*):

  > ### Material layout checks  (ngen_renderer/include/ngen/renderer/material_layout.h)
  >
  > The C++ side of a material's generated layout: its value types, and the macros a game uses to
  > check its parameter struct and textures against it at compile time.
  >
  > **Interface:**
  > - The header includes `ngen/renderer/material.h`, so a generated header that includes it
  >   compiles on its own; the macros name everything fully qualified (`::ngen::renderer::`,
  >   `::ngen::rhi::`).
  > - `struct MaterialField { uint32_t offset; uint32_t size; }` and `struct MaterialResource {
  >   uint32_t binding; rhi::BindingKind kind; }`, each with a defaulted `operator==`.
  > - `NGEN_CHECK_MATERIAL_SIZE(Type, layout)`: `sizeof(Type)` equals `layout::kParameterSize`.
  > - `NGEN_CHECK_MATERIAL_FIELD(Type, field, layout)`: `offsetof(Type, field)` and the member's
  >   size equal `layout::fields::field`'s.
  > - `NGEN_CHECK_MATERIAL_TEXTURE(index, texture, sampler, layout)`: `layout::resources::texture`
  >   is `{materialTextureBinding(index, hasValues), SampledTexture}` and `sampler` is
  >   `{materialSamplerBinding(index, hasValues), Sampler}`, `hasValues` being
  >   `layout::kParameterSize != 0`, the binding functions being the
  >   [Material store](../material_store/material_store.md) spec's.
  >
  > **Requirements:**
  > - Each macro is one `static_assert` whose message names the macro's type or field and the
  >   layout, so a mismatch stops the build at the game's own source line. The checks promise
  >   that the total size and every checked field agree with the layout; a member the game adds
  >   inside padding, leaving both unchanged, is not detected. A field or resource the
  >   material does not have fails to compile, as an unknown name in the layout's namespace.
  >
  > **Acceptance (build):**
  > - For the test material with a `float4 tint` and two textures, the header gives
  >   `kParameterSize` 16, `fields::tint` {0, 16}, and `baseTexture` {1, SampledTexture},
  >   `baseSampler` {2, Sampler}, `maskTexture` {3, SampledTexture}, `maskSampler` {4, Sampler}. A
  >   C++ struct matching it, checked with every macro, compiles; a struct with its fields swapped,
  >   one with an extra field that changes its size, and a texture checked at the wrong index each fail the build, with
  >   the compiler output naming the field or texture. A material whose block holds a
  >   `StructuredBuffer`, built with `LAYOUT_HEADER`, fails the build naming it, and so does one with a `Texture2D` array in its block.
- **Replace** (header › Blocked by): "[Materials](../material/material.md)" → "[Materials](../material/material.md),
  [Material store](../material_store/material_store.md)"
- **Add** (Example application › Mesh example): "The cube's values are a C++ struct
  `MeshParameters { std::array<float, 4> albedoAlpha; std::array<float, 4> roughnessMetalness; }`,
  checked with `NGEN_CHECK_MATERIAL_SIZE` and `NGEN_CHECK_MATERIAL_FIELD` for both fields against
  the layout header `ngen_compile_material` writes for `mesh_material.slang`; the description's
  `parameters` are its bytes."

**Read first:** [Material build](material_build.md) and its code (`cmake/materials.cmake` and the
reflection check, `cmake/material_reflection_check.cmake`),
[Material store](../material_store/material_store.md) for `materialTextureBinding`,
`ngen_renderer/tests/material_build.cmake`, `example/CMakeLists.txt` `example_add_material`,
`example/mesh/mesh.cpp` `makeParameters`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/include/ngen/renderer/material_layout.h | create | code |
| cmake/materials.cmake, the reflection script | modify | config |
| ngen_renderer/tests (build tests, a compile-fail project) | create / modify | code |
| example/CMakeLists.txt `example_add_material` | modify | config |
| example/mesh/mesh.cpp `makeParameters` | modify | code |

**Fixed:** `material_layout.h` opens with `// Spec: material-build. Behaviour changes go through it.`
The names `LAYOUT_HEADER`, `LAYOUT_NAMESPACE`, `MaterialField`, `MaterialResource`,
`kParameterSize`, `fields`, `resources` and the three macros. `kParameterSize` is the block's
value size as reflection gives it.
**Free:** whether the header is written by the same script as the check or a second one, how the
compile-fail tests are run (a test project built in a `cmake -P` script, as the existing build
tests are), and the example's layout namespace name.
**Guardrails:** the header is written only from reflection of a material that passed the set-2
check. A field's `size` is its own size from reflection, not its stride to the next field.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · the build and
  all tests pass on Windows and macOS, and the Android APK builds, existing tests each checking
  what it checked.
- *Human check:* swap the two fields of `MeshParameters` in `example/mesh/mesh.cpp`, build, and see
  the build fail naming the field; swap them back, and `example_mesh` draws the cube as before.

**Delegation:** Sonnet implementer, full review: a public header and a build output games depend
on.
