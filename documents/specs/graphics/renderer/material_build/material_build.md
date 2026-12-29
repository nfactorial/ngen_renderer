# Material build — Spec

> - **Template:** v1 · **ID:** material-build
> - **Status:** built
> - **Blocked by:** [Materials](../material/material.md), [RHI descriptions](../../rhi/descriptions/descriptions.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

A game builds each of its materials, with the shading model it names, into one SPIR-V at build
time, through a CMake function that also checks the material declares its resources where ngen
binds them. A game can also check its C++ parameter struct and resource list against the
material's layout, so a disagreement fails the build.

## Scope

**In:**
- `ngen_compile_slang_module`, the CMake function that compiles one Slang source to a
  `.slang-module`.
- `ngen_compile_material`, the CMake function that links a material, its shading model and ngen's
  forward shader (the [Materials](../material/material.md) spec's modules) into one SPIR-V, and
  its reflection check.
- The C++ header of a material's layout and sources that `ngen_compile_material` can write, and
  `material_layout.h`'s value types and compile-time checks against it.
- `material_bindings.h`, the binding numbers of a material's resources in its group.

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

### ngen_compile_material  (cmake/materials.cmake, cmake/material_reflection_check.cmake, cmake/material_block_check.cmake, cmake/material_layout_header.cmake)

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
  module (below), a helper's own import or any of the reflection check's three scripts changes, and not
  when none has: the link rule depends explicitly on `forward.slang`, every module it names and those
  scripts, and also writes a depfile and gives it to CMake (`DEPFILE`). A material that names no
  export fails the build. A material that imports
  another shading model by name links without error, with the model it imports in place of the
  one `MODEL` names, because that model is found on the import path and compiled from source at
  the link.
- The link also writes the program's reflection (`-reflection-json <output>.json`), and the rule
  then checks it with a CMake script (`cmake -P`), `material_reflection_check.cmake`, which includes
  `material_block_check.cmake` for the block's fields and `material_layout_header.cmake` for the header:
  every global parameter other than ngen's own
  (`frame` at set 0 binding 0, `lightPool` at set 0 binding 1, `camera` at set 1 binding 0,
  `mesh`'s push constants, `meshConstants`, and the forward shader's specialization constants `alphaTest`,
  `alphaCutoff` and `alphaFades` at ids 0, 1 and 2) must be one `ParameterBlock` at set 2. Any other
  parameter, a loose resource in any set or a second block, fails the build with a message naming
  the output, the parameter and where it is: `ngen_compile_material: <output name>: '<parameter>'
  <where>; a material's resources belong in its ParameterBlock at set 2`, where `<where>` is `is
  at set <s> binding <b>` for a loose resource, `is a loose value` for a loose value,
  `is a ParameterBlock at set <s>` for a block, `is a push constant` for a push
  constant, and `is bound as <kind>` for a binding of any other kind. The check identifies ngen's
  parameters by name and binding together (a specialization constant's binding being its id), so
  a material resource placed at an engine binding still fails. It reads a parameter's set and binding from slangc 2026.17's reflection: a
  `ParameterBlock`'s binding is kind `subElementRegisterSpace` with its set as the index, a loose
  resource's is `descriptorTableSlot` with its binding as the index and its set as `space` (absent
  for set 0), and a push constant and a specialization constant each have their own kind, the
  latter with its id as the index. It reports the first violation only, and the first `ParameterBlock` it meets is the
  material's, so a second one fails even at set 2. A parameter bound as uniform data, or one with
  several bindings and no descriptor slot among them, is a loose value. A failing check, or an error in the check itself, leaves no SPIR-V output, so the
  next build runs the rule again. The check runs inside the link's rule, so it runs for every
  material in every project that uses `ngen_compile_material`.
- The check then goes through the block's fields. Each is a value, or a *readable resource*: a `Texture1D`,
  `Texture2D`, `Texture3D` or `TextureCube`, or the array form Slang has of one; a `SamplerState`; a
  `StructuredBuffer` or `ByteAddressBuffer`; a `Buffer`; or a fixed-size, one-dimensional array of one of
  these. A field that holds nothing (an empty struct, a zero-size array of values) builds, is left out of the
  header and takes no binding. A block of something other than a struct (`ParameterBlock<Texture2D>`) is
  judged as one field, named as the block is.
- Any other field fails the build, leaving no SPIR-V, with a message naming the first:
  `ngen_compile_material: <output name>: '<field>' <problem>; a material's block holds values, textures,
  samplers, read-only buffers and fixed-size arrays of these`. `<problem>` is `is a <kind> resource, which
  shaders can write` for one with an access, `is an unbounded array` for one with no size,
  `is an array of arrays`, `is a struct holding resources`, and otherwise `is a <kind>`, a texture's other
  modifiers following its shape (`texture2D multisample`). A writable resource's `<kind>` is its access and
  base shape only, as reflection names them: `RWTexture2DArray` reads `readWrite texture2D`, and `RWBuffer`
  `readWrite textureBuffer`. An array's element is judged as a field is. From slangc 2026.17's reflection, an
  unbounded array's `elementCount` is 0, and a resource shaders only read has no `access`.
- A `SamplerComparisonState` is not refused but taken as a `Sampler`, because reflection gives it the same
  kind as a `SamplerState`.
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
    `inline constexpr ngen::rhi::LayoutBinding <field>{binding, kind, count, dimension}`: a texture is a
    `SampledTexture` of its dimension, a sampler a `Sampler`, a structured or byte-address buffer a
    `StorageBuffer` and a `Buffer` a `TexelBuffer`; `count` is an array's size, or 1; `dimension` is
    `Texture2D` for all but a texture.
  - `inline constexpr ngen::renderer::MaterialLayout kLayout`: `kParameterSize`, then every entry of
    `fields` and of `resources` with its name, each in declaration order. The arrays it views are
    constants of the same header.
  - `inline constexpr ngen::renderer::MaterialSource kSource`: the path of the material's source, and of
    the model's when `MODEL` is a path; the model is empty for `unlit` and `standard`. Each path is made
    absolute and lexically normalised, with symlinks not resolved, and has forward slashes. They are
    written into the header's string literals as UTF-8 with no escaping, so a path containing `"` or `\`
    is not supported, and a game built by MSVC from a path that is not ASCII compiles with `/utf-8`.

  A material with no `ParameterBlock` gives `kParameterSize` 0, empty `fields` and
  `resources`, and a `kLayout` with neither.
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
- A material declaring a specialization constant of its own (`[[vk::constant_id(3)]] const bool extra = false;`,
  read in `evaluate`) fails the build, and the output names `extra` and says
  `is bound as specializationConstant`. It leaves no SPIR-V output.
- A material whose block holds a `RWStructuredBuffer`, a `RWTexture2D`, an unbounded `Texture2D` array, a
  `Texture2D` array of arrays, a struct with a texture in it, a `Texture2DMS` or a `ConstantBuffer` fails the
  build with `LAYOUT_HEADER` and without it. The output names the field and the problem, and no SPIR-V is left.
- Touching any one of the reflection check's three scripts links a built material again.

### Material binding numbers  (ngen_renderer/include/ngen/renderer/material_bindings.h)

The bindings, in a material's group, of its resources.

**Interface:** (namespace `ngen::renderer`)
- `constexpr uint32_t materialResourceBinding(size_t index, bool hasParameters)`: the binding of the block's
  resource field `index`, counted from 0 in declaration order: `index` + 1 with parameters and `index` without.
  `hasParameters` says whether the material's block has values. An array is one field.

**Requirements:**
- The header includes only standard headers, and compiles on its own.

**Acceptance:**
- With parameters, resources 0 and 7 are at 1 and 8. Without, they are at 0 and 7.

### Material layout checks  (ngen_renderer/include/ngen/renderer/material_layout.h)

The C++ side of a material's generated layout: its value types, and the macros a game uses to
check its parameter struct and resources against it at compile time.

**Interface:**
- The header includes `ngen/renderer/material_bindings.h`, `ngen/rhi/descriptions.h`, `<array>`,
  `<cstddef>`, `<cstdint>`, `<span>` and `<string_view>`, so a generated header that includes it
  compiles on its own; the macros name everything fully qualified (`::ngen::renderer::`,
  `::ngen::rhi::`).
- `struct MaterialField { uint32_t offset; uint32_t size; }`, with a defaulted `operator==`.
- `struct NamedMaterialField { std::string_view name; MaterialField field; }` and
  `struct NamedMaterialResource { std::string_view name; rhi::LayoutBinding binding; }`, each with a
  defaulted `operator==`.
- `struct MaterialLayout { std::size_t parameterSize = 0; std::span<const NamedMaterialField> fields; std::span<const NamedMaterialResource> resources; }`:
  a material's whole layout. It views its entries and does not own them.
- `struct MaterialSource { std::string_view material; std::string_view model; }`: the sources a
  material is built from. `model` is the path of a game's shading model, and empty for one of ngen's.
- `NGEN_CHECK_MATERIAL_SIZE(Type, layout)`: `sizeof(Type)` equals `layout::kParameterSize`.
- `NGEN_CHECK_MATERIAL_FIELD(Type, field, layout)`: `offsetof(Type, field)` and the member's
  size equal `layout::fields::field`'s.
- `NGEN_CHECK_MATERIAL_TEXTURE(index, field, dimension, count, layout)`: `layout::resources::field` is the
  block's resource field `index`, a `SampledTexture` of that `TextureDimension` and count. `dimension` is given
  as the enumerator's name alone.
- `NGEN_CHECK_MATERIAL_RESOURCE(index, field, kind, count, layout)`: the same for a resource of any other kind,
  `kind` being the `BindingKind` enumerator's name alone.
- Both take the expected binding from `materialResourceBinding(index, layout::kParameterSize != 0)`.

**Requirements:**
- Each macro is one `static_assert` whose message names the macro's type or field and the
  layout, so a mismatch stops the build at the game's own source line. The checks promise that
  the total size and every checked field agree with the layout; a member the game adds inside
  padding, leaving both unchanged, is not detected. A field or resource the material does not
  have fails to compile, as an unknown name in the layout's namespace.

**Acceptance (build):**
- For the test material with a `float4 tint` and two textures, the header gives
  `kParameterSize` 16, `fields::tint` {0, 16}, and `baseTexture` {1, SampledTexture, 1, Texture2D},
  `baseSampler` {2, Sampler, 1, Texture2D}, `maskTexture` {3, SampledTexture, 1, Texture2D}, `maskSampler`
  {4, Sampler, 1, Texture2D}. A
  C++ struct matching it, checked with every macro, compiles; a struct
  with an extra field that changes its size, and a texture checked at the wrong index each
  fail the build, with the compiler output naming the field or texture, or, for the size, the
  struct and the layout. A resource checked with the wrong kind, count or dimension fails the build too,
  naming the field. For a material whose block has two values, a struct with the two swapped fails the build,
  naming the field.
- For a test material whose block has a `float4`, then a field of every readable resource (each texture type and
  its array form, a `SamplerState`, a `StructuredBuffer`, a `ByteAddressBuffer`, a `Buffer<float4>`, a
  `Texture2D[4]` and a `SamplerState[2]`), the header gives bindings 1, 2, 3 and on in that order, each with its
  kind, count and dimension, and a source checking every one with the macros compiles.
- For the test material with a `float4 tint` and two textures, `kLayout` has `parameterSize` 16, one
  field `{"tint", {0, 16}}` and four resources, `baseTexture`, `baseSampler`, `maskTexture` and
  `maskSampler` in that order, each equal to the constant of its name. `kSource.material` names an
  existing file, and `kSource.model` is empty.
- For a material of a model given by path, `kSource.model` names that model's file.
- The header of a material with no `ParameterBlock`, that of one with values alone and that of one
  with resources alone each compile, and give a `kLayout` with no entry of the kind they lack.

## Pending changes

### Build record with project paths  [ready]

**Blocked by:** [Material reload](../../material_reload.md)
**Milestone:** [Simple material reload](../../../README.md)

**Brief:** The generated layout header names a material's sources relative to the project's root folder in place of by
absolute path, and gives the sources and the layout together as one constant, `kBuild`. The reload library, which reads
those paths, is told the root folder by its own build.

**Changes:**
- **Replace** (ngen_compile_material › Requirements): "Each path is made absolute and lexically normalised, with symlinks
  not resolved, and has forward slashes." becomes: "Each path is relative to the project's root folder
  (`CMAKE_SOURCE_DIR`, the top project's, whichever project calls the function), lexically normalised, with symlinks not
  resolved, and has forward slashes; one outside that folder starts with `..`. When either source has no path relative to
  the root, being on another Windows drive, both paths are empty and configure warns, naming the source and saying the
  material cannot be reloaded; the material builds as any other."
- **Add** (ngen_compile_material › Requirements, after `kSource`): "`inline constexpr ngen::renderer::MaterialBuild
  kBuild`: `kSource` and `kLayout`."
- **Add** (Material layout checks › Interface): "`struct MaterialBuild { MaterialSource source; MaterialLayout layout; }`:
  what a material was built from and with. It views what it names and does not own it. One whose `source.material` is
  empty, as a default one's is, names no build."
- **Replace** (Material layout checks › Acceptance): "`kSource.material` names an existing file, and `kSource.model` is
  empty." becomes: "`kSource.material` is not absolute and, taken from the project's root folder, names an existing file;
  `kSource.model` is empty. `kBuild` holds `kSource`'s paths and views `kLayout`'s entries."
- **Replace** (Material layout checks › Acceptance): "`kSource.model` names that model's file." becomes: "`kSource.model`,
  taken from the project's root folder, names that model's file."
- **Add** (Material layout checks › Acceptance): "In a project whose material is in a folder beside its root,
  `kSource.material` starts with `../` and names the file from the root." and "No generated layout header of ngen's own
  build holds the path of the folder ngen is in."
- **Add** (Material reload › Constraints and key decisions): "A relative path of a `MaterialSource` is taken from the
  project's root folder, which the library's build gives it (`CMAKE_SOURCE_DIR`, the folder the layout headers' paths are
  relative to), whatever the working directory. An absolute one is used as it is. `MaterialReload::material` and `update`'s
  messages give the path as the source did."
- **Add** (Material reload › MaterialReloader › Acceptance): "A material watched with its header's own `kSource`, with the
  working directory a folder other than the project's root, makes the first `update` return nothing."

**Read first:** `cmake/materials.cmake`, `cmake/material_layout_header.cmake`,
`ngen_material_reload/source/material_reloader.cpp`, `ngen_material_reload/source/material_compiler.cpp`,
`ngen_renderer/tests/material_layout.cmake`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| cmake/materials.cmake `ngen_compile_material` | modify | code |
| cmake/material_layout_header.cmake `writeLayoutHeader` | modify | code |
| ngen_renderer/include/ngen/renderer/material_layout.h `MaterialSource`, `MaterialBuild` | modify | code |
| ngen_material_reload/CMakeLists.txt, ngen_material_reload/source/ | modify | code |
| ngen_material_reload/include/ngen/renderer/material_reloader.h (comments) | modify | code |
| ngen_renderer/tests/material_layout.cmake, ngen_renderer/tests/material_layout/ | modify | code |
| example/tests/scene_fixture.h `expectMaterialsToBeReloadable` | modify | code |
| ngen_material_reload/tests/ | modify | code |

**Fixed:** the names `MaterialBuild`, `source`, `layout` and `kBuild`; `kSource` and `kLayout` stay. `ngen_compile_material`'s
arguments are unchanged.
**Free:** the name of the library's root definition, and where the reloader joins it to a path.
**Guardrails:**
- The root is a private definition of the reload library alone, so a program that does not link it holds no path of the
  machine it was built on from its materials.
- Files are read, and imports found, by the joined absolute path, so what the reloader watches is unchanged.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in Changes is covered by a test · tests and build pass,
  existing ones each checking what it checked, a source's path being taken from the root
- *Human check:* run `example_mesh` from `build/windows/example/Debug`, save a visible edit to
  `example/mesh/mesh_material.slang`, and see the die change

**Delegation:** Sonnet implementer, full review. A generated format another library reads, with stated requirements.
