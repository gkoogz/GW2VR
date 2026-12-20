#pragma once

#include <cmath>
#include <limits>

namespace vr {
// The private source-depth replay uses D32_FLOAT. A viewport ending
// at 1 would discard a z=w triangle in a LESS test against the clear
// value. Scaling by half is exact for normal floats and leaves the
// entire closed clip range distinguishable from an untouched pixel.
struct SurfaceDepth {
    static constexpr float end=.5f;
    static constexpr float clipTolerance=2*std::numeric_limits<float>::epsilon();
    static bool farPlane(float slope,float offset,float distance) noexcept {
        return slope>=1 && offset<0 && distance>0 && std::isfinite(distance) &&
            std::abs((slope-1.f)+offset/distance)<1.e-6f;
    }
};
} // namespace vr
