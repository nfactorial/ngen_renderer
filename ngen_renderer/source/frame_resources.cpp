// Spec: renderer. Behaviour changes go through it.
#include "frame_resources.h"

#include <utility>

namespace ngen::renderer
{
    FrameResources::FrameResources(rhi::Device &device) : device_(&device)
    {
    }

    FrameResources::~FrameResources()
    {
        release();
    }

    FrameResources::FrameResources(FrameResources &&other) noexcept
        : device_(std::exchange(other.device_, nullptr)),
          buffers_(std::exchange(other.buffers_, {})),
          groups_(std::exchange(other.groups_, {}))
    {
    }

    FrameResources &FrameResources::operator=(FrameResources &&other) noexcept
    {
        if (this != &other)
        {
            release();
            device_ = std::exchange(other.device_, nullptr);
            buffers_ = std::exchange(other.buffers_, {});
            groups_ = std::exchange(other.groups_, {});
        }
        return *this;
    }

    void FrameResources::add(const rhi::BufferHandle buffer)
    {
        buffers_.push_back(buffer);
    }

    void FrameResources::add(const rhi::BindGroupHandle group)
    {
        groups_.push_back(group);
    }

    void FrameResources::release()
    {
        if (device_ == nullptr)
        {
            return;
        }
        for (const rhi::BindGroupHandle group : groups_)
        {
            device_->destroy(group);
        }
        for (const rhi::BufferHandle buffer : buffers_)
        {
            device_->destroy(buffer);
        }
        device_ = nullptr;
        buffers_.clear();
        groups_.clear();
    }
} // namespace ngen::renderer
