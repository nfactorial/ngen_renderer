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

namespace ngen::renderer
{
    // The Frame group's layout: {0: UniformBuffer}, the 16-byte block holding the frame's rotation.
    [[nodiscard]] rhi::BindGroupLayout frameGroupLayout();

    // The Pass (camera) group's layout: {0: UniformBuffer}, the 128-byte block holding a camera's view then projection.
    [[nodiscard]] rhi::BindGroupLayout passGroupLayout();

    // The clip-space rotation (a, b, c, d) for a swap chain transform: a vertex's clip position (x, y) is drawn at
    // (a*x + b*y, c*x + d*y).
    [[nodiscard]] std::array<float, 4> frameRotation(rhi::SurfaceTransform transform);

    // One frame's uniform buffer and a bind group over it at binding 0: the frame group, or a stage's camera group.
    // Owns both and destroys them with itself, so the renderer keeps it alive until after endFrame.
    class UniformGroup
    {
    public:
        // Creates a host-visible uniform buffer holding `data`, and a group of `layout` (whose only binding is a
        // UniformBuffer at 0) over it. Called after beginFrame. A failure frees what was created.
        [[nodiscard]] static std::expected<UniformGroup, ngen::Error> create(rhi::Device &device,
                                                                             const rhi::BindGroupLayout &layout,
                                                                             std::span<const std::byte> data);

        ~UniformGroup();
        UniformGroup(const UniformGroup &) = delete;
        UniformGroup &operator=(const UniformGroup &) = delete;
        UniformGroup(UniformGroup &&other) noexcept;
        UniformGroup &operator=(UniformGroup &&other) noexcept;

        [[nodiscard]] rhi::BindGroupHandle handle() const;

    private:
        UniformGroup(rhi::Device &device, rhi::BufferHandle buffer);

        // Destroys the group and buffer, leaving the object empty.
        void release();

        rhi::Device *device_;
        rhi::BufferHandle buffer_;
        rhi::BindGroupHandle group_;
    };
} // namespace ngen::renderer
