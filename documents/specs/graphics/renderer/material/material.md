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
- `ngen_compile_slang_module`, the CMake function that compiles one Slang source to a
  `.slang-module`, and `ngen_compile_material`, the CMake function that builds a material and its
  shading model into one SPIR-V.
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

### ngen_compile_material  (cmake/materials.cmake)

Builds a material and its shading model into one SPIR-V at build time.

**Interface:**
- `ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv>)`

**Requirements:**
- ngen's `lighting`, `shading`, `unlit` and `standard` modules are each compiled once per build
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
- The link takes `forward.slang`, the shared `lighting` and `shading` modules, the one model the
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
- A material importing a helper module in a subfolder of its own folder, which imports a second
  helper, builds to valid SPIR-V 1.3 for Vulkan 1.1; touching the second helper rebuilds the
  output, and building again with nothing changed does not.
- A game shading model given by path that imports a helper kept in a subfolder of its own folder
  builds, with a material for it, to valid SPIR-V 1.3 for Vulkan 1.1, and touching that helper
  rebuilds the output.
- Configuring a project that calls `ngen_compile_material` with `MODEL Unlit` fails, and the
  output names `Unlit`, `unlit` and `standard`.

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
- Two materials in one project link one shared `lighting.slang-module` file, and building the
  second compiles none of ngen's modules again. Touching a shared module no linked model uses
  (`standard.slang` for an Unlit material) rebuilds that module and links no material again.
- A project that adds ngen with `add_subdirectory` and has two sibling subdirectories, each
  calling `ngen_compile_material`, builds both materials from a clean tree, compiles each shared
  module exactly once, and links both after it.

**Acceptance (a `gpu` test: real Vulkan device, validation on):** creating a material from each
test material, with `depth` true and false, sends no `Warning` or `Error` to the sink; among them
is a material with a parameter block and two textures, which declares and uses binding 0 and
bindings 1 to 4 of set 2.

## Pending changes

### Per-mesh data accessor  [ready]

**Blocked by:** none
**Milestone:** [Material shape](../../../README.md)

**Brief:** The mesh's 112 bytes of push constants move out of `forward.slang` into a shared `mesh`
module, and every shader reads them through that module's one accessor, so where per-mesh data
lives can change in one place.

**Changes:**
- **Add** (Modules and interfaces, a module before *Forward shader*):

  > ### Mesh data  (ngen_renderer/shaders/material/mesh.slang)
  >
  > The Slang module that holds a mesh's per-draw data: its world transform and its light set.
  >
  > **Interface:**
  > - `module mesh;`, importing `lighting` for `LightSetData`.
  > - `public struct MeshData { public column_major float4x4 world; public LightSetData lights; }`:
  >   112 bytes, `world` at offset 0 and `lights` at 64.
  > - `public MeshData meshData()`: the current draw's data.
  >
  > **Requirements:**
  > - The data is the mesh's push constants (`[[vk::push_constant]]`, 112 bytes), declared in this
  >   module only and read only through `meshData`. The size is frozen at 112 bytes, because
  >   `MaterialStore` makes every pipeline with a `pushConstantSize` of 112.
- **Replace** (Forward shader › Requirements): "and the mesh's push constants
  (`[[vk::push_constant]]`, 112 bytes: `column_major float4x4 world` then `LightSetData
  lights`)" → "and the mesh's `world` and `lights`, read through `mesh`'s `meshData()`".
- **Replace** (ngen_compile_material › Requirements): "ngen's `lighting`, `shading`, `unlit` and
  `standard` modules" → "ngen's `lighting`, `mesh`, `shading`, `unlit` and `standard` modules", and
  "The link takes `forward.slang`, the shared `lighting` and `shading` modules" → "The link takes
  `forward.slang`, the shared `lighting`, `mesh` and `shading` modules".
- **Add** (MaterialStore › Acceptance (build)): "A linked test material's SPIR-V declares exactly
  one push-constant block, of 112 bytes, holding `world` at offset 0 and `lights` at 64, and
  `forward.slang` declares no push constant of its own."

**Read first:** `ngen_renderer/shaders/material/forward.slang`,
`ngen_renderer/shaders/lighting/lighting.slang` (a module that declares a bound global another
module reads), `cmake/materials.cmake`, `ngen_renderer/tests/CMakeLists.txt`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/shaders/material/mesh.slang | create | code |
| ngen_renderer/shaders/material/forward.slang | modify | code |
| cmake/materials.cmake (shared module list, link) | modify | config |
| ngen_renderer/tests/CMakeLists.txt and a check script | modify | config |

**Fixed:** `mesh.slang` opens with `// Spec: material. Behaviour changes go through it.` The module
name `mesh`, `MeshData`'s layout and the accessor's name `meshData`. The C++ side (the renderer's
push-constant writes, `pushConstantSize` 112) is unchanged.
**Free:** the push-constant variable's own name, and how the build test reads the SPIR-V
(`spirv-dis`, or `slangc -reflection-json`).
**Guardrails:** the `mesh` module is a shared module, compiled once with the others and linked
into every material, as `lighting` is.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test · the build and all tests pass,
  existing ones each checking what it checked, the `gpu` material test included · a grep finds
  `push_constant` in `mesh.slang` only, among ngen's shaders.
- *Human check:* run `example_mesh`: the cube turns and is lit as before.

**Delegation:** Sonnet implementer, light review: a move behind an unchanged binary interface.

### Shading model surface  [ready]

**Blocked by:** none
**Milestone:** [Material shape](../../../README.md)

**Brief:** `IShadingModel` declares each model's surface as an associated type, a small integer ID
and whether the model can be deferred, so a later deferred path can choose and tag models
without changing them.

**Changes:**
- **Replace** (Shading interfaces › Interface): "`public interface IShadingModel { public float4
  shade(MaterialInput input, LightSetData lights); }`" →
  "`public interface IShadingModel { associatedtype Surface; static const uint kId; static const
  bool kDeferrable; public float4 shade(MaterialInput input, LightSetData lights); }`: `Surface` is
  the struct its materials output, the model's pins; `kId` is the model's ID, from 0 to 15
  because a G-buffer stores it in four stencil bits, and unique among the models a game links;
  `kDeferrable` is false when the model's surface cannot be stored in a G-buffer or the model
  does its own lighting, so it can only be drawn forward."
- **Add** (Constraints and key decisions): "A shading model's material interface returns the
  model's `Surface` from `evaluate`. ngen's models take IDs 0 and 1; a game's models take 2 to
  15."
- **Add** (Unlit › Interface): "`Surface` is `UnlitPins`, `kId` is 0 and `kDeferrable` is true."
- **Add** (Standard › Interface): "`Surface` is `StandardPins`, `kId` is 1 and `kDeferrable` is
  true."
- **Add** (MaterialStore › Acceptance (build)): "Unlit's `kId` is 0 and Standard's is 1, and both
  are deferrable, read from a model linked as `Model` through `ngen_compile_material`. A shading
  model given by path that omits `Surface`, `kId` or `kDeferrable` fails the build."

**Read first:** `ngen_renderer/shaders/material/shading.slang`, `unlit.slang`, `standard.slang`,
`ngen_renderer/tests/shaders/models/`, `ngen_renderer/tests/material_build.cmake`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/shaders/material/shading.slang `IShadingModel` | modify | code |
| ngen_renderer/shaders/material/unlit.slang, standard.slang | modify | code |
| ngen_renderer/tests/shaders/models/test_model.slang, helped_model.slang | modify | code |
| ngen_renderer/tests (build tests) | modify | config |

**Fixed:** the requirement names `Surface`, `kId` and `kDeferrable`. `UnlitPins`,
`StandardPins`, `IUnlitMaterial` and `IStandardMaterial` keep their names, so materials are
unchanged. The test-only models take `kId` 2 and 3 and `kDeferrable` false.
**Free:** how the test reads a linked model's constants (a test shader that outputs them, read
from the SPIR-V, for instance), and whether `kId` and `kDeferrable` carry `public`.
**Guardrails:** the constants are read through the linked `Model` type, as the forward shader
sees it, so the test proves they survive link-time specialisation.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test · the build and all tests pass,
  existing ones each checking what it checked.
- *Human check:* none visible beyond the build; run `example_mesh` and the cube draws as before.
  The milestone check proves the rest.

**Delegation:** Sonnet implementer, light review: Slang declarations no C++ relies on yet.

### Material parameter block  [ready]

**Blocked by:** [Materials](material.md) › `Per-mesh data accessor`, [Example application](../../../examples/example.md)
**Milestone:** [Material shape](../../../README.md)

**Brief:** A material declares all its parameters, values and resources alike, as one
`ParameterBlock` at set 2, and the build fails when a material resource lands anywhere else. A
material with no values has its textures from binding 0.

**Changes:**
- **Replace** (Forward shader › Requirements): "A material's own values are declared in its
  module: its parameter block at `[[vk::binding(0, 2)]]` as a `ConstantBuffer`, texture i at
  `[[vk::binding(1 + 2i, 2)]]` and its sampler at `[[vk::binding(2 + 2i, 2)]]`." → "A material
  declares its parameters, values and resources alike, as the fields of one struct `P` in
  `[[vk::binding(0, 2)]] ParameterBlock<P>`, and declares no other bound global. Slang puts the
  block's values, when it has any, in a uniform buffer at binding 0, and its resources after it in
  declaration order: texture i and its sampler are the block's `Texture2D` and `SamplerState`
  fields at `materialTextureBinding(i, hasValues)` and `materialSamplerBinding(i, hasValues)`."
- **Add** (MaterialStore › Interface): "`constexpr uint32_t materialTextureBinding(size_t index,
  bool hasParameters)` and `constexpr uint32_t materialSamplerBinding(size_t index, bool
  hasParameters)`: texture i's binding is 1 + 2i with parameters and 2i without; its sampler's is
  one more."
- **Replace** (MaterialStore › Interface, `groupLayout`): "then for texture i `1 + 2i:
  SampledTexture` and `2 + 2i: Sampler`" → "then for texture i
  `materialTextureBinding(i, hasParameters): SampledTexture` and
  `materialSamplerBinding(i, hasParameters): Sampler`, `hasParameters` being `parameters` not
  empty"; the group `create` makes uses the same bindings.
- **Replace** (MaterialStore › Requirements, the caller's contract): "the material declares
  binding 0 of set 2 exactly when `parameters` is not empty; texture i is at bindings 1 + 2i
  (texture) and 2 + 2i (sampler); and the material declares no other bound resource" → "the
  material's block has values exactly when `parameters` is not empty; its resources are texture
  and sampler pairs, texture i the 2i-th resource and its sampler the next; and it declares no
  other bound resource. `ngen_compile_material` checks that the material's resources are in set
  2; the store cannot check the rest."
- **Add** (ngen_compile_material › Requirements): "The link also writes the program's reflection
  (`-reflection-json <output>.json`), and the rule then checks it with a CMake script
  (`cmake -P`): every global parameter other than ngen's own (`frame` at set 0 binding 0,
  `lightPool` at set 0 binding 1, `camera` at set 1 binding 0, and `mesh`'s push constants) must
  be one `ParameterBlock` at set 2. Any other parameter, a loose resource in any set or a second
  block, fails the build with a message naming the output, the parameter and where it
  is: `ngen_compile_material: <output name>: '<parameter>' <where>; a
  material's resources belong in its ParameterBlock at set 2`, where `<where>` is `is at set <s>
  binding <b>` for a loose resource or value, `is a ParameterBlock at set <s>` for a block, and `is
  a push constant` for a push constant. A failing check leaves no SPIR-V
  output, so the next build runs the rule again."
- **Add** (MaterialStore › Acceptance (against `FakeDevice`)): "A description with no
  parameters and one texture t with sampler s has `Material` layout `{0: SampledTexture, 1:
  Sampler}` and a group with entries `{0: t, 1: s}`. 16 textures and no parameters give a
  `Material` layout of 32 bindings, 0 to 31."
- **Add** (ngen_compile_material › Acceptance (build)): "A material declaring, beside its block,
  `[[vk::binding(1, 0)]] Texture2D` fails the build, and the output names the texture, set 0 and
  binding 1; so does one with an undecorated loose texture (which Slang places in set 0), and one
  with a second `ParameterBlock` at set 3, whose message says `is a ParameterBlock at set 3`; and
  one with a loose value global (`uniform float4 tint;` outside its block), named in the message.
  Each leaves no SPIR-V output. The project's own test materials and the example's
  pass the check."
- **Replace** (MaterialStore › Acceptance (a `gpu` test)): "among them is a material with a
  parameter block and two textures, which declares and uses binding 0 and bindings 1 to 4 of set
  2" → "among them are a material whose block has values and two textures, at bindings 0 to 4 of
  set 2, and one whose block has one texture and no values, at bindings 0 and 1".
- **Replace** (Example application › Mesh example, its constraint on the material): "Its parameter
  block is 32 bytes:" → "Its `ParameterBlock` at set 2 holds 32 bytes of values:".

**Read first:** [Materials](material.md) and its code: `ngen_renderer/source/material.cpp`,
`ngen_renderer/include/ngen/renderer/material.h`, `cmake/materials.cmake`,
`ngen_renderer/tests/material_build.cmake`, `ngen_renderer/tests/shaders/materials/`,
`example/mesh/mesh_material.slang`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/include/ngen/renderer/material.h, source/material.cpp `groupLayout`, `create` | modify | code |
| cmake/materials.cmake `ngen_compile_material` | modify | config |
| cmake/material_reflection_check.cmake | create | config |
| ngen_renderer/tests/shaders/materials/*.slang (each with bound resources) | modify | code |
| ngen_renderer/tests (a texture-only material, the failing materials, build tests) | create / modify | code |
| example/mesh/mesh_material.slang | modify | code |

**Fixed:** The `<where>` wording above. `cmake/material_reflection_check.cmake` opens with `# Spec: material. Behaviour
changes go through it.` The error message above. Reflection JSON from slangc 2026.17 reports a
`ParameterBlock` as `"binding": {"kind": "subElementRegisterSpace", "index": <set>}`, a loose
resource as `{"kind": "descriptorTableSlot", "index": <binding>}` with a `"space"` key giving its
set, absent for set 0, and push constants by their own kind; the check reads the set from these.
A parameter block with only resources starts them at binding 0 (checked with slangc 2026.17).
**Free:** the check's script structure, the helper functions' placement in `material.h`, and the
failing test materials' names.
**Guardrails:** the check identifies ngen's parameters by name and binding together, so a
material resource placed at an engine binding still fails. The check runs inside the link's rule,
so it runs for every material in every project that uses `ngen_compile_material`.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · the build and
  all tests pass on Windows and macOS, existing ones each checking what it checked
  (`T-kept-tests`: the texture-binding expectations change only where a material has no values) ·
  a grep finds no `vk::binding(` with set 2 outside a `ParameterBlock` declaration in ngen's and
  the example's materials.
- *Human check:* run `example_mesh`: the cube looks as before. Then add a global
  `Texture2D stray;` to `example/mesh/mesh_material.slang`, use it in `evaluate`, build, and see the
  build fail naming `stray`; remove it.

**Delegation:** Sonnet implementer, full review: a shared build function every material goes
through, and a public layout rule.

### Material layout check  [ready]

**Blocked by:** [Materials](material.md) › `Material parameter block`, [Example application](../../../examples/example.md)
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
  binds only these."
- **Add** (Modules and interfaces, a module after *MaterialStore*):

  > ### Material layout checks  (ngen_renderer/include/ngen/renderer/material_layout.h)
  >
  > The C++ side of a material's generated layout: its value types, and the macros a game uses to
  > check its parameter struct and textures against it at compile time.
  >
  > **Interface:**
  > - `struct MaterialField { uint32_t offset; uint32_t size; }` and `struct MaterialResource {
  >   uint32_t binding; rhi::BindingKind kind; }`, each with a defaulted `operator==`.
  > - `NGEN_CHECK_MATERIAL_SIZE(Type, layout)`: `sizeof(Type)` equals `layout::kParameterSize`.
  > - `NGEN_CHECK_MATERIAL_FIELD(Type, field, layout)`: `offsetof(Type, field)` and the member's
  >   size equal `layout::fields::field`'s.
  > - `NGEN_CHECK_MATERIAL_TEXTURE(index, texture, sampler, layout)`: `layout::resources::texture`
  >   is `{materialTextureBinding(index, hasValues), SampledTexture}` and `sampler` is
  >   `{materialSamplerBinding(index, hasValues), Sampler}`, `hasValues` being
  >   `layout::kParameterSize != 0`.
  >
  > **Requirements:**
  > - Each macro is one `static_assert` whose message names the macro's type or field and the
  >   layout, so a mismatch stops the build at the game's own source line. A field or resource the
  >   material does not have fails to compile, as an unknown name in the layout's namespace.
- **Add** (MaterialStore › Acceptance (build), or the new module's): "For the test material with
  a `float4 tint` and two textures, the header gives `kParameterSize` 16, `fields::tint` {0, 16},
  and `baseTexture` {1, SampledTexture}, `baseSampler` {2, Sampler}, `maskTexture` {3,
  SampledTexture}, `maskSampler` {4, Sampler}. A C++ struct matching it, checked with every macro,
  compiles; a struct with its fields swapped, one with an extra field, and a texture checked at
  the wrong index each fail the build, with the compiler output naming the field or texture. A
  material whose block holds a `StructuredBuffer`, built with `LAYOUT_HEADER`, fails the build
  naming it."
- **Add** (Example application › Mesh example): "The cube's values are a C++ struct
  `MeshParameters { std::array<float, 4> albedoAlpha; std::array<float, 4> roughnessMetalness; }`,
  checked with `NGEN_CHECK_MATERIAL_SIZE` and `NGEN_CHECK_MATERIAL_FIELD` for both fields against
  the layout header `ngen_compile_material` writes for `mesh_material.slang`; the description's
  `parameters` are its bytes."

**Read first:** [Materials](material.md) and its code (`cmake/materials.cmake` and the reflection
check the parameter-block change adds), `ngen_renderer/tests/material_build.cmake`,
`example/CMakeLists.txt` `example_add_material`, `example/mesh/mesh.cpp` `makeParameters`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/include/ngen/renderer/material_layout.h | create | code |
| cmake/materials.cmake, the reflection script | modify | config |
| ngen_renderer/tests (build tests, a compile-fail project) | create / modify | code |
| example/CMakeLists.txt `example_add_material` | modify | config |
| example/mesh/mesh.cpp `makeParameters` | modify | code |

**Fixed:** `material_layout.h` opens with `// Spec: material. Behaviour changes go through it.`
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
