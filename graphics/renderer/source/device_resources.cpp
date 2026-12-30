// Spec: device-resources. Behaviour changes go through it.
#include "device_resources.h"

#include <utility>

namespace ngen::renderer
{
    DeviceResources::DeviceResources(rhi::Device &device) : device_(&device)
    {
    }

    DeviceResources::~DeviceResources()
    {
        release();
    }

    DeviceResources::DeviceResources(DeviceResources &&other) noexcept
        : device_(std::exchange(other.device_, nullptr)),
          buffers_(std::exchange(other.buffers_, {})),
          groups_(std::exchange(other.groups_, {})),
          pipelines_(std::exchange(other.pipelines_, {})),
          shaders_(std::exchange(other.shaders_, {})),
          samplers_(std::exchange(other.samplers_, {}))
    {
    }

    DeviceResources &DeviceResources::operator=(DeviceResources &&other) noexcept
    {
        if (this != &other)
        {
            release();
            device_ = std::exchange(other.device_, nullptr);
            buffers_ = std::exchange(other.buffers_, {});
            groups_ = std::exchange(other.groups_, {});
            pipelines_ = std::exchange(other.pipelines_, {});
            shaders_ = std::exchange(other.shaders_, {});
            samplers_ = std::exchange(other.samplers_, {});
        }
        return *this;
    }

    void DeviceResources::reserve(const Room &room)
    {
        buffers_.reserve(buffers_.size() + room.buffers);
        groups_.reserve(groups_.size() + room.groups);
        pipelines_.reserve(pipelines_.size() + room.pipelines);
        shaders_.reserve(shaders_.size() + room.shaders);
        samplers_.reserve(samplers_.size() + room.samplers);
    }

    void DeviceResources::add(const rhi::BufferHandle buffer)
    {
        buffers_.push_back(buffer);
    }

    void DeviceResources::add(const rhi::BindGroupHandle group)
    {
        groups_.push_back(group);
    }

    void DeviceResources::add(const rhi::PipelineHandle pipeline)
    {
        pipelines_.push_back(pipeline);
    }

    void DeviceResources::add(const rhi::ShaderHandle shader)
    {
        shaders_.push_back(shader);
    }

    void DeviceResources::add(const rhi::SamplerHandle sampler)
    {
        samplers_.push_back(sampler);
    }

    void DeviceResources::release()
    {
        if (device_ == nullptr)
        {
            return;
        }
        for (const rhi::BindGroupHandle group : groups_)
        {
            device_->destroy(group);
        }
        for (const rhi::PipelineHandle pipeline : pipelines_)
        {
            device_->destroy(pipeline);
        }
        for (const rhi::BufferHandle buffer : buffers_)
        {
            device_->destroy(buffer);
        }
        for (const rhi::SamplerHandle sampler : samplers_)
        {
            device_->destroy(sampler);
        }
        for (const rhi::ShaderHandle shader : shaders_)
        {
            device_->destroy(shader);
        }
        device_ = nullptr;
        buffers_.clear();
        groups_.clear();
        pipelines_.clear();
        shaders_.clear();
        samplers_.clear();
    }
} // namespace ngen::renderer
