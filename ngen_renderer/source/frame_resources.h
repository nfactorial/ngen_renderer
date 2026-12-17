// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/device.h>
#include <ngen/rhi/handle.h>

#include <vector>

namespace ngen::renderer
{
    // The buffers and bind groups one frame creates, owned in one place: it records each as it is created and
    // destroys them all, groups first, when it is destroyed. Created on a device after beginFrame, so the renderer
    // keeps it alive until after endFrame and the device frees them once the frame has finished. A default-constructed
    // or moved-from one owns nothing.
    class FrameResources
    {
    public:
        FrameResources() = default;
        explicit FrameResources(rhi::Device &device);
        ~FrameResources();
        FrameResources(const FrameResources &) = delete;
        FrameResources &operator=(const FrameResources &) = delete;
        FrameResources(FrameResources &&other) noexcept;
        FrameResources &operator=(FrameResources &&other) noexcept;

        // Takes ownership of a handle created on this one's device. Only valid on one made with a device.
        void add(rhi::BufferHandle buffer);
        void add(rhi::BindGroupHandle group);

    private:
        // Destroys everything recorded, leaving the object empty.
        void release();

        rhi::Device *device_ = nullptr;
        std::vector<rhi::BufferHandle> buffers_;
        std::vector<rhi::BindGroupHandle> groups_;
    };
} // namespace ngen::renderer
