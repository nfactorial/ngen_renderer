// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/renderer/render_list.h>

#include <array>

namespace example
{
    // The transforms the examples place their meshes with, in the renderer's column-major Matrix4. Angles are in
    // radians, counter-clockwise seen from the axis's positive end.

    // a * b: b is applied to a point first.
    [[nodiscard]] ngen::renderer::Matrix4 multiply(const ngen::renderer::Matrix4 &a, const ngen::renderer::Matrix4 &b);
    [[nodiscard]] ngen::renderer::Matrix4 translation(const std::array<float, 3> &offset);
    [[nodiscard]] ngen::renderer::Matrix4 scaling(const std::array<float, 3> &factors);
    [[nodiscard]] ngen::renderer::Matrix4 rotationX(float angle);
    [[nodiscard]] ngen::renderer::Matrix4 rotationY(float angle);
    [[nodiscard]] ngen::renderer::Matrix4 rotationZ(float angle);
} // namespace example
