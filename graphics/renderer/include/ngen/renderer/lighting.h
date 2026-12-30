// Spec: lighting. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>

// Light is in photometric units, a world unit being one metre. A view's exposure is a factor above 0 that every light
// value is multiplied by before it is shaded, because real values pass the largest 16-bit float, 65504.
namespace ngen::renderer
{
    constexpr uint32_t kMaxLights = 256;
    constexpr uint32_t kMaxLightsPerSet = 8;

    // `direction` is the direction the light travels, in world space. `color` x `intensity` is the illuminance in lux
    // of a surface facing the light.
    struct DirectionalLight
    {
        std::array<float, 3> direction{0, -1, 0};
        std::array<float, 3> color{1, 1, 1};
        float intensity = 1;
    };

    // `color` x `intensity` is its luminous intensity in candela. Its radiance at distance d is
    // color x intensity x saturate(1 - (d / range)^4)^2 / max(d^2, 0.0001), so it reaches exactly 0 at `range`.
    struct PointLight
    {
        std::array<float, 3> position{};
        std::array<float, 3> color{1, 1, 1};
        float intensity = 1;
        float range = 10;
    };

    using Light = std::variant<DirectionalLight, PointLight>;

    // The first `count` indices name lights of the pool.
    struct LightSet
    {
        std::array<uint32_t, kMaxLightsPerSet> indices{};
        uint32_t count = 0;
    };

    // The exposure of a camera setting EV100, 1 / (1.2 x 2^ev100), which takes the brightest luminance that setting
    // holds to 1.
    [[nodiscard]] float exposureOf(float ev100);

    // The luminous intensity in candela of a point light that sends out `lumens` in all, lumens / (4 pi).
    [[nodiscard]] float candelaOf(float lumens);

    // LightPoolData's bytes (lighting.slang): 32 for the ambient colour, exposure and count, then 32 for each of 256
    // lights.
    inline constexpr size_t kLightPoolBytes = 8224;
    // LightSetData's bytes: the count and the 8 indices.
    inline constexpr size_t kLightSetBytes = 48;

    // Writes all of `pool` with the pool's uniform block: lights in the order given, entries past the count zero.
    // `ambient` is the luminance in nits of light arriving evenly from every direction. It and each light's color x
    // intensity are written multiplied by `exposure`, which is written too.
    // Checked whole first, so an error leaves `pool` as it was: at most kMaxLights lights; `exposure` finite and above
    // 0; every value finite; ambient and each light's color and intensity at or above 0; ambient x exposure and
    // color x intensity x exposure finite; a directional light's direction of length above 0 (written normalised); a
    // point light's range above 0. A breach is InvalidArgument beginning "packLightPool:" and naming the light's index,
    // `ambient`, `exposure` or the count.
    [[nodiscard]] std::expected<void, ngen::Error> packLightPool(const std::array<float, 3> &ambient, float exposure,
                                                                 std::span<const Light> lights,
                                                                 std::span<std::byte, kLightPoolBytes> pool);

    // A set's push constant data. The count is at most kMaxLightsPerSet and each of the first `count` indices is
    // below `poolSize`; a breach is InvalidArgument beginning "packLightSet:" and naming the count or the position.
    [[nodiscard]] std::expected<std::array<std::byte, kLightSetBytes>, ngen::Error> packLightSet(
        const LightSet &set, size_t poolSize);
} // namespace ngen::renderer
