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
- `struct ShaderConstant { uint32_t id; uint32_t value; }`, comparable with `==`: a value for
  the shader's specialization constant `id`, as its 32 bits: an unsigned integer as it is, a float
  through `std::bit_cast`, a boolean as 0 or 1.
- `struct ShaderEntry { ShaderHandle shader; std::string entryPoint; std::vector<ShaderConstant> constants; }`:
  a constant the shader declares and `constants` leaves out keeps the shader's default; one the shader
  does not declare is ignored.
- `enum class Topology { TriangleList, TriangleStrip, LineList }`, `enum class CullMode { None, Front, Back }`,
  `enum class FrontFace { Clockwise, CounterClockwise }`, `enum class PolygonMode { Fill, Line }`
- `enum class BlendMode { Opaque, Alpha, Premultiplied, Additive, Multiply }`
- `enum class BindingSlot : uint32_t { Frame = 0, Pass = 1, Material = 2 }`, ordered by how often
  a slot's group changes, and `constexpr uint32_t kBindingSlotCount = 3`.
- `enum class BindingKind { UniformBuffer, SampledTexture, Sampler }`
- `struct LayoutBinding { uint32_t binding; BindingKind kind; }`, comparable with `==`. Every
  binding is visible to the vertex and fragment stages.
- `struct BindGroupLayout { std::vector<LayoutBinding> bindings; }`, comparable with `==`.
- `struct GraphicsPipelineDescription { ShaderEntry vertex; ShaderEntry fragment; std::vector<VertexBinding> bindings; std::vector<VertexAttribute> attributes; Topology topology = TriangleList; CullMode cull = Back; FrontFace frontFace = Clockwise; PolygonMode polygonMode = Fill; BlendMode blend = Opaque; bool alphaToCoverage = false; std::array<BindGroupLayout, kBindingSlotCount> groups; uint32_t pushConstantSize = 0; DepthState depth; }`:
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
- The ids in one `ShaderEntry`'s `constants` are unique.
- `Opaque` writes the fragment's colour as it is. `Alpha` gives colour
  `src.rgb × src.a + dst.rgb × (1 − src.a)` and alpha `src.a + dst.a × (1 − src.a)`.
- `Premultiplied` gives colour `src.rgb + dst.rgb × (1 − src.a)` and alpha
  `src.a + dst.a × (1 − src.a)`. `Additive` gives colour `src.rgb + dst.rgb`, and `Multiply`
  `src.rgb × dst.rgb`; both leave the target's alpha as it is.
- With `alphaToCoverage`, the fragment's alpha is the share of the pixel's samples it covers. Where the
  target has one sample per pixel it has no effect.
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
- A pipeline description whose fragment entry has two constants of id 1 is `InvalidArgument` naming
  `fragment.constants`; the same id in the vertex and in the fragment entry is valid.

## Pending changes

### Buffer ranges and frame counts  (in [RHI](../rhi.md))

### Read-only buffers and fixed-size arrays  [ready]

**Blocked by:** [RHI](../rhi.md) › `Buffer ranges and frame counts`, [RHI Vulkan backend](../../rhi_vulkan/rhi_vulkan.md), [RHI Vulkan context](../../rhi_vulkan/context/context.md)
**Milestone:** [Material instances and parameter storage](../../../README.md)

**Brief:** A bind group may hold storage buffers and texel buffers that shaders read, and a binding may be a
fixed-size array of textures, samplers, storage buffers or texel buffers.

**Changes:**
- **Add** (Scope, Out): "- Buffers and textures that shaders write. Unbounded arrays."
- **Replace** (Descriptions, Interface): "`enum class BufferUsage : uint32_t { Vertex = 1, Uniform = 2, Index = 4 }`, a
  flag set with `|` and `&`" with "`enum class BufferUsage : uint32_t { Vertex = 1, Uniform = 2, Index = 4, Storage = 8,
  Texel = 16 }`, a flag set with `|` and `&`".
- **Replace** (Descriptions, Interface): "`enum class BindingKind { UniformBuffer, SampledTexture, Sampler }`" with
  "`enum class BindingKind { UniformBuffer, SampledTexture, Sampler, StorageBuffer, TexelBuffer }`: shaders only read a
  `StorageBuffer` (Slang's `StructuredBuffer` and `ByteAddressBuffer`) and a `TexelBuffer` (its `Buffer`), whose
  elements are converted from the format they are bound with."
- **Replace** (Descriptions, Interface): "`struct LayoutBinding { uint32_t binding; BindingKind kind; }`, comparable with
  `==`." with "`struct LayoutBinding { uint32_t binding; BindingKind kind; uint32_t count = 1; }`, comparable with `==`:
  `count` is the number of elements of an array of that kind, 1 for a binding that is not an array."
- **Add** (Descriptions, Interface, after `BufferRange`): "- `enum class TexelFormat { R8G8B8A8Unorm, R16G16B16A16Float,
  R32Uint, R32Float, R32G32B32A32Float }`, each one every Vulkan device can read from a buffer, and `uint32_t
  texelSize(TexelFormat)`: 4, 8, 4, 4 and 16 bytes respectively, 0 for a value outside the enum.
  - `struct TexelBuffer { BufferRange range; TexelFormat format = TexelFormat::R32G32B32A32Float; }`, comparable with
  `==`.
  - `constexpr uint64_t kMaxStorageRange = 134217728` and `constexpr uint32_t kMaxTexels = 65536`: the most bytes a
  `StorageBuffer` element and the most texels a `TexelBuffer` element cover, because those are the sizes every Vulkan
  device supports." (three items of the list)
- **Replace** (Descriptions, Interface): "`using BoundResource = std::variant<BufferHandle, BufferRange, TextureHandle,
  SamplerHandle>`" with "`using BoundResource = std::variant<BufferHandle, BufferRange, TexelBuffer, TextureHandle,
  SamplerHandle>`".
- **Replace** (Descriptions, Interface): "`struct BindGroupEntry { uint32_t binding; BoundResource resource; }`" with
  "`struct BindGroupEntry { uint32_t binding; BoundResource resource; uint32_t element = 0; }`: `element` is the index in
  the binding's array."
- **Replace** (Descriptions, Requirements): "Across a pipeline's three layouts together there are at most 12
  `UniformBuffer`, 16 `SampledTexture` and 16 `Sampler` bindings, because those are Vulkan 1.1's guaranteed per-stage
  limits and every binding is visible to both stages." with "Across a pipeline's three layouts together, counting every
  element of an array, there are at most 12 `UniformBuffer`, 16 `Sampler` and 4 `StorageBuffer`, and at most 16
  `SampledTexture` and `TexelBuffer` together, because those are Vulkan 1.1's guaranteed per-stage limits and every
  binding is visible to both stages."
- **Add** (Descriptions, Requirements, after that one): "- A layout binding's `count` is at least 1, and is 1 for a
  `UniformBuffer`; the error names the binding."
- **Replace** (Descriptions, Requirements): "A bind group has exactly one entry for each layout binding and no other
  entry, and each entry's resource is of the binding's kind: a `BufferHandle` or a `BufferRange` for `UniformBuffer`, a
  `TextureHandle` for `SampledTexture`, a `SamplerHandle` for `Sampler`." with "A bind group has exactly one entry for
  each element of each layout binding and no other entry, and each entry's resource is of the binding's kind: a
  `BufferHandle` or a `BufferRange` for `UniformBuffer` and `StorageBuffer`, a `TexelBuffer` for `TexelBuffer`, a
  `TextureHandle` for `SampledTexture`, a `SamplerHandle` for `Sampler`. The error names the binding, and the element
  when its `count` is above 1.
  - A `TexelBuffer`'s range has a `size` that is above 0, a multiple of its format's `texelSize`, and at most `kMaxTexels`
  texels." (two items of the list)
- **Add** (Descriptions, Acceptance):
  "- A pipeline with 5 `StorageBuffer` elements across its layouts, one with a `SampledTexture` array of 10 and a
  `TexelBuffer` array of 7, and a layout with a `UniformBuffer` of count 2 or a `Sampler` of count 0, are each
  `InvalidArgument`; 4 storage buffers with 9 textures and 7 texel buffers are valid.
  - With layout `{0: SampledTexture × 2}`, a group with entries for elements 0 and 1 is valid; one with only element 0,
  one with element 0 twice, and one with elements 0, 1 and 2 are each `InvalidArgument` naming binding 0.
  - An `R32G32B32A32Float` texel buffer of 24 bytes, and one of 65537 texels, are `InvalidArgument` naming the binding;
  one of 65536 texels is valid." (three items of the list)
- **Replace** (RHI › Device, Requirements): "a `UniformBuffer` buffer lacks `BufferUsage::Uniform`, or a `BufferRange`'s
  `offset`" with "its buffer lacks the usage of the binding's kind (`Uniform`, `Storage` or `Texel`), a `StorageBuffer`'s
  range or whole buffer is above `kMaxStorageRange`, or a `BufferRange`'s `offset`, a texel buffer's included,".
- **Replace** (RHI Vulkan backend › Constraints): "`SampledTexture` is `SAMPLED_IMAGE` (layout
  `SHADER_READ_ONLY_OPTIMAL`), `Sampler` is `SAMPLER`; stages are vertex and fragment." with "`SampledTexture` is
  `SAMPLED_IMAGE` (layout `SHADER_READ_ONLY_OPTIMAL`), `Sampler` is `SAMPLER`, `StorageBuffer` is `STORAGE_BUFFER` and
  `TexelBuffer` is `UNIFORM_TEXEL_BUFFER`; a binding's `count` is its descriptor count, and stages are vertex and
  fragment.
  - A buffer with `BufferUsage::Storage` is created with `VK_BUFFER_USAGE_STORAGE_BUFFER_BIT`, and one with `Texel` with
  `VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT`. A bind group owns a `VkBufferView` for each of its texel buffers, and
  destroys them when its set is freed." (two items of the list)
- **Add** (RHI Vulkan backend › VulkanDevice, Acceptance, a `gpu` test that reads the image back): "- A shader whose
  group holds a uniform buffer, a storage buffer, a texel buffer, an array of 3 textures and a sampler, each holding its
  own known colour, and which picks the array's element by a push constant, draws the sum of what it reads within 2 of
  255 for each of the three elements, with no `Warning` or `Error` message."
- **Replace** (RHI Vulkan context › Constraints): "`fillModeNonSolid` is enabled where the device has it." with
  "`fillModeNonSolid`, `shaderSampledImageArrayDynamicIndexing` and `shaderStorageBufferArrayDynamicIndexing` are each
  enabled where the device has them."

**Read first:** `ngen_rhi/source/descriptions.cpp`, `ngen_rhi/source/binding_state.cpp`, `ngen_rhi/source/fake_device.cpp`,
`ngen_rhi_vulkan/source/bind_group.{h,cpp}`, `ngen_rhi_vulkan/source/buffer.{h,cpp}`,
`ngen_rhi_vulkan/source/device_impl.cpp` (`descriptorWrite`, `createBindGroup`), `ngen_rhi_vulkan/source/vulkan_context.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_rhi/include/ngen/rhi/binding_state.h`, `ngen_rhi/source/binding_state.cpp` `isLive` | modify | code |
| `ngen_rhi/source/fake_device.cpp` `createBindGroup` | modify | code |
| `ngen_rhi_vulkan/source/bind_group.{h,cpp}` | modify | code |
| `ngen_rhi_vulkan/source/buffer.cpp`, `ngen_rhi_vulkan/source/device_impl.cpp` | modify | code |
| `ngen_rhi_vulkan/source/vulkan_context.cpp` | modify | code |
| tests, and a test shader, in `ngen_rhi/tests/` and `ngen_rhi_vulkan/tests/` | create, modify | code |

**Fixed:** the names, values and member order above; existing `LayoutBinding{b, kind}` and `BindGroupEntry{b, resource}`
still compile and mean what they did.
**Free:** how a texel buffer's view is held by the group, and how the kind and resource are matched.
**Guardrails:**
- A buffer resource fits two kinds, so an entry is checked against its binding's kind; the resource alone doesn't
  give it.
- Each descriptor pool holds 256 descriptors of every kind, the two new ones included.
- `isLive` covers a texel buffer's buffer, so a group is refused once that buffer is destroyed.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test · CLAUDE.md's checks pass for the machine in
  use, and the Android APK builds, existing tests each checking what they checked.
- *Human check:* run `example_materials`: it looks as it did and prints nothing.

**Delegation:** Sonnet implementer, full review: a public interface shared by both backends.

### Texture dimensions  [ready]

**Blocked by:** [RHI descriptions](descriptions.md) › `Read-only buffers and fixed-size arrays`, [RHI](../rhi.md), [RHI Vulkan backend](../../rhi_vulkan/rhi_vulkan.md), [RHI Vulkan context](../../rhi_vulkan/context/context.md)
**Milestone:** [Material instances and parameter storage](../../../README.md)

**Brief:** A texture may be 1D, 2D, 3D or a cube, and all but 3D may be arrays. A layout says which dimension each of
its textures has, so a texture of another one is refused when the bind group is made.

**Changes:**
- **Replace** (Scope, Out): "Textures that are rendered to, mipmaps, texture arrays, 3D and cube textures." with
  "Textures that are rendered to, and mipmaps."
- **Add** (Descriptions, Interface, before `TextureDescription`): "- `enum class TextureDimension { Texture1D,
  Texture1DArray, Texture2D, Texture2DArray, Texture3D, TextureCube, TextureCubeArray }`, named as Slang names the types
  that read them."
- **Replace** (Descriptions, Interface): "`struct TextureDescription { uint32_t width; uint32_t height; TextureFormat
  format = R8G8B8A8Unorm; }`: a 2D texture with one mip level, sampled by shaders. `constexpr uint32_t kMaxTextureSize =
  4096`." with "`struct TextureDescription { uint32_t width; uint32_t height; TextureFormat format = R8G8B8A8Unorm;
  TextureDimension dimension = Texture2D; uint32_t depth = 1; uint32_t layers = 1; }`: a texture with one mip level,
  sampled by shaders. A cube's faces are layers, in the order +X, −X, +Y, −Y, +Z, −Z.
  - `uint64_t textureBytes(const TextureDescription&)`: width × height × depth × layers × 4, the size of its pixels.
  Pixels are given layer by layer, in each depth slice by slice, and in each row by row.
  - `constexpr uint32_t kMaxTextureSize = 4096`, `constexpr uint32_t kMaxTextureSize3D = 256`, `constexpr uint32_t
  kMaxTextureLayers = 256` and `constexpr uint64_t kMaxTextureBytes = 1073741824`." (three items of the list)
- **Replace** (Descriptions, Interface): "`struct SamplerDescription { Filter minFilter = Linear; Filter magFilter =
  Linear; AddressMode addressU = ClampToEdge; AddressMode addressV = ClampToEdge; }`" with "`struct SamplerDescription {
  Filter minFilter = Linear; Filter magFilter = Linear; AddressMode addressU = ClampToEdge; AddressMode addressV =
  ClampToEdge; AddressMode addressW = ClampToEdge; }`: `addressW` is for a 3D texture's depth."
- **Replace** (Descriptions, Interface): "`struct LayoutBinding { uint32_t binding; BindingKind kind; uint32_t count = 1;
  }`, comparable with `==`:" with "`struct LayoutBinding { uint32_t binding; BindingKind kind; uint32_t count = 1;
  TextureDimension dimension = Texture2D; }`, comparable with `==`: `dimension` is a `SampledTexture`'s, and stays at its
  default for every other kind;".
- **Replace** (Descriptions, Requirements): "A texture's `width` and `height` are each 1 to `kMaxTextureSize`, because 4096
  is the 2D size every Vulkan 1.1 device supports." with "A texture's `width`, `height`, `depth` and `layers` are each at
  least 1. `width` and `height` are at most `kMaxTextureSize`, or `kMaxTextureSize3D` for a `Texture3D`, whose `depth` has
  that limit too; `layers` is at most `kMaxTextureLayers`; and `textureBytes` is at most `kMaxTextureBytes`; because every
  Vulkan 1.1 device supports those.
  - `height` is 1 for the 1D dimensions, `depth` is 1 for all but `Texture3D`, and `layers` is 1 for `Texture1D`,
  `Texture2D` and `Texture3D`, 6 for `TextureCube`, and a multiple of 6 for `TextureCubeArray`. A cube's `width` and
  `height` are equal.
  - A layout binding other than a `SampledTexture` has the default `dimension`; the error names the binding." (three items
  of the list)
- **Add** (Descriptions, Acceptance): "- These are valid: `Texture1D` 64 × 1; `Texture2DArray` 8 × 8 of 256 layers;
  `Texture3D` 256 × 256 × 256; `TextureCube` 16 × 16 of 6 layers; `TextureCubeArray` 16 × 16 of 12. These are
  `InvalidArgument` naming the field: `Texture1D` of height 2 (`height`); `Texture2D` of 2 layers (`layers`); `Texture3D`
  of width 257 (`width`) or depth 257 (`depth`); `TextureCube` 16 × 8 (`height`) or of 5 layers (`layers`);
  `TextureCubeArray` of 8 layers (`layers`); and `Texture2DArray` 4096 × 4096 of 17 layers (`layers`), which is above
  `kMaxTextureBytes`."
- **Replace** (RHI › Device, Requirements): "`writeTexture` whose `pixels` size is not `width × height × 4`," with
  "`writeTexture` whose `pixels` size is not the texture's `textureBytes`,".
- **Add** (RHI › Device, Requirements):
  "- `createBindGroup` returns `InvalidArgument` naming the binding when a texture's `dimension` is not its layout
  binding's; the message names both.
  - A device without cube arrays returns `Unsupported` for a `TextureCubeArray` texture, and for a pipeline whose layouts
  have one." (two items of the list)
- **Replace** (RHI Vulkan backend › Constraints): "A texture is a `VK_IMAGE_TYPE_2D` image with one mip level and one
  layer, optimal tiling," with "A texture is an image of its dimension's type (`VK_IMAGE_TYPE_1D`, `2D`, or `3D`, a cube
  being a `2D` image with `CUBE_COMPATIBLE`) with one mip level and its description's layers, optimal tiling,".
- **Replace** (RHI Vulkan backend › Constraints): "with one image view." with "with one image view, of the view type its
  dimension names, over every layer. An upload clears, copies and transitions every layer and slice."
- **Replace** (RHI Vulkan backend › Constraints): "A sampler uses the description's filters and address modes for U and V (W
  is clamp to edge)," with "A sampler uses the description's filters and address modes,".
- **Add** (RHI Vulkan backend › VulkanDevice, Acceptance, a `gpu` test that reads the image back): "- For each
  `TextureDimension`, a texture whose every layer, slice or face holds its own colour, written with one `writeTexture`
  and sampled by a shader that takes its coordinate from a push constant, draws the colour of the layer, slice or face
  asked for within 2 of 255, with no `Warning` or `Error` message. `TextureCubeArray` is skipped where creating it
  returns `Unsupported`.
  - A `Texture2DArray` in a group whose layout says `Texture2D` returns `InvalidArgument` naming the binding, on this device
  and on a `FakeDevice` alike." (two items of the list)
- **Add** (RHI Vulkan context › Constraints, after the item on `fillModeNonSolid`): "- `imageCubeArray` is enabled where the
  device has it."
- **Replace** (RHI Vulkan context › VulkanContext, Interface): "the sample count and whether `fillModeNonSolid` is
  available." with "the sample count and whether `fillModeNonSolid` and `imageCubeArray` are available."

**Read first:** `ngen_rhi/source/descriptions.cpp`, `ngen_rhi/source/fake_device.cpp`,
`ngen_rhi_vulkan/source/texture.{h,cpp}`, `ngen_rhi_vulkan/source/device_impl.cpp`,
`ngen_rhi_vulkan/source/vulkan_context.{h,cpp}`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_rhi/source/fake_device.cpp` | modify | code |
| `ngen_rhi_vulkan/source/texture.{h,cpp}` `Texture`, `Sampler`, `Uploader` | modify | code |
| `ngen_rhi_vulkan/source/device_impl.cpp`, `ngen_rhi_vulkan/source/vulkan_context.{h,cpp}` | modify | code |
| tests, and a test shader for each dimension, in `ngen_rhi/tests/` and `ngen_rhi_vulkan/tests/` | create, modify | code |

**Fixed:** the names, values and member order above; `TextureDescription{w, h}` and `{w, h, format}` still mean a 2D
texture. The fake device has cube arrays.
**Free:** the order the checks run in, where a description breaks more than one rule.
**Guardrails:**
- A 3D image has one array layer and a cube has no depth: the copy and the barriers take `depth` from the extent and
  `layers` from the subresource range.
- `textureBytes` is computed in 64 bits.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test · CLAUDE.md's checks pass for the machine in
  use, and the Android APK builds, existing tests each checking what they checked.
- *Human check:* run `example_sprites`: its textures look as they did.

**Delegation:** Sonnet implementer, full review: a public interface shared by both backends.
