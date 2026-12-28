#pragma once
#include "HudPlacement.h"

namespace vr {
// Eye displacement tangent to the character panel, divided by the distance
// to the preview. Defaults are only for startup before the first XR pair.
// No game-camera input or headset rotation is manufactured from this data.
struct PortraitView {
    static constexpr float initial=.032f/1.8f;
    float lx=-initial,ly=0,rx=initial,ry=0;
    static PortraitView measure(const HudPlacement& panel,const Eye& l,const Eye& r,float scale) noexcept {
        if(!(scale>0 && panel.halfWidth>0 && panel.halfHeight>0))return {};
        const auto center=panel.placed(.5f,.5f);
        const float distance=std::hypot(center.y,center.z);
        if(!std::isfinite(distance) || distance<.1f)return {};
        float middle[3]{},half[3]{};
        for(unsigned i=0;i<3;++i) {
            middle[i]=.5f*scale*(l.position[i]+r.position[i]);
            half[i]=.5f*scale*(r.position[i]-l.position[i]);
            if(!std::isfinite(middle[i]) || !std::isfinite(half[i]))return {};
        }
        const float baseline=std::hypot(half[0],half[1],half[2]);
        if(!(baseline>=.016f && baseline<=.05f))return {};
        // Clamp only the common translation. Clamping individual eyes
        // would collapse or invert stereo when leaning across the centre.
        // Eye space looks along -Z, while panel depth increases along +Z.
        const float x=middle[0],y=middle[1]*panel.cosine-middle[2]*panel.sine;
        const float gain=.145f/std::max(.145f,std::hypot(x,y));
        const float bx=half[0],by=half[1]*panel.cosine-half[2]*panel.sine;
        const float k=1.f/std::max(1.45f,distance);
        const float ky=k/panel.stretch(.5f);
        return {(gain*x-bx)*k,(gain*y-by)*ky,(gain*x+bx)*k,(gain*y+by)*ky};
    }
};
static_assert(sizeof(PortraitView)==16);
} // namespace vr
