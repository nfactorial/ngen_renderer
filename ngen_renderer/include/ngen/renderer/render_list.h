// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/renderer/configuration.h>
#include <ngen/renderer/frame_constants.h>
#include <ngen/renderer/lighting.h>
#include <ngen/renderer/material.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace ngen::renderer
{
    // A stage, by its place in its stage list.
    struct StageId
    {
        uint32_t index;
        StageListId list = {};

        friend bool operator==(const StageId &, const StageId &) = default;
    };

    struct VertexBufferBinding
    {
        rhi::BufferHandle buffer;
        uint64_t offset = 0;
    };

    // How many vertex buffers a draw item can hold: its pipeline uses vertex bindings below this only.
    constexpr uint32_t kMaxItemVertexBuffers = 4;

    // A 4 x 4 matrix of 16 floats, column-major: the element in row r, column c is at index c * 4 + r, and a point is
    // a column vector transformed as M * p. The renderer copies matrices into GPU memory as they are.
    using Matrix4 = std::array<float, 16>;

    // A stage's view and projection. The view is rigid (a rotation and a translation only); render does not check this.
    // The projection produces Vulkan's clip space (x right, y down, depth 1 at the
    // near plane to 0 at the far plane, for the RHI's reversed-Z) for its target's size: an action's texture's, or the
    // window's in its own orientation, because the frame's rotation is applied after it.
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

    // A draw item's pipeline declares the renderer's frameGroupLayout() at BindingSlot::Frame, its depth use matches
    // its stage's `depth`, and its `targets` hold its stage list's; its vertex shader applies the frame's rotation to
    // its clip position. The item gives a
    // `group` exactly when its pipeline declares a Material layout, and `pushConstants` of exactly its pipeline's
    // pushConstantSize; the pipeline declares no Pass layout. The device checks what it is given; of the above, the
    // renderer checks only that `pushConstants` is of this frame.
    // `pushConstants`, made by the renderer's frameConstants() since the last render, names the bytes pushed, none when
    // its size is 0.
    // The index in `vertexBuffers` is the vertex binding, and a null `buffer` binds nothing there.
    struct DrawItem
    {
        StageId stage;
        rhi::PipelineHandle pipeline;
        std::array<VertexBufferBinding, kMaxItemVertexBuffers> vertexBuffers;
        uint32_t vertexCount = 0;
        uint32_t instanceCount = 1;
        uint32_t firstVertex = 0;
        uint32_t firstInstance = 0;
        rhi::BindGroupHandle group; // bound at BindingSlot::Material; null for none
        ConstantsRef pushConstants;
    };

    // An indexed draw from buffers the game created, placed by `world` and drawn through its stage's camera: its clip
    // position is projection * view * world * position. It is drawn with its material's pipeline and group, which must
    // be live in the renderer's MaterialStore; the material names its stage's list, and is made with `depth` set exactly
    // when its stage has depth. Its stage must have a camera in the list. `lights` names the pool lights that light it,
    // none by default.
    // `vertexBuffer` is bound at binding 0, the only one a material's vertex layout reads.
    // `vertexLayout` is the layout of the vertices in its buffer, and must be its material's.
    struct MeshItem
    {
        StageId stage;
        MaterialHandle material;
        VertexBufferBinding vertexBuffer;
        IndexBufferBinding indexBuffer;
        uint32_t indexCount = 0;
        uint32_t firstIndex = 0;
        int32_t vertexOffset = 0;
        Matrix4 world{};
        LightSet lights{};
        VertexLayout vertexLayout = VertexLayout::OneUvSet;
    };

    // A textured, tinted rectangle. `position` is its top-left corner in the target's pixels, the window's for the main
    // stage list, from its top-left, y down; `size` is in pixels; `uv` is (u0, v0, u1, v1), mapped to the top-left and
    // bottom-right corners. The texture's colour is multiplied by `tint`.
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

    // One stage list's request for a frame: the draw items, mesh items and sprites, each in the order the game added
    // them, a camera for each stage that has one, and its own ambient colour, exposure and light pool. Light is in the
    // photometric units lighting.h gives.
    class RenderList
    {
    public:
        void add(const DrawItem &item);
        void add(const MeshItem &mesh);
        void add(const Sprite &sprite);
        // Setting a stage's camera again replaces it.
        void setCamera(StageId stage, const Camera &camera);
        // The luminance in nits of light arriving evenly from every direction. Black until set.
        void setAmbient(const std::array<float, 3> &ambient);
        // Sets the exposure to exposureOf(ev100). It scales what materials shade; a clear colour, a sprite and a draw
        // item's output are written as they are given, and a draw item's shader can read the exposure in the frame
        // group's light pool.
        void setEv100(float ev100);
        // Appends a light to the pool and returns its index, which a mesh item's `lights` names.
        uint32_t addLight(const Light &light);
        // Removes the mesh items, cameras and sprites too, and resets the exposure, the ambient colour and the lights.
        // It keeps the list's storage, so filling it again with as much allocates nothing.
        void clear();
        [[nodiscard]] std::span<const DrawItem> items() const;
        [[nodiscard]] std::span<const MeshItem> meshes() const;
        // One per stage, in the order each stage's camera was first set.
        [[nodiscard]] std::span<const StageCamera> cameras() const;
        [[nodiscard]] std::span<const Sprite> sprites() const;
        [[nodiscard]] std::array<float, 3> ambient() const;
        // 1 until set.
        [[nodiscard]] float exposure() const;
        // The pool, in the order the lights were added.
        [[nodiscard]] std::span<const Light> lights() const;

    private:
        std::vector<DrawItem> items_;
        std::vector<MeshItem> meshes_;
        std::vector<StageCamera> cameras_;
        std::vector<Sprite> sprites_;
        std::array<float, 3> ambient_{};
        float exposure_ = 1;
        std::vector<Light> lights_;
    };

    // One use of a texture stage list in a frame. `color` is drawn to; `depth` is the depth its stages with `depth`
    // use, null when it has none, and its contents are undefined after the action. Both are the game's: render target
    // textures, `color` of the stage list's target and `depth` a Depth one of `color`'s size and sample count. The
    // list's items sample only textures that are not drawn to by the action itself.
    struct RenderToTextureAction
    {
        StageListId stageList;
        rhi::TextureHandle color;
        rhi::TextureHandle depth;
        RenderList list;
    };
} // namespace ngen::renderer
