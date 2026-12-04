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

    std::expected<FrameGroup, ngen::Error> FrameGroup::create(rhi::Device &device)
    {
        const std::array<float, 4> rotation = frameRotation(device.swapChainTransform());

        auto buffer = device.createBuffer(rhi::BufferDescription{sizeof(rotation), rhi::BufferUsage::Uniform});
        if (!buffer)
        {
            return std::unexpected(std::move(buffer.error()));
        }
        // From here the frame group owns the buffer, so an early return frees it.
        FrameGroup frameGroup(device, *buffer);

        if (auto written = device.writeBuffer(*buffer, 0, std::as_bytes(std::span(rotation))); !written)
        {
            return std::unexpected(std::move(written.error()));
        }

        rhi::BindGroupDescription description;
        description.layout = frameGroupLayout();
        description.entries = {{0, *buffer}};
        auto group = device.createBindGroup(description);
        if (!group)
        {
            return std::unexpected(std::move(group.error()));
        }
        frameGroup.group_ = *group;
        return frameGroup;
    }

    FrameGroup::FrameGroup(rhi::Device &device, const rhi::BufferHandle buffer) : device_(&device), buffer_(buffer)
    {
    }

    FrameGroup::~FrameGroup()
    {
        release();
    }

    FrameGroup::FrameGroup(FrameGroup &&other) noexcept
        : device_(std::exchange(other.device_, nullptr)),
          buffer_(std::exchange(other.buffer_, {})),
          group_(std::exchange(other.group_, {}))
    {
    }

    FrameGroup &FrameGroup::operator=(FrameGroup &&other) noexcept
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

    rhi::BindGroupHandle FrameGroup::handle() const
    {
        return group_;
    }

    void FrameGroup::release()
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
