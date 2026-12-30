// Spec: example. Behaviour changes go through it.
#include "texture.h"

#include <algorithm>
#include <utility>

namespace example
{
    ngen::platform::PixelSize textureSize(const ngen::platform::PixelSize window)
    {
        return {std::clamp(window.width, 1u, ngen::rhi::kMaxTextureSize),
                std::clamp(window.height, 1u, ngen::rhi::kMaxTextureSize)};
    }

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
