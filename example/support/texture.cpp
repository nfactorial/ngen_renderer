// Spec: example. Behaviour changes go through it.
#include "texture.h"

#include <utility>

namespace example
{
    std::expected<ngen::rhi::TextureHandle, ngen::Error> createFilledTexture(
        ngen::rhi::Device &device, const ngen::rhi::TextureDescription &description,
        const std::span<const std::byte> pixels)
    {
        auto texture = device.createTexture(description);
        if (!texture)
        {
            return texture;
        }
        if (auto written = device.writeTexture(*texture, pixels); !written)
        {
            device.destroy(*texture);
            return std::unexpected(std::move(written.error()));
        }
        return texture;
    }
} // namespace example
