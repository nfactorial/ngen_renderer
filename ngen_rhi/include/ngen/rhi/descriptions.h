// Spec: rhi-descriptions, rhi-barriers. Behaviour changes go through them.
#pragma once

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace ngen::rhi
{
    // A flag set: any non-empty combination is allowed.
    enum class BufferUsage : uint32_t
    {
        Vertex = 1,
        Uniform = 2,
        Index = 4,
        Storage = 8,
        Texel = 16,
    };

    constexpr BufferUsage operator|(const BufferUsage a, const BufferUsage b)
    {
        return static_cast<BufferUsage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
    }

    constexpr BufferUsage operator&(const BufferUsage a, const BufferUsage b)
    {
        return static_cast<BufferUsage>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
    }

    // Buffers are host-visible in this milestone.
    struct BufferDescription
    {
        uint64_t size;
        BufferUsage usage;
    };

    // The size of one index in an index buffer: 2 and 4 bytes.
    enum class IndexType
    {
        Uint16,
        Uint32,
    };

    enum class ShaderStage
    {
        Vertex,
        Fragment,
    };

    // Bytecode in the format the backend consumes (SPIR-V for Vulkan); createShader copies the span.
    struct ShaderDescription
    {
        std::span<const std::byte> bytecode;
    };

    // Vertex attribute formats.
    enum class Format
    {
        R32G32Float,
        R32G32B32Float,
        R32G32B32A32Float,
    };

    // The bytes an attribute of the format takes in a vertex.
    [[nodiscard]] uint32_t formatSize(Format format);

    struct VertexAttribute
    {
        uint32_t location;
        uint32_t binding;
        Format format;
        uint32_t offset;
    };

    // The vertex binding numbers a pipeline and bindVertexBuffer may use: 16 is the maxVertexInputBindings every
    // Vulkan device supports.
    constexpr uint32_t kMaxVertexBindings = 16;

    struct VertexBinding
    {
        uint32_t binding;
        uint32_t stride;
        bool perInstance = false;
    };

    // A value for the shader's specialization constant `id`, as its 32 bits: an unsigned integer as it is, a float
    // through std::bit_cast, a boolean as 0 or 1.
    struct ShaderConstant
    {
        uint32_t id;
        uint32_t value;

        friend bool operator==(const ShaderConstant &, const ShaderConstant &) = default;
    };

    // A constant the shader declares and `constants` leaves out keeps the shader's default; one the shader does not
    // declare is ignored. Ids are unique.
    struct ShaderEntry
    {
        ShaderHandle shader;
        std::string entryPoint;
        std::vector<ShaderConstant> constants = {};
    };

    enum class Topology
    {
        TriangleList,
        TriangleStrip,
        LineList,
    };

    enum class CullMode
    {
        None,
        Front,
        Back,
    };

    enum class FrontFace
    {
        Clockwise,
        CounterClockwise,
    };

    enum class PolygonMode
    {
        Fill,
        Line,
    };

    // Opaque writes the fragment's colour as it is. Alpha is straight alpha blending: colour is
    // src.rgb * src.a + dst.rgb * (1 - src.a). Premultiplied colour is src.rgb + dst.rgb * (1 - src.a). Both give
    // alpha src.a + dst.a * (1 - src.a). Additive colour is src.rgb + dst.rgb and Multiply colour is
    // src.rgb * dst.rgb; both leave the target's alpha as it is.
    enum class BlendMode
    {
        Opaque,
        Alpha,
        Premultiplied,
        Additive,
        Multiply,
    };

    // The three bind group slots, ordered by how often their groups change. A slot's value indexes
    // GraphicsPipelineDescription::groups.
    enum class BindingSlot : uint32_t
    {
        Frame = 0,
        Pass = 1,
        Material = 2,
    };

    constexpr uint32_t kBindingSlotCount = 3;

    // Shaders only read a StorageBuffer (Slang's StructuredBuffer and ByteAddressBuffer) and a TexelBuffer (its
    // Buffer), whose elements are converted from the format they are bound with.
    enum class BindingKind
    {
        UniformBuffer,
        SampledTexture,
        Sampler,
        StorageBuffer,
        TexelBuffer,
    };

    // A texture's shape, named as Slang names the types that read it.
    enum class TextureDimension
    {
        Texture1D,
        Texture1DArray,
        Texture2D,
        Texture2DArray,
        Texture3D,
        TextureCube,
        TextureCubeArray,
    };

    // One resource a shader reads through a bind group. Every binding is visible to the vertex and fragment stages.
    struct LayoutBinding
    {
        uint32_t binding;
        BindingKind kind;
        // The number of elements of an array of the kind, 1 for a binding that is not an array. At least 1, and 1
        // for a UniformBuffer.
        uint32_t count = 1;
        // A SampledTexture's dimension; it stays at its default for every other kind.
        TextureDimension dimension = TextureDimension::Texture2D;

        friend bool operator==(const LayoutBinding &, const LayoutBinding &) = default;
    };

    // The resources one slot's bind group holds. Binding numbers are unique.
    struct BindGroupLayout
    {
        std::vector<LayoutBinding> bindings;

        friend bool operator==(const BindGroupLayout &, const BindGroupLayout &) = default;
    };

    // The device's depth format, of the swap chain's depth image and of Depth textures: depth only, with no stencil. The
    // backend chooses it.
    enum class DepthFormat
    {
        D32Float,
        X8D24Unorm,
        D16Unorm,
    };

    enum class CompareOp
    {
        Less,
        LessOrEqual,
        Greater,
        GreaterOrEqual,
        Always,
    };

    // The RHI's depth convention is reversed-Z: nearer fragments have greater depth, so the defaults are Greater
    // and a clear of 0. A pipeline uses depth when `test` is set; `write` without `test` is invalid, because depth
    // is written only by fragments that pass the test.
    struct DepthState
    {
        bool test = false;
        bool write = false;
        CompareOp compare = CompareOp::Greater;

        friend bool operator==(const DepthState &, const DepthState &) = default;
    };

    // Rows top to bottom, tightly packed. Depth is the device's depthFormat(): a shader reads its depth in the red
    // channel, through a sampler with Nearest filters, because a device need not filter depth.
    enum class TextureFormat
    {
        R8G8B8A8Unorm,
        R8G8B8A8Srgb,
        R16G16B16A16Float,
        Depth,
    };

    // Whether samples is a number of samples per pixel that can be asked for: 1, 2, 4 or 8. Whether a device can draw
    // with it is the device's to say.
    [[nodiscard]] bool isSampleCount(uint32_t samples);

    // The swap chain, whatever its format and sample count.
    struct SwapChainTarget
    {
        friend bool operator==(const SwapChainTarget &, const SwapChainTarget &) = default;
    };

    // Any render target texture of the format and sample count.
    struct TextureTarget
    {
        TextureFormat format;
        uint32_t sampleCount = 1;

        friend bool operator==(const TextureTarget &, const TextureTarget &) = default;
    };

    // What a pipeline draws to.
    using PipelineTarget = std::variant<SwapChainTarget, TextureTarget>;

    // The pipeline draws to each of its targets, and when its depth state tests, to the pass's depth image; viewport
    // and scissor are set while recording.
    struct GraphicsPipelineDescription
    {
        ShaderEntry vertex;
        ShaderEntry fragment;
        std::vector<VertexBinding> bindings;
        std::vector<VertexAttribute> attributes;
        Topology topology = Topology::TriangleList;
        CullMode cull = CullMode::Back;
        FrontFace frontFace = FrontFace::Clockwise;
        PolygonMode polygonMode = PolygonMode::Fill;
        BlendMode blend = BlendMode::Opaque;
        // The fragment's alpha is the share of the pixel's samples it covers. No effect where the target has one
        // sample per pixel.
        bool alphaToCoverage = false;
        // Indexed by BindingSlot; a slot the pipeline does not use keeps an empty layout. Across the three layouts,
        // counting every element of an array, there are at most 12 UniformBuffer, 16 Sampler and 4 StorageBuffer,
        // and at most 16 SampledTexture and TexelBuffer together.
        std::array<BindGroupLayout, kBindingSlotCount> groups;
        // Bytes of push constants, visible to the vertex and fragment stages: a multiple of 4, at most 128.
        uint32_t pushConstantSize = 0;
        DepthState depth;
        // What the pipeline draws to: at least one target, each listed once. A TextureTarget's format is not Depth, and
        // its sampleCount is 1, 2, 4 or 8. A pass drawing to anything else refuses the pipeline.
        std::vector<PipelineTarget> targets = {SwapChainTarget{}};
    };

    // The bytes a pixel of the format takes: 4, 4 and 8; 0 for Depth, whose pixels are never given, and for a value
    // outside the enum.
    [[nodiscard]] uint32_t texelSize(TextureFormat format);

    // A texture with one mip level, sampled by shaders. A renderTarget can also be drawn to, with sampleCount samples
    // per pixel; shaders then sample its resolved colour. A renderTarget is a Texture2D, a Depth texture is a
    // renderTarget, and sampleCount is 1, 2, 4 or 8, and 1 without renderTarget. width, height, depth and layers are
    // each at least 1. width and height are at most kMaxTextureSize, or kMaxTextureSize3D for a Texture3D, whose depth
    // has that limit too; layers is at most kMaxTextureLayers and textureBytes at most kMaxTextureBytes. height is 1
    // for the 1D dimensions, depth is 1 for all but Texture3D, and layers is 1 for Texture1D, Texture2D and Texture3D,
    // 6 for TextureCube and a multiple of 6 for TextureCubeArray. A cube's width and height are equal; its faces are
    // layers, in the order +X, -X, +Y, -Y, +Z, -Z.
    struct TextureDescription
    {
        uint32_t width;
        uint32_t height;
        TextureFormat format = TextureFormat::R8G8B8A8Unorm;
        TextureDimension dimension = TextureDimension::Texture2D;
        uint32_t depth = 1;
        uint32_t layers = 1;
        bool renderTarget = false;
        uint32_t sampleCount = 1;
    };

    // width x height x depth x layers x the format's texelSize: the size of a texture's pixels, which are given layer by
    // layer, in each depth slice by slice, and in each row by row.
    [[nodiscard]] uint64_t textureBytes(const TextureDescription &description);

    // The limits every Vulkan 1.1 device supports: a texture's width and height, a 3D texture's width, height and
    // depth, a texture's layers and the bytes of its pixels.
    constexpr uint32_t kMaxTextureSize = 4096;
    constexpr uint32_t kMaxTextureSize3D = 256;
    constexpr uint32_t kMaxTextureLayers = 256;
    constexpr uint64_t kMaxTextureBytes = 1073741824;

    enum class Filter
    {
        Nearest,
        Linear,
    };

    enum class AddressMode
    {
        ClampToEdge,
        Repeat,
    };

    struct SamplerDescription
    {
        Filter minFilter = Filter::Linear;
        Filter magFilter = Filter::Linear;
        AddressMode addressU = AddressMode::ClampToEdge;
        AddressMode addressV = AddressMode::ClampToEdge;
        AddressMode addressW = AddressMode::ClampToEdge; // for a 3D texture's depth
    };

    // `size` bytes of a buffer from `offset`.
    struct BufferRange
    {
        BufferHandle buffer;
        uint64_t offset = 0;
        uint64_t size = 0;

        friend bool operator==(const BufferRange &, const BufferRange &) = default;
    };

    // The formats a texel buffer is read in; every Vulkan device can read each of them from a buffer.
    enum class TexelFormat
    {
        R8G8B8A8Unorm,
        R16G16B16A16Float,
        R32Uint,
        R32Float,
        R32G32B32A32Float,
    };

    // The bytes a texel of the format takes: 4, 8, 4, 4 and 16; 0 for a value outside the enum.
    [[nodiscard]] uint32_t texelSize(TexelFormat format);

    // A range of a buffer read as texels of one format. Its range's size is above 0, a multiple of the format's
    // texelSize and at most kMaxTexels texels.
    struct TexelBuffer
    {
        BufferRange range;
        TexelFormat format = TexelFormat::R32G32B32A32Float;

        friend bool operator==(const TexelBuffer &, const TexelBuffer &) = default;
    };

    // The most bytes a StorageBuffer element and the most texels a TexelBuffer element cover: the sizes every Vulkan
    // device supports.
    constexpr uint64_t kMaxStorageRange = 134217728;
    constexpr uint32_t kMaxTexels = 65536;

    // What a bind group entry binds; a BufferHandle is the whole buffer.
    using BoundResource = std::variant<BufferHandle, BufferRange, TexelBuffer, TextureHandle, SamplerHandle>;

    // One element of one binding of a bind group: a BufferHandle or a BufferRange for a UniformBuffer or
    // StorageBuffer binding, a TexelBuffer for TexelBuffer, a TextureHandle for SampledTexture, a SamplerHandle for
    // Sampler.
    struct BindGroupEntry
    {
        uint32_t binding;
        BoundResource resource;
        uint32_t element = 0; // the index in the binding's array
    };

    // An immutable set of resources matching one slot's layout: exactly one entry for each element of each layout
    // binding.
    struct BindGroupDescription
    {
        BindGroupLayout layout;
        std::vector<BindGroupEntry> entries;
    };

    // What a device found for the handle a bind group entry names (a range's or a texel buffer's being its buffer):
    // the resource's description, or std::monostate when the handle is null or stale.
    using BoundDescription = std::variant<std::monostate, BufferDescription, TextureDescription, SamplerDescription>;

    enum class LoadOp
    {
        Load,
        Clear,
        DontCare,
    };

    enum class StoreOp
    {
        Store,
        DontCare,
    };

    // The colour image a pass renders to.
    struct ColorTarget
    {
        LoadOp load = LoadOp::Clear;
        StoreOp store = StoreOp::Store;
        std::array<float, 4> clearColor = {0, 0, 0, 1};
        TextureHandle texture = {}; // the render target drawn to; null for the swap chain image

        friend bool operator==(const ColorTarget &, const ColorTarget &) = default;
    };

    // The depth image a pass renders to. clearDepth is finite and from 0 to 1.
    struct DepthTarget
    {
        LoadOp load = LoadOp::Clear;
        StoreOp store = StoreOp::DontCare;
        float clearDepth = 0;
        TextureHandle texture = {}; // the Depth render target drawn to; null for the swap chain's depth image

        friend bool operator==(const DepthTarget &, const DepthTarget &) = default;
    };

    // How a resource is used. Undefined means its contents may be discarded.
    enum class ResourceState
    {
        Undefined,
        ColorAttachment,
        DepthAttachment,
        ShaderRead,
        Present,
    };

    // The clockwise rotation, as the viewer sees it, that content must be drawn with so that it appears upright
    // once presented on a swap chain whose images are in the display's native orientation.
    enum class SurfaceTransform
    {
        Identity,
        Rotate90,
        Rotate180,
        Rotate270,
    };

    // The size with width and height exchanged for Rotate90 and Rotate270, else unchanged. Converts between window
    // orientation and native orientation; it is its own inverse.
    [[nodiscard]] ngen::platform::PixelSize rotateSize(ngen::platform::PixelSize size, SurfaceTransform transform);

    // Names this frame's swap chain image, together with the multisampled image passes render to when the device's
    // sample count is above 1.
    struct SwapChainImage
    {
        friend bool operator==(const SwapChainImage &, const SwapChainImage &) = default;
    };

    // Names the swap chain's depth image.
    struct SwapChainDepth
    {
        friend bool operator==(const SwapChainDepth &, const SwapChainDepth &) = default;
    };

    // A test-only target, for code that only computes barriers (such as a render graph's compile). Shaders may
    // read it. No device has an image behind it, so a command list rejects a barrier on it.
    struct TestImage
    {
        uint32_t id = 0;

        friend bool operator==(const TestImage &, const TestImage &) = default;
    };

    // What a barrier applies to. A TextureHandle names a render target texture, with its multisampled image when it has
    // one. What is true of every target of a kind is asked of barrierTargetTraits, and how one is spelled of
    // barrierTargetSpelling; any other std::visit has one case per alternative, so a target added later is a compile
    // error wherever it is unhandled.
    using BarrierTarget = std::variant<SwapChainImage, SwapChainDepth, TextureHandle, TestImage>;

    // What holds for a barrier target. A TextureHandle's hold for every render target texture: that a colour one never
    // takes DepthAttachment, nor a Depth one ColorAttachment, is CommandState's to check, as it knows the description.
    struct BarrierTargetTraits
    {
        const char *name = "";       // what a message calls the target
        bool shaderReadable = false; // shaders may read it
        bool deviceImage = false;    // a device has an image behind it
        bool colorRenderable = false;
        bool depthRenderable = false;
        bool presentable = false; // it is presented
    };

    // Allocates nothing.
    [[nodiscard]] BarrierTargetTraits barrierTargetTraits(const BarrierTarget &target);

    // How a target's value is spelled in a message. It builds a string, so it is for when a message needs it.
    [[nodiscard]] std::string barrierTargetSpelling(const BarrierTarget &target);

    // Makes every earlier use of the target in `before` finish before any later use in `after`, and leaves the
    // target in `after`.
    struct Barrier
    {
        BarrierTarget target;
        ResourceState before = ResourceState::Undefined;
        ResourceState after = ResourceState::Undefined;

        friend bool operator==(const Barrier &, const Barrier &) = default;
    };

    // Check the *Descriptions* requirements; each failure is InvalidArgument naming the field. Shared by
    // every Device implementation. Whether a pipeline's shader handles are live is the device's to check.
    [[nodiscard]] std::expected<void, ngen::Error> validate(const BufferDescription &description);
    [[nodiscard]] std::expected<void, ngen::Error> validate(const ShaderDescription &description);
    [[nodiscard]] std::expected<void, ngen::Error> validate(const GraphicsPipelineDescription &description);
    [[nodiscard]] std::expected<void, ngen::Error> validate(const TextureDescription &description);
    // clearDepth is finite and from 0 to 1.
    [[nodiscard]] std::expected<void, ngen::Error> validate(const DepthTarget &target);
    // What takes the resource a bind group's entry names is checked by the entry's validate, below.
    [[nodiscard]] std::expected<void, ngen::Error> validate(const BindGroupDescription &description);
    // An entry against the layout binding it fills and the resource it names, for a device to call for each entry of a
    // description that has passed validate. A null or stale handle, for which `found` is std::monostate, is refused,
    // and the message names the handle's type. A buffer entry binds its BufferRange, its texel buffer's range or, for a
    // BufferHandle, the whole buffer: the buffer's usage has the flag of the binding's kind (Uniform, Storage or
    // Texel), the range's offset is a multiple of alignment (the device's bufferOffsetAlignment(), above 0), the range
    // ends within the buffer, where overflow counts as past the end, and a StorageBuffer's is at most kMaxStorageRange.
    // A texture has the dimension of its layout binding; the message names both. It is not a Depth texture of more than
    // one sample, because depth is not resolved. Each failure is InvalidArgument naming the binding.
    [[nodiscard]] std::expected<void, ngen::Error> validate(const BindGroupEntry &entry, const LayoutBinding &binding,
                                                            const BoundDescription &found, uint32_t alignment);

    // Checks a barrier against its target's tracked state, for every command list to share. In order: a state the
    // target never takes (ColorAttachment, DepthAttachment, ShaderRead or Present where its traits say it is not
    // colour renderable, depth renderable, shader readable or presentable), `after` of Undefined, then `before` not
    // the tracked state. Each failure is InvalidArgument; a wrong `before` names both states. Where barrier may be
    // called (outside a pass) is the command list's to check. A barrier that passes allocates nothing.
    [[nodiscard]] std::expected<void, ngen::Error> validate(const Barrier &barrier, ResourceState trackedState);
} // namespace ngen::rhi
