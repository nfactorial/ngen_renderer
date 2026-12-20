# Materials — Spec

> - **Template:** v1 · **ID:** material
> - **Status:** built
> - **Blocked by:** [RHI](../../rhi/rhi.md), [Forward lighting](../lighting/lighting.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

A material says how a surface looks: a Slang function that outputs the inputs ("pins") its
shading model takes. A shading model turns those pins into a colour. ngen ships two shading
models, Unlit and Standard (metallic-roughness), and games add their own models and materials
beside them through the same interface. A material and its shading model are combined at build
time into one SPIR-V, and `MaterialStore` makes a pipeline and a bind group from it.

## Scope

**In:**
- The Slang interfaces for shading models and materials, the built-in Unlit and Standard
  models, and ngen's forward shader.
- `ngen_compile_material`, the CMake function that builds a material and its shading model into
  one SPIR-V.
- `MaterialDescription`, `MaterialHandle` and `MaterialStore`: creating and destroying materials
  on an RHI device.

**Out (non-goals):**
- Lit shading for Unlit: it shades without lights.
- Photometric light units and exposure: light values are radiometric.
- Vertex layouts other than the one below.
- Transparency in use: a description's blend mode is the setting it will use.
- Compiling Slang at run time: the store accepts only finished SPIR-V.

## Constraints and key decisions

- Every C++ type is in namespace `ngen::renderer`, in the `ngen_renderer` target. It reaches the
  GPU only through `ngen::rhi::Device`.
- A material and its shading model are combined at build time by Slang's link-time
  specialisation: the forward shader declares `extern struct Model : IShadingModel;`, a shading
  model module declares `extern struct Material : I<Model>Material;` and ends with
  `export struct Model : IShadingModel = <its type>;`, and a material module ends with
  `export struct Material : I<Model>Material = <its type>;`. Each module is compiled to a
  `.slang-module` on its own and they are linked with the forward shader, because compiling them
  as sources in one `slangc` call is one unit and their declarations conflict.
- Each shading model owns its pins and the material interface that outputs them: a material is
  written for one shading model. A game adds a shading model by writing a module of that shape;
  built-in models are not replaced in place.
- A `MaterialDescription` is the one entry point for configuring how a surface renders, so later
  settings (transparency's stage, foliage's two-sided lighting) are added as fields with
  defaults that keep existing materials as they are.
- The vertex layout of every material is one interleaved binding 0 of stride 48: `position`
  (`R32G32B32Float`, offset 0, location 0), `normal` (`R32G32B32Float`, offset 12, location 1),
  `tangent` (`R32G32B32A32Float`, offset 24, location 2; xyz and the bitangent's sign in w) and
  `uv` (`R32G32Float`, offset 40, location 3).

## Modules and interfaces

### Shading interfaces  (ngen_renderer/shaders/material/shading.slang)

The Slang module every shading model and material imports: what a surface point offers a
material, and what a shading model provides.

**Interface:**
- `module shading;`, with `__exported import lighting;`, so a module that imports `shading` also
  sees the [Forward lighting](../lighting/lighting.md) spec's declarations.
- `public struct MaterialInput { public float3 worldPosition; public float3 worldNormal; public float4 worldTangent; public float2 uv; public float3 viewDirection; }`:
  the interpolated surface point; `worldNormal` is unit length, `worldTangent.w` is the
  bitangent's sign.
- `public interface IShadingModel { public float4 shade(MaterialInput input, LightSetData lights); }`: `lights` is the mesh's
  light set, for `lighting`'s `sumLights`; the colour and
  alpha of a surface point.

### Unlit  (ngen_renderer/shaders/material/unlit.slang)

The shading model that outputs its material's colour as it is.

**Interface:**
- `module unlit;`, importing `shading`.
- `public struct UnlitPins { public float3 color; public float alpha; }`
- `public interface IUnlitMaterial { public UnlitPins evaluate(MaterialInput input); }`
- `shade` ignores `lights` and returns `float4(color, alpha)`.

### Standard  (ngen_renderer/shaders/material/standard.slang)

The metallic-roughness shading model: a physically based BRDF over the mesh's lights, plus ambient
and emitted light.

**Interface:**
- `module standard;`, importing `shading`.
- `public struct StandardPins { public float3 albedo; public float alpha; public float3 normal; public float roughness; public float metalness; public float3 emissive; }`:
  `normal` is in tangent space, (0, 0, 1) for a flat surface; `roughness` and `metalness` are
  from 0 to 1.
- `public interface IStandardMaterial { public StandardPins evaluate(MaterialInput input); }`
- `shade` returns `float4(ambientLight() × albedo + sumLights(surface, worldPosition, lights) + emissive, alpha)`,
  where `surface` is an `ILitSurface` built from the pins and the input as *Requirements* says.

**Requirements:**
- The shading normal n is `normalize(T·nₜ.x + B·nₜ.y + N·nₜ.z)`, where nₜ is the pins'
  `normal`, N and T are the input's `worldNormal` and `worldTangent.xyz`, and
  B = `cross(N, T) × worldTangent.w`. A pins normal of (0, 0, 1) gives n = N.
- Roughness r is the pins' `roughness` clamped to [0.045, 1], and α = r², because a smaller
  α makes a highlight too thin to show and overflows half precision.
- F0 = `lerp(float3(0.04), albedo, metalness)`; the diffuse colour c = albedo × (1 − metalness).
- For one light, with l its `direction`, E its `radiance`, v the input's `viewDirection`,
  h = `normalize(l + v)`, NoL = `dot(n, l)`, NoV = `max(dot(n, v), 1e-4)`, NoH = `saturate(dot(n, h))`
  and LoH = `saturate(dot(l, h))`: `respond` is 0 when NoL ≤ 0, else
  (c / π + D × Vis × F) × E × NoL, where D = α² / (π × (NoH² × (α² − 1) + 1)²),
  Vis = 0.5 / (NoL × √(NoV² × (1 − α²) + α²) + NoV × √(NoL² × (1 − α²) + α²)) and
  F = F0 + (1 − F0) × (1 − LoH)⁵.
- Light values are radiometric: a light's radiance is used as it is, with no scale.

**Acceptance:**
- With albedo (1, 1, 1), metalness 0, roughness 1, a flat normal, black ambient and no emissive,
  a surface lit head on (l = n = v) by one directional light of radiance (π, π, π) shades to
  (1.01, 1.01, 1.01): diffuse 1 plus a specular of D × Vis × F × π = 0.01, with D = 1/π,
  Vis = 0.25 and F = 0.04. With an empty light set it shades to black; with ambient
  (0.2, 0.2, 0.2) and albedo (0.5, 0.25, 1) and no lights, to (0.1, 0.05, 0.2).

### Forward shader  (ngen_renderer/shaders/material/forward.slang)

ngen's mesh shader: entry points `vertexMain` and `fragmentMain`, calling the linked shading
model.

**Requirements:**
- It reads a frame block (`[[vk::binding(0, 0)]]`, 16 bytes: `float4 rotation` holding
  (a, b, c, d)), the light pool (declared by `lighting`,
  `[[vk::binding(1, 0)]]`), a camera block (`[[vk::binding(0, 1)]]`, 144 bytes: `column_major
  float4x4 view`, `column_major float4x4 projection`, then `float4 position`) and the mesh's push
  constants (`[[vk::push_constant]]`, 112 bytes: `column_major float4x4 world` then `LightSetData
  lights`), with the vertex layout above. Matrices are column-major and
  multiply column vectors, `mul(M, p)`.
- `vertexMain` outputs the clip position `mul(projection, mul(view, mul(world, position)))`, with
  its (x, y) then rotated to (a·x + b·y, c·x + d·y); the world position;
  the world normal and the world tangent's xyz (each `mul(world, float4(v, 0))`, normalised;
  correct for worlds with uniform scale); the tangent's w; and the uv.
- `fragmentMain` builds a `MaterialInput` from them, normalising the interpolated normal and
  tangent, with `viewDirection` the unit vector from the world position to the camera's position
  (the unit normal when they coincide), and returns `shade(input, lights)` of a `Model` instance.
- A material's own values are declared in its module: its parameter block at
  `[[vk::binding(0, 2)]]` as a `ConstantBuffer`, texture i at `[[vk::binding(1 + 2i, 2)]]` and its
  sampler at `[[vk::binding(2 + 2i, 2)]]`.

### ngen_compile_material  (cmake/materials.cmake)

Builds a material and its shading model into one SPIR-V at build time.

**Interface:**
- `ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv>)`

**Requirements:**
- It compiles `lighting.slang` (with its folder on the import path), `shading.slang`, the shading
  model (a built-in named by its name, or a game's
  module by path) and the material, each to a `.slang-module` with ngen's material shader folder
  on the import path, then links them with `forward.slang` to SPIR-V 1.3, as
  `ngen_compile_slang` compiles (`-target spirv -profile spirv_1_3 -fvk-use-entrypoint-name`,
  both entry points).
- The output is rebuilt when `forward.slang`, `lighting.slang`, `shading.slang`, the model's source or the
  material's source changes. A material that names no export, or
  one for another model's interface, fails the build.
- A relative material or model path is resolved from the calling folder's source directory,
  and a relative `OUTPUT` from its binary directory. A `MODEL` other than `unlit` or `standard`
  is a path to the game's model module, whose folder is added to the import path so its
  material imports it by name. A missing `MODEL` or `OUTPUT`, or an extra argument, stops
  configure with the function's usage.
- A material imports only `shading`, `lighting` and its model: a module that a precompiled module imports
  must itself be among the linked modules, and the function links only these.
- The function is available to every project that adds ngen with `add_subdirectory`.

### MaterialStore  (ngen_renderer/include/ngen/renderer/material.h)

Owns the materials made on a device: for each, its shader, pipeline, parameter buffer and bind
group, named by a handle.

**Interface:**
- `using MaterialHandle = rhi::Handle<struct MaterialTag>`
- `struct MaterialTexture { rhi::TextureHandle texture; rhi::SamplerHandle sampler; }`
- `constexpr uint32_t kMaxMaterialTextures = 16`: the most textures a material has, because the
  RHI allows 16 `SampledTexture` and 16 `Sampler` bindings across a pipeline, and the `Frame` and
  `Pass` groups hold none. Raising it for devices with more is a change to this constant and the
  RHI's limit.
- `struct MaterialDescription { std::span<const std::byte> spirv; std::vector<std::byte> parameters; std::vector<MaterialTexture> textures; rhi::BlendMode blend = rhi::BlendMode::Opaque; rhi::CullMode cull = rhi::CullMode::Back; rhi::FrontFace frontFace = rhi::FrontFace::CounterClockwise; bool depth = true; }`:
  `spirv` is `ngen_compile_material`'s output, copied by `create`; `parameters` are the bytes of
  the material's parameter block; `depth` makes the pipeline test and write depth
  (`DepthState{true, true, Greater}`), for a stage with depth.
- `struct MaterialBinding { rhi::PipelineHandle pipeline; rhi::BindGroupHandle group; }`: `group`
  is null for a material with no parameters and no textures.
- `class MaterialStore`, move-only (a moved-from store holds no device and no materials, and may
  only be destroyed or assigned to), constructed as
  `MaterialStore(rhi::Device&, rhi::BindGroupLayout frameLayout, rhi::BindGroupLayout passLayout)`:
  the device it creates on (not owned; it must outlive the store), and the layouts of the groups
  bound at `BindingSlot::Frame` and `BindingSlot::Pass` with its materials, `{0: UniformBuffer, 1: UniformBuffer}` over the frame block and the light pool and `{0:
  UniformBuffer}` over the camera block above:
  - `std::expected<MaterialHandle, ngen::Error> create(const MaterialDescription&)`
  - `void destroy(MaterialHandle)`: ignores a null or stale handle.
  - `const MaterialBinding *find(MaterialHandle) const`: null for a null or stale handle.
  - `size_t size() const`: live materials.
  - `static rhi::BindGroupLayout groupLayout(const MaterialDescription&)`: the material's group
    layout: `0: UniformBuffer` when `parameters` is not empty, then for texture i
    `1 + 2i: SampledTexture` and `2 + 2i: Sampler`, in that order.

**Requirements:**
- A description and its `spirv` agree, as the caller's contract: `parameters` are byte for byte
  the material's parameter block; the material declares binding 0 of set 2 exactly when
  `parameters` is not empty; texture i is at bindings 1 + 2i (texture) and 2 + 2i (sampler); and
  the material declares no other bound resource. The store cannot check this.
- `create` checks first: `spirv` is not empty and its size is a multiple of 4; `parameters`' size
  is a multiple of 16 and at most 16384 (the uniform size every Vulkan device supports);
  `textures` holds at most `kMaxMaterialTextures` entries. A breach returns `InvalidArgument`
  whose message begins `create:` and names the field, and creates nothing.
- `create` then creates, in order: the shader; the pipeline (entry points `vertexMain` and
  `fragmentMain`, the vertex layout above, `TriangleList`, the description's `cull`, `frontFace`
  and `blend`, groups `Frame` = `frameLayout`, `Pass` = `passLayout`
  and `Material` = `groupLayout(description)`, `pushConstantSize` 112, and the depth state `depth` gives, or none); a host-visible `Uniform` buffer of
  `parameters`' size holding them, when not empty; and the bind group over the buffer and each
  texture and sampler, when the layout is not empty.
- When any step fails, `create` destroys what it created for that material and returns the error
  as the device gave it. Texture and sampler handles are checked by the device.
- `destroy` destroys the material's bind group, buffer, pipeline and shader; the device frees
  them once the frames using them have finished. Destroying the store destroys every material
  still live.

**Acceptance (against `FakeDevice`):**
- A description with 16 parameter bytes and one texture t with sampler s creates one shader, one
  pipeline whose description has one binding `{0, 48}`, the four attributes above, `Material`
  layout `{0: UniformBuffer, 1: SampledTexture, 2: Sampler}`, `Frame` and `Pass` layouts equal to
  those the store was given, `pushConstantSize` 112 and depth `{true, true, Greater}`; one `Uniform` buffer
  of 16 bytes holding the parameters; and one group with entries `{0: buffer, 1: t, 2: s}`.
  `find` gives that pipeline and group.
- A description with no parameters and no textures creates a shader and a pipeline with an
  empty `Material` layout, no buffer and no group; `find` gives a null group.
- With `depth` false the pipeline has the default `DepthState`; with `blend` `Alpha` its blend is
  `Alpha`.
- Empty `spirv`, `parameters` of 12 bytes, `parameters` of 16400 bytes and 17 textures each
  return `InvalidArgument` naming the field and create nothing. 16 textures and 16 parameter bytes
  create a material whose `Material` layout has 33 bindings.
- When the bind group fails (a destroyed texture), `create` returns the device's error and
  `liveShaders()`, `livePipelines()`, `liveBuffers()` and `liveBindGroups()` return to their
  values before it once frames complete.
- `destroy` of a material, then `completeFrames()` and a `beginFrame`, returns the live counts to
  their values before `create`; `find` on its handle is then null, and `destroy` again does
  nothing. Destroying a store with two live materials does the same for both.

**Acceptance (build):**
- A test material for each built-in model, and a test-only shading model given by path with a
  material for it, each compiled through `ngen_compile_material`, are valid SPIR-V 1.3 for
  Vulkan 1.1 with entry points `vertexMain` and `fragmentMain`.

**Acceptance (a `gpu` test: real Vulkan device, validation on):** creating a material from each
test material, with `depth` true and false, sends no `Warning` or `Error` to the sink; among them
is a material with a parameter block and two textures, which declares and uses binding 0 and
bindings 1 to 4 of set 2.

## Pending changes

### Shared Slang module build  [ready]

**Blocked by:** none
**Milestone:** [Material builds](../../../README.md)

**Brief:** One CMake helper compiles a Slang source to a `.slang-module` and records the files it
reads, so the module is rebuilt when any of them changes. ngen's own modules (`lighting`,
`shading`, `unlit`, `standard`) are compiled once per build tree and every material links those,
in place of each material compiling its own copies. The lighting build test compiles its modules
through the same helper, and the material build test copies ngen's whole shader folder.

**Changes:**
- **Add** (Modules and interfaces): a module block, before *ngen_compile_material*:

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
    through other imports, and is not rebuilt when none has.
  - Relative `source` paths resolve from the calling folder's source directory, a relative
    `OUTPUT` from its binary directory. A missing `OUTPUT`, or an extra argument, stops configure
    with the function's usage. Relative `IMPORT_PATH` folders resolve from the calling folder's
    source directory, as `source` does.
  - It is available to every project that adds ngen with `add_subdirectory`.

  **Acceptance (build):**
  - A module built with it is compiled again (its own rule runs, seen apart from any link) after
    its source is touched, after a module it imports indirectly is touched, and after a file it
    `#include`s is touched, and its rule does not run when nothing has changed.

- **Replace** (ngen_compile_material › Requirements): "It compiles `lighting.slang` (with its
  folder on the import path), `shading.slang`, the shading model (a built-in named by its name,
  or a game's module by path) and the material, each to a `.slang-module` with ngen's material
  shader folder on the import path, then links them" with: "ngen's `lighting`, `shading`,
  `unlit` and `standard` modules are each compiled once per build tree, through
  `ngen_compile_slang_module`, into one folder shared by every material. A game's shading model
  given by path, and the material, are each compiled through `ngen_compile_slang_module` beside
  the material's output, with ngen's material and lighting shader folders and the model's folder
  on the import path. The link takes `forward.slang`, the shared `lighting` and `shading`
  modules, the one model the material names (the shared `unlit` or `standard` module, or the
  game's model module) and the material's module, and no other module".
- **Replace** (ngen_compile_material › Requirements): "The output is rebuilt when
  `forward.slang`, `lighting.slang`, `shading.slang`, the model's source or the material's
  source changes." with: "The output is rebuilt when `forward.slang`, or the source of any
  module it links, changes, and not when none has."

**Read first:** `cmake/materials.cmake`, `cmake/shaders.cmake`, `ngen_renderer/tests/CMakeLists.txt`
(the material and lighting build tests), `ngen_renderer/tests/material_build.cmake`,
`ngen_renderer/tests/material_build/CMakeLists.txt`, `ngen_renderer/tests/material_parent/CMakeLists.txt`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| cmake/materials.cmake `ngen_compile_slang_module`, `ngen_compile_material` | modify | config |
| ngen_renderer/tests/CMakeLists.txt (lighting build test, material build tests) | modify | config |
| ngen_renderer/tests/material_build.cmake | modify | config |
| ngen_renderer/tests/material_build/CMakeLists.txt | modify | config |

**Fixed:** the function name and signature above; `ngen_compile_material`'s signature is
unchanged; `slangc`'s depfile target is the `-o` path as given, so the rule passes the same
absolute path to `-o`, `OUTPUT` and `DEPFILE`.
**Free:** the shared modules' folder and how the one rule per shared module is defined once
(for instance by a custom target that owns them, which each material's link depends on); the
helper's internal structure; the tests.
**Guardrails:**
- Each shared module has exactly one rule in the build tree, defined in one directory; a
  material in any directory, including a project that adds ngen with `add_subdirectory`,
  depends on it at the target level as well as on the module file, so its link runs after the
  module is built.
- Each rule creates its output folder first, because slangc reports success without writing
  when the folder is missing.
- The link rule keeps its explicit `DEPENDS` on `forward.slang` and every module it names.
- `material_build.cmake` copies `ngen_renderer/shaders` whole and the test `shaders` folder
  whole, so a new shader folder needs no edit to the test.

**Done when:**
- *Agent-checkable:* the helper's acceptance and `ngen_compile_material`'s rebuild acceptance are
  covered by build tests, on the repo's generator (Visual Studio on Windows, the macOS preset's
  on macOS) · two materials in one project link the same shared `lighting.slang-module` file ·
  the lighting build test's modules are compiled through `ngen_compile_slang_module` · tests and
  build pass, existing ones each checking what it checked (`T-kept-tests`) · a build test of a
  parent project that adds ngen with `add_subdirectory` and has two sibling subdirectories, each
  calling `ngen_compile_material`, builds both materials from a clean tree, compiles each shared
  module exactly once, and links both after it.
- *Human check:* run `ctest --test-dir build/windows -C Debug -R "MaterialBuild|LightingBuild"`
  and see them pass; build the example and see it draw as before.

**Delegation:** Sonnet implementer, full review: it changes the build function games call.

### Material helper modules  [ready]

**Blocked by:** [Materials](material.md) › `Shared Slang module build`
**Milestone:** [Material builds](../../../README.md)

**Brief:** A material, or a game's shading model, may import helper modules of its own, kept in
its folder or below it, and those may import further helpers. The link finds them on the import
path and compiles them from source, and the material is rebuilt when any module it imports,
directly or indirectly, changes.

**Changes:**
- **Replace** (ngen_compile_material › Requirements): "A material imports only `shading`,
  `lighting` and its model: a module that a precompiled module imports must itself be among the
  linked modules, and the function links only these." with: "A material or game model may import
  helper modules found on the import path: the material's folder and the model's folder, besides
  ngen's shader folders. A helper in a subfolder is imported by its dotted path
  (`import helpers.noise;` for `helpers/noise.slang`). The link compiles each helper from source,
  because the import path comes ahead of every module argument in the link's `slangc` call. The
  link rule also writes a depfile and gives it to CMake (`DEPFILE`), keeping its explicit
  `DEPENDS`, so the output is rebuilt when a helper, or a helper's own import, changes."
- **Add** (ngen_compile_material › Acceptance (build)): "A material importing a helper module in
  a subfolder of its own folder, which imports a second helper, builds to valid SPIR-V 1.3 for
  Vulkan 1.1; touching the second helper rebuilds the output, and building again with nothing
  changed does not."

**Read first:** `cmake/materials.cmake`, `ngen_renderer/tests/material_build.cmake`,
`ngen_renderer/tests/material_build/CMakeLists.txt`, `ngen_renderer/tests/shaders/materials/unlit_textured.slang`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| cmake/materials.cmake `ngen_compile_material` | modify | config |
| ngen_renderer/tests/shaders/materials/ (a material with two nested helpers) | create | code |
| ngen_renderer/tests/material_build.cmake, material_build/CMakeLists.txt | modify | config |
| ngen_renderer/tests/CMakeLists.txt (SPIR-V validation of the new material) | modify | config |

**Fixed:** in the link's `slangc` call, every `-I` comes before `forward.slang` and the module
arguments; the material's folder is on the import path of both the material's module rule and
the link.
**Free:** the test material's and helpers' names and contents; the tests.
**Guardrails:** helpers are compiled from source at the link, found through the import path;
the function does not list them, parse depfiles or compile them to modules of their own, because
slangc uses a `.slang-module` it finds without checking it is current.

**Done when:**
- *Agent-checkable:* the new acceptance criterion is covered by the material build tests · tests
  and build pass, existing ones each checking what it checked (`T-kept-tests`).
- *Human check:* none beyond the milestone check, which this change's tests prove: the material
  build tests pass in `ctest`.

**Delegation:** Sonnet implementer, full review: it changes the build function games call.

### Material model path check  [ready]

**Blocked by:** [Materials](material.md) › `Material helper modules`
**Milestone:** [Material builds](../../../README.md)

**Brief:** A `MODEL` that names neither built-in model and no existing file stops configure,
naming the value given, so a misspelt built-in name such as `Unlit` is not reported as a missing
file at build time.

**Changes:**
- **Add** (ngen_compile_material › Requirements): "A `MODEL` other than `unlit` or `standard`
  whose resolved path is not an existing file stops configure with a message naming the
  `MODEL` value as given, its resolved path, and the built-in names `unlit` and `standard`."
- **Add** (ngen_compile_material › Acceptance (build)): "Configuring a project that calls
  `ngen_compile_material` with `MODEL Unlit` fails, and the output names `Unlit`, `unlit` and
  `standard`."

**Read first:** `cmake/materials.cmake`, `ngen_renderer/tests/material_build.cmake`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| cmake/materials.cmake `ngen_compile_material` | modify | config |
| ngen_renderer/tests/material_build.cmake, material_build/CMakeLists.txt, tests/CMakeLists.txt | modify | config |

**Free:** the message's wording beyond what it names; how the test configures the failing call
apart from the passing ones (so the other build tests still configure); the tests.
**Guardrails:** names are matched exactly: `unlit` and `standard` are the built-in names, and any
other value is a path.

**Done when:**
- *Agent-checkable:* the new acceptance criterion is covered by a build test · tests and build
  pass, existing ones each checking what it checked (`T-kept-tests`).
- *Human check:* none beyond the milestone check: change a material's `MODEL` in the example to
  `Unlit`, configure, and read the message.

**Delegation:** Sonnet implementer, light review: a configure-time check that nothing relies on.

