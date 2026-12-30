// Spec: lighting. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/lighting.h>

#include <array>
#include <cstddef>
#include <expected>
#include <span>
#include <utility>
#include <vector>

namespace ngen::renderer::tests
{
    // packLightPool's bytes, or its error. The pool it packs into holds none of them before: every byte is one it must
    // write.
    [[nodiscard]] inline std::expected<std::vector<std::byte>, ngen::Error> packedLightPool(
        const std::array<float, 3> &ambient, const std::span<const Light> lights, const float exposure = 1)
    {
        std::array<std::byte, kLightPoolBytes> pool;
        pool.fill(std::byte{0xcd});
        if (auto packed = packLightPool(ambient, exposure, lights, pool); !packed)
        {
            return std::unexpected(std::move(packed.error()));
        }
        return std::vector<std::byte>(pool.begin(), pool.end());
    }
} // namespace ngen::renderer::tests
