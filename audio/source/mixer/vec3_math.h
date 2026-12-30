// Spec: audio-mixer. Behaviour changes go through it.
#pragma once

#include <ngen/audio/types.h>

#include <cmath>

namespace ngen::audio
{
    [[nodiscard]] inline Vec3 operator-(const Vec3 &a, const Vec3 &b)
    {
        return Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
    }

    [[nodiscard]] inline float dot(const Vec3 &a, const Vec3 &b)
    {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    // Right-handed.
    [[nodiscard]] inline Vec3 cross(const Vec3 &a, const Vec3 &b)
    {
        return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }

    [[nodiscard]] inline float length(const Vec3 &v)
    {
        return std::sqrt(dot(v, v));
    }

    // The caller guarantees `v` is not the zero vector.
    [[nodiscard]] inline Vec3 normalise(const Vec3 &v)
    {
        const float inverse = 1.0F / length(v);
        return Vec3{v.x * inverse, v.y * inverse, v.z * inverse};
    }
} // namespace ngen::audio
