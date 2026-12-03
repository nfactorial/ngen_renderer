// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/handle.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace ngen::renderer
{
    struct StageId
    {
        uint32_t index;

        friend bool operator==(const StageId &, const StageId &) = default;
    };

    struct VertexBufferBinding
    {
        uint32_t binding;
        rhi::BufferHandle buffer;
        uint64_t offset = 0;
    };

    struct DrawItem
    {
        StageId stage;
        rhi::PipelineHandle pipeline;
        std::vector<VertexBufferBinding> vertexBuffers;
        uint32_t vertexCount;
        uint32_t instanceCount = 1;
        uint32_t firstVertex = 0;
        uint32_t firstInstance = 0;
    };

    // A textured, tinted rectangle. `position` is its top-left corner in window pixels, from the window's top-left,
    // y down; `size` is in pixels; `uv` is (u0, v0, u1, v1), mapped to the top-left and bottom-right corners. The
    // texture's colour is multiplied by `tint`.
    struct Sprite
    {
        StageId stage;
        int32_t layer = 0;
        rhi::TextureHandle texture;
        rhi::SamplerHandle sampler;
        std::array<float, 2> position;
        std::array<float, 2> size;
        std::array<float, 4> uv = {0, 0, 1, 1};
        std::array<float, 4> tint = {1, 1, 1, 1};
    };

    // One frame's request: the draw items and the sprites, each in the order the game added them.
    class RenderList
    {
    public:
        void add(DrawItem item);
        void add(Sprite sprite);
        // Removes the sprites too.
        void clear();
        [[nodiscard]] std::span<const DrawItem> items() const;
        [[nodiscard]] std::span<const Sprite> sprites() const;

    private:
        std::vector<DrawItem> items_;
        std::vector<Sprite> sprites_;
    };
} // namespace ngen::renderer
