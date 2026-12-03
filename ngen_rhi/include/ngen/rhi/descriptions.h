// Spec: rhi. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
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
    // A flag set: Vertex | Uniform is allowed.
    enum class BufferUsage : uint32_t
    {
        Vertex = 1,
        Uniform = 2,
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

    struct VertexAttribute
    {
        uint32_t location;
        uint32_t binding;
        Format format;
        uint32_t offset;
    };

    struct VertexBinding
    {
        uint32_t binding;
        uint32_t stride;
        bool perInstance = false;
    };

    struct ShaderEntry
    {
        ShaderHandle shader;
        std::string entryPoint;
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
    // src.rgb * src.a + dst.rgb * (1 - src.a), alpha is src.a + dst.a * (1 - src.a).
    enum class BlendMode
    {
        Opaque,
        Alpha,
    };

    // The pipeline renders to the swap chain's colour format; viewport and scissor are set while recording.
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
    };

    // 4 bytes per pixel, rows top to bottom, tightly packed.
    enum class TextureFormat
    {
        R8G8B8A8Unorm,
        R8G8B8A8Srgb,
    };

    // A 2D texture with one mip level, sampled by shaders. width and height are each 1 to 4096.
    struct TextureDescription
    {
        uint32_t width;
        uint32_t height;
        TextureFormat format = TextureFormat::R8G8B8A8Unorm;
    };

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
    };

    // The largest texture width or height: the 2D size every Vulkan 1.1 device supports.
    constexpr uint32_t kMaxTextureSize = 4096;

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

    struct ColorTarget
    {
        LoadOp load = LoadOp::Clear;
        StoreOp store = StoreOp::Store;
        std::array<float, 4> clearColor = {0, 0, 0, 1};

        friend bool operator==(const ColorTarget &, const ColorTarget &) = default;
    };

    // How a resource is used. Undefined means its contents may be discarded.
    enum class ResourceState
    {
        Undefined,
        ColorAttachment,
        ShaderRead,
        Present,
    };

    // Names this frame's swap chain image.
    struct SwapChainImage
    {
        friend bool operator==(const SwapChainImage &, const SwapChainImage &) = default;
    };

    // A test-only target, for code that only computes barriers (such as a render graph's compile). Shaders may
    // read it. No device has an image behind it, so a command list rejects a barrier on it.
    struct TestImage
    {
        uint32_t id = 0;

        friend bool operator==(const TestImage &, const TestImage &) = default;
    };

    // What a barrier applies to (textures join it later). Backends std::visit it, so a target added later is a
    // compile error wherever it is unhandled.
    using BarrierTarget = std::variant<SwapChainImage, TestImage>;

    // Makes every earlier use of the target in `before` finish before any later use in `after`, and leaves the
    // target in `after`.
    struct Barrier
    {
        BarrierTarget target;
        ResourceState before;
        ResourceState after;

        friend bool operator==(const Barrier &, const Barrier &) = default;
    };

    // Check the *Descriptions* requirements; each failure is InvalidArgument naming the field. Shared by
    // every Device implementation. Whether a pipeline's shader handles are live is the device's to check.
    [[nodiscard]] std::expected<void, ngen::Error> validate(const BufferDescription &description);
    [[nodiscard]] std::expected<void, ngen::Error> validate(const ShaderDescription &description);
    [[nodiscard]] std::expected<void, ngen::Error> validate(const GraphicsPipelineDescription &description);
    [[nodiscard]] std::expected<void, ngen::Error> validate(const TextureDescription &description);

    // Checks a barrier against its target's tracked state, for every command list to share: `before` must be
    // the tracked state, `after` must not be Undefined, and the swap chain image is never ShaderRead (a TestImage
    // may be). Each failure is InvalidArgument; a wrong `before` names both states. Where barrier may be called
    // (outside a pass) is the command list's to check.
    [[nodiscard]] std::expected<void, ngen::Error> validate(const Barrier &barrier, ResourceState trackedState);
} // namespace ngen::rhi
