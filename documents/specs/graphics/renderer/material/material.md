# Materials — Spec

> - **Template:** v1 · **ID:** material
> - **Status:** ready
> - **Blocked by:** [RHI](../../rhi.md)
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
- Lights and lighting: a shading model in this spec shades without lights.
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
- `module shading;`
- `public struct MaterialInput { public float3 worldPosition; public float3 worldNormal; public float4 worldTangent; public float2 uv; }`:
  the interpolated surface point; `worldNormal` is unit length, `worldTangent.w` is the
  bitangent's sign.
- `public interface IShadingModel { public float4 shade(MaterialInput input); }`: the colour and
  alpha of a surface point.

### Unlit  (ngen_renderer/shaders/material/unlit.slang)

The shading model that outputs its material's colour as it is.

**Interface:**
- `module unlit;`, importing `shading`.
- `public struct UnlitPins { public float3 color; public float alpha; }`
- `public interface IUnlitMaterial { public UnlitPins evaluate(MaterialInput input); }`
- `shade` returns `float4(color, alpha)`.

### Standard  (ngen_renderer/shaders/material/standard.slang)

The metallic-roughness shading model. Until lights exist it outputs its emitted and base colour.

**Interface:**
- `module standard;`, importing `shading`.
- `public struct StandardPins { public float3 albedo; public float alpha; public float3 normal; public float roughness; public float metalness; public float3 emissive; }`:
  `normal` is in tangent space, (0, 0, 1) for a flat surface; `roughness` and `metalness` are
  from 0 to 1.
- `public interface IStandardMaterial { public StandardPins evaluate(MaterialInput input); }`
- `shade` returns `float4(albedo + emissive, alpha)`.

### Forward shader  (ngen_renderer/shaders/material/forward.slang)

ngen's mesh shader: entry points `vertexMain` and `fragmentMain`, calling the linked shading
model.

**Requirements:**
- It reads a frame block (`[[vk::binding(0, 0)]]`, 16 bytes: `float4 rotation` holding
  (a, b, c, d)), a camera block (`[[vk::binding(0, 1)]]`, 128 bytes: `column_major float4x4 view`
  then `column_major float4x4 projection`) and the world matrix (`[[vk::push_constant]]`, 64 bytes:
  `column_major float4x4 world`), with the vertex layout above. Matrices are column-major and
  multiply column vectors, `mul(M, p)`.
- `vertexMain` outputs the clip position `mul(projection, mul(view, mul(world, position)))`, with
  its (x, y) then rotated to (a·x + b·y, c·x + d·y); the world position;
  the world normal and the world tangent's xyz (each `mul(world, float4(v, 0))`, normalised;
  correct for worlds with uniform scale); the tangent's w; and the uv.
- `fragmentMain` builds a `MaterialInput` from them, normalising the interpolated normal and
  tangent, and returns `Model.shade(input)`.
- A material's own values are declared in its module: its parameter block at
  `[[vk::binding(0, 2)]]` as a `ConstantBuffer`, texture i at `[[vk::binding(1 + 2i, 2)]]` and its
  sampler at `[[vk::binding(2 + 2i, 2)]]`.

### ngen_compile_material  (cmake/materials.cmake)

Builds a material and its shading model into one SPIR-V at build time.

**Interface:**
- `ngen_compile_material(<material.slang> MODEL <unlit | standard | model.slang> OUTPUT <file.spv>)`

**Requirements:**
- It compiles `shading.slang`, the shading model (a built-in named by its name, or a game's
  module by path) and the material, each to a `.slang-module` with ngen's material shader folder
  on the import path, then links them with `forward.slang` to SPIR-V 1.3, as
  `ngen_compile_slang` compiles (`-target spirv -profile spirv_1_3 -fvk-use-entrypoint-name`,
  both entry points).
- The output is rebuilt when `forward.slang`, `shading.slang`, the model's source or the
  material's source changes. A material that names no export, or
  one for another model's interface, fails the build.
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
- `class MaterialStore`, move-only, constructed as
  `MaterialStore(rhi::Device&, rhi::BindGroupLayout frameLayout, rhi::BindGroupLayout passLayout)`:
  the device it creates on (not owned; it must outlive the store), and the layouts of the groups
  bound at `BindingSlot::Frame` and `BindingSlot::Pass` with its materials, each `{0:
  UniformBuffer}` over the frame and camera blocks above:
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
  naming the field, and creates nothing.
- `create` then creates, in order: the shader; the pipeline (entry points `vertexMain` and
  `fragmentMain`, the vertex layout above, `TriangleList`, the description's `cull`, `frontFace`
  and `blend`, groups `Frame` = `frameLayout`, `Pass` = `passLayout`
  and `Material` = `groupLayout(description)`, `pushConstantSize`
  64, and the depth state `depth` gives, or none); a host-visible `Uniform` buffer of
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
  those the store was given, `pushConstantSize` 64 and depth `{true, true, Greater}`; one `Uniform` buffer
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

## Build

**Milestone:** [Lit meshes (forward)](../../../README.md)

**Read first:** `cmake/shaders.cmake`;
`ngen_renderer/CMakeLists.txt` and `ngen_renderer/tests/CMakeLists.txt` (how shaders are
compiled for the library and its tests); `ngen_renderer/tests/shaders/test_mesh.slang`;
`ngen_renderer/source/sprite_path.cpp` (creating a shader and pipeline and cleaning up on
failure).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/shaders/material/shading.slang, unlit.slang, standard.slang, forward.slang | create | code |
| cmake/materials.cmake `ngen_compile_material`, and where the root CMakeLists includes cmake files | create | code |
| ngen_renderer/include/ngen/renderer/material.h, ngen_renderer/source/material.cpp | create | code |
| ngen_renderer/CMakeLists.txt | modify | config |
| ngen_renderer/tests/material_tests.cpp, test materials under ngen_renderer/tests/shaders/ | create | code |
| ngen_renderer/tests/CMakeLists.txt, vulkan_renderer_tests.cpp | modify | code |

**Fixed:** the Slang module names, interfaces, pins and bindings above; `kMaxMaterialTextures`; `ngen_compile_material`'s
signature; the public names in `material.h`; the vertex layout; the material group's binding
numbers; each new file opens with `// Spec: material. Behaviour changes go through it.` (`#` for
CMake).
**Free:** how the built-in shading model modules are compiled and cached in the build tree; the
store's internals; the test materials; the tests.
**Guardrails:**
- Every module is compiled on its own to a `.slang-module` and then linked; source files given
  together to one `slangc` call conflict.
- The store records the device's own error from a failed step and still destroys what it made.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test · the
  Windows build and tests pass, existing ones each checking what it checked.
- *Human check:* none of its own; the mesh example shows it at the milestone check.

**Delegation:** deep implementer, full review. A new public interface and a build-time shader
toolchain that every material and the lighting path build on.

## Pending changes
