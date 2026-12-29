# Material store — Spec

> - **Template:** v1 · **ID:** material-store
> - **Status:** built
> - **Blocked by:** [RHI](../../rhi/rhi.md), [RHI descriptions](../../rhi/descriptions/descriptions.md), [Materials](../material/material.md), [Material build](../material_build/material_build.md), [Device resources](../device_resources/device_resources.md)
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

`MaterialStore` makes a material on an RHI device from its built SPIR-V and its parameters: its
shader, pipelines, stored parameters and bind group, named by a handle.

## Scope

**In:**
- `MaterialDescription`, `MaterialHandle` and `MaterialStore`: creating and destroying materials
  on an RHI device.
- Material instances: materials that share another's shader and pipelines.

**Out (non-goals):**
- Sorting transparent materials: they blend in the order they are drawn.
- Compiling Slang at run time: the store accepts only finished SPIR-V.

## Constraints and key decisions

- Every C++ type is in namespace `ngen::renderer`, in the `ngen_renderer` target. It reaches the
  GPU only through `ngen::rhi::Device`.
- A `MaterialDescription` is the one entry point for configuring how a surface renders, so later
  settings (transparency's stage, foliage's two-sided lighting) are added as fields with
  defaults that keep existing materials as they are.
- A material's program is the [Materials](../material/material.md) spec's forward shader linked
  with the material: its entry points, vertex layouts, bind groups and push constants are that
  spec's.
- Every pipeline a material is drawn with is made by `create`, one variant for the target of each stage
  list its description names, so the store makes none while drawing.
- A material's handles are owned through the [Device resources](../device_resources/device_resources.md)
  spec's `DeviceResources`, one for the shader and pipelines it shares with its instances and one for
  its bind group, with room reserved before each handle is created, so a creation that fails part-way
  destroys what it made.
- `MaterialStore` holds its implementation through a `unique_ptr` to a type its header only declares,
  because `DeviceResources` is internal to the renderer.
- A material's parameters keep the same place, and its bind group is written once, for the material's
  life.
- An instance has its own parameter values and resources and nothing else of its own: blend, culling,
  depth and the rest are its base's, because they are the pipelines'.
- A shader and its pipelines belong to every material that shares them, and live until the last of those is
  destroyed, in whatever order they are.
- Its tests on the RHI's `FakeDevice` are in `ngen_renderer_tests`, with a file for each area: creation,
  pipeline state, lifetime, instances and parameter storage.

## Modules and interfaces

### MaterialStore  (ngen_renderer/include/ngen/renderer/material.h)

Owns the materials made on a device: for each, its shader, pipelines, place in the parameter storage
and bind group, named by a handle.

**Interface:**
- `using MaterialHandle = rhi::Handle<struct MaterialTag>`
- `struct MaterialResource { std::vector<rhi::BoundResource> elements; rhi::TextureDimension dimension = rhi::TextureDimension::Texture2D; }`:
  what one resource field of the material's block holds, one element for a field that is not an array.
  A `BufferHandle` or `BufferRange` is a `StorageBuffer`, and every other resource is the kind of its
  name. `dimension` is the field's, for textures.
- `enum class MaterialDomain { Surface }`: what a material describes; a surface is the only domain.
- `enum class MaterialBlend { Opaque, Masked, Premultiplied, Additive, Multiply }`: `Opaque` ignores
  alpha. `Masked` draws only where alpha reaches the cutoff. `Premultiplied` is transparent: alpha fades
  the diffuse light and what is behind, not the highlights. `Additive` adds the colour to what is behind,
  its diffuse light faded by alpha. `Multiply` multiplies what is behind by the colour, ignoring alpha.
- `enum class VertexLayout { OneUvSet, TwoUvSets }`: which of the [Materials](../material/material.md) spec's two
  vertex layouts a mesh's vertices have.
- `struct MaterialDescription { std::span<const std::byte> spirv; std::vector<std::byte> parameters; std::vector<MaterialResource> resources; MaterialDomain domain = MaterialDomain::Surface; MaterialBlend blend = MaterialBlend::Opaque; float cutoff = 0.5f; bool alphaToCoverage = false; rhi::CullMode cull = rhi::CullMode::Back; rhi::FrontFace frontFace = rhi::FrontFace::CounterClockwise; bool depth = true; bool depthTest = true; std::optional<bool> depthWrite; VertexLayout vertexLayout = VertexLayout::OneUvSet; std::vector<StageListId> stageLists = {StageListId{}}; }`:
  `spirv` is `ngen_compile_material`'s output, copied by `create`; `parameters` are the bytes of
  the material's parameter block; `resources` are its resource fields, in declaration order;
  `cutoff` is `Masked`'s;
  `alphaToCoverage` smooths a `Masked` material's edges where it is drawn with several samples per pixel;
  `CullMode::None` makes a two-sided material, whose back faces are lit with their normals reversed.
  `stageLists` are the stage lists it is drawn in, the main one unless given, as the
  renderer's configuration numbers them. `depth` says the material is drawn in stages with
  depth, in every one of them. There, `depthTest` hides it behind nearer
  surfaces, and `depthWrite` makes it hide what is drawn later behind it: unset, `Opaque` and `Masked`
  write and the others do not. Without `depth` neither has an effect. `vertexLayout` is the layout of the meshes
  it is drawn on, whether or not it reads the second set.
- `struct MaterialInstanceDescription { std::vector<std::byte> parameters; std::vector<MaterialResource> resources; }`:
  an instance's own values and resources, given in full, as `MaterialDescription`'s are.
- `struct MaterialBinding { rhi::PipelineHandle pipeline; rhi::BindGroupHandle group; VertexLayout vertexLayout = VertexLayout::OneUvSet; }`:
  `group` is null for a material with no parameters and no resources; `vertexLayout` is the material's, an instance's
  being its base's.
- `class MaterialStore`, move-only (a moved-from store holds no device and no materials: its `size()`
  is 0 and its `find` null, and otherwise it may only be destroyed or assigned to), constructed as
  `MaterialStore(rhi::Device&, rhi::BindGroupLayout frameLayout, rhi::BindGroupLayout passLayout, std::vector<rhi::PipelineTarget> targets = {rhi::SwapChainTarget{}})`:
  the device it creates on (not owned; it must outlive the store), what each stage list draws to, by its
  index (checked only by the device, as a pipeline is made with them), and the layouts of the groups
  bound at `BindingSlot::Frame` and `BindingSlot::Pass` with its materials, `{0: UniformBuffer, 1: UniformBuffer}` over the frame block and the light pool and `{0:
  UniformBuffer}` over the camera block:
  - `std::expected<MaterialHandle, ngen::Error> create(const MaterialDescription&)`
  - `std::expected<MaterialHandle, ngen::Error> createInstance(MaterialHandle base, const MaterialInstanceDescription&)`:
    a material sharing `base`'s shader and pipelines. The handle is used as one from `create` is.
    `base` may itself be an instance.
  - `void destroy(MaterialHandle)`: ignores a null or stale handle.
  - `const MaterialBinding *find(MaterialHandle, StageListId = {}) const`: what a draw of it in that stage
    list binds; null for a null or stale handle, and for a list the material doesn't name.
  - `size_t size() const`: live materials.
  - `static rhi::BindGroupLayout groupLayout(const MaterialDescription&)`: the material's group
    layout: `0: UniformBuffer` when `parameters` is not empty, then for `resources[i]` a binding at
    `materialResourceBinding(i, hasParameters)` of its elements' kind, their number and its
    `dimension`, `hasParameters` being `parameters` not empty and the function the
    [Material build](../material_build/material_build.md) spec's; the description has passed
    `create`'s checks; the group `create` makes uses the same bindings.

**Requirements:**
- A description and its `spirv` agree, as the caller's contract: `parameters` are byte for byte
  the material's parameter block; the material's block has values exactly when `parameters` is
  not empty; `resources` has one entry for each of the block's resource fields, in declaration order,
  with the field's kind, array size and dimension; a texel buffer's format gives the type the field
  reads; and it declares no other bound resource. `ngen_compile_material` checks that
  the material's resources are in set 2; the store cannot check the rest.
- `create` checks first: `spirv` is not empty and its size is a multiple of 4; `parameters`' size
  is a multiple of 16 and at most 16384 (the uniform size every Vulkan device supports); each entry
  of `resources` has at least one element, all of one kind, and the default `dimension` unless they are
  textures; `cutoff` is finite and from 0 to 1;
  `alphaToCoverage` is set only with `Masked`; `stageLists` is not empty, names each list once, and names only
  lists the store has a target for. A breach returns `InvalidArgument`
  whose message begins `create:` and names the field (a bad entry as `resources[i]`), and creates
  nothing.
- How many resources of each kind a material may have is the RHI's limit across a pipeline, less what
  the `Frame` and `Pass` groups hold, and is checked by the device.
- `create` then creates, in order: the shader; the pipeline, or two as below (entry points `vertexMain` and
  `fragmentMain`, the bindings and attributes `vertexInput` gives for `vertexLayout`, `TriangleList`,
  the description's `cull` and `frontFace`, the blend state below, groups `Frame` = `frameLayout`, `Pass` =
  `passLayout` and `Material` = `groupLayout(description)`, `pushConstantSize` 112, the depth state below, and as `targets`
  those of its `stageLists`, each distinct one once); a
  place in the store's `ParameterStorage` holding `parameters`, when not empty; and the bind group
  over that range and every element of every resource, when the layout is not empty. A material's pipelines
  are created, and their targets listed, in the order `stageLists` first reaches them.
- A pipeline's `blend` is `Opaque` for `Opaque` and `Masked`, and the RHI mode of the same name for the
  others. Its fragment entry always has the three constants of the [Materials](../material/material.md)
  spec's forward shader: `alphaTest` is 0 for every mode but `Masked`, and for `Masked` 2 when
  `alphaToCoverage` is set and the target has more than one sample, else 1, a `SwapChainTarget` having the
  device's `sampleCount()`; `alphaCutoff` is `cutoff`;
  `alphaFades` is 1 for `Premultiplied` and `Additive`, else 0. A pipeline's `alphaToCoverage` is set
  exactly when its `alphaTest` is 2.
- A material whose `stageLists` give targets of both `alphaTest` 1 and 2 has two pipelines, one for the
  targets of each; every other material has one.
- With `depth`, the depth state is `{true, w, c}`: w is `depthWrite`, or its default for the mode when
  unset, and c is `Greater` with `depthTest` and `Always` without, because a pipeline in a pass with depth
  must use depth. Without `depth` it is the default `DepthState`.
- When any step fails, `create` destroys what it created for that material, a page of the parameter
  storage aside, and returns the error as the device gave it. Resource handles are checked by the
  device.
- `createInstance` checks first that `base` is live, that `parameters` has the size of `base`'s, and
  that `resources` passes `create`'s checks and gives the same group layout as `base`'s. A breach
  returns `InvalidArgument` whose message begins `createInstance:` and names `base` or the field, and
  creates nothing.
- `createInstance` then stores the parameters and creates the bind group, as `create` does, and
  creates no shader and no pipeline. A step that fails is handled as `create` handles it, and leaves
  `base` as it was.
- `find` gives an instance, for each of its base's stage lists, the pipeline handle of its base, and its
  own group. `size()` counts
  instances.
- `destroy` destroys the material's bind group, and, when no other live material shares them, then its
  pipelines and its shader, which the device frees once the frames using them have finished, and
  releases its place in the parameter storage. Destroying the store destroys every material
  still live, then the storage.

**Acceptance (against `FakeDevice`):**
- A description with 16 parameter bytes and one texture t with sampler s creates one shader, one
  pipeline whose description has one binding `{0, 48}`, five attributes, those at locations 3 and 4
  both `R32G32Float` at offset 40,
  `Material` layout `{0: UniformBuffer, 1: SampledTexture, 2: Sampler}`, `Frame` and `Pass`
  layouts equal to those the store was given, `pushConstantSize` 112 and depth
  `{true, true, Greater}`; one `Uniform` buffer of 65536 bytes, with the parameters written at offset
  0; and one group with entries `{0: {buffer, 0, 16}, 1: t, 2: s}`. A second such material creates no
  buffer, and its entry 0 is `{buffer, 256, 16}`. `find` gives that pipeline and group.
- A description with no parameters and no resources creates a shader and a pipeline with an
  empty `Material` layout, no buffer and no group; `find` gives a null group.
- With `depth` false the pipeline has the default `DepthState`; its `depthTest` and `depthWrite` then change nothing.
- With `vertexLayout` `TwoUvSets` the pipeline has one binding `{0, 56}`, and its attributes at locations 3 and 4 are
  at offsets 40 and 48. `find` gives `TwoUvSets` for that material and for an instance of it.
- On a device of 4 samples, the pipeline's blend, fragment constants (ids 0, 1, 2), `alphaToCoverage` and
  depth write are, for a default description of each mode: `Opaque`: `Opaque`, (0, 0.5, 0), false, true.
  `Masked`: `Opaque`, (1, 0.5, 0), false, true. `Masked` with `alphaToCoverage` and cutoff 0.25: `Opaque`,
  (2, 0.25, 0), true, true. `Premultiplied`: `Premultiplied`, (0, 0.5, 1), false, false. `Additive`:
  `Additive`, (0, 0.5, 1), false, false. `Multiply`: `Multiply`, (0, 0.5, 0), false, false.
- On a device of 1 sample, `Masked` with `alphaToCoverage` has `alphaTest` 1 and `alphaToCoverage` false.
- `depthTest` false gives `{true, true, Always}` for `Opaque`; `depthWrite` true gives
  `{true, true, Greater}` for `Premultiplied`, and `depthWrite` false `{true, false, Greater}` for `Opaque`.
- A cutoff of −0.1, 1.1 or NaN, and `alphaToCoverage` with `Opaque`, each return `InvalidArgument` naming
  the field and create nothing.
- Empty `spirv`, `parameters` of 12 bytes, `parameters` of 16400 bytes, a `resources[0]` with no
  elements, one mixing a texture and a sampler, and one of a sampler with dimension `Texture3D` each
  return `InvalidArgument` naming the field and create nothing. 16 textures, 16 samplers and 16
  parameter bytes create a material whose `Material` layout has 33 bindings; a 17th texture makes
  `create` return the device's `InvalidArgument` naming `SampledTexture`, with nothing of the material
  live once frames complete.
- A description with no parameters and one texture t with sampler s has `Material` layout
  `{0: SampledTexture, 1: Sampler}` and a group with entries `{0: t, 1: s}`. 16 textures each followed
  by its sampler, and no parameters, give a `Material` layout of 32 bindings, 0 to 31.
- With 16 parameter bytes and resources of an array of textures t and u, a sampler s, a storage buffer
  range r and a texel buffer x, the `Material` layout is `{0: UniformBuffer, 1: SampledTexture × 2,
  2: Sampler, 3: StorageBuffer, 4: TexelBuffer}`, and the group's entries are the parameters' range, t
  and u as elements 0 and 1 of binding 1, s, r and x. An instance of it whose first resource has one
  element returns `InvalidArgument` naming `resources`.
- When the bind group fails (a destroyed texture), `create` returns the device's error,
  `liveShaders()`, `livePipelines()` and `liveBindGroups()` return to their values before it once
  frames complete, and the next material's parameters take the place the failed one had.
- `destroy` of a material, then `completeFrames()` and a `beginFrame`, returns the live counts of
  shaders, pipelines and bind groups to their values before `create`; `find` on its handle is then
  null, and `destroy` again does nothing. Destroying a store with two live materials returns those
  counts, and `liveBuffers()`, to their values before the store's first material.
- Destroying a material with 16 parameter bytes makes exactly three destroy calls on the device: its
  bind group, its pipeline, then its shader.
- From a base with 16 parameter bytes and one texture, two instances with their own bytes and textures
  add two to `liveBindGroups()` and `size()`, and nothing to `liveShaders()` and `livePipelines()`.
  All three have one pipeline handle and three different groups, each naming its own range and texture.
- With the base destroyed and its frames finished, `find` on it is null, both instances are still
  found, and `livePipelines()` is unchanged; once the instances are destroyed too, `liveShaders()` and
  `livePipelines()` return to their values before the base. Destroying the instances first and the base
  last ends the same.
- An instance made from an instance whose base has been destroyed has that same pipeline handle.
- `createInstance` from a null or destroyed handle, with 32 bytes, and with no resources, each return
  `InvalidArgument` naming `base`, `parameters` and `resources` in turn, and create nothing.
- An instance of a material with no parameters and no resources has a null group.

With a store on a device of 4 samples whose targets are `{SwapChainTarget}`, `{R16G16B16A16Float, 4}`,
`{R8G8B8A8Unorm, 1}` and `{R16G16B16A16Float, 4}`:

- A default description makes one pipeline whose `targets` are `{SwapChainTarget}`; `find` for list 1 is null.
  One naming lists 0 to 3 makes one pipeline whose `targets` are the first three, and `find` gives its handle for
  every list. An instance of it is found for every list too.
- A `Masked` one with `alphaToCoverage` naming lists 0 to 3 makes two: one of `alphaTest` 2 for
  `{SwapChainTarget, {R16G16B16A16Float, 4}}`, and one of `alphaTest` 1, with no `alphaToCoverage`, for
  `{{R8G8B8A8Unorm, 1}}`. `find` gives the second for list 2 and the first for the others.
- `stageLists` that are empty, name list 1 twice or name list 4 each return `InvalidArgument` naming
  `stageLists` and create nothing.

**Acceptance (a `gpu` test: real Vulkan device, validation on):** creating a material, with
`depth` true and false, sends no `Warning` or `Error` to the sink for each of these: one whose block has values
and two textures, at bindings 0 to 4 of set 2; one whose block has one texture and no values, at bindings 0
and 1; one whose block has values alone; and one with no parameters and no resources. A material of each `MaterialBlend`, and a
`Masked` one with `alphaToCoverage`, made on a device of 4 samples, send no `Warning` or `Error` either.

**Acceptance (a `gpu` test that reads the image back):** an `Unlit` material of colour
(0.8, 0.4, 0.2), made by the store and drawn with the pipeline and group `find` gives over
(0.5, 0.5, 0.5, 0.2) in a `UNORM` image, with a light pool of exposure 1, leaves these within 2 of 255, with no
`Warning` or `Error` message:
- With alpha 0.25 and cutoff 0.5: `Opaque` (0.8, 0.4, 0.2, 1); `Masked` (0.5, 0.5, 0.5, 0.2);
  `Premultiplied` (0.575, 0.475, 0.425, 0.4); `Additive` (0.7, 0.6, 0.55, 0.2); `Multiply`
  (0.4, 0.2, 0.1, 0.2).
- `Masked` with alpha and cutoff both 0.25: (0.8, 0.4, 0.2, 1).
- On a device of 4 samples, `Masked` with `alphaToCoverage` and alpha and cutoff both 0.5 covers
  part of each pixel: the mean red is between 0.5 and 0.8, and neither.
- An `Unlit` material whose block has a `float4`, a `Texture2D[2]`, a `Texture3D`, a `TextureCube`, a
  `SamplerState`, a `StructuredBuffer<float4>` and a `Buffer<float4>`, and whose colour is the sum of
  a value read from each, draws that sum; an instance of it with other values and resources draws its
  own.
- An `Unlit` material whose colour is (`uv0.x`, `uv1.x`, `uv1.y`), drawn on vertices whose second set differs from
  the first, shows both sets with `TwoUvSets`, and (`uv0.x`, `uv0.x`, `uv0.y`) on 48-byte vertices with `OneUvSet`.

### ParameterStorage  (ngen_renderer/source/parameter_storage.h)

Owns the uniform buffers that blocks of parameters are kept in, and decides where in them each block
goes. Internal to `ngen_renderer`.

**Interface:**
- `explicit ParameterStorage(rhi::Device&)`: the device is not owned and must outlive it. It creates
  nothing until the first `store`.
- `std::expected<rhi::BufferRange, ngen::Error> store(std::span<const std::byte>)`: takes a free
  place, writes the bytes there and returns it. The bytes are 1 to 16384 long.
- `void release(rhi::BufferRange)`: gives back a place `store` returned.

**Requirements:**
- Places are in *pages*, host-visible `Uniform` buffers of 65536 bytes. A place's offset is a multiple
  of the device's `bufferOffsetAlignment()`, and it takes its size rounded up to that multiple. The
  returned range's `size` is the bytes' own.
- `store` takes the first place that fits, from the oldest page's start on, and creates a page only
  when none has room.
- A place released while the device's `framesBegun()` is n is free again once its `framesFinished()`
  is at least n, because a frame begun before then may still read it. Free neighbours join, so a page
  all of whose places are free has room for the largest block.
- A page lives until the storage is destroyed.
- When creating a page or writing the bytes fails, `store` returns the device's error and the place
  stays free.

**Acceptance (against `FakeDevice`, whose alignment is 256):**
- Blocks of 32, 300 and 16 bytes are at offsets 0, 256 and 768 of one buffer, with sizes 32, 300 and
  16.
- 256 blocks of 16 bytes fill one page, and the 257th is at offset 0 of a second.
- A place released while a frame that began before is unfinished is not returned by `store`; after
  that frame finishes and the next `beginFrame`, the next block of its size is there. Released with no
  frame begun, it is returned at once.
- After a page's 256 blocks are released and their frames finish, four blocks of 16384 bytes fit in it
  and `liveBuffers()` is unchanged.

### VertexInput  (ngen_renderer/source/vertex_input.h)

Says how a pipeline reads the vertices of each `VertexLayout`. Internal to `ngen_renderer`.

**Interface:**
- `struct VertexInput { std::vector<rhi::VertexBinding> bindings; std::vector<rhi::VertexAttribute> attributes; }`: a
  `GraphicsPipelineDescription`'s fields of the same names.
- `VertexInput vertexInput(VertexLayout)`: those of the [Materials](../material/material.md) spec's layout of that
  name, the attributes in order of location.

**Acceptance:**
- `OneUvSet` gives one per-vertex binding `{0, 48}` and five attributes on binding 0, at locations 0 to 4:
  `R32G32B32Float` at offset 0, `R32G32B32Float` at 12, `R32G32B32A32Float` at 24, `R32G32Float` at 40 and
  `R32G32Float` at 40.
- `TwoUvSets` gives one per-vertex binding `{0, 56}` and the same attributes, but for location 4's offset, 48.

## Pending changes

### Shader replacement  [ready]

**Blocked by:** none
**Milestone:** [Material hot reload](../../../README.md)

**Brief:** `MaterialStore` can replace the shader of a live material: `replaceShader` takes new SPIR-V, makes the
material's pipelines again from it and swaps them in behind the same handles, for the material and every material that
shares its shader. A failure leaves the old ones in use. `contains` says whether a handle is live.

**Changes:**
- **Add** (Scope, *In*): "Replacing the shader of a live material."
- **Replace** (Constraints and key decisions): "Every pipeline a material is drawn with is made by `create`, one variant
  for the target of each stage list its description names, so the store makes none while drawing." → "Every pipeline a
  material is drawn with is made by `create` or `replaceShader`, one variant for the target of each stage list its
  description names, so the store makes none while drawing."
- **Replace** (Constraints and key decisions): "A shader and its pipelines belong to every material that shares them, and
  live until the last of those is destroyed, in whatever order they are." → "A shader and its pipelines belong to every
  material that shares them, and live until the last of those is destroyed, in whatever order they are, or until
  `replaceShader` replaces them."
- **Add** (MaterialStore, *Interface*, in `class MaterialStore`):
  - `bool contains(MaterialHandle) const`: whether the handle names a live material, whatever stage lists it names; false
    for a null or stale handle.
  - `std::expected<void, ngen::Error> replaceShader(MaterialHandle, std::span<const std::byte> spirv)`: gives the material,
    and every material that shares its shader, pipelines made from `spirv`. Every handle, parameter value, resource and
    bind group stays as it is. Called between frames; a binding `find` gave before it is not used after it.
- **Add** (MaterialStore, *Requirements*):
  - `spirv` declares the same parameter block and resources as the SPIR-V it replaces, as the caller's contract: the store
    cannot check it.
  - `replaceShader` checks first that the material is live, and that `spirv` is not empty and its size is a multiple of 4.
    A breach returns `InvalidArgument` whose message begins `replaceShader:` and names `material` or `spirv`, and creates
    nothing.
  - `replaceShader` then creates the shader, then the pipelines, in the order `create` makes them and with the descriptions
    `create` gave them, the shader aside. Only once every one exists does it swap them in, for all the materials that share
    them, and destroy the old pipelines and then the old shader, which the device frees once the frames using them have
    finished. When a step fails it destroys what it created and returns the error as the device gave it, and every material
    keeps the shader and pipelines it had.
- **Add** (MaterialStore, *Acceptance (against `FakeDevice`)*):
  - After `replaceShader` on a base with two instances, `find` gives all three one new pipeline handle and the groups they
    had. `liveShaders()`, `livePipelines()`, `liveBindGroups()` and `liveBuffers()` are as they were before it once the
    frames finish. The new pipeline's description equals the old one's but for the shader handle.
  - `replaceShader` on an instance whose base has been destroyed gives every instance left the new pipeline.
  - On the store of four targets below, a `Masked` material with `alphaToCoverage` naming lists 0 to 3 has two new pipelines
    after it, whose targets, constants and `alphaToCoverage` are those of the two they replace, and `find` gives each for
    the lists it did.
  - While a frame begun before `replaceShader` is unfinished, the old pipeline is still live.
  - With the shader's creation failing, the first pipeline's, or the second's of a material of two, it returns the device's
    error, `find` gives the handles it gave before, and the live counts return to their values once the frames finish.
  - A null handle, a destroyed one, empty `spirv` and `spirv` of 6 bytes each return `InvalidArgument` naming `material` or
    `spirv`, and create nothing.
  - `contains` is true for a material that names list 1 alone, and false for a null handle, for it once destroyed, and on a
    moved-from store.
- **Add** (MaterialStore, *Acceptance (a `gpu` test that reads the image back)*): an opaque material whose shader is
  replaced by that of another material with the same block draws what that other material draws with the first one's
  parameters, with no `Warning` or `Error` message.

**Read first:** `ngen_renderer/source/material.cpp`, `ngen_renderer/include/ngen/renderer/material.h`,
`ngen_renderer/source/device_resources.h`, `ngen_rhi/include/ngen/rhi/handle.h`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/material.h` `MaterialStore` | modify | code |
| `ngen_renderer/source/material.cpp` `MaterialStore::Impl` | modify | code |
| `ngen_renderer/tests/material_*_tests.cpp` (a file for replacement, or the lifetime tests) | create or modify | code |
| `ngen_renderer/tests/shaders/materials/` (a second material with a probe's block) | create | code |
| `ngen_renderer/tests/CMakeLists.txt` | modify | config |

**Fixed:** the two signatures above; `find`'s signature and its result; `HandlePool` as it is.
**Free:** how the materials that share a program come to give its new pipelines, and what of the description is kept to make
them again; the tests' files and names.
**Guardrails:**
- `HandlePool` cannot be iterated, so the store finds the materials sharing a program some other way.
- The description's `spirv` span belongs to the caller of `create`, so what is kept never refers to it.
- Room for the new handles is reserved in a new `DeviceResources` before each is created, as `create` does.
- `find` still allocates nothing, because the renderer calls it for every mesh item.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in Changes is covered by a test · the checks in `CLAUDE.md`
  for the machine pass, the allocation tests included, existing tests each checking what they checked.
- *Human check:* none of its own; the milestone's check shows it.

**Delegation:** Sonnet implementer, full review. A public interface of shared code, with stated requirements.
