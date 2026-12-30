// Spec: renderer. Behaviour changes go through it.
#include "frame_group.h"

namespace ngen::renderer
{
    rhi::BindGroupLayout frameGroupLayout()
    {
        return {{{0, rhi::BindingKind::UniformBuffer}, {1, rhi::BindingKind::UniformBuffer}}};
    }

    rhi::BindGroupLayout passGroupLayout()
    {
        return {{{0, rhi::BindingKind::UniformBuffer}}};
    }

    std::array<float, 4> frameRotation(const rhi::SurfaceTransform transform)
    {
        switch (transform)
        {
        case rhi::SurfaceTransform::Rotate90:
            return {0, -1, 1, 0};
        case rhi::SurfaceTransform::Rotate180:
            return {-1, 0, 0, -1};
        case rhi::SurfaceTransform::Rotate270:
            return {0, 1, -1, 0};
        case rhi::SurfaceTransform::Identity:
            break;
        }
        return {1, 0, 0, 1};
    }
} // namespace ngen::renderer
