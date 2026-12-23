# RHI descriptions — Spec

> - **Template:** v1 · **ID:** rhi-descriptions
> - **Status:** built
> - **Blocked by:** [RHI handles](../handles/handles.md), [Platform](../../../platform/platform.md)
> - **Background (not needed to build):** Feature: [RHI](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

The plain values that say what the RHI creates and how it renders: descriptions of buffers,
textures, samplers, bind groups, shaders and graphics pipelines, the render-target and depth values,
and the value types they use. A shared `validate` checks each description's rules, so every
backend rejects the same descriptions with the same errors.

## Scope

**In:**
- The descriptions and the enums and structs they use.
- `formatSize`, `rotateSize` and the description `validate` functions.
- The RHI's depth convention.

**Out (non-goals):**
- Whether a description's handles are live, and anything else only a device knows.
- Textures that are rendered to, mipmaps, texture arrays, 3D and cube textures.
- Bindless binding, and bind groups that change after creation.

## Constraints and key decisions

- The values are in `ngen_rhi`'s `descriptions.h`, under namespace `ngen::rhi`. No graphics API
  type appears in it.
- Each `validate` returns `std::expected<void, ngen::Error>` and is `[[nodiscard]]`; a broken
  requirement is `InvalidArgument` naming the field.
- The RHI's depth convention is reversed-Z: nearer fragments have greater depth, because it
  keeps precision at distance with a float format. The defaults follow it (`clearDepth` 0,
  compare `Greater`), and a projection built for this RHI maps the near plane to 1 and the far
  plane to 0. Other clear values and compare ops are valid; the convention fixes only the
  defaults.

## Modules and interfaces

### Descriptions  (ngen_rhi/include/ngen/rhi/descriptions.h)

The plain values that say what to create, and the rules they must keep.

**Interface:**
- `enum class BufferUsage : uint32_t { Vertex = 1, Uniform = 2, Index = 4 }`, a flag set with `|` and `&`
- `struct BufferDescription { uint64_t size; BufferUsage usage; }`: buffers are host-visible.
- `enum class IndexType { Uint16, Uint32 }`: 2 and 4 bytes per index.
- `enum class ShaderStage { Vertex, Fragment }`
- `struct ShaderDescription { std::span<const std::byte> bytecode; }`: bytecode in the format the
  backend consumes (SPIR-V for Vulkan); the span is copied by `createShader`.
- `enum class Format { R32G32Float, R32G32B32Float, R32G32B32A32Float }` (vertex attributes), and
  `uint32_t formatSize(Format)`: 8, 12 and 16 bytes respectively, 0 for a value outside the enum.
- `struct VertexAttribute { uint32_t location; uint32_t binding; Format format; uint32_t offset; }`
- `struct VertexBinding { uint32_t binding; uint32_t stride; bool perInstance = false; }` and
  `constexpr uint32_t kMaxVertexBindings = 16`: the vertex binding numbers a pipeline and
  `bindVertexBuffer` may use, because 16 is the `maxVertexInputBindings` every Vulkan device
  supports.
- `struct ShaderEntry { ShaderHandle shader; std::string entryPoint; }`
- `enum class Topology { TriangleList, TriangleStrip, LineList }`, `enum class CullMode { None, Front, Back }`,
  `enum class FrontFace { Clockwise, CounterClockwise }`, `enum class PolygonMode { Fill, Line }`
- `enum class BlendMode { Opaque, Alpha }`
- `enum class BindingSlot : uint32_t { Frame = 0, Pass = 1, Material = 2 }`, ordered by how often
  a slot's group changes, and `constexpr uint32_t kBindingSlotCount = 3`.
- `enum class BindingKind { UniformBuffer, SampledTexture, Sampler }`
- `struct LayoutBinding { uint32_t binding; BindingKind kind; }`, comparable with `==`. Every
  binding is visible to the vertex and fragment stages.
- `struct BindGroupLayout { std::vector<LayoutBinding> bindings; }`, comparable with `==`.
- `struct GraphicsPipelineDescription { ShaderEntry vertex; ShaderEntry fragment; std::vector<VertexBinding> bindings; std::vector<VertexAttribute> attributes; Topology topology = TriangleList; CullMode cull = Back; FrontFace frontFace = Clockwise; PolygonMode polygonMode = Fill; BlendMode blend = Opaque; std::array<BindGroupLayout, kBindingSlotCount> groups; uint32_t pushConstantSize = 0; DepthState depth; }`:
  the pipeline renders to the swap chain's colour format; viewport and scissor are set while
  recording. `groups` is indexed by `BindingSlot`, every layout empty by default; push constants
  are visible to the vertex and fragment stages. The default `depth` uses no depth.
- `enum class TextureFormat { R8G8B8A8Unorm, R8G8B8A8Srgb }`: 4 bytes per pixel, rows top to
  bottom, tightly packed.
- `struct TextureDescription { uint32_t width; uint32_t height; TextureFormat format = R8G8B8A8Unorm; }`:
  a 2D texture with one mip level, sampled by shaders. `constexpr uint32_t kMaxTextureSize = 4096`.
- `enum class Filter { Nearest, Linear }`, `enum class AddressMode { ClampToEdge, Repeat }`
- `struct SamplerDescription { Filter minFilter = Linear; Filter magFilter = Linear; AddressMode addressU = ClampToEdge; AddressMode addressV = ClampToEdge; }`
- `struct BindGroupEntry { uint32_t binding; std::variant<BufferHandle, TextureHandle, SamplerHandle> resource; }`
- `struct BindGroupDescription { BindGroupLayout layout; std::vector<BindGroupEntry> entries; }`:
  an immutable set of resources matching one slot's layout.
- `std::expected<void, ngen::Error> validate(const BufferDescription&)`, and likewise for
  `ShaderDescription`, `GraphicsPipelineDescription`, `TextureDescription`, `DepthTarget` and
  `BindGroupDescription`: checks the requirements below, for every backend to share. Whether a
  bind group's handles are live, and a uniform buffer's usage, are the device's to check.
- `enum class LoadOp { Load, Clear, DontCare }`, `enum class StoreOp { Store, DontCare }`
- `struct ColorTarget { LoadOp load = Clear; StoreOp store = Store; std::array<float, 4> clearColor = {0, 0, 0, 1}; }`,
  comparable with `==`.
- `enum class DepthFormat { D32Float, X8D24Unorm, D16Unorm }`: the depth image's format, depth
  only, with no stencil.
- `enum class CompareOp { Less, LessOrEqual, Greater, GreaterOrEqual, Always }`
- `struct DepthState { bool test = false; bool write = false; CompareOp compare = Greater; }`: a
  pipeline *uses depth* when `test` is set. Comparable with `==`.
- `struct DepthTarget { LoadOp load = Clear; StoreOp store = DontCare; float clearDepth = 0; }`,
  comparable with `==`.
- `enum class SurfaceTransform { Identity, Rotate90, Rotate180, Rotate270 }`: the clockwise
  rotation, as the viewer sees it, that content must be drawn with so that it appears upright
  once presented.
- `ngen::platform::PixelSize rotateSize(ngen::platform::PixelSize, SurfaceTransform)`: width and
  height exchanged for `Rotate90` and `Rotate270`, else unchanged; it is its own inverse.

**Requirements:**
- A buffer `size` is above 0, and `usage` is non-empty with no unknown bits.
- Shader `bytecode` is non-empty.
- Every attribute's `binding` names a binding in `bindings`; binding numbers are unique and
  below `kMaxVertexBindings` (checked before uniqueness, and the message names the binding's
  index in `bindings`); attribute locations are unique.
- The vertex and fragment `entryPoint`s are non-empty.
- `Opaque` writes the fragment's colour as it is. `Alpha` gives colour
  `src.rgb × src.a + dst.rgb × (1 − src.a)` and alpha `src.a + dst.a × (1 − src.a)`.
- A texture's `width` and `height` are each 1 to `kMaxTextureSize`, because 4096 is the 2D size
  every Vulkan 1.1 device supports.
- In a layout, binding numbers are unique.
- `pushConstantSize` is a multiple of 4 and at most 128, because 128 bytes is the size every
  Vulkan device supports.
- Across a pipeline's three layouts together there are at most 12 `UniformBuffer`, 16
  `SampledTexture` and 16 `Sampler` bindings, because those are Vulkan 1.1's guaranteed per-stage
  limits and every binding is visible to both stages. A breach returns `InvalidArgument` naming
  the kind. A single layout stays within the same counts.
- A bind group has exactly one entry for each layout binding and no other entry, and each
  entry's resource is of the binding's kind: a `BufferHandle` for `UniformBuffer`, a
  `TextureHandle` for `SampledTexture`, a `SamplerHandle` for `Sampler`.
- A `DepthState` with `write` set and `test` unset is `InvalidArgument`, because depth is
  written only by fragments that pass the test.
- A `DepthTarget`'s `clearDepth` is finite and from 0 to 1.

**Acceptance:**
- A pipeline description with a `VertexBinding` of binding 16 is `InvalidArgument` naming
  `bindings`.
- `rotateSize({640, 480}, Rotate270)` is 480 × 640; with `Rotate180` it is 640 × 480.

## Pending changes

### Blend modes and shader constants  [ready]

**Blocked by:** [RHI Vulkan rendering](../../rhi_vulkan/rendering/rendering.md)
**Milestone:** [Material pipelines](../../../README.md)

**Brief:** A pipeline can blend in three more ways (premultiplied, additive and multiply), and each of
its shader entries can be given values for the shader's specialization constants, so one shader serves
pipelines that differ in a few fixed switches. The Vulkan backend maps both.

**Changes:**
- **Replace** (Descriptions, Interface): "- `struct ShaderEntry { ShaderHandle shader; std::string entryPoint; }`"
  with "- `struct ShaderConstant { uint32_t id; uint32_t value; }`, comparable with `==`: a value for
  the shader's specialization constant `id`, as its 32 bits: an unsigned integer as it is, a float
  through `std::bit_cast`, a boolean as 0 or 1.
  - `struct ShaderEntry { ShaderHandle shader; std::string entryPoint; std::vector<ShaderConstant> constants; }`:
  a constant the shader declares and `constants` leaves out keeps the shader's default; one the shader
  does not declare is ignored." (two items of the list)
- **Replace** (Descriptions, Interface): "- `enum class BlendMode { Opaque, Alpha }`" with
  "- `enum class BlendMode { Opaque, Alpha, Premultiplied, Additive, Multiply }`"
- **Add** (Descriptions, Requirements, after the item beginning "The vertex and fragment `entryPoint`s"):
  "- The ids in one `ShaderEntry`'s `constants` are unique."
- **Add** (Descriptions, Requirements, after the item beginning "`Opaque` writes the fragment's colour"):
  "- `Premultiplied` gives colour `src.rgb + dst.rgb × (1 − src.a)` and alpha
  `src.a + dst.a × (1 − src.a)`. `Additive` gives colour `src.rgb + dst.rgb`, and `Multiply`
  `src.rgb × dst.rgb`; both leave the target's alpha as it is."
- **Add** (Descriptions, Acceptance): "- A pipeline description whose fragment entry has two constants of
  id 1 is `InvalidArgument` naming `fragment.constants`; the same id in the vertex and in the fragment
  entry is valid."
- **Add** (RHI Vulkan rendering › Pipeline, Requirements, after the item beginning "`Opaque` disables
  blending"): "- `Premultiplied`, `Additive` and `Multiply` enable blending with `ADD` and these
  factors (source, then destination): `Premultiplied` colour and alpha `ONE`, `ONE_MINUS_SRC_ALPHA`;
  `Additive` colour `ONE`, `ONE`, alpha `ZERO`, `ONE`; `Multiply` colour `DST_COLOR`, `ZERO`, alpha
  `ZERO`, `ONE`. All four channels are written.
  - Each stage's `constants` are its `VkSpecializationInfo`, one 4-byte map entry per constant; a stage
  with none has no specialization info." (two items of the list)
- **Add** (RHI Vulkan rendering › Pipeline, a new **Acceptance:** part after Requirements): "- Each
  `BlendMode` maps to the factors above, and `Opaque` leaves blending off.
  - On a real device with validation on, a pipeline of each `BlendMode`, and one whose fragment shader
  declares a `uint`, a `float` and a `bool` specialization constant and is given all three, are created
  with no `Warning` or `Error` message."

**Read first:** `ngen_rhi/source/descriptions.cpp` (`validate(const GraphicsPipelineDescription &)`),
`ngen_rhi_vulkan/source/pipeline.cpp` (the blend mapping, `Pipeline::variant`),
`ngen_rhi_vulkan/tests/smoke_tests.cpp` (`EveryPipelineStateCreatesAValidPipeline`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h` `BlendMode`, `ShaderConstant`, `ShaderEntry` | modify | code |
| `ngen_rhi/source/descriptions.cpp` `validate(const GraphicsPipelineDescription &)` | modify | code |
| `ngen_rhi/tests/descriptions_tests.cpp` | modify | code |
| `ngen_rhi_vulkan/source/pipeline.h`, `pipeline.cpp` | modify | code |
| `ngen_rhi_vulkan/tests/` (choice and smoke tests, a test shader with constants, `CMakeLists.txt`) | modify | code |

**Fixed:** the public names above; `constants` is the last member of `ShaderEntry`, so
`{shader, "vertexMain"}` still initialises one; `Alpha`'s blending is as it is, since the sprites use it.
**Free:** where the blend mapping is declared so a test can reach it, and the tests.
**Guardrails:**
- The specialization data must outlive the `vkCreateGraphicsPipelines` call, and every format variant
  of a pipeline is made with the same constants.
- The blend mapping's switch names every mode, so a mode added later is noticed by the compiler.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · CLAUDE.md's checks
  pass for the machine in use, and the Android APK builds, existing tests each checking what they
  checked.
- *Human check:* none by eye: nothing draws with the new modes yet. The milestone's example shows them.

**Delegation:** Sonnet implementer, full review: a direct mapping, but it changes the RHI's public
descriptions.

### Multisampling and alpha-to-coverage  (in [RHI](../rhi.md))
