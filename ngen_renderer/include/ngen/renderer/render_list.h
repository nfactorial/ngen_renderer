// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/renderer/lighting.h>
#include <ngen/renderer/material.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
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

    // A 4 x 4 matrix of 16 floats, column-major: the element in row r, column c is at index c * 4 + r, and a point is
    // a column vector transformed as M * p. The renderer copies matrices into GPU memory as they are.
    using Matrix4 = std::array<float, 16>;

    // A stage's view and projection. The view is rigid (a rotation and a translation only); render does not check this.
    // The projection produces Vulkan's clip space (x right, y down, depth 1 at the
    // near plane to 0 at the far plane, for the RHI's reversed-Z) for the window's orientation, because the frame's
    // rotation is applied after it.
    struct Camera
    {
        Matrix4 view{};
        Matrix4 projection{};
    };

    struct StageCamera
    {
        StageId stage;
        Camera camera;
    };

    struct IndexBufferBinding
    {
        rhi::BufferHandle buffer;
        rhi::IndexType type = rhi::IndexType::Uint32;
        uint64_t offset = 0;
    };

    // A draw item's pipeline declares the renderer's frameGroupLayout() at BindingSlot::Frame, and its depth use
    // matches its stage's `depth`; its vertex shader applies the frame's rotation to its clip position. The item gives a
    // `group` exactly when its pipeline declares a Material layout, and `pushConstants` of exactly its pipeline's
    // pushConstantSize; the pipeline declares no Pass layout. The device checks what it is given; the renderer does not.
    struct DrawItem
    {
        StageId stage;
        rhi::PipelineHandle pipeline;
        std::vector<VertexBufferBinding> vertexBuffers;
        uint32_t vertexCount = 0;
        uint32_t instanceCount = 1;
        uint32_t firstVertex = 0;
        uint32_t firstInstance = 0;
        rhi::BindGroupHandle group;           // bound at BindingSlot::Material; null for none
        std::vector<std::byte> pushConstants; // empty for none
    };

    // An indexed draw from buffers the game created, placed by `world` and drawn through its stage's camera: its clip
    // position is projection * view * world * position. It is drawn with its material's pipeline and group, which must
    // be live in the renderer's MaterialStore; the material is made with `depth` set exactly when the item's stage has
    // depth. Its stage must have a camera in the list. `lights` names the pool lights that light it, none by default.
    // `vertexLayout` is the layout of the vertices in its buffer, and must be its material's.
    struct MeshItem
    {
        StageId stage;
        MaterialHandle material;
        std::vector<VertexBufferBinding> vertexBuffers;
        IndexBufferBinding indexBuffer;
        uint32_t indexCount = 0;
        uint32_t firstIndex = 0;
        int32_t vertexOffset = 0;
        Matrix4 world{};
        LightSet lights{};
        VertexLayout vertexLayout = VertexLayout::OneUvSet;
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

    // One frame's request: the draw items, mesh items and sprites, each in the order the game added them, a
    // camera for each stage that has one, and the frame's ambient colour and light pool.
    class RenderList
    {
    public:
        void add(DrawItem item);
        void add(MeshItem mesh);
        void add(Sprite sprite);
        // Setting a stage's camera again replaces it.
        void setCamera(StageId stage, const Camera &camera);
        // Black until set.
        void setAmbient(const std::array<float, 3> &ambient);
        // Appends a light to the pool and returns its index, which a mesh item's `lights` names.
        uint32_t addLight(const Light &light);
        // Removes the mesh items, cameras and sprites too, and resets the ambient colour and the lights.
        void clear();
        [[nodiscard]] std::span<const DrawItem> items() const;
        [[nodiscard]] std::span<const MeshItem> meshes() const;
        // One per stage, in the order each stage's camera was first set.
        [[nodiscard]] std::span<const StageCamera> cameras() const;
        [[nodiscard]] std::span<const Sprite> sprites() const;
        [[nodiscard]] std::array<float, 3> ambient() const;
        // The pool, in the order the lights were added.
        [[nodiscard]] std::span<const Light> lights() const;

    private:
        std::vector<DrawItem> items_;
        std::vector<MeshItem> meshes_;
        std::vector<StageCamera> cameras_;
        std::vector<Sprite> sprites_;
        std::array<float, 3> ambient_{};
        std::vector<Light> lights_;
    };
} // namespace ngen::renderer
