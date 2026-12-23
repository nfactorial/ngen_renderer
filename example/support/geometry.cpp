// Spec: example. Behaviour changes go through it.
#include "geometry.h"

#include <utility>

namespace example
{
    std::expected<ngen::rhi::BufferHandle, ngen::Error> createFilledBuffer(ngen::rhi::Device &device,
                                                                           const ngen::rhi::BufferUsage usage,
                                                                           const std::span<const std::byte> data)
    {
        auto buffer = device.createBuffer({data.size(), usage});
        if (!buffer)
        {
            return buffer;
        }
        if (auto written = device.writeBuffer(*buffer, 0, data); !written)
        {
            device.destroy(*buffer);
            return std::unexpected(std::move(written.error()));
        }
        return buffer;
    }
} // namespace example
