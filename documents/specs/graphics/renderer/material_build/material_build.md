# Material build — Spec

> - **Template:** v1 · **ID:** material-build
> - **Status:** built
> - **Blocked by:** [Materials](../material/material.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

A game builds each of its materials, with the shading model it names, into one SPIR-V at build
time, through a CMake function that also checks the material declares its resources where ngen
binds them. A game can also check its C++ parameter struct and texture order against the
material's layout, so a disagreement fails the build.

## Scope

**In:**
- `ngen_compile_slang_module`, the CMake function that compiles one Slang source to a
  `.slang-module`.
- `ngen_compile_material`, the CMake function that links a material, its shading model and ngen's
  forward shader (the [Materials](../material/material.md) spec's modules) into one SPIR-V, and
  its reflection check.
- The C++ header of a material's layout that `ngen_compile_material` can write, and
  `material_layout.h`'s value types and compile-time checks against it.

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
- `ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv> [LAYOUT_HEADER <file.h> LAYOUT_NAMESPACE <name>])`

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
  at set <s> binding <b>` for a loose resource, `is a loose value` for a loose value,
  `is a ParameterBlock at set <s>` for a block, `is a push constant` for a push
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
- With `LAYOUT_HEADER`, the rule also writes that C++ header (a relative path is from the calling
  folder's binary directory) from the reflection the check reads, after the check passes; it is
  an output of the rule, rewritten whenever the SPIR-V is. `LAYOUT_HEADER` without
  `LAYOUT_NAMESPACE`, or the reverse, stops configure with the function's usage. The header
  includes `ngen/renderer/material_layout.h` and declares, in `namespace <name>`:
  - `inline constexpr std::size_t kParameterSize`: the byte size of the block's values as
    reflection gives it (0 with none).
  - in `namespace fields`, for each top-level value field of the block (one reflection binds as
    uniform data, so a struct or array of values is one field), an
    `inline constexpr ngen::renderer::MaterialField <field>{offset, size}`, `size` being the
    field's own size, not its stride to the next.
  - in `namespace resources`, for each resource field, an
    `inline constexpr ngen::renderer::MaterialResource <field>{binding, kind}`.

  A material with no `ParameterBlock` gives `kParameterSize` 0 and empty `fields` and
  `resources`.
- The layout header describes only resources the store binds: a `Texture2D` is
  `SampledTexture` and a `SamplerState` is `Sampler`, each a top-level, non-array field, because
  the store binds texture i and its sampler as single fields. With `LAYOUT_HEADER`, a resource of
  any other kind, or a texture or sampler in an array or a nested struct, fails the build and
  leaves no SPIR-V output. The message names the first such field only:
  `ngen_compile_material: <output name>: <problem>; LAYOUT_HEADER describes only value fields,
  Texture2D and SamplerState fields in a material's block`, where `<problem>` is, for example,
  `'<field>' is a <kind> resource`, `'<field>' is an array of resources` or
  `'<field>' is a struct holding resources`. A texture's `<kind>` is its shape with its access
  before it and any other modifier after it (`readWrite texture2D`, `texture2D array`).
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
  outside its block), whose message ends `'tint' is a loose value; a material's resources belong
  in its ParameterBlock at set 2`. Each leaves no SPIR-V output. The project's own test
  materials and the example's pass the check.

### Material layout checks  (ngen_renderer/include/ngen/renderer/material_layout.h)

The C++ side of a material's generated layout: its value types, and the macros a game uses to
check its parameter struct and textures against it at compile time.

**Interface:**
- The header includes `ngen/renderer/material.h`, `<cstddef>` and `<cstdint>`, so a generated
  header that includes it compiles on its own; the macros name everything fully qualified
  (`::ngen::renderer::`, `::ngen::rhi::`).
- `struct MaterialField { uint32_t offset; uint32_t size; }` and `struct MaterialResource {
  uint32_t binding; rhi::BindingKind kind; }`, each with a defaulted `operator==`.
- `NGEN_CHECK_MATERIAL_SIZE(Type, layout)`: `sizeof(Type)` equals `layout::kParameterSize`.
- `NGEN_CHECK_MATERIAL_FIELD(Type, field, layout)`: `offsetof(Type, field)` and the member's
  size equal `layout::fields::field`'s.
- `NGEN_CHECK_MATERIAL_TEXTURE(index, texture, sampler, layout)`: `layout::resources::texture`
  is `{materialTextureBinding(index, hasValues), SampledTexture}` and `sampler` is
  `{materialSamplerBinding(index, hasValues), Sampler}`, `hasValues` being
  `layout::kParameterSize != 0`, the binding functions being the
  [Material store](../material_store/material_store.md) spec's.

**Requirements:**
- Each macro is one `static_assert` whose message names the macro's type or field and the
  layout, so a mismatch stops the build at the game's own source line. The checks promise that
  the total size and every checked field agree with the layout; a member the game adds inside
  padding, leaving both unchanged, is not detected. A field or resource the material does not
  have fails to compile, as an unknown name in the layout's namespace.

**Acceptance (build):**
- For the test material with a `float4 tint` and two textures, the header gives
  `kParameterSize` 16, `fields::tint` {0, 16}, and `baseTexture` {1, SampledTexture},
  `baseSampler` {2, Sampler}, `maskTexture` {3, SampledTexture}, `maskSampler` {4, Sampler}. A
  C++ struct matching it, checked with every macro, compiles; a struct with its fields swapped,
  one with an extra field that changes its size, and a texture checked at the wrong index each
  fail the build, with the compiler output naming the field or texture. A material whose block
  holds a `StructuredBuffer`, built with `LAYOUT_HEADER`, fails the build naming it, and so does
  one with a `Texture2D` array in its block.

## Pending changes

### Material binding numbers header  [ready]

**Blocked by:** [Material store](../material_store/material_store.md), [RHI descriptions](../../rhi/descriptions/descriptions.md)
**Milestone:** [Material shape](../../../README.md)

**Brief:** The two functions that give a texture's and its sampler's binding in a material's group,
`materialTextureBinding` and `materialSamplerBinding`, move unchanged from `material.h` to a new
public header this spec owns, `material_bindings.h`. `material.h` and `material_layout.h` both
include it, so `material_layout.h` no longer needs `material.h`, and every source that includes
either header compiles as before.

**Changes:**
- **Replace** (header, *Blocked by*): "[Materials](../material/material.md)" with
  "[Materials](../material/material.md), [RHI descriptions](../../rhi/descriptions/descriptions.md)".
- **Add** (Scope, In): "`material_bindings.h`, the binding numbers of a material's textures and
  samplers in its group."
- **Add** (Modules and interfaces, before *Material layout checks*):

  "### Material binding numbers  (ngen_renderer/include/ngen/renderer/material_bindings.h)

  The bindings, in a material's group, of its textures and their samplers.

  **Interface:** (namespace `ngen::renderer`)
  - `constexpr uint32_t materialTextureBinding(size_t index, bool hasParameters)` and
    `constexpr uint32_t materialSamplerBinding(size_t index, bool hasParameters)`: texture
    `index`'s binding is 1 + 2 × `index` with parameters and 2 × `index` without; its sampler's is
    one more. `hasParameters` says whether the material's block has values.

  **Requirements:**
  - The header includes only standard headers, and compiles on its own.

  **Acceptance:**
  - With parameters, texture 0 and its sampler are at 1 and 2, and texture 3 and its sampler at 7
    and 8. Without, they are at 0 and 1, and at 6 and 7."
- **Replace** (Material layout checks, Interface): "The header includes `ngen/renderer/material.h`,
  `<cstddef>` and `<cstdint>`" with "The header includes `ngen/renderer/material_bindings.h`,
  `ngen/rhi/descriptions.h`, `<cstddef>` and `<cstdint>`".
- **Replace** (Material layout checks, Interface): "`layout::kParameterSize != 0`, the binding
  functions being the [Material store](../material_store/material_store.md) spec's." with
  "`layout::kParameterSize != 0`."
- **Remove** (Material store › MaterialStore, Interface): the item "`constexpr uint32_t
  materialTextureBinding(size_t index, bool hasParameters)` and `constexpr uint32_t
  materialSamplerBinding(size_t index, bool hasParameters)`: texture i's binding is 1 + 2i with
  parameters and 2i without; its sampler's is one more."
- **Replace** (Material store › MaterialStore, Interface, `groupLayout`): "`hasParameters` being
  `parameters` not empty; the group `create` makes uses the same bindings." with "`hasParameters`
  being `parameters` not empty, the binding functions being the
  [Material build](../material_build/material_build.md) spec's; the group `create` makes uses the
  same bindings."

**Read first:** `ngen_renderer/include/ngen/renderer/material.h`,
`ngen_renderer/include/ngen/renderer/material_layout.h`,
`ngen_renderer/tests/material_layout/CMakeLists.txt` (its sources compile against the headers with
no library linked).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/material_bindings.h` | create | code |
| `ngen_renderer/include/ngen/renderer/material.h` (the two functions leave; it includes the new header) | modify | code |
| `ngen_renderer/include/ngen/renderer/material_layout.h` (its includes) | modify | code |
| `ngen_renderer/tests/material_tests.cpp` (the test of the two functions' values leaves) | modify | code |
| `ngen_renderer/tests/material_bindings_tests.cpp` (that test, with the same assertions) | create | code |
| `ngen_renderer/tests/CMakeLists.txt` (the new test source) | modify | code |

**Fixed:**
- The header's path, and the two functions' names, namespace, signatures and values.
- `material_bindings.h` and `material_bindings_tests.cpp` each open with
  `// Spec: material-build. Behaviour changes go through it.`
- `material.h` includes `ngen/renderer/material_bindings.h`, so a source that includes only
  `material.h` still has both functions.
- `kMaxMaterialTextures` stays in `material.h`.

**Free:** comment wording, and any further tests.

**Guardrails:**
- The comment on the functions in `material.h`, which says why the bindings are what they are,
  moves with them.
- A source that used something `material_layout.h` brought in only through `material.h` gets its
  own include of the header that declares it.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test, the new header's
  test source including it before any other header · CLAUDE.md's checks pass for the machine in
  use, and the Android APK builds, existing tests each checking what it checked ·
  `material_layout.h` does not include `material.h` · the two functions are defined only in
  `material_bindings.h`.
- *Human check:* build and run `example_mesh`: it draws the cube as before.

**Delegation:** Sonnet implementer, full review: a small move, but between public headers games
include.
