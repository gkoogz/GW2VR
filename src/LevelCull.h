#pragma once
#include "LiveSwitch.h"
#include <atomic>
#include <cmath>

namespace vr {
namespace switches {
// Off: every dynamic resolution level redraws all kept scenery, however small.
inline LiveSwitch levelSmall{"level-small"};
}
// What the owner called culling, per dynamic resolution level (the table is
// in DynamicLevels.h). Scenery the add-on keeps from earlier looks and
// redraws beside the game's own picture is left out while it looks smaller
// from the eye than this part of the eye's field of view. 0: all of it
// is redrawn. Set where settings are applied, read once per eye.
// Only what the add-on redraws: nothing in the game is touched.
inline std::atomic<float> keptSmallest{0};
inline std::atomic<unsigned long long> keptLeftOut{0}; // draws, since the start
inline float keptLimit() noexcept {
    return switches::levelSmall.on() ? keptSmallest.load(std::memory_order_relaxed) : 0.f;
}
// How large a box looks from the eye: the widest angle between two of its
// corners, as the square of its chord (2 sin of half the angle; for the
// sizes in question the angle itself). An angle from the eye does not
// change when the head turns, so a small object cannot come and go with
// the sway of a still head or on a turn, as its size on the flat eye
// picture would: there the same object is up to twice as large at the side
// as in the middle.
// Planes: the four sides of the eye as scenery::EyePlanes holds them
// (w+x, w-x, w+y, w-y over the box's four coordinates); left to up are
// the tangents of the eye's field of view, which turn a place in the
// picture into a direction. The corners of the box bound it exactly while
// all of them lie in front of the eye; otherwise the answer is -1 and the
// box is never small. The search ends at the first pair wider than `enough`,
// before the other corners are looked at.
template<class Planes,class Box>
float widthInEye(const Planes& p,const Box& box,float left,float right,float down,float up,
                 float enough=4.f) noexcept {
    if(!p.ready || !(right>left && up>down)) return -1;
    unsigned flat=0;
    for(unsigned i=0;i<4;++i) flat|=unsigned(box.low[i]==box.high[i])<<i;
    // The direction from the eye to one corner; false behind or beside the eye.
    const auto direction=[&](unsigned corner,float* way) noexcept {
        float x=0,y=0,w=0;
        for(unsigned i=0;i<4;++i) {
            const float v=(corner>>i&1) ? box.high[i] : box.low[i];
            x+=.5f*(p.plane[0][i]-p.plane[1][i])*v;
            y+=.5f*(p.plane[2][i]-p.plane[3][i])*v;
            w+=.5f*(p.plane[0][i]+p.plane[1][i])*v;
        }
        if(!(w>1.e-6f)) return false;
        x=.5f*(right+left+x/w*(right-left));
        y=.5f*(up+down+y/w*(up-down));
        if(!(x>-1.e6f && x<1.e6f && y>-1.e6f && y<1.e6f)) return false;
        const float length=1/std::sqrt(x*x+y*y+1);
        way[0]=x*length;way[1]=y*length;way[2]=length;
        return true;
    };
    const auto chord=[](const float* a,const float* b) noexcept {
        const float dx=a[0]-b[0],dy=a[1]-b[1],dz=a[2]-b[2];
        return dx*dx+dy*dy+dz*dz;
    };
    float way[16][3];
    // Two opposite corners first: nearly every box is known to be large
    // after them, and this runs for every kept draw of every eye.
    if(!direction(0,way[0]) || !direction(15&~flat,way[1])) return -1;
    float widest=chord(way[0],way[1]);
    if(widest>enough) return widest;
    unsigned count=2;
    for(unsigned corner=1;corner<(15&~flat);++corner) {
        if(corner&flat) continue; // the same place as the corner without that bit
        if(!direction(corner,way[count])) return -1;
        ++count;
    }
    for(unsigned a=0;a<count;++a) for(unsigned b=a+1;b<count;++b) {
        const float c=chord(way[a],way[b]);
        if(c>widest && (widest=c)>enough) return widest;
    }
    return widest;
}
// `limit` is a part of the eye's field of view from left to right, as the
// table of the levels gives it.
template<class Planes,class Box>
bool smallInEye(const Planes& p,const Box& box,float limit,float left,float right,float down,float up) noexcept {
    if(!(limit>0)) return false;
    const float most=limit*(right-left),width=widthInEye(p,box,left,right,down,up,most*most);
    return width>=0 && width<most*most;
}
} // namespace vr
