// Spec: example. Behaviour changes go through it.
#include "projection.h"

#include <cmath>

namespace example
{
    namespace
    {
        constexpr float kFieldOfView = 60.0f * 3.14159265358979f / 180.0f;
        constexpr float kNear = 0.1f;
        constexpr float kFar = 100.0f;
    } // namespace

    // Depth is 1 at view depth -near and 0 at -far, and -f at element 5 puts +Y up on screen (clip y points down); the
    // cube's winding is correct only together with it.
    ngen::renderer::Matrix4 makeProjection(const ngen::platform::PixelSize size)
    {
        const float aspect = size.width == 0 || size.height == 0
                                 ? 1.0f
                                 : static_cast<float>(size.width) / static_cast<float>(size.height);
        const float f = 1.0f / std::tan(kFieldOfView / 2);
        ngen::renderer::Matrix4 projection{};
        projection[0] = f / aspect;
        projection[5] = -f;
        projection[10] = kNear / (kFar - kNear);
        projection[11] = -1;
        projection[14] = kNear * kFar / (kFar - kNear);
        return projection;
    }
} // namespace example
