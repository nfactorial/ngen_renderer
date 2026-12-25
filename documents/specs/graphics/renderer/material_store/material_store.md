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
- Sorting transparent materials: they blend in the order they are drawn.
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
- Every pipeline a material is drawn with is made by `create`, so the store makes none while drawing.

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
- `enum class MaterialDomain { Surface }`: what a material describes; a surface is the only domain.
- `enum class MaterialBlend { Opaque, Masked, Premultiplied, Additive, Multiply }`: `Opaque` ignores
  alpha. `Masked` draws only where alpha reaches the cutoff. `Premultiplied` is transparent: alpha fades
  the diffuse light and what is behind, not the highlights. `Additive` adds the colour to what is behind,
  its diffuse light faded by alpha. `Multiply` multiplies what is behind by the colour, ignoring alpha.
- `struct MaterialDescription { std::span<const std::byte> spirv; std::vector<std::byte> parameters; std::vector<MaterialTexture> textures; MaterialDomain domain = MaterialDomain::Surface; MaterialBlend blend = MaterialBlend::Opaque; float cutoff = 0.5f; bool alphaToCoverage = false; rhi::CullMode cull = rhi::CullMode::Back; rhi::FrontFace frontFace = rhi::FrontFace::CounterClockwise; bool depth = true; bool depthTest = true; std::optional<bool> depthWrite; }`:
  `spirv` is `ngen_compile_material`'s output, copied by `create`; `parameters` are the bytes of
  the material's parameter block; `cutoff` is `Masked`'s;
  `alphaToCoverage` smooths a `Masked` material's edges on a device with several samples per pixel;
  `CullMode::None` makes a two-sided material, whose back faces are lit with their normals reversed.
  `depth` says the material is drawn in a stage with depth. There, `depthTest` hides it behind nearer
  surfaces, and `depthWrite` makes it hide what is drawn later behind it: unset, `Opaque` and `Masked`
  write and the others do not. Without `depth` neither has an effect.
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
    `parameters` not empty, the binding functions being the
    [Material build](../material_build/material_build.md) spec's; the group `create` makes uses the
    same bindings.

**Requirements:**
- A description and its `spirv` agree, as the caller's contract: `parameters` are byte for byte
  the material's parameter block; the material's block has values exactly when `parameters` is
  not empty; its resources are texture and sampler pairs, texture i the 2i-th resource and its
  sampler the next; and it declares no other bound resource. `ngen_compile_material` checks that
  the material's resources are in set 2; the store cannot check the rest.
- `create` checks first: `spirv` is not empty and its size is a multiple of 4; `parameters`' size
  is a multiple of 16 and at most 16384 (the uniform size every Vulkan device supports);
  `textures` holds at most `kMaxMaterialTextures` entries; `cutoff` is finite and from 0 to 1;
  `alphaToCoverage` is set only with `Masked`. A breach returns `InvalidArgument`
  whose message begins `create:` and names the field, and creates nothing.
- `create` then creates, in order: the shader; the pipeline (entry points `vertexMain` and
  `fragmentMain`, the [Materials](../material/material.md) spec's vertex layout, `TriangleList`,
  the description's `cull` and `frontFace`, the blend state below, groups `Frame` = `frameLayout`, `Pass` =
  `passLayout` and `Material` = `groupLayout(description)`, `pushConstantSize` 112, and the depth state below); a host-visible `Uniform` buffer of
  `parameters`' size holding them, when not empty; and the bind group over the buffer and each
  texture and sampler, when the layout is not empty.
- The pipeline's `blend` is `Opaque` for `Opaque` and `Masked`, and the RHI mode of the same name for the
  others. Its fragment entry always has the three constants of the [Materials](../material/material.md)
  spec's forward shader: `alphaTest` is 0 for every mode but `Masked`, and for `Masked` 2 when
  `alphaToCoverage` is set and the device's `sampleCount()` is above 1, else 1; `alphaCutoff` is `cutoff`;
  `alphaFades` is 1 for `Premultiplied` and `Additive`, else 0. The pipeline's `alphaToCoverage` is set
  exactly when `alphaTest` is 2.
- With `depth`, the depth state is `{true, w, c}`: w is `depthWrite`, or its default for the mode when
  unset, and c is `Greater` with `depthTest` and `Always` without, because a pipeline in a pass with depth
  must use depth. Without `depth` it is the default `DepthState`.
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
- With `depth` false the pipeline has the default `DepthState`; its `depthTest` and `depthWrite` then change nothing.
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
block has one texture and no values, at bindings 0 and 1. A material of each `MaterialBlend`, and a
`Masked` one with `alphaToCoverage`, made on a device of 4 samples, send no `Warning` or `Error` either.

**Acceptance (a `gpu` test that reads the image back):** an `Unlit` material of colour
(0.8, 0.4, 0.2), made by the store and drawn with the pipeline and group `find` gives over
(0.5, 0.5, 0.5, 0.2) in a `UNORM` image, leaves these within 2 of 255, with no `Warning` or `Error`
message:
- With alpha 0.25 and cutoff 0.5: `Opaque` (0.8, 0.4, 0.2, 1); `Masked` (0.5, 0.5, 0.5, 0.2);
  `Premultiplied` (0.575, 0.475, 0.425, 0.4); `Additive` (0.7, 0.6, 0.55, 0.2); `Multiply`
  (0.4, 0.2, 0.1, 0.2).
- `Masked` with alpha and cutoff both 0.25: (0.8, 0.4, 0.2, 1).
- On a device of 4 samples, `Masked` with `alphaToCoverage` and alpha and cutoff both 0.5 covers
  part of each pixel: the mean red is between 0.5 and 0.8, and neither.

## Pending changes

### Material resources owner  [ready]

**Blocked by:** [Device resources](../device_resources/device_resources.md)
**Milestone:** [Material instances and parameter storage](../../../README.md)

**Brief:** Each material's shader, pipeline, parameter buffer and bind group are owned through the
renderer's `DeviceResources`, in place of a class in `material.h` with hand-written moves and
release. Nothing a game calls changes; a material's pipeline is destroyed before its buffer rather
than after it.

**Changes:**
- **Add** (Constraints, at the end): "- Each material's handles are owned through one
  [Device resources](../device_resources/device_resources.md) spec's `DeviceResources`, with room reserved before each is
  created, so a creation that fails part-way destroys what it made.
  - `MaterialStore` holds its implementation through a `unique_ptr` to a type its header only declares, because
  `DeviceResources` is internal to the renderer." (two items of the list)
- **Replace** (MaterialStore, Requirements): "`destroy` destroys the material's bind group, buffer, pipeline and
  shader; the device frees them once the frames using them have finished." with "`destroy` destroys the material's
  bind group, then its pipeline, its buffer and its shader; the device frees them once the frames using them have
  finished."
- **Replace** (MaterialStore, Interface): "(a moved-from store holds no device and no materials, and may only be
  destroyed or assigned to)" with "(a moved-from store holds no device and no materials: its `size()` is 0 and its
  `find` null, and otherwise it may only be destroyed or assigned to)".
- **Add** (MaterialStore, Acceptance against `FakeDevice`): "- Destroying a material with 16 parameter bytes makes
  exactly four destroy calls on the device: its bind group, its pipeline, its buffer, then its shader."

**Read first:** `ngen_renderer/source/device_resources.h`, `ngen_renderer/source/material.cpp`,
`ngen_renderer/source/sprite_path.cpp` (how it reserves, creates and adds),
`ngen_renderer/tests/forwarding_device.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/material.h` `MaterialStore` (its private `Resources` goes) | modify | code |
| `ngen_renderer/source/material.cpp` | modify | code |
| `ngen_renderer/tests/material_tests.cpp` | modify | code |

**Fixed:** every public name and signature in `material.h`. `MaterialStore` declares its destructor and
moves in the header and defaults them in `material.cpp`; its copies stay deleted.
**Free:** the implementation type's name and layout.
**Guardrails:**
- `size()` and `find` answer on a moved-from store, which has no implementation object.
- The pipeline and group handles a material's `find` returns are plain values beside its `DeviceResources`.

**Done when:**
- *Agent-checkable:* the criterion above is covered by a test · CLAUDE.md's checks pass for the machine in use,
  and the Android APK builds, existing tests each checking what they checked · `material.h` and `material.cpp`
  hold no `release` function and no call to `device_->destroy`.
- *Human check:* none: nothing drawn changes, and the tests prove the rest.

**Delegation:** Sonnet implementer, light review: one class's private state, with no public behaviour changed.

### Parameter storage  [ready]

**Blocked by:** [Material store](material_store.md) › `Material resources owner`, [RHI](../../rhi/rhi.md) › `Buffer ranges and frame counts`
**Milestone:** [Material instances and parameter storage](../../../README.md)

**Brief:** Materials' parameter blocks are placed at fixed offsets in a few large uniform buffers, in place
of one small buffer each. A destroyed material's place is used again once no frame can be reading it.

**Changes:**
- **Replace** (Goal): "its shader, pipeline, parameter buffer and bind group, named by a handle." with "its shader,
  pipeline, stored parameters and bind group, named by a handle."
- **Replace** (MaterialStore, the module's responsibility): "for each, its shader, pipeline, parameter buffer and bind
  group, named by a handle." with "for each, its shader, pipeline, place in the parameter storage and bind group,
  named by a handle."
- **Add** (Constraints, at the end): "- A material's parameters keep the same place, and its bind group is written once,
  for the material's life."
- **Add** (Modules and interfaces, a new module after MaterialStore):

  "### ParameterStorage  (ngen_renderer/source/parameter_storage.h)

  Owns the uniform buffers that blocks of parameters are kept in, and decides where in them each block goes.
  Internal to `ngen_renderer`.

  **Interface:**
  - `explicit ParameterStorage(rhi::Device&)`: the device is not owned and must outlive it. It creates nothing until
    the first `store`.
  - `std::expected<rhi::BufferRange, ngen::Error> store(std::span<const std::byte>)`: takes a free place, writes the
    bytes there and returns it. The bytes are 1 to 16384 long.
  - `void release(rhi::BufferRange)`: gives back a place `store` returned.

  **Requirements:**
  - Places are in *pages*, host-visible `Uniform` buffers of 65536 bytes. A place's offset is a multiple of the
    device's `bufferOffsetAlignment()`, and it takes its size rounded up to that multiple. The returned range's `size`
    is the bytes' own.
  - `store` takes the first place that fits, from the oldest page's start on, and creates a page only when none has
    room.
  - A place released while the device's `framesBegun()` is n is free again once its `framesFinished()` is at least n,
    because a frame begun before then may still read it. Free neighbours join, so a page all of whose places are free
    has room for the largest block.
  - A page lives until the storage is destroyed.
  - When creating a page or writing the bytes fails, `store` returns the device's error and the place stays free.

  **Acceptance (against `FakeDevice`, whose alignment is 256):**
  - Blocks of 32, 300 and 16 bytes are at offsets 0, 256 and 768 of one buffer, with sizes 32, 300 and 16.
  - 256 blocks of 16 bytes fill one page, and the 257th is at offset 0 of a second.
  - A place released while a frame that began before is unfinished is not returned by `store`; after that frame
    finishes and the next `beginFrame`, the next block of its size is there. Released with no frame begun, it is
    returned at once.
  - After a page's 256 blocks are released and their frames finish, four blocks of 16384 bytes fit in it and
    `liveBuffers()` is unchanged."
- **Replace** (MaterialStore, Requirements): "a host-visible `Uniform` buffer of `parameters`' size holding them, when
  not empty; and the bind group over the buffer and each texture and sampler, when the layout is not empty." with "a
  place in the store's `ParameterStorage` holding `parameters`, when not empty; and the bind group over that range and
  each texture and sampler, when the layout is not empty."
- **Replace** (MaterialStore, Requirements): "bind group, then its pipeline, its buffer and its shader; the device frees
  them once the frames using them have finished. Destroying the store destroys every material still live." with "bind
  group, then its pipeline and its shader, which the device frees once the frames using them have finished, and
  releases its place in the parameter storage. Destroying the store destroys every material still live, then the
  storage."
- **Replace** (MaterialStore, Requirements): "When any step fails, `create` destroys what it created for that material"
  with "When any step fails, `create` destroys what it created for that material, a page of the parameter storage
  aside,".
- **Replace** (MaterialStore, Acceptance): "one `Uniform` buffer of 16 bytes holding the parameters; and one group with
  entries `{0: buffer, 1: t, 2: s}`." with "one `Uniform` buffer of 65536 bytes, with the parameters written at offset
  0; and one group with entries `{0: {buffer, 0, 16}, 1: t, 2: s}`. A second such material creates no buffer, and its
  entry 0 is `{buffer, 256, 16}`."
- **Replace** (MaterialStore, Acceptance): "`liveShaders()`, `livePipelines()`, `liveBuffers()` and `liveBindGroups()`
  return to their values before it once frames complete." with "`liveShaders()`, `livePipelines()` and
  `liveBindGroups()` return to their values before it once frames complete, and the next material's parameters take
  the place the failed one had."
- **Replace** (MaterialStore, Acceptance): "`destroy` of a material, then `completeFrames()` and a `beginFrame`, returns
  the live counts to their values before `create`;" with "`destroy` of a material, then `completeFrames()` and a
  `beginFrame`, returns the live counts of shaders, pipelines and bind groups to their values before `create`;".
- **Replace** (MaterialStore, Acceptance): "Destroying a store with two live materials does the same for both." with
  "Destroying a store with two live materials returns those counts, and `liveBuffers()`, to their values before the
  store's first material."
- **Replace** (MaterialStore, Acceptance): "makes exactly four destroy calls on the device: its bind group, its pipeline,
  its buffer, then its shader." with "makes exactly three destroy calls on the device: its bind group, its pipeline,
  then its shader."

**Read first:** `ngen_renderer/source/material.cpp`, `ngen_renderer/source/device_resources.h`,
`ngen_rhi/include/ngen/rhi/retiring_pool.h`, `ngen_renderer/tests/material_tests.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/source/parameter_storage.h`, `ngen_renderer/source/parameter_storage.cpp` | create | code |
| `ngen_renderer/source/material.cpp` | modify | code |
| `ngen_renderer/include/ngen/renderer/material.h` (its comments) | modify | code |
| `ngen_renderer/CMakeLists.txt`, `ngen_renderer/tests/CMakeLists.txt` | modify | config |
| `ngen_renderer/tests/parameter_storage_tests.cpp` | create | code |
| `ngen_renderer/tests/material_tests.cpp`, `ngen_renderer/tests/renderer_material_tests.cpp` | modify | code |

**Fixed:** the names above; the page size 65536 and the 16384-byte limit are named constants, the second the one
`create` checks. The created files open with the `material-store` code pointer.
**Free:** how free places are kept, and whether a material's place is held by an owning type that releases it.
**Guardrails:**
- The pages are owned through a `DeviceResources`, and destroyed after every material's group.
- `FakeDevice` keeps no buffer contents, so a test of what was written reads it from the forwarding test device.
- Tests that counted one buffer for each material count pages instead; each still proves that nothing leaks.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test · CLAUDE.md's checks pass for the machine in
  use, and the Android APK builds, existing tests each checking what they checked.
- *Human check:* run `example_materials`: every tile keeps its own colour and pattern, and nothing is printed.

**Delegation:** Sonnet implementer, full review: stated requirements, but reuse depends on frame ordering.

### Material instances  [ready]

**Blocked by:** [Material store](material_store.md) › `Parameter storage`, [Renderer](../renderer.md)
**Milestone:** [Material instances and parameter storage](../../../README.md)

**Brief:** `createInstance` makes a material from an existing one with its own parameter values and textures.
It shares the existing one's shader and pipeline, so it costs a place in the parameter storage and a bind
group, and drawing one after another changes only the material group.

**Changes:**
- **Add** (Scope, In): "- Material instances: materials that share another's shader and pipeline."
- **Add** (Constraints, at the end): "- An instance has its own parameter values and textures and nothing else of its
  own: blend, culling, depth and the rest are its base's, because they are the pipeline's.
  - A shader and pipeline belong to every material that shares them, and live until the last of those is destroyed, in
  whatever order they are." (two items of the list)
- **Add** (MaterialStore, Interface, after `MaterialDescription`): "- `struct MaterialInstanceDescription {
  std::vector<std::byte> parameters; std::vector<MaterialTexture> textures; }`: an instance's own values and textures,
  given in full, as `MaterialDescription`'s are."
- **Add** (MaterialStore, Interface, after `create`): "- `std::expected<MaterialHandle, ngen::Error>
  createInstance(MaterialHandle base, const MaterialInstanceDescription&)`: a material sharing `base`'s shader and
  pipeline. The handle is used as one from `create` is. `base` may itself be an instance."
- **Add** (MaterialStore, Requirements):
  "- `createInstance` checks first that `base` is live, that `parameters` has the size of `base`'s, and that `textures`
  has as many entries as `base`'s, so that the two have the same group layout. A breach returns `InvalidArgument` whose
  message begins `createInstance:` and names `base` or the field, and creates nothing.
  - It then stores the parameters and creates the bind group, as `create` does, and creates no shader and no pipeline.
  A step that fails is handled as `create` handles it, and leaves `base` as it was.
  - `find` gives an instance the pipeline handle of its base, and its own group. `size()` counts instances."
  (three items of the list)
- **Replace** (MaterialStore, Requirements): "bind group, then its pipeline and its shader, which the device frees once
  the frames using them have finished, and releases its place in the parameter storage." with "bind group, and, when no
  other live material shares them, then its pipeline and its shader, which the device frees once the frames using them
  have finished, and releases its place in the parameter storage."
- **Add** (MaterialStore, Acceptance against `FakeDevice`):
  "- From a base with 16 parameter bytes and one texture, two instances with their own bytes and textures add two to
  `liveBindGroups()` and `size()`, and nothing to `liveShaders()` and `livePipelines()`. All three have one pipeline
  handle and three different groups, each naming its own range and texture.
  - With the base destroyed and its frames finished, `find` on it is null, both instances are still found, and
  `livePipelines()` is unchanged; once the instances are destroyed too, `liveShaders()` and `livePipelines()` return to
  their values before the base. Destroying the instances first and the base last ends the same.
  - An instance made from an instance whose base has been destroyed has that same pipeline handle.
  - `createInstance` from a null or destroyed handle, with 32 bytes, and with no textures, each return
  `InvalidArgument` naming `base`, `parameters` and `textures` in turn, and create nothing.
  - An instance of a material with no parameters and no textures has a null group." (five items of the list)
- **Replace** (Renderer › Renderer, Requirements): "binds its material's pipeline (always for the pass's first mesh item,
  then skipping the bind when the previous mesh item had the same material)," with "binds its material's pipeline (always
  for the pass's first mesh item, then skipping the bind when the previous mesh item's material had the same pipeline),
  binds its material's group when it has one that is not already bound,".
- **Replace** (Renderer › Renderer, Requirements): "Mesh items track their own bound material, so a pipeline a draw item
  bound is bound again for a mesh item and its groups follow it." with "Mesh items track their own bound pipeline and
  material group, so a pipeline a draw item bound is bound again for a mesh item and its groups follow it."
- **Add** (Renderer › Renderer, Acceptance): "- Three Opaque mesh items whose materials are m, an instance i of m, and i
  again record one `bindPipeline`, one `bindGroup(Frame)`, one `bindGroup(Pass)`, and two `bindGroup(Material)`, m's
  before the first `drawIndexed` and i's before the second. With m, i and m, there are three of the last."

**Read first:** `ngen_renderer/source/material.cpp`, `ngen_renderer/source/parameter_storage.h`,
`ngen_renderer/source/frame_steps.cpp` (`recordMeshes`), `ngen_renderer/tests/renderer_material_tests.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/material.h` | modify | code |
| `ngen_renderer/source/material.cpp` | modify | code |
| `ngen_renderer/source/frame_steps.cpp` `recordMeshes` | modify | code |
| `ngen_renderer/tests/material_tests.cpp`, `ngen_renderer/tests/renderer_material_tests.cpp` | modify | code |

**Fixed:** the names above, and that an instance is a `MaterialHandle` like any other.
**Free:** how sharing is counted. `std::shared_ptr` suits it: the ownership is truly shared.
**Guardrails:**
- Two materials made by `create` from equal descriptions keep a shader and pipeline each: only `createInstance` shares.
- After a pipeline is bound its material group is always bound, because binding a pipeline clears every group.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test · CLAUDE.md's checks pass for the machine in
  use, and the Android APK builds, existing tests each checking what they checked.
- *Human check:* run `example_mesh` and `example_materials`: both look as they did. Instances themselves are seen in
  the milestone check.

**Delegation:** Sonnet implementer, full review: a public interface and shared lifetimes.

### Material resource list  [ready]

**Blocked by:** [Material store](material_store.md) › `Material instances`, [Material build](../material_build/material_build.md) › `Every readable kind in a material's block`
**Milestone:** [Material instances and parameter storage](../../../README.md)

**Brief:** A material and an instance take their resources as one list, an entry for each resource field of the material's
block in order, so C++ can give every kind the block can hold. It replaces the list of texture and sampler pairs.

**Changes:**
- **Remove** (MaterialStore, Interface): the item "`struct MaterialTexture { rhi::TextureHandle texture; rhi::SamplerHandle
  sampler; }`", and the item beginning "`constexpr uint32_t kMaxMaterialTextures = 16`" and ending "the RHI's limit."
- **Add** (MaterialStore, Interface, in their place): "- `struct MaterialResource { std::vector<rhi::BoundResource> elements;
  rhi::TextureDimension dimension = rhi::TextureDimension::Texture2D; }`: what one resource field of the material's block
  holds, one element for a field that is not an array. A `BufferHandle` or `BufferRange` is a `StorageBuffer`, and every
  other resource is the kind of its name. `dimension` is the field's, for textures."
- **Replace** (MaterialStore, Interface): "`std::vector<MaterialTexture> textures;`" with "`std::vector<MaterialResource>
  resources;`", in `MaterialDescription` and in `MaterialInstanceDescription`.
- **Replace** (MaterialStore, Interface): "`parameters` are the bytes of the material's parameter block;" with
  "`parameters` are the bytes of the material's parameter block; `resources` are its resource fields, in declaration
  order;".
- **Replace** (MaterialStore, Interface): "is null for a material with no parameters and no textures." with "is null for a
  material with no parameters and no resources."
- **Replace** (MaterialStore, Interface): "`0: UniformBuffer` when `parameters` is not empty, then for texture i
  `materialTextureBinding(i, hasParameters): SampledTexture` and `materialSamplerBinding(i, hasParameters): Sampler`, in
  that order, `hasParameters` being `parameters` not empty, the binding functions being the [Material
  build](../material_build/material_build.md) spec's;" with "`0: UniformBuffer` when `parameters` is not empty, then for
  `resources[i]` a binding at `materialResourceBinding(i, hasParameters)` of its elements' kind, their number and its
  `dimension`, `hasParameters` being `parameters` not empty and the function the [Material
  build](../material_build/material_build.md) spec's; the description has passed `create`'s checks;".
- **Replace** (MaterialStore, Requirements): "its resources are texture and sampler pairs, texture i the 2i-th resource and
  its sampler the next; and it declares no other bound resource." with "`resources` has one entry for each of the block's
  resource fields, in declaration order, with the field's kind, array size and dimension; a texel buffer's format gives the
  type the field reads; and it declares no other bound resource."
- **Replace** (MaterialStore, Requirements): "`textures` holds at most `kMaxMaterialTextures` entries;" with "each entry of
  `resources` has at least one element, all of one kind, and the default `dimension` unless they are textures;".
- **Add** (MaterialStore, Requirements): "- How many resources of each kind a material may have is the RHI's limit across a
  pipeline, less what the `Frame` and `Pass` groups hold, and is checked by the device."
- **Replace** (MaterialStore, Requirements): "and the bind group over that range and each texture and sampler, when the
  layout is not empty." with "and the bind group over that range and every element of every resource, when the layout is
  not empty."
- **Replace** (MaterialStore, Requirements): "Texture and sampler handles are checked by the device." with "Resource handles
  are checked by the device."
- **Replace** (MaterialStore, Requirements): "and that `textures` has as many entries as `base`'s, so that the two have the
  same group layout." with "and that `resources` passes `create`'s checks and gives the same group layout as `base`'s."
- **Replace** (MaterialStore, Acceptance): "and 17 textures each return `InvalidArgument` naming the field and create
  nothing. 16 textures and 16 parameter bytes create a material whose `Material` layout has 33 bindings." with "a
  `resources[0]` with no elements, one mixing a texture and a sampler, and one of a sampler with dimension `Texture3D` each
  return `InvalidArgument` naming the field and create nothing. 16 textures, 16 samplers and 16 parameter bytes create a
  material whose `Material` layout has 33 bindings; a 17th texture makes `create` return the device's `InvalidArgument`
  naming `SampledTexture`, with nothing of the material live once frames complete."
- **Replace** (MaterialStore, Acceptance): "A description with no parameters and no textures creates a shader" with "A
  description with no parameters and no resources creates a shader".
- **Replace** (MaterialStore, Acceptance): "16 textures and no parameters give a `Material` layout of 32 bindings, 0 to 31."
  with "16 textures each followed by its sampler, and no parameters, give a `Material` layout of 32 bindings, 0 to 31."
- **Replace** (MaterialStore, Acceptance): "with 32 bytes, and with no textures, each return `InvalidArgument` naming `base`,
  `parameters` and `textures` in turn," with "with 32 bytes, and with no resources, each return `InvalidArgument` naming
  `base`, `parameters` and `resources` in turn,".
- **Replace** (MaterialStore, Acceptance): "An instance of a material with no parameters and no textures has a null group."
  with "An instance of a material with no parameters and no resources has a null group."
- **Replace** (Constraints): "An instance has its own parameter values and textures and nothing else of its own:" with "An
  instance has its own parameter values and resources and nothing else of its own:".
- **Add** (MaterialStore, Acceptance against `FakeDevice`): "- With 16 parameter bytes and resources of an array of textures
  t and u, a sampler s, a storage buffer range r and a texel buffer x, the `Material` layout is `{0: UniformBuffer, 1:
  SampledTexture × 2, 2: Sampler, 3: StorageBuffer, 4: TexelBuffer}`, and the group's entries are the parameters' range, t
  and u as elements 0 and 1 of binding 1, s, r and x. An instance of it whose first resource has one element returns
  `InvalidArgument` naming `resources`."
- **Add** (MaterialStore, Acceptance, the `gpu` test that reads the image back): "- An `Unlit` material whose block has a
  `float4`, a `Texture2D[2]`, a `Texture3D`, a `TextureCube`, a `SamplerState`, a `StructuredBuffer<float4>` and a
  `Buffer<float4>`, and whose colour is the sum of a value read from each, draws that sum; an instance of it with other
  values and resources draws its own."
- **Replace** (Material build › Scope, In): "`material_bindings.h`, the binding numbers of a material's textures and samplers
  in its group." with "`material_bindings.h`, the binding numbers of a material's resources in its group."
- **Replace** (Material build › Goal): "its C++ parameter struct and texture order against" with "its C++ parameter struct
  and resource list against".
- **Replace** (Material build › Material binding numbers, the module's responsibility): "The bindings, in a material's group,
  of its textures and their samplers." with "The bindings, in a material's group, of its resources."
- **Remove** (Material build › Material binding numbers, Interface): the item beginning "`constexpr uint32_t
  materialTextureBinding(size_t index, bool hasParameters)`" and ending "says whether the material's block has values."
- **Replace** (Material build › Material binding numbers, Interface): "`index` + 1 with parameters and `index` without." with
  "`index` + 1 with parameters and `index` without. `hasParameters` says whether the material's block has values."
- **Replace** (Material build › Material binding numbers, Acceptance): "With parameters, texture 0 and its sampler are at 1
  and 2, and texture 3 and its sampler at 7 and 8. Without, they are at 0 and 1, and at 6 and 7." with "With parameters,
  resources 0 and 7 are at 1 and 8. Without, they are at 0 and 7."

**Read first:** `ngen_renderer/include/ngen/renderer/material.h`, `ngen_renderer/source/material.cpp`,
`ngen_renderer/include/ngen/renderer/material_bindings.h`, `ngen_renderer/tests/material_tests.cpp`,
`ngen_renderer/tests/vulkan_renderer_tests.cpp`, `ngen_renderer/tests/material_shading_tests.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/material.h`, `ngen_renderer/source/material.cpp` | modify | code |
| `ngen_renderer/include/ngen/renderer/material_bindings.h` | modify | code |
| `ngen_renderer/tests/material_tests.cpp`, `material_bindings_tests.cpp`, `material_shading_tests.cpp`, `vulkan_renderer_tests.cpp` | modify | code |
| `ngen_renderer/tests/shaders/materials/` (the material of every kind) | create | code |

**Fixed:** the names above. A texture and its sampler are two entries of the list.
**Free:** how an element's kind is found.
**Guardrails:**
- A test that gave a texture and sampler pair gives the two entries, and checks what it checked.
- The error for a bad entry names it by index: `create: resources[2] has no elements`.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test · CLAUDE.md's checks pass for the machine in
  use, and the Android APK builds, existing tests each checking what they checked · `MaterialTexture`,
  `kMaxMaterialTextures`, `materialTextureBinding` and `materialSamplerBinding` appear nowhere in the code.
- *Human check:* run `example_mesh` and `example_materials`: both look as they did and print nothing.

**Delegation:** Sonnet implementer, full review: it replaces part of the public material interface.
