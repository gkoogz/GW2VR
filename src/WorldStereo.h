#pragma once
#include "View.h"
#include <cmath>

namespace vr {
// Stereo for the game world only. Input and XR submission always use the
// original views. Move each scene eye away from the cyclopean midpoint
// along the actual binocular axis (including head roll and yaw). Changing
// the room scale here would also amplify lean and displace controls.
struct WorldStereo {
    static constexpr unsigned normal=100,maximum=120;
    static constexpr unsigned valid(unsigned percent) noexcept {
        return percent>=normal && percent<=maximum ? percent : normal;
    }
    static constexpr float gain(unsigned percent) noexcept {
        return float(valid(percent))/float(normal);
    }
    // Lighting and labels reconstruct the observer from a scene eye. The
    // hand and menus are physical objects. Keep both distances together
    // so rendering from a predicted pose cannot mix in another sample.
    struct Offset {
        float scene{},hand{};
        constexpr Offset(float both=0) noexcept:scene(both),hand(both) {}
        constexpr Offset(float world,float physical) noexcept:scene(world),hand(physical) {}
    };
    Eye eyes[2];
    WorldStereo()=default;
    WorldStereo(const Eye& left,const Eye& right,unsigned percent) noexcept:eyes{left,right} {
        float half[3]{};
        for(unsigned j=0;j<3;++j)half[j]=.5f*(right.position[j]-left.position[j]);
        const float physical=std::hypot(half[0],half[1],half[2]);
        if(!std::isfinite(physical))return;
        const float amount=gain(percent);
        distance_={physical*amount,physical};
        if(amount==1.f)return;
        for(unsigned j=0;j<3;++j) {
            const float extra=(amount-1.f)*half[j];
            eyes[0].position[j]-=extra;
            eyes[1].position[j]+=extra;
        }
    }
    Offset offset(unsigned i) const noexcept {
        return i?distance_:Offset{-distance_.scene,-distance_.hand};
    }
private:
    Offset distance_;
};
} // namespace vr
