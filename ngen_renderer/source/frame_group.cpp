// Spec: renderer. Behaviour changes go through it.
#include "frame_group.h"

#include <span>
#include <utility>

namespace ngen::renderer
{
    rhi::BindGroupLayout frameGroupLayout()
    {
        return {{{0, rhi::BindingKind::UniformBuffer}}};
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

    std::expected<UniformGroup, ngen::Error> UniformGroup::create(rhi::Device &device,
                                                                  const rhi::BindGroupLayout &layout,
                                                                  const std::span<const std::byte> data)
    {
        auto buffer = device.createBuffer(rhi::BufferDescription{data.size(), rhi::BufferUsage::Uniform});
        if (!buffer)
        {
            return std::unexpected(std::move(buffer.error()));
        }
        // From here the uniform group owns the buffer, so an early return frees it.
        UniformGroup uniformGroup(device, *buffer);

        if (auto written = device.writeBuffer(*buffer, 0, data); !written)
        {
            return std::unexpected(std::move(written.error()));
        }

        rhi::BindGroupDescription description;
        description.layout = layout;
        description.entries = {{0, *buffer}};
        auto group = device.createBindGroup(description);
        if (!group)
        {
            return std::unexpected(std::move(group.error()));
        }
        uniformGroup.group_ = *group;
        return uniformGroup;
    }

    UniformGroup::UniformGroup(rhi::Device &device, const rhi::BufferHandle buffer) : device_(&device), buffer_(buffer)
    {
    }

    UniformGroup::~UniformGroup()
    {
        release();
    }

    UniformGroup::UniformGroup(UniformGroup &&other) noexcept
        : device_(std::exchange(other.device_, nullptr)),
          buffer_(std::exchange(other.buffer_, {})),
          group_(std::exchange(other.group_, {}))
    {
    }

    UniformGroup &UniformGroup::operator=(UniformGroup &&other) noexcept
    {
        if (this != &other)
        {
            release();
            device_ = std::exchange(other.device_, nullptr);
            buffer_ = std::exchange(other.buffer_, {});
            group_ = std::exchange(other.group_, {});
        }
        return *this;
    }

    rhi::BindGroupHandle UniformGroup::handle() const
    {
        return group_;
    }

    void UniformGroup::release()
    {
        if (device_ == nullptr)
        {
            return;
        }
        device_->destroy(group_);
        device_->destroy(buffer_);
        device_ = nullptr;
    }
} // namespace ngen::renderer
