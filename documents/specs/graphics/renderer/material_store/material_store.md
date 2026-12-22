# Material store — Spec

> - **Template:** v1 · **ID:** material-store
> - **Status:** built
> - **Blocked by:** [RHI](../../rhi/rhi.md), [Materials](../material/material.md), [Material build](../material_build/material_build.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

`MaterialStore` makes a material on an RHI device from its built SPIR-V and its parameters: its
shader, pipeline, parameter buffer and bind group, named by a handle.

## Scope

**In:**
- `MaterialDescription`, `MaterialHandle` and `MaterialStore`: creating and destroying materials
  on an RHI device.

**Out (non-goals):**
- Transparency in use: a description's blend mode is the setting it will use.
- Compiling Slang at run time: the store accepts only finished SPIR-V.

## Constraints and key decisions

- Every C++ type is in namespace `ngen::renderer`, in the `ngen_renderer` target. It reaches the
  GPU only through `ngen::rhi::Device`.
- A `MaterialDescription` is the one entry point for configuring how a surface renders, so later
  settings (transparency's stage, foliage's two-sided lighting) are added as fields with
  defaults that keep existing materials as they are.
- A material's program is the [Materials](../material/material.md) spec's forward shader linked
  with the material: its entry points, vertex layout, bind groups and push constants are that
  spec's.

## Modules and interfaces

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
- `constexpr uint32_t materialTextureBinding(size_t index, bool hasParameters)` and
  `constexpr uint32_t materialSamplerBinding(size_t index, bool hasParameters)`: texture i's
  binding is 1 + 2i with parameters and 2i without; its sampler's is one more.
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
  UniformBuffer}` over the camera block:
  - `std::expected<MaterialHandle, ngen::Error> create(const MaterialDescription&)`
  - `void destroy(MaterialHandle)`: ignores a null or stale handle.
  - `const MaterialBinding *find(MaterialHandle) const`: null for a null or stale handle.
  - `size_t size() const`: live materials.
  - `static rhi::BindGroupLayout groupLayout(const MaterialDescription&)`: the material's group
    layout: `0: UniformBuffer` when `parameters` is not empty, then for texture i
    `materialTextureBinding(i, hasParameters): SampledTexture` and
    `materialSamplerBinding(i, hasParameters): Sampler`, in that order, `hasParameters` being
    `parameters` not empty; the group `create` makes uses the same bindings.

**Requirements:**
- A description and its `spirv` agree, as the caller's contract: `parameters` are byte for byte
  the material's parameter block; the material's block has values exactly when `parameters` is
  not empty; its resources are texture and sampler pairs, texture i the 2i-th resource and its
  sampler the next; and it declares no other bound resource. `ngen_compile_material` checks that
  the material's resources are in set 2; the store cannot check the rest.
- `create` checks first: `spirv` is not empty and its size is a multiple of 4; `parameters`' size
  is a multiple of 16 and at most 16384 (the uniform size every Vulkan device supports);
  `textures` holds at most `kMaxMaterialTextures` entries. A breach returns `InvalidArgument`
  whose message begins `create:` and names the field, and creates nothing.
- `create` then creates, in order: the shader; the pipeline (entry points `vertexMain` and
  `fragmentMain`, the [Materials](../material/material.md) spec's vertex layout, `TriangleList`,
  the description's `cull`, `frontFace` and `blend`, groups `Frame` = `frameLayout`, `Pass` =
  `passLayout` and `Material` = `groupLayout(description)`, `pushConstantSize` 112, and the depth
  state `depth` gives, or none); a host-visible `Uniform` buffer of
  `parameters`' size holding them, when not empty; and the bind group over the buffer and each
  texture and sampler, when the layout is not empty.
- When any step fails, `create` destroys what it created for that material and returns the error
  as the device gave it. Texture and sampler handles are checked by the device.
- `destroy` destroys the material's bind group, buffer, pipeline and shader; the device frees
  them once the frames using them have finished. Destroying the store destroys every material
  still live.

**Acceptance (against `FakeDevice`):**
- A description with 16 parameter bytes and one texture t with sampler s creates one shader, one
  pipeline whose description has one binding `{0, 48}`, the four attributes of the vertex layout,
  `Material` layout `{0: UniformBuffer, 1: SampledTexture, 2: Sampler}`, `Frame` and `Pass`
  layouts equal to those the store was given, `pushConstantSize` 112 and depth
  `{true, true, Greater}`; one `Uniform` buffer of 16 bytes holding the parameters; and one group
  with entries `{0: buffer, 1: t, 2: s}`. `find` gives that pipeline and group.
- A description with no parameters and no textures creates a shader and a pipeline with an
  empty `Material` layout, no buffer and no group; `find` gives a null group.
- With `depth` false the pipeline has the default `DepthState`; with `blend` `Alpha` its blend is
  `Alpha`.
- Empty `spirv`, `parameters` of 12 bytes, `parameters` of 16400 bytes and 17 textures each
  return `InvalidArgument` naming the field and create nothing. 16 textures and 16 parameter bytes
  create a material whose `Material` layout has 33 bindings.
- A description with no parameters and one texture t with sampler s has `Material` layout
  `{0: SampledTexture, 1: Sampler}` and a group with entries `{0: t, 1: s}`. 16 textures and no
  parameters give a `Material` layout of 32 bindings, 0 to 31.
- When the bind group fails (a destroyed texture), `create` returns the device's error and
  `liveShaders()`, `livePipelines()`, `liveBuffers()` and `liveBindGroups()` return to their
  values before it once frames complete.
- `destroy` of a material, then `completeFrames()` and a `beginFrame`, returns the live counts to
  their values before `create`; `find` on its handle is then null, and `destroy` again does
  nothing. Destroying a store with two live materials does the same for both.

**Acceptance (a `gpu` test: real Vulkan device, validation on):** creating a material from each
test material, with `depth` true and false, sends no `Warning` or `Error` to the sink; among them
are a material whose block has values and two textures, at bindings 0 to 4 of set 2, and one whose
block has one texture and no values, at bindings 0 and 1.

## Pending changes

### Material binding numbers header  (in [Material build](../material_build/material_build.md))
