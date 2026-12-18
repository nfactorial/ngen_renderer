// Spec: renderer. Behaviour changes go through it.
#include "frame_group.h"

#include <span>
#include <utility>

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

    std::expected<UniformGroup, ngen::Error> UniformGroup::create(
        rhi::Device &device, const rhi::BindGroupLayout &layout,
        const std::span<const std::span<const std::byte>> blocks)
    {
        // From here the uniform group owns what it has made, so an early return frees it.
        UniformGroup uniformGroup(device);
        uniformGroup.resources_.reserve({.buffers = blocks.size(), .groups = 1});

        rhi::BindGroupDescription description;
        description.layout = layout;
        for (size_t i = 0; i < blocks.size(); ++i)
        {
            auto buffer = device.createBuffer(rhi::BufferDescription{blocks[i].size(), rhi::BufferUsage::Uniform});
            if (!buffer)
            {
                return std::unexpected(std::move(buffer.error()));
            }
            uniformGroup.resources_.add(*buffer);
            if (auto written = device.writeBuffer(*buffer, 0, blocks[i]); !written)
            {
                return std::unexpected(std::move(written.error()));
            }
            description.entries.push_back({static_cast<uint32_t>(i), *buffer});
        }

        auto group = device.createBindGroup(description);
        if (!group)
        {
            return std::unexpected(std::move(group.error()));
        }
        uniformGroup.resources_.add(*group);
        uniformGroup.group_ = *group;
        return uniformGroup;
    }

    UniformGroup::UniformGroup(rhi::Device &device) : resources_(device)
    {
    }

    rhi::BindGroupHandle UniformGroup::handle() const
    {
        return group_;
    }
} // namespace ngen::renderer
