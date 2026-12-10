// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <cstddef>
#include <expected>
#include <span>
#include <vector>

namespace ngen::renderer
{
    // The Frame group's layout: {0: UniformBuffer, 1: UniformBuffer}: binding 0 is the 16-byte block holding the frame's
    // rotation, binding 1 the light pool (`kLightPoolBytes`, in `LightPoolData`'s layout).
    [[nodiscard]] rhi::BindGroupLayout frameGroupLayout();

    // The Pass (camera) group's layout: {0: UniformBuffer}, the 144-byte block holding a camera's view,
    // projection, then world position.
    [[nodiscard]] rhi::BindGroupLayout passGroupLayout();

    // The clip-space rotation (a, b, c, d) for a swap chain transform: a vertex's clip position (x, y) is drawn at
    // (a*x + b*y, c*x + d*y).
    [[nodiscard]] std::array<float, 4> frameRotation(rhi::SurfaceTransform transform);

    // One frame's uniform buffers and a bind group over them, buffer i at binding i: the frame group, or a stage's
    // camera group. Owns them all and destroys them with itself, so the renderer keeps it alive until after endFrame.
    class UniformGroup
    {
    public:
        // Creates a host-visible uniform buffer holding each of `blocks`, and a group of `layout` (whose bindings are
        // UniformBuffers at 0 to blocks.size() - 1) over them. Called after beginFrame. A failure frees what was
        // created.
        [[nodiscard]] static std::expected<UniformGroup, ngen::Error> create(
            rhi::Device &device, const rhi::BindGroupLayout &layout, std::span<const std::span<const std::byte>> blocks);

        ~UniformGroup();
        UniformGroup(const UniformGroup &) = delete;
        UniformGroup &operator=(const UniformGroup &) = delete;
        UniformGroup(UniformGroup &&other) noexcept;
        UniformGroup &operator=(UniformGroup &&other) noexcept;

        [[nodiscard]] rhi::BindGroupHandle handle() const;

    private:
        explicit UniformGroup(rhi::Device &device);

        // Destroys the group and buffers, leaving the object empty.
        void release();

        rhi::Device *device_;
        std::vector<rhi::BufferHandle> buffers_;
        rhi::BindGroupHandle group_;
    };
} // namespace ngen::renderer
