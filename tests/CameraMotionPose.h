#pragma once
// Opt-in trajectory for the simulator. Exercise each independent axis and
// allow the real game's camera time to settle. No movement or action binds.
#include "FakeXR.h"
#include <algorithm>
#include <cmath>

namespace vr::audit::motion {
inline bool cameraTest{};
inline fake::Head cameraPose(double seconds) noexcept {
    // Seconds, yaw, pitch and roll in degrees, then local metres.
    struct Stop { double t; float yaw,pitch=0,roll=0,x=0,y=0,z=0; };
    static constexpr Stop route[]={
        {0,0},{3,0},
        {4,0,0,9,.18f,.08f,.06f},{5.5,0,0,9,.18f,.08f,.06f},
        {6.2,0},{6.5,0},
        {7.6,30},{9,30},
        {10.7,75},{12.4,75},
        {14,120},{15.7,120},
        {18.2,0},{19,0},
        {20.3,0,24},{22,0,24},
        {23.9,-46,-13},{25.8,-46,-13},
        {27.8,0},{30,0}
    };
    fake::Head h{};
    if(!(seconds>0 && seconds<30))return h;
    for(unsigned i=1;i<sizeof(route)/sizeof(*route);++i) {
        const auto &a=route[i-1],&b=route[i];
        if(seconds>b.t)continue;
        const auto t=float((seconds-a.t)/(b.t-a.t));
        const auto w=t*t*(3-2*t);
        auto sample=[w](float from,float to){return from+(to-from)*w;};
        constexpr float rad=.01745329252f;
        h.yaw=rad*sample(a.yaw,b.yaw);
        h.pitch=rad*sample(a.pitch,b.pitch);
        h.roll=rad*sample(a.roll,b.roll);
        h.x=sample(a.x,b.x);
        h.y=sample(a.y,b.y);
        h.z=sample(a.z,b.z);
        break;
    }
    return h;
}
} // namespace vr::audit::motion
