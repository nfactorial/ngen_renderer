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

### Material description state  [ready]

**Blocked by:** [RHI descriptions](../../rhi/descriptions/descriptions.md) › `Blend modes and shader constants`, [RHI](../../rhi/rhi.md) › `Multisampling and alpha-to-coverage`, [Materials](../material/material.md) › `Surface before shading`
**Milestone:** [Material pipelines](../../../README.md)

**Brief:** A material's description says how its surface meets what is behind it: its domain, a blend mode
of the material's own (masked included), the mask's cutoff and whether it uses alpha-to-coverage, and
depth test and write apart. `create` turns them into the pipeline's state and the forward shader's
constants, so one SPIR-V serves every mode.

**Changes:**
- **Add** (MaterialStore, Interface, before the item beginning "`struct MaterialDescription`"):
  "- `enum class MaterialDomain { Surface }`: what a material describes; a surface is the only domain.
  - `enum class MaterialBlend { Opaque, Masked, Premultiplied, Additive, Multiply }`: `Opaque` ignores
  alpha. `Masked` draws only where alpha reaches the cutoff. `Premultiplied` is transparent: alpha fades
  the diffuse light and what is behind, not the highlights. `Additive` adds the colour to what is behind,
  its diffuse light faded by alpha. `Multiply` multiplies what is behind by the colour, ignoring alpha."
  (two items of the list)
- **Replace** (MaterialStore, Interface): "rhi::BlendMode blend = rhi::BlendMode::Opaque; rhi::CullMode cull = rhi::CullMode::Back; rhi::FrontFace frontFace = rhi::FrontFace::CounterClockwise; bool depth = true; }`:"
  with "MaterialDomain domain = MaterialDomain::Surface; MaterialBlend blend = MaterialBlend::Opaque; float cutoff = 0.5f; bool alphaToCoverage = false; rhi::CullMode cull = rhi::CullMode::Back; rhi::FrontFace frontFace = rhi::FrontFace::CounterClockwise; bool depth = true; bool depthTest = true; std::optional<bool> depthWrite; }`:"
- **Replace** (MaterialStore, Interface): "`depth` makes the pipeline test and write depth
  (`DepthState{true, true, Greater}`), for a stage with depth." with "`cutoff` is `Masked`'s;
  `alphaToCoverage` smooths a `Masked` material's edges on a device with several samples per pixel;
  `CullMode::None` makes a two-sided material, whose back faces are lit with their normals reversed.
  `depth` says the material is drawn in a stage with depth. There, `depthTest` hides it behind nearer
  surfaces, and `depthWrite` makes it hide what is drawn later behind it: unset, `Opaque` and `Masked`
  write and the others do not. Without `depth` neither has an effect."
- **Replace** (Scope, Out): "- Transparency in use: a description's blend mode is the setting it will use." with
  "- Sorting transparent materials: they blend in the order they are drawn."
- **Add** (Constraints, at the end): "- Every pipeline a material is drawn with is made by `create`, so none is
  made while drawing."
- **Replace** (MaterialStore, Requirements): "`textures` holds at most `kMaxMaterialTextures` entries. A breach"
  with "`textures` holds at most `kMaxMaterialTextures` entries; `cutoff` is finite and from 0 to 1;
  `alphaToCoverage` is set only with `Masked`. A breach"
- **Replace** (MaterialStore, Requirements): "the description's `cull`, `frontFace` and `blend`, groups" with
  "the description's `cull` and `frontFace`, the blend state below, groups"
- **Replace** (MaterialStore, Requirements): "`pushConstantSize` 112, and the depth
  state `depth` gives, or none);" with "`pushConstantSize` 112, and the depth state below);"
- **Add** (MaterialStore, Requirements, after the item beginning "`create` then creates, in order"):
  "- The pipeline's `blend` is `Opaque` for `Opaque` and `Masked`, and the RHI mode of the same name for the
  others. Its fragment entry always has the three constants of the Materials spec's forward shader:
  `alphaTest` is 0 for every mode but `Masked`, and for `Masked` 2 when `alphaToCoverage` is set and the
  device's `sampleCount()` is above 1, else 1; `alphaCutoff` is `cutoff`; `alphaFades` is 1 for
  `Premultiplied` and `Additive`, else 0. The pipeline's `alphaToCoverage` is set exactly when `alphaTest`
  is 2.
  - With `depth`, the depth state is `{true, w, c}`: w is `depthWrite`, or its default for the mode when
  unset, and c is `Greater` with `depthTest` and `Always` without, because a pipeline in a pass with depth
  must use depth. Without `depth` it is the default `DepthState`." (two items of the list)
- **Replace** (MaterialStore, Acceptance): "with `blend` `Alpha` its blend is
  `Alpha`." with "its `depthTest` and `depthWrite` then change nothing."
- **Add** (MaterialStore, Acceptance, after that item): "- On a device of 4 samples, the pipeline's blend,
  fragment constants (ids 0, 1, 2), `alphaToCoverage` and depth write are, for a default description of
  each mode: `Opaque`: `Opaque`, (0, 0.5, 0), false, true. `Masked`: `Opaque`, (1, 0.5, 0), false, true.
  `Masked` with `alphaToCoverage` and cutoff 0.25: `Opaque`, (2, 0.25, 0), true, true. `Premultiplied`:
  `Premultiplied`, (0, 0.5, 1), false, false. `Additive`: `Additive`, (0, 0.5, 1), false, false.
  `Multiply`: `Multiply`, (0, 0.5, 0), false, false.
  - On a device of 1 sample, `Masked` with `alphaToCoverage` has `alphaTest` 1 and `alphaToCoverage` false.
  - `depthTest` false gives `{true, true, Always}` for `Opaque`; `depthWrite` true gives
  `{true, true, Greater}` for `Premultiplied`, and `depthWrite` false `{true, false, Greater}` for `Opaque`.
  - A cutoff of −0.1, 1.1 or NaN, and `alphaToCoverage` with `Opaque`, each return `InvalidArgument` naming
  the field and create nothing." (four items of the list)
- **Add** (MaterialStore, `gpu` Acceptance): "A material of each `MaterialBlend`, and a `Masked` one with
  `alphaToCoverage`, made on a device of 4 samples, send no `Warning` or `Error` either."

**Read first:** `ngen_renderer/source/material.cpp` (`validate`, `pipelineDescription`),
`ngen_renderer/tests/material_tests.cpp`, `ngen_renderer/shaders/material/forward.slang`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/material.h` `MaterialDomain`, `MaterialBlend`, `MaterialDescription` | modify | code |
| `ngen_renderer/source/material.cpp` | modify | code |
| `ngen_renderer/tests/material_tests.cpp`, `vulkan_renderer_tests.cpp` | modify | code |

**Fixed:** the public names, order and defaults above. A description that sets none of the new fields
gives the pipeline it gave before, but for its fragment constants, which hold the shader's defaults.
**Free:** private helpers and the tests.
**Guardrails:**
- `MaterialBlend` is mapped by a switch naming every mode, not by casting to `rhi::BlendMode`: the two
  differ, and materials have no straight-alpha mode.
- `domain` changes nothing yet: nothing branches on it.
- The renderer's rule stands that a mesh item's material has `depth` set exactly when its stage has
  depth.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · CLAUDE.md's checks
  pass for the machine in use, and the Android APK builds, existing tests each checking what they
  checked.
- *Human check:* run `example_mesh`: the cube looks as it did. The milestone's example shows the modes.

**Delegation:** Sonnet implementer, full review: a stated mapping, on the interface every game uses.
