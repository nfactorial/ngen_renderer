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
- `formatSize`, `texelSize`, `textureBytes`, `rotateSize` and the description `validate` functions.
- The RHI's depth convention.

**Out (non-goals):**
- Finding the resource a handle names, and anything else only a device knows.
- Textures that are rendered to, and mipmaps.
- Buffers and textures that shaders write. Unbounded arrays.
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
- `enum class BufferUsage : uint32_t { Vertex = 1, Uniform = 2, Index = 4, Storage = 8, Texel = 16 }`, a flag
  set with `|` and `&`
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
- `enum class BindingKind { UniformBuffer, SampledTexture, Sampler, StorageBuffer, TexelBuffer }`: shaders
  only read a `StorageBuffer` (Slang's `StructuredBuffer` and `ByteAddressBuffer`) and a `TexelBuffer` (its
  `Buffer`), whose elements are converted from the format they are bound with.
- `struct LayoutBinding { uint32_t binding; BindingKind kind; uint32_t count = 1; TextureDimension dimension = Texture2D; }`,
  comparable with `==`: `count` is the number of elements of an array of that kind, 1 for a binding that is
  not an array; `dimension` is a `SampledTexture`'s, and stays at its default for every other kind. A shader
  picks an element of a `TexelBuffer` array by a constant index only. Every binding is visible to the vertex
  and fragment stages.
- `struct BindGroupLayout { std::vector<LayoutBinding> bindings; }`, comparable with `==`.
- `struct GraphicsPipelineDescription { ShaderEntry vertex; ShaderEntry fragment; std::vector<VertexBinding> bindings; std::vector<VertexAttribute> attributes; Topology topology = TriangleList; CullMode cull = Back; FrontFace frontFace = Clockwise; PolygonMode polygonMode = Fill; BlendMode blend = Opaque; bool alphaToCoverage = false; std::array<BindGroupLayout, kBindingSlotCount> groups; uint32_t pushConstantSize = 0; DepthState depth; }`:
  the pipeline renders to the swap chain's colour format; viewport and scissor are set while
  recording. `groups` is indexed by `BindingSlot`, every layout empty by default; push constants
  are visible to the vertex and fragment stages. The default `depth` uses no depth.
- `enum class TextureFormat { R8G8B8A8Unorm, R8G8B8A8Srgb }`: 4 bytes per pixel, rows top to
  bottom, tightly packed.
- `enum class TextureDimension { Texture1D, Texture1DArray, Texture2D, Texture2DArray, Texture3D, TextureCube, TextureCubeArray }`,
  named as Slang names the types that read them.
- `struct TextureDescription { uint32_t width; uint32_t height; TextureFormat format = R8G8B8A8Unorm; TextureDimension dimension = Texture2D; uint32_t depth = 1; uint32_t layers = 1; }`:
  a texture with one mip level, sampled by shaders. A cube's faces are layers, in the order +X, −X, +Y, −Y,
  +Z, −Z.
- `uint64_t textureBytes(const TextureDescription&)`: width × height × depth × layers × 4, the size of its
  pixels. Pixels are given layer by layer, in each depth slice by slice, and in each row by row.
- `constexpr uint32_t kMaxTextureSize = 4096`, `constexpr uint32_t kMaxTextureSize3D = 256`,
  `constexpr uint32_t kMaxTextureLayers = 256` and `constexpr uint64_t kMaxTextureBytes = 1073741824`.
- `enum class Filter { Nearest, Linear }`, `enum class AddressMode { ClampToEdge, Repeat }`
- `struct SamplerDescription { Filter minFilter = Linear; Filter magFilter = Linear; AddressMode addressU = ClampToEdge; AddressMode addressV = ClampToEdge; AddressMode addressW = ClampToEdge; }`:
  `addressW` is for a 3D texture's depth.
- `struct BufferRange { BufferHandle buffer; uint64_t offset = 0; uint64_t size = 0; }`, comparable with `==`:
  `size` bytes of a buffer from `offset`.
- `enum class TexelFormat { R8G8B8A8Unorm, R16G16B16A16Float, R32Uint, R32Float, R32G32B32A32Float }`, each one
  every Vulkan device can read from a buffer, and `uint32_t texelSize(TexelFormat)`: 4, 8, 4, 4 and 16 bytes
  respectively, 0 for a value outside the enum.
- `struct TexelBuffer { BufferRange range; TexelFormat format = TexelFormat::R32G32B32A32Float; }`, comparable
  with `==`.
- `constexpr uint64_t kMaxStorageRange = 134217728` and `constexpr uint32_t kMaxTexels = 65536`: the most
  bytes a `StorageBuffer` element and the most texels a `TexelBuffer` element cover, because those are the
  sizes every Vulkan device supports.
- `using BoundResource = std::variant<BufferHandle, BufferRange, TexelBuffer, TextureHandle, SamplerHandle>`:
  what a bind group entry binds; a `BufferHandle` is the whole buffer.
- `struct BindGroupEntry { uint32_t binding; BoundResource resource; uint32_t element = 0; }`: `element` is the
  index in the binding's array.
- `struct BindGroupDescription { BindGroupLayout layout; std::vector<BindGroupEntry> entries; }`:
  an immutable set of resources matching one slot's layout.
- `std::expected<void, ngen::Error> validate(const BufferDescription&)`, and likewise for
  `ShaderDescription`, `GraphicsPipelineDescription`, `TextureDescription`, `DepthTarget` and
  `BindGroupDescription`: checks the requirements below, for every backend to share. What takes the
  resource a bind group's entry names is checked by the entry's `validate`, below.
- `using BoundDescription = std::variant<std::monostate, BufferDescription, TextureDescription, SamplerDescription>`:
  what a device found for the handle a bind group entry names (a range's or a texel buffer's being its buffer): the
  resource's description, or `std::monostate` when the handle is null or stale.
- `std::expected<void, ngen::Error> validate(const BindGroupEntry& entry, const LayoutBinding& binding, const BoundDescription& found, uint32_t alignment)`:
  an entry against the layout binding it fills and the resource it names, for a device to call for each entry of a
  description that has passed `validate`. `alignment` is the device's `bufferOffsetAlignment()`, above 0. A breach is
  `InvalidArgument` naming the binding.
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
- A texture's `width`, `height`, `depth` and `layers` are each at least 1. `width` and `height` are at most
  `kMaxTextureSize`, or `kMaxTextureSize3D` for a `Texture3D`, whose `depth` has that limit too; `layers` is at
  most `kMaxTextureLayers`; and `textureBytes` is at most `kMaxTextureBytes`; because every Vulkan 1.1 device
  supports those.
- `height` is 1 for the 1D dimensions, `depth` is 1 for all but `Texture3D`, and `layers` is 1 for `Texture1D`,
  `Texture2D` and `Texture3D`, 6 for `TextureCube`, and a multiple of 6 for `TextureCubeArray`. A cube's
  `width` and `height` are equal.
- A texture whose `dimension` is not a `TextureDimension` is `InvalidArgument` naming `dimension`.
- In a layout, binding numbers are unique.
- A layout binding's `count` is at least 1, and is 1 for a `UniformBuffer`; the error names the binding.
- A layout binding other than a `SampledTexture` has the default `dimension`; the error names the binding.
- `pushConstantSize` is a multiple of 4 and at most 128, because 128 bytes is the size every
  Vulkan device supports.
- Across a pipeline's three layouts together, counting every element of an array, there are at most 12
  `UniformBuffer`, 16 `Sampler` and 4 `StorageBuffer`, and at most 16 `SampledTexture` and `TexelBuffer`
  together, because those are Vulkan 1.1's guaranteed per-stage limits and every binding is visible to both
  stages. A breach returns `InvalidArgument` naming the kind. A single layout stays within the same counts.
- A bind group has exactly one entry for each element of each layout binding and no other entry, and each
  entry's resource is of the binding's kind: a `BufferHandle` or a `BufferRange` for `UniformBuffer` and
  `StorageBuffer`, a `TexelBuffer` for `TexelBuffer`, a `TextureHandle` for `SampledTexture`, a
  `SamplerHandle` for `Sampler`. The error names the binding, and the element when its `count` is above 1.
- A `BufferRange` in a bind group has a `size` above 0; the error names its binding.
- A `TexelBuffer`'s `format` is a `TexelFormat`, and its range has a `size` that is above 0, a multiple of
  its format's `texelSize`, and at most `kMaxTexels` texels.
- An entry whose handle is null or stale is refused, and the message names the handle's type (`BufferHandle`,
  `TextureHandle` or `SamplerHandle`). A `found` holding the description of another kind of resource than the
  entry's handle names is refused the same way.
- A buffer entry's range is its `BufferRange`, its texel buffer's range, or, for a `BufferHandle`, the whole buffer. The
  buffer's `usage` has the flag of the binding's kind (`Uniform`, `Storage` or `Texel`), the range's offset is a multiple
  of `alignment`, the range ends within the buffer, where overflow counts as past the end, and a `StorageBuffer`'s range
  is at most `kMaxStorageRange`.
- A texture entry's texture has the `dimension` of its layout binding; the message names both dimensions.
- A `DepthState` with `write` set and `test` unset is `InvalidArgument`, because depth is
  written only by fragments that pass the test.
- A `DepthTarget`'s `clearDepth` is finite and from 0 to 1.

**Acceptance:**
- A pipeline description with a `VertexBinding` of binding 16 is `InvalidArgument` naming
  `bindings`.
- `rotateSize({640, 480}, Rotate270)` is 480 × 640; with `Rotate180` it is 640 × 480.
- A pipeline description whose fragment entry has two constants of id 1 is `InvalidArgument` naming
  `fragment.constants`; the same id in the vertex and in the fragment entry is valid.
- A pipeline with 5 `StorageBuffer` elements across its layouts, one with a `SampledTexture` array of 10 and a
  `TexelBuffer` array of 7, and a layout with a `UniformBuffer` of count 2 or a `Sampler` of count 0, are each
  `InvalidArgument`; 4 storage buffers with 9 textures and 7 texel buffers are valid.
- With layout `{0: SampledTexture × 2}`, a group with entries for elements 0 and 1 is valid; one with only
  element 0, one with element 0 twice, and one with elements 0, 1 and 2 are each `InvalidArgument` naming
  binding 0.
- An `R32G32B32A32Float` texel buffer of 24 bytes, and one of 65537 texels, are `InvalidArgument` naming the
  binding; one of 65536 texels is valid.
- These are valid: `Texture1D` 64 × 1; `Texture2DArray` 8 × 8 of 256 layers; `Texture3D` 256 × 256 × 256;
  `TextureCube` 16 × 16 of 6 layers; `TextureCubeArray` 16 × 16 of 12. These are `InvalidArgument` naming the
  field: `Texture1D` of height 2 (`height`); `Texture2D` of 2 layers (`layers`); `Texture3D` of width 257
  (`width`) or depth 257 (`depth`); `TextureCube` 16 × 8 (`height`) or of 5 layers (`layers`);
  `TextureCubeArray` of 8 layers (`layers`); and `Texture2DArray` 4096 × 4096 of 17 layers (`layers`), which is
  above `kMaxTextureBytes`.
- For each of a `BufferHandle`, a `BufferRange`, a `TexelBuffer`, a `TextureHandle` and a `SamplerHandle` at binding 3,
  the entry's `validate` with `std::monostate` is `InvalidArgument` naming binding 3 and the handle's type. A
  `SamplerHandle` with a `SamplerDescription` is valid.
- With alignment 256 and a 1024-byte `Uniform` buffer filling a `UniformBuffer` binding 3, the whole buffer and the
  ranges {256, 16} and {768, 256} (offset, size) are valid; {16, 16}, {768, 257} and {2⁶⁴ − 256, 512} are each
  `InvalidArgument` naming binding 3, and so is {256, 16} of a buffer with only `Vertex` usage.
- A `Storage` buffer of `kMaxStorageRange` bytes bound whole is valid, and one 256 bytes larger is `InvalidArgument`.
- A `Texture2DArray` filling a `Texture2D` binding is `InvalidArgument` naming both dimensions.

## Pending changes

### Render target textures  [ready]

**Blocked by:** [RHI](../rhi.md), [RHI fake device](../../rhi_fake.md), [RHI Vulkan backend](../../rhi_vulkan/rhi_vulkan.md), [RHI Vulkan context](../../rhi_vulkan/context/context.md), [RHI Vulkan backend](../../rhi_vulkan/rhi_vulkan.md) › `Resources in a class of their own`
**Milestone:** [Render to texture](../../../README.md)

**Brief:** A texture can be made as a render target: a 2D texture with its own size, sample count and format that passes will draw to and
shaders sample. Two formats join: `R16G16B16A16Float`, for high dynamic range, and `Depth`, the device's own depth format. This change
makes, clears, samples and destroys such textures; drawing to one is a later change.

**Changes:**
- **Replace** (Scope, Out): "Textures that are rendered to, and mipmaps." with "Mipmaps. Render targets of more than one layer, or other
  than 2D."
- **Replace** (Scope, In): "`formatSize`, `texelSize`, `textureBytes`, `rotateSize` and the description `validate` functions." with
  "`formatSize`, both `texelSize`s, `textureBytes`, `rotateSize` and the description `validate` functions."
- **Replace** (Descriptions, Interface): "`enum class TextureFormat { R8G8B8A8Unorm, R8G8B8A8Srgb }`: 4 bytes per pixel, rows top to bottom,
  tightly packed." with "`enum class TextureFormat { R8G8B8A8Unorm, R8G8B8A8Srgb, R16G16B16A16Float, Depth }` and
  `uint32_t texelSize(TextureFormat)`: 4, 4 and 8 bytes per pixel, rows top to bottom, tightly packed, and 0 for `Depth`, whose pixels are
  never given. `Depth` is the device's `depthFormat()`. A shader reads its depth in the red channel, through a sampler with `Nearest`
  filters, because a device need not filter depth."
- **Replace** (Descriptions, Interface): "uint32_t depth = 1; uint32_t layers = 1; }`: a texture with one mip level, sampled by shaders."
  with "uint32_t depth = 1; uint32_t layers = 1; bool renderTarget = false; uint32_t sampleCount = 1; }`: a texture with one mip level,
  sampled by shaders. A `renderTarget` can also be drawn to, with `sampleCount` samples per pixel; shaders then sample its resolved
  colour."
- **Replace** (Descriptions, Interface): "width × height × depth × layers × 4, the size of its pixels." with "width × height × depth ×
  layers × the format's `texelSize`, the size of its pixels."
- **Add** (Descriptions, Requirements): "- A `renderTarget` texture is a `Texture2D`; the error names `renderTarget`. A `Depth` texture is a
  `renderTarget`; the error names `format`. `sampleCount` is 1, 2, 4 or 8, and 1 without `renderTarget`; the error names `sampleCount`."
- **Replace** (Descriptions, Requirements): "A texture entry's texture has the `dimension` of its layout binding; the message names both
  dimensions." with "A texture entry's texture has the `dimension` of its layout binding; the message names both dimensions. It is not a
  `Depth` texture of more than one sample, because depth is not resolved."
- **Add** (Descriptions, Acceptance): "- `textureBytes` of an 8 × 4 `R16G16B16A16Float` texture is 256, and of a `Depth` one 0. These are
  valid: a 4096 × 4096 `R16G16B16A16Float` render target of 4 samples, and a `Depth` render target of 1. These are `InvalidArgument` naming
  the field: a `TextureCube` render target (`renderTarget`), a `Depth` texture that is no render target (`format`), a render target of 3
  samples and an ordinary texture of 4 (`sampleCount`)."
- **Add** (Descriptions, Acceptance): "- An entry naming a `Depth` texture of 4 samples is `InvalidArgument` naming its binding; one of 1
  sample is valid."
- **Replace** (rhi › Device, Interface): "the texture starts as transparent black (every byte 0), ready to be sampled." with "the texture
  starts as transparent black (every byte 0; depth 0 for a `Depth` one), ready to be sampled."
- **Add** (rhi › Device, Interface, after `writeTexture`): "- `std::optional<TextureDescription> textureDescription(TextureHandle) const`: what
  the texture was created from; none for a null or stale handle."
- **Replace** (rhi › Device, Requirements): "or to a null or stale handle, returns `InvalidArgument` and changes nothing." with "or to a null
  or stale handle or a render target, returns `InvalidArgument` and changes nothing."
- **Add** (rhi › Device, Requirements): "- `createTexture` returns `Unsupported` for a render target of a `sampleCount` the device cannot
  draw with. Every device can draw with 1, with 4 and with its own `sampleCount()`."
- **Add** (rhi-fake › FakeDevice, Interface, after `sampleCount()`): "- It can draw to textures of every valid `sampleCount`."
- **Add** (rhi-fake › Acceptance): "- `textureDescription` gives the description a render target was created from, and none once it is
  destroyed. `writeTexture` to it returns `InvalidArgument`."
- **Replace** (rhi › Device, Requirements): "It is the only depth image, used by every frame." with "It is the only depth image the
  device makes for itself, used by every frame."
- **Add** (rhi-vulkan › DeviceResourcePools, Interface): "- `textureDescription(TextureHandle) const`, as `Device`'s."
- **Replace** (rhi-vulkan-context › Constraints): "the physical device supports as an optimal-tiling depth attachment," with "the physical
  device supports, with optimal tiling, both as a depth attachment and for sampling,".
- **Replace** (rhi-vulkan › Constraints): "both are mandatory sampled formats, so no format check is made." with "`R16G16B16A16Float` is
  `VK_FORMAT_R16G16B16A16_SFLOAT`, and `Depth` is the context's depth format. The three colour formats are mandatory for sampling, drawing to
  and blending, so no format check is made."
- **Add** (rhi-vulkan › Constraints, after the item on textures): "- A render target's image has `COLOR_ATTACHMENT` or
  `DEPTH_STENCIL_ATTACHMENT` usage besides. With more than one sample, a colour one also owns a multisampled image of the same format and
  extent, which is drawn to and resolved into the sampled one. A `Depth` one is a single image of that sample count, without `SAMPLED`
  usage. `createTexture` clears both images. Between frames a multisampled image is in its attachment layout, and every other image in
  `SHADER_READ_ONLY_OPTIMAL`."
- **Add** (rhi-vulkan › VulkanDevice, Requirements): "- `createTexture` returns `Unsupported` for a `sampleCount` not in both
  `framebufferColorSampleCounts` and `framebufferDepthSampleCounts`."
- **Add** (rhi-vulkan › Acceptance, smoke test): "- Creating and destroying a render target of each format, with 1 and with 4 samples, sends
  no `Warning` or `Error` message to the sink."
- **Add** (rhi-vulkan › Acceptance, reading the image back): "- A 1 × 1 `R16G16B16A16Float` texture written with (4, 2, 1, 1), drawn by a
  shader that samples it and multiplies by 0.25, gives (1, 0.5, 0.25, 0.25) within 2 of 255. Drawn by the same shader, a colour render
  target just created gives (0, 0, 0, 0), with 1 and with 4 samples. No `Warning` or `Error` message is sent."

**Read first:** `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp`, `ngen_rhi/include/ngen/rhi/device.h`,
`ngen_rhi_vulkan/source/texture.{h,cpp}`, `ngen_rhi_vulkan/source/vulkan_context.cpp` (its depth formats),
`ngen_rhi_vulkan/source/device_selection.{h,cpp}`, `ngen_rhi_vulkan/tests/texture_dimension_tests.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_rhi/include/ngen/rhi/device.h`, `fake_device.h`, `ngen_rhi/source/fake_device.cpp` | modify | code |
| `ngen_rhi_vulkan/source/texture.h`, `texture.cpp`, `device_resource_pools.h`, `device_resource_pools.cpp` | modify | code |
| `ngen_rhi_vulkan/source/device_impl.h`, `device_impl.cpp`, `vulkan_device.cpp`, `vulkan_context.cpp` | modify | code |
| `ngen_rhi_vulkan/include/ngen/rhi/vulkan/vulkan_device.h` | modify | code |
| `ngen_rhi_vulkan/tests/shaders/` (a scaling shader), `ngen_rhi_vulkan/tests/CMakeLists.txt` | create, modify | code, config |
| `ngen_renderer/tests/forwarding_device.h` | modify | code |

**Fixed:** the names and defaults above. The new fields go last in `TextureDescription`, so existing initialisers keep their meaning.
**Free:** private helpers, and how the uploader is told which images to clear.
**Guardrails:**
- A clear of a multisampled image ends in its attachment layout, never in `SHADER_READ_ONLY_OPTIMAL`, which its usage does not allow.
- A depth image is cleared with `vkCmdClearDepthStencilImage`, and its barriers and view use the depth aspect.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a test · CLAUDE.md's checks pass for the machine
  in use, existing tests each checking what they checked.
- *Human check:* run `example_materials`, and see that it looks as before and prints nothing. Drawing to these textures is proven by
  `Rendering to textures`.

**Delegation:** Sonnet implementer, full review: a public interface and both devices.

### Pipelines for each target they draw to  [ready]

**Blocked by:** [RHI descriptions](descriptions.md) › `Render target textures`, [RHI](../rhi.md), [RHI binding state](../binding_state/binding_state.md), [RHI command state](../../rhi_command_state.md), [RHI Vulkan backend](../../rhi_vulkan/rhi_vulkan.md), [RHI Vulkan rendering](../../rhi_vulkan/rendering/rendering.md), [RHI Vulkan swap chain](../../rhi_vulkan/swap_chain/swap_chain.md)
**Milestone:** [Render to texture](../../../README.md)

**Brief:** A pipeline description lists the targets the pipeline draws to: the swap chain, by default, and textures by their format and
sample count. `createPipeline` makes a variant for each, so none is made while drawing, and a pipeline bound in a pass it was not made for
is refused. The render pass cache serves any sample count. Every pass still draws to the swap chain.

**Changes:**
- **Add** (Descriptions, Interface, before `GraphicsPipelineDescription`): "- `struct SwapChainTarget {}`,
  `struct TextureTarget { TextureFormat format; uint32_t sampleCount = 1; }` and
  `using PipelineTarget = std::variant<SwapChainTarget, TextureTarget>`, each comparable with `==`: what a pipeline draws to: the swap chain,
  whatever its format and sample count, or any render target texture of a format and sample count."
- **Replace** (Descriptions, Interface): "uint32_t pushConstantSize = 0; DepthState depth; }`: the pipeline renders to the swap chain's colour
  format; viewport and scissor are set while recording." with
  "uint32_t pushConstantSize = 0; DepthState depth; std::vector<PipelineTarget> targets = {SwapChainTarget{}}; }`: the pipeline draws to each
  of its `targets`; viewport and scissor are set while recording."
- **Add** (Descriptions, Requirements): "- A pipeline has at least one target, each listed once. A `TextureTarget`'s `format` is not `Depth`
  and its `sampleCount` is 1, 2, 4 or 8. The error names `targets`."
- **Add** (Descriptions, Acceptance): "- A pipeline description with no `targets`, with `SwapChainTarget` twice, with a `TextureTarget` of
  `Depth`, and with one of 3 samples are each `InvalidArgument` naming `targets`; `R16G16B16A16Float` with 1 sample and with 4 beside
  `SwapChainTarget` is valid."
- **Add** (rhi › Device, Requirements): "- `createPipeline` returns `Unsupported` for a `TextureTarget` whose `sampleCount` `createTexture`
  refuses as such."
- **Replace** (rhi › CommandList, Requirements): "including a `bindPipeline` whose depth use does not match the pass's," with "including a
  `bindPipeline` of a pipeline not made for the pass's target, or whose depth use does not match the pass's,".
- **Replace** (rhi-binding-state › Binding state, Interface): "`void beginPass(bool hasDepth)`: no pipeline is bound in the pass, and no
  group, push constants or index buffer are set; the frame's pipeline and vertex buffers stay bound. `hasDepth` says whether the pass has
  depth." with "`void beginPass(const PassTarget&)`: no pipeline is bound in the pass, and no group, push constants or index buffer are set;
  the frame's pipeline and vertex buffers stay bound. `struct PassTarget { PipelineTarget color; bool hasDepth = false; }` says what the pass
  draws to and whether it has depth."
- **Replace** (rhi-binding-state › Binding state, Requirements): "`bindPipeline` fails when the pipeline uses depth and the pass has none, or
  the pass has depth and the pipeline does not use it; the message says which." with "`bindPipeline` fails when the pass's target is not one
  of the pipeline's `targets` (the message names the target), then when the pipeline uses depth and the pass has none, or the pass has depth
  and the pipeline does not use it; the message says which."
- **Replace** (rhi-binding-state › Binding state, Requirements): "and `draw` checks its depth use" with "and `draw` checks its targets and
  depth use".
- **Replace** (rhi-binding-state › Binding state, Requirements): "while the bound pipeline's depth use does not match the pass's, which a
  pipeline bound in an earlier pass can cause," with "while the bound pipeline has no target that is the pass's, or its depth use does not
  match the pass's, which a pipeline bound in an earlier pass can cause,".
- **Replace** (rhi-binding-state › Binding state, Requirements): "when the pass's depth use matches the refused pipeline's," with "when the
  pass's target and depth use match the refused pipeline's,".
- **Add** (rhi-binding-state › Binding state, Acceptance): "- In a pass drawing to `TextureTarget{R16G16B16A16Float, 1}`, `bindPipeline` of a
  pipeline with the default `targets`, and of one made for that format with 4 samples, each fail naming the target; one listing the
  pass's target beside `SwapChainTarget` is bound, there and in a swap chain pass."
- **Replace** (rhi-command-state › Command state, Interface): "`struct PassBegin { std::optional<Barrier> color; std::optional<Barrier> depth; }`: the
  transitions a pass makes for itself, colour first." with
  "`struct PassBegin { PassTarget target; std::optional<Barrier> color; std::optional<Barrier> depth; }`: what a pass draws to, and the
  transitions it makes for itself, colour first."
- **Replace** (rhi-command-state › Command state, Interface): "`void beginRendering(const PassBegin&, bool hasDepth)`: makes them, opens the pass
  and calls `bindings().beginPass(hasDepth)`." with "`void beginRendering(const PassBegin&)`: makes them, opens the pass and calls
  `bindings().beginPass` with its `target`."
- **Replace** (rhi-vulkan-rendering › Goal): "pipelines that keep a variant per colour format they are used with, so a pipeline handle
  survives a swap chain whose format changes," with "pipelines that keep a variant per colour format and sample count they draw with, so
  one handle serves several targets and survives a swap chain whose format changes,".
- **Replace** (rhi-vulkan-rendering › RenderPassCache, Interface): "`RenderPassCache(VkDevice, VkFormat depthFormat, uint32_t sampleCount)`,
  and `sampleCount()`: the samples of every pass it makes." with "`RenderPassCache(VkDevice, VkFormat depthFormat)`.
  `struct AttachmentKind { VkFormat format; uint32_t sampleCount; }`, comparable with `==`, is a pass's colour format and the samples of its
  attachments."
- **Replace** (rhi-vulkan-rendering › RenderPassCache, Interface): "`get(colourFormat, LoadOp, StoreOp," with
  "`get(AttachmentKind, LoadOp, StoreOp,", and "`compatible(colourFormat, withDepth)" with "`compatible(AttachmentKind, withDepth)".
- **Replace** (rhi-vulkan-rendering › RenderPassCache, Requirements): "per distinct (colour format, colour `LoadOp`," with "per distinct
  (`AttachmentKind`, colour `LoadOp`,", and "Every pass of a colour format and depth use" with "Every pass of an `AttachmentKind` and depth
  use".
- **Replace** (rhi-vulkan-rendering › Pipeline): "its layout and one `VkPipeline` per colour format it has been used with," with "its layout
  and one `VkPipeline` per `AttachmentKind` it draws with,".
- **Replace** (rhi-vulkan-rendering › Pipeline, Interface): "VkPipelineCache, initialFormat) → std::expected<Pipeline, ngen::Error>`: makes the
  layout and the variant for `initialFormat`." with
  "VkPipelineCache, std::span<const AttachmentKind> kinds) → std::expected<Pipeline, ngen::Error>`: makes the layout and a variant for each of
  `kinds`."
- **Replace** (rhi-vulkan-rendering › Pipeline, Interface): "`variant(RenderPassCache&, VkFormat) → std::expected<VkPipeline, ngen::Error>`: the
  variant for the colour format," with "`variant(RenderPassCache&, AttachmentKind) → std::expected<VkPipeline, ngen::Error>`: the variant for
  it,", and "`hasVariant(VkFormat) → bool`: whether the pipeline has a variant for the colour format." with
  "`hasVariant(AttachmentKind) → bool`: whether the pipeline has a variant for it."
- **Replace** (rhi-vulkan-rendering › Pipeline, Requirements): "against the cache's compatible pass of its format," with "against the cache's
  compatible pass of its `AttachmentKind`,", and "so it works with every cached pass of that format and depth use." with "so it works with
  every cached pass of that kind and depth use."
- **Replace** (rhi-vulkan-rendering › Pipeline, Requirements): "Each variant has the cache's sample count. `alphaToCoverage` enables" with
  "Each variant has its `AttachmentKind`'s sample count. `alphaToCoverage` enables".
- **Replace** (rhi-vulkan-rendering › Pipeline, Acceptance): "A pipeline created for `B8G8R8A8_UNORM` has a variant for it and none for
  `R8G8B8A8_UNORM`; after `variant` of the second format it has both." with "A pipeline created for `B8G8R8A8_UNORM` and
  `R16G16B16A16_SFLOAT`, each with 1 sample, has a variant for both and none for `R8G8B8A8_UNORM` or for `R16G16B16A16_SFLOAT` with 4; after
  `variant` of either it has that one too."
- **Replace** (rhi-vulkan › Constraints): "`createPipeline` creates the variant for the swap chain's current format, or for `B8G8R8A8_UNORM`
  when there is no swap chain; after a recreation changes the format, binding a pipeline creates the new format's variant if it has none,
  and its handle stays valid." with "`createPipeline` creates a variant for each of the description's `targets`. `SwapChainTarget`'s has the
  swap chain's current format, or `B8G8R8A8_UNORM` when there is no swap chain, and the device's sample count; a `TextureTarget`'s has its
  own. After a recreation changes the swap chain's format, binding a pipeline with a `SwapChainTarget` in a pass that draws to the swap chain
  creates the new format's variant if it has none, and its handle stays valid."
- **Replace** (rhi-vulkan › Constraints): "A pass uses the cached render pass for the swap chain's format and its ops." with "A pass uses the
  cached render pass for its target's format and sample count and its ops."
- **Add** (rhi-vulkan › Acceptance, smoke test): "- A pipeline whose `targets` are the swap chain and `R16G16B16A16Float` with 1 and with 4
  samples is created and destroyed with no `Warning` or `Error` message to the sink."
- **Replace** (rhi-vulkan-swap-chain › SwapChain, Requirements): "made against the render pass cache's compatible passes," with "made against
  the render pass cache's compatible passes for its format and the context's sample count,".

**Read first:** `ngen_rhi/source/binding_state.cpp`, `ngen_rhi/source/command_state.cpp`, `ngen_rhi_vulkan/source/pipeline.{h,cpp}`,
`ngen_rhi_vulkan/source/render_pass_cache.{h,cpp}`, `ngen_rhi_vulkan/source/command_list.cpp` (`beginRendering`, `bindPipeline`),
`ngen_rhi_vulkan/tests/pipeline_state_tests.cpp`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_rhi/include/ngen/rhi/binding_state.h`, `command_state.h` | modify | code |
| `ngen_rhi/source/binding_state.cpp`, `command_state.cpp`, `fake_device.cpp` | modify | code |
| `ngen_rhi_vulkan/source/pipeline.h`, `pipeline.cpp`, `render_pass_cache.h`, `render_pass_cache.cpp` | modify | code |
| `ngen_rhi_vulkan/source/swap_chain.cpp`, `command_list.cpp`, `device_impl.cpp`, `device_resource_pools.cpp` | modify | code |
| `ngen_rhi_vulkan/tests/offscreen_test.h` | modify | code |

**Fixed:** the public names above. `targets` goes last in `GraphicsPipelineDescription`, so existing descriptions draw to the swap chain as
they do.
**Free:** how a refused target is worded, beyond naming it.
**Guardrails:**
- `bindPipeline` in the Vulkan command list makes a missing variant only when the pass's target is one of the pipeline's `targets`, so a
  refused bind makes no pipeline.
- The `Warning` for a variant made while recording stays only for the swap chain's changed format, the one case left that makes one.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in *Changes* is covered by a test · CLAUDE.md's checks pass for the machine
  in use, existing tests each checking what they checked.
- *Human check:* run `example_mesh`, `example_materials` and `example_instances` (4 samples per pixel), and see that they look as before and
  print nothing.

**Delegation:** deep implementer, full review: shared binding rules, and the format and sample count of every render pass and pipeline.

### Rendering to textures  (in [RHI](../rhi.md))
