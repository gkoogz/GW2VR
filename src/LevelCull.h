#pragma once
#include "LiveSwitch.h"
#include <atomic>

namespace vr {
namespace switches {
// Off: every dynamic resolution level redraws all kept scenery, however small.
inline LiveSwitch levelSmall{"level-small"};
}
// What the owner called culling, per dynamic resolution level (the table is
// in DynamicLevels.h). Scenery the add-on keeps from earlier looks and
// redraws beside the game's own picture is left out while it is smaller
// than this part of the eye picture, in width and in height. 0: all of it
// is redrawn. Set where settings are applied, read once per eye.
// Only what the add-on redraws: nothing in the game is touched.
inline std::atomic<float> keptSmallest{0};
inline std::atomic<unsigned long long> keptLeftOut{0}; // draws, since the start
inline float keptLimit() noexcept {
    return switches::levelSmall.on() ? keptSmallest.load(std::memory_order_relaxed) : 0.f;
}
// Planes: the four sides of the eye as scenery::EyePlanes holds them
// (w+x, w-x, w+y, w-y over the box's four coordinates). The sixteen corners
// of the box bound its picture exactly while all of them lie in front of
// the eye. A box that reaches beside or behind the eye is never small.
template<class Planes,class Box>
bool smallInEye(const Planes& p,const Box& box,float limit) noexcept {
    if(!(limit>0) || !p.ready) return false;
    float low[2]{1.e9f,1.e9f},high[2]{-1.e9f,-1.e9f};
    for(unsigned corner=0;corner<16;++corner) {
        float x=0,y=0,w=0;
        for(unsigned i=0;i<4;++i) {
            const float v=(corner>>i&1) ? box.high[i] : box.low[i];
            x+=.5f*(p.plane[0][i]-p.plane[1][i])*v;
            y+=.5f*(p.plane[2][i]-p.plane[3][i])*v;
            w+=.5f*(p.plane[0][i]+p.plane[1][i])*v;
        }
        if(!(w>1.e-6f)) return false;
        x/=w;y/=w;
        if(!(x>-1.e6f && x<1.e6f && y>-1.e6f && y<1.e6f)) return false;
        if(x<low[0]) low[0]=x;
        if(x>high[0]) high[0]=x;
        if(y<low[1]) low[1]=y;
        if(y>high[1]) high[1]=y;
    }
    // The whole picture is 2 wide and 2 high in these units.
    return high[0]-low[0]<2*limit && high[1]-low[1]<2*limit;
}
} // namespace vr
