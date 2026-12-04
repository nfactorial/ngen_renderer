// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <array>
#include <expected>

namespace ngen::renderer
{
    // The Frame group's layout: {0: UniformBuffer}, the 16-byte block holding the frame's rotation.
    [[nodiscard]] rhi::BindGroupLayout frameGroupLayout();

    // The clip-space rotation (a, b, c, d) for a swap chain transform: a vertex's clip position (x, y) is drawn at
    // (a*x + b*y, c*x + d*y).
    [[nodiscard]] std::array<float, 4> frameRotation(rhi::SurfaceTransform transform);

    // One frame's uniform buffer and the Frame bind group over it. Owns both and destroys them with itself, so the
    // renderer keeps it alive until after endFrame.
    class FrameGroup
    {
    public:
        // Creates the buffer and group on the device, holding the rotation of the device's swap chain transform at
        // this moment. Called after beginFrame.
        [[nodiscard]] static std::expected<FrameGroup, ngen::Error> create(rhi::Device &device);

        ~FrameGroup();
        FrameGroup(const FrameGroup &) = delete;
        FrameGroup &operator=(const FrameGroup &) = delete;
        FrameGroup(FrameGroup &&other) noexcept;
        FrameGroup &operator=(FrameGroup &&other) noexcept;

        [[nodiscard]] rhi::BindGroupHandle handle() const;

    private:
        FrameGroup(rhi::Device &device, rhi::BufferHandle buffer);

        // Destroys the group and buffer, leaving the object empty.
        void release();

        rhi::Device *device_;
        rhi::BufferHandle buffer_;
        rhi::BindGroupHandle group_;
    };
} // namespace ngen::renderer
