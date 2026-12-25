// Spec: device-resources. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <vector>

namespace ngen::renderer
{
    // The buffers, bind groups, pipelines and shaders created on one device, owned in one place: it records each as
    // it is created and destroys them all when it is destroyed, bind groups first, then pipelines, then buffers,
    // then shaders. A frame's is made after beginFrame, so the renderer keeps it alive until after endFrame and the
    // device frees its handles once the frame has finished. A default-constructed or moved-from one owns nothing.
    class DeviceResources
    {
    public:
        DeviceResources() = default;
        explicit DeviceResources(rhi::Device &device);
        ~DeviceResources();
        DeviceResources(const DeviceResources &) = delete;
        DeviceResources &operator=(const DeviceResources &) = delete;
        DeviceResources(DeviceResources &&other) noexcept;
        DeviceResources &operator=(DeviceResources &&other) noexcept;

        // How many more handles of each kind a caller is about to add.
        struct Room
        {
            size_t buffers = 0;
            size_t groups = 0;
            size_t pipelines = 0;
            size_t shaders = 0;
        };

        // Makes room for `room` more handles, so the adds that follow cannot allocate. A caller reserves before it
        // creates a handle, so an allocation failure never leaves a created handle unowned.
        void reserve(const Room &room);

        // Takes ownership of a handle created on this one's device. Only valid on one made with a device.
        void add(rhi::BufferHandle buffer);
        void add(rhi::BindGroupHandle group);
        void add(rhi::PipelineHandle pipeline);
        void add(rhi::ShaderHandle shader);

    private:
        // Destroys everything recorded, leaving the object empty.
        void release();

        rhi::Device *device_ = nullptr;
        std::vector<rhi::BufferHandle> buffers_;
        std::vector<rhi::BindGroupHandle> groups_;
        std::vector<rhi::PipelineHandle> pipelines_;
        std::vector<rhi::ShaderHandle> shaders_;
    };
} // namespace ngen::renderer
