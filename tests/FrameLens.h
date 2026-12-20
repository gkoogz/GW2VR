#pragma once
#include <cmath>

namespace vr::audit {
// SteamVR projection and eye transforms measured on the connected Frame.
// These describe submitted rectangles, not an optical visibility mask.
// GetProjectionMatrix validates -Y for the third raw tangent. OpenXR
// XrFovf instead orders the upper angle before the lower angle.
// This profile belongs only to the simulator. The live renderer always
// takes XrView::fov and XrView::pose from xrLocateViews.
struct FrameLens {
    float left,right,down,up,x;
    template<class Fov> Fov angles() const noexcept {
        return {std::atan(left),std::atan(right),std::atan(up),std::atan(down)};
    }
};
inline constexpr FrameLens frameLenses[2]{
    {-1.70475388f,1.18675280f,-1.74230456f,1.16351247f,-.03201989f},
    {-1.21580529f,1.66785502f,-1.72402573f,1.17566109f, .03201989f}
};
} // namespace vr::audit
