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
- Whether a description's handles are live, and anything else only a device knows.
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
  `BindGroupDescription`: checks the requirements below, for every backend to share. Whether a
  bind group's handles are live, a buffer's usage, where a range lies in its buffer, and a texture's
  dimension, are the device's to check.
- `std::expected<void, ngen::Error> validate(const BufferRange& range, const LayoutBinding& binding, BufferUsage usage, uint64_t bufferSize, uint32_t alignment)`:
  the range a bind group entry binds (a texel buffer's, or the whole buffer for a `BufferHandle`) against the
  buffer layout binding it fills and its buffer: `usage` has the flag of the binding's kind (`Uniform`,
  `Storage` or `Texel`), the offset is a multiple of `alignment` (the device's `bufferOffsetAlignment()`,
  above 0), the range ends within the buffer's `bufferSize` bytes, where overflow counts as past the end, and
  a `StorageBuffer`'s is at most `kMaxStorageRange`. A breach is `InvalidArgument` naming the binding. For a
  device to call once it has found the buffer.
- `std::expected<void, ngen::Error> validate(const TextureDescription& texture, const LayoutBinding& binding)`:
  whether a texture bind group entry's texture has the `dimension` of the `SampledTexture` layout binding it
  fills; a mismatch is `InvalidArgument` naming the binding and both dimensions. For a device to call once it
  has found the texture.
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

## Pending changes

### Shared bind group entry check  [ready]

**Blocked by:** none
**Milestone:** [Material instances and parameter storage](../../../README.md)

**Brief:** One check covers everything about a bind group entry that takes the resource it names: whether the handle is
live, the buffer rules and the texture's dimension. A device finds the resource and calls it once for each entry, in
place of each device running the rules in a sequence of its own, so a new rule is added in one place.

**Changes:**
- **Replace** (Scope, Out): "Whether a description's handles are live, and anything else only a device knows." with
  "Finding the resource a handle names, and anything else only a device knows."
- **Replace** (Descriptions, Interface): "Whether a bind group's handles are live, a buffer's usage, where a range lies in
  its buffer, and a texture's dimension, are the device's to check." with "What takes the resource a bind group's entry
  names is checked by the entry's `validate`, below."
- **Replace** (Descriptions, Interface): "- `std::expected<void, ngen::Error> validate(const BufferRange& range, const LayoutBinding& binding, BufferUsage usage, uint64_t bufferSize, uint32_t alignment)`:
  the range a bind group entry binds (a texel buffer's, or the whole buffer for a `BufferHandle`) against the
  buffer layout binding it fills and its buffer: `usage` has the flag of the binding's kind (`Uniform`,
  `Storage` or `Texel`), the offset is a multiple of `alignment` (the device's `bufferOffsetAlignment()`,
  above 0), the range ends within the buffer's `bufferSize` bytes, where overflow counts as past the end, and
  a `StorageBuffer`'s is at most `kMaxStorageRange`. A breach is `InvalidArgument` naming the binding. For a
  device to call once it has found the buffer.
  - `std::expected<void, ngen::Error> validate(const TextureDescription& texture, const LayoutBinding& binding)`:
  whether a texture bind group entry's texture has the `dimension` of the `SampledTexture` layout binding it
  fills; a mismatch is `InvalidArgument` naming the binding and both dimensions. For a device to call once it
  has found the texture." with
  "- `using BoundDescription = std::variant<std::monostate, BufferDescription, TextureDescription, SamplerDescription>`:
  what a device found for the handle a bind group entry names (a range's or a texel buffer's being its buffer): the
  resource's description, or `std::monostate` when the handle is null or stale.
  - `std::expected<void, ngen::Error> validate(const BindGroupEntry& entry, const LayoutBinding& binding, const BoundDescription& found, uint32_t alignment)`:
  an entry against the layout binding it fills and the resource it names, for a device to call for each entry of a
  description that has passed `validate`. `alignment` is the device's `bufferOffsetAlignment()`, above 0. A breach is
  `InvalidArgument` naming the binding." (two items of the list)
- **Add** (Descriptions, Requirements, after the item on a `TexelBuffer`'s `format`):
  "- An entry whose handle is null or stale is refused, and the message names the handle's type (`BufferHandle`,
  `TextureHandle` or `SamplerHandle`).
  - A buffer entry's range is its `BufferRange`, its texel buffer's range, or, for a `BufferHandle`, the whole buffer. The
  buffer's `usage` has the flag of the binding's kind (`Uniform`, `Storage` or `Texel`), the range's offset is a multiple
  of `alignment`, the range ends within the buffer, where overflow counts as past the end, and a `StorageBuffer`'s range
  is at most `kMaxStorageRange`.
  - A texture entry's texture has the `dimension` of its layout binding; the message names both dimensions." (three items
  of the list)
- **Add** (Descriptions, Acceptance):
  "- For each of a `BufferHandle`, a `BufferRange`, a `TexelBuffer`, a `TextureHandle` and a `SamplerHandle` at binding 3,
  the entry's `validate` with `std::monostate` is `InvalidArgument` naming binding 3 and the handle's type. A
  `SamplerHandle` with a `SamplerDescription` is valid.
  - With alignment 256 and a 1024-byte `Uniform` buffer filling a `UniformBuffer` binding 3, the whole buffer and the
  ranges {256, 16} and {768, 256} (offset, size) are valid; {16, 16}, {768, 257} and {2⁶⁴ − 256, 512} are each
  `InvalidArgument` naming binding 3, and so is {256, 16} of a buffer with only `Vertex` usage.
  - A `Storage` buffer of `kMaxStorageRange` bytes bound whole is valid, and one 256 bytes larger is `InvalidArgument`.
  - A `Texture2DArray` filling a `Texture2D` binding is `InvalidArgument` naming both dimensions." (four items of the
  list)

**Read first:** `ngen_rhi/source/descriptions.cpp` (the two `validate` functions replaced), `ngen_rhi/source/fake_device.cpp`
`FakeDevice::createBindGroup`, `ngen_rhi_vulkan/source/device_impl.cpp` from `DeviceImpl::createBindGroup` to its last
`descriptorWrite`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/descriptions.h`, `ngen_rhi/source/descriptions.cpp` | modify | code |
| `ngen_rhi/source/fake_device.cpp` `createBindGroup`, `boundRange` | modify | code |
| `ngen_rhi_vulkan/source/device_impl.{h,cpp}` `createBindGroup`, `descriptorWrite`, `boundBuffer` | modify | code |
| `ngen_rhi_vulkan/source/texture.{h,cpp}` `Sampler` (keeps the description it was made from) | modify | code |
| `ngen_rhi/tests/descriptions_tests.cpp` | modify | code |

**Fixed:** `BoundDescription` and the new `validate`, as above. The two functions it replaces leave `descriptions.h`; what
is left of them is private to `descriptions.cpp`. Every message keeps its text, except `FakeDevice`'s for a null or stale
handle, which becomes the one the Vulkan device gives.
**Free:** how each device turns a handle into a `BoundDescription`, and the private helpers.
**Guardrails:**
- Both devices return the check's error as it is, so an entry refused by both gives equal messages.
- The Vulkan device checks an entry before it makes that entry's descriptor, a texel buffer's view included. Its
  `maxUniformBufferRange` check stays its own, after the shared one, because the limit is the device's.
- `ResourceLiveness` stays as it is: a command list still asks it whether a bound group's resources are live.

**Done when:**
- *Agent-checkable:* every criterion above is covered by a test that needs no device · CLAUDE.md's checks pass for the
  machine in use, and the Android APK builds, existing tests each checking what they checked · `fake_device.cpp` and
  `device_impl.cpp` hold no `null or stale` message about a bind group's entries.
- *Human check:* none: nothing drawn changes, and the tests prove the rest.

**Delegation:** Sonnet implementer, full review: a public interface shared by both backends.
