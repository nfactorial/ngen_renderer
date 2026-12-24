// Spec: example. Behaviour changes go through it.
#include "matrix.h"

#include <cmath>
#include <cstddef>

namespace example
{
    using ngen::renderer::Matrix4;

    // Column-major: the element in row r, column c is at c * 4 + r.
    Matrix4 multiply(const Matrix4 &a, const Matrix4 &b)
    {
        Matrix4 result{};
        for (size_t column = 0; column < 4; ++column)
        {
            for (size_t row = 0; row < 4; ++row)
            {
                float sum = 0;
                for (size_t k = 0; k < 4; ++k)
                {
                    sum += a[k * 4 + row] * b[column * 4 + k];
                }
                result[column * 4 + row] = sum;
            }
        }
        return result;
    }

    Matrix4 translation(const std::array<float, 3> &offset)
    {
        return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, offset[0], offset[1], offset[2], 1};
    }

    Matrix4 scaling(const std::array<float, 3> &factors)
    {
        return {factors[0], 0, 0, 0, 0, factors[1], 0, 0, 0, 0, factors[2], 0, 0, 0, 0, 1};
    }

    Matrix4 rotationX(const float angle)
    {
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        return {1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1};
    }

    Matrix4 rotationY(const float angle)
    {
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
    }

    Matrix4 rotationZ(const float angle)
    {
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        return {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    }
} // namespace example
