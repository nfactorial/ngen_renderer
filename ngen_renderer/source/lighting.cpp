// Spec: lighting. Behaviour changes go through it.
#include <ngen/renderer/lighting.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace ngen::renderer
{
    namespace
    {
        constexpr size_t kPoolHeaderBytes = 32;
        constexpr size_t kLightBytes = 32;
        static_assert(kPoolHeaderBytes + kMaxLights * kLightBytes == kLightPoolBytes);

        std::unexpected<ngen::Error> invalid(std::string message)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::InvalidArgument, std::move(message)));
        }

        bool validColor(const std::array<float, 3> &color)
        {
            for (const float c : color)
            {
                if (!std::isfinite(c) || c < 0)
                {
                    return false;
                }
            }
            return true;
        }

        bool finite(const std::array<float, 3> &values)
        {
            for (const float v : values)
            {
                if (!std::isfinite(v))
                {
                    return false;
                }
            }
            return true;
        }

        float length(const std::array<float, 3> &v)
        {
            return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        }

        void put(std::byte *const destination, const float x, const float y, const float z, const float w)
        {
            const float values[4] = {x, y, z, w};
            std::memcpy(destination, values, sizeof(values));
        }

        void put(std::byte *const destination, const uint32_t x, const uint32_t y, const uint32_t z, const uint32_t w)
        {
            const uint32_t values[4] = {x, y, z, w};
            std::memcpy(destination, values, sizeof(values));
        }

        // What each component of a light's color, and of the ambient colour with an intensity of 1, is written as.
        float exposed(const float color, const float intensity, const float exposure)
        {
            return color * intensity * exposure;
        }

        bool finiteExposed(const std::array<float, 3> &color, const float intensity, const float exposure)
        {
            for (const float c : color)
            {
                if (!std::isfinite(exposed(c, intensity, exposure)))
                {
                    return false;
                }
            }
            return true;
        }

        // The colour and intensity checks both kinds share: finite, at or above 0, and an exposed radiance that is
        // finite too.
        std::optional<std::string> radianceProblem(const std::array<float, 3> &color, const float intensity,
                                                   const float exposure)
        {
            if (!validColor(color) || !std::isfinite(intensity) || intensity < 0)
            {
                return "color and intensity must be finite and at or above 0";
            }
            if (!finiteExposed(color, intensity, exposure))
            {
                return "color times intensity times exposure must be finite";
            }
            return std::nullopt;
        }

        // What is wrong with a light, if anything. A visitor, so a new kind of light fails to compile until it has
        // a check.
        struct LightProblem
        {
            float exposure;

            std::optional<std::string> operator()(const DirectionalLight &light) const
            {
                if (auto problem = radianceProblem(light.color, light.intensity, exposure))
                {
                    return problem;
                }
                if (!finite(light.direction) || !(length(light.direction) > 0) ||
                    !std::isfinite(length(light.direction)))
                {
                    return "direction must be finite with a length above 0";
                }
                return std::nullopt;
            }

            std::optional<std::string> operator()(const PointLight &light) const
            {
                if (auto problem = radianceProblem(light.color, light.intensity, exposure))
                {
                    return problem;
                }
                if (!finite(light.position))
                {
                    return "position must be finite";
                }
                if (!std::isfinite(light.range) || !(light.range > 0))
                {
                    return "range must be finite and above 0";
                }
                return std::nullopt;
            }
        };

        // Writes a checked light's 32-byte entry.
        struct LightWriter
        {
            std::byte *entry;
            float exposure;

            void operator()(const DirectionalLight &light) const
            {
                const float scale = 1.0f / length(light.direction);
                const auto &d = light.direction;
                const auto &c = light.color;
                const float k = light.intensity;
                put(entry, d[0] * scale, d[1] * scale, d[2] * scale, 0.0f);
                put(entry + 16, exposed(c[0], k, exposure), exposed(c[1], k, exposure), exposed(c[2], k, exposure),
                    0.0f);
            }

            void operator()(const PointLight &light) const
            {
                const auto &c = light.color;
                const float k = light.intensity;
                put(entry, light.position[0], light.position[1], light.position[2], 1.0f);
                put(entry + 16, exposed(c[0], k, exposure), exposed(c[1], k, exposure), exposed(c[2], k, exposure),
                    light.range);
            }
        };
    } // namespace

    float exposureOf(const float ev100)
    {
        return 1.0f / (1.2f * std::exp2(ev100));
    }

    float candelaOf(const float lumens)
    {
        return lumens / (4.0f * std::numbers::pi_v<float>);
    }

    std::expected<void, ngen::Error> packLightPool(const std::array<float, 3> &ambient, const float exposure,
                                                   const std::span<const Light> lights,
                                                   const std::span<std::byte, kLightPoolBytes> pool)
    {
        if (lights.size() > kMaxLights)
        {
            return invalid("packLightPool: count " + std::to_string(lights.size()) + " is above kMaxLights (" +
                           std::to_string(kMaxLights) + ")");
        }
        if (!std::isfinite(exposure) || !(exposure > 0))
        {
            return invalid("packLightPool: exposure must be finite and above 0");
        }
        if (!validColor(ambient))
        {
            return invalid("packLightPool: ambient must be finite and at or above 0");
        }
        if (!finiteExposed(ambient, 1.0f, exposure))
        {
            return invalid("packLightPool: ambient times exposure must be finite");
        }
        for (size_t i = 0; i < lights.size(); ++i)
        {
            if (const auto problem = std::visit(LightProblem{exposure}, lights[i]))
            {
                return invalid("packLightPool: light " + std::to_string(i) + ": " + *problem);
            }
        }

        put(pool.data(), exposed(ambient[0], 1.0f, exposure), exposed(ambient[1], 1.0f, exposure),
            exposed(ambient[2], 1.0f, exposure), exposure);
        put(pool.data() + 16, static_cast<uint32_t>(lights.size()), 0u, 0u, 0u);
        for (size_t i = 0; i < lights.size(); ++i)
        {
            std::visit(LightWriter{pool.data() + kPoolHeaderBytes + i * kLightBytes, exposure}, lights[i]);
        }
        std::ranges::fill(pool.subspan(kPoolHeaderBytes + lights.size() * kLightBytes), std::byte{0});
        return {};
    }

    std::expected<std::array<std::byte, kLightSetBytes>, ngen::Error> packLightSet(const LightSet &set,
                                                                                    const size_t poolSize)
    {
        if (set.count > kMaxLightsPerSet)
        {
            return invalid("packLightSet: count " + std::to_string(set.count) + " is above kMaxLightsPerSet (" +
                           std::to_string(kMaxLightsPerSet) + ")");
        }
        for (uint32_t i = 0; i < set.count; ++i)
        {
            if (set.indices[i] >= poolSize)
            {
                return invalid("packLightSet: index " + std::to_string(set.indices[i]) + " at position " +
                               std::to_string(i) + " is not below the pool size " + std::to_string(poolSize));
            }
        }

        std::array<std::byte, kLightSetBytes> bytes{};
        put(bytes.data(), set.count, 0u, 0u, 0u);
        for (uint32_t i = 0; i < set.count; ++i)
        {
            std::memcpy(bytes.data() + 16 + i * sizeof(uint32_t), &set.indices[i], sizeof(uint32_t));
        }
        return bytes;
    }
} // namespace ngen::renderer
