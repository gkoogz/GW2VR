#pragma once
#include "FakeXR.h"
#include "CameraMotionPose.h"
#include <algorithm>
#include <cmath>

namespace vr::audit::motion {
// Seconds since the first usable pair. Wait for the game to settle, look
// in a gentle circle, then make one faster side-to-side turn. End at rest.
// The character does not move. Angles are radians and distances are metres.
inline constexpr double duration=30.;
inline bool fast{},glance{};
// Reproducible checks at fixed peak velocities. A short acceleration
// ramp at each end leaves both the prediction error at a stop and a
// steady-speed interval observable. No game bindings or avatar movement.
inline fake::Head glancePose(double t) noexcept {
    fake::Head p;
    if(!(t>=9. && t<27.))return p;
    const double speed=t<15.?60.:t<21.?120.:200.;
    const double within=std::fmod(t-9.,6.);
    constexpr double ramp=.12, rad=.017453292519943295;
    constexpr struct {double start, distance;} strokes[]={
        {.2,36.},{1.4,-72.},{3.1,36.},{4.2,-36.},{5.2,36.}
    };
    double angle=0;
    for(const auto& stroke:strokes) {
        const double s=within-stroke.start;
        if(s<=0)break;
        const double length=std::abs(stroke.distance), elapsed=length/speed+ramp;
        const double remain=elapsed-s;
        const double done=s>=elapsed?length:
            s<ramp?speed*s*s/(2*ramp):
            remain<ramp?length-speed*remain*remain/(2*ramp):speed*(s-.5*ramp);
        angle+=std::copysign(done,stroke.distance);
    }
    p.yaw=float(angle*rad);
    p.x=.086f*std::sin(p.yaw);
    p.z=.086f*(1-std::cos(p.yaw));
    return p;
}
inline fake::Head pose(double t) noexcept {
    if(cameraTest)return cameraPose(t);
    if(glance)return glancePose(t);
    fake::Head p;
    const auto wave=[](double seconds,double laps) {
        return float(seconds*6.283185307179586* laps);
    };
    if(t>=9 && t<19) {
        const double s=t-9;
        const float angle=wave(s,.40);
        const float w=std::sin(wave(std::min({s,10-s,1.}),.25));
        const float v=w*w;
        p.yaw=.22f*v*std::sin(angle);
        p.pitch=.147f*v*std::cos(angle);
        p.roll=.049f*v*std::sin(angle+.7f);
        p.x=.047f*v*std::sin(angle+.19f);
        p.y=.028f*v*std::cos(angle+.4f);
        p.z=.019f*v*std::sin(2*angle);
    } else if(t>=19 && t<27) {
        const double s=t-19;
        const float w=std::sin(wave(std::min({s,8-s,1.}),.25));
        const float v=w*w;
        const float a=wave(s,fast?.6:.25);
        p.yaw=1.25f*v*std::sin(a);
        p.pitch=.064f*v*std::sin(a*2);
        p.x=.086f*std::sin(p.yaw);
        p.z=.086f*(1-std::cos(p.yaw));
    }
    return p;
}

// The simulator must not give the world worker perfect foreknowledge
// of a turn. Extrapolate from the recent past, including at reversals.
inline fake::Head predict(double t,double ahead) noexcept {
    auto p=pose(t);
    if(ahead<=0) return p;
    const auto prior=pose(t-.011);
    const float step=float(std::min(.07,ahead)/.011);
    for(auto member:{&fake::Head::yaw,&fake::Head::pitch,&fake::Head::roll,
                     &fake::Head::x,&fake::Head::y,&fake::Head::z})
        p.*member+=(p.*member-prior.*member)*step;
    return p;
}
} // namespace vr::audit::motion
