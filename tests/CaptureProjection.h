#pragma once
#include "View.h"
#include <cmath>
#include <cstdint>

namespace vr {
// One definition for the camera properties that invalidate every cached
// projection. Rotation, origin, character movement and roll are irrelevant.
struct CaptureProjection {
    uint32_t width{},height{};
    Lens lens{};
    float farZ{};

    static bool close(float value,float ref,float tolerance=.00001f) noexcept {
        return std::isfinite(value) && std::isfinite(ref) &&
               std::abs(value-ref)<=tolerance*std::abs(ref);
    }
    static bool sameLens(Lens a,Lens b) noexcept {
        return close(a.tanX,b.tanX) && close(a.tanY,b.tanY);
    }
    bool matches(const CaptureProjection& original) const noexcept {
        return width==original.width && height==original.height &&
               sameLens(lens,original.lens) && close(farZ,original.farZ);
    }
};
} // namespace vr
