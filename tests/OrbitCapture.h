#pragma once
#include "AngleSweep.h"
#include <atomic>
namespace vr {
// A fixed third-person pitch makes a true 180 degree horizontal pan look
// much smaller in 3D. Use horizontal heading for the four capture sectors.
inline float orbitYaw(const good_render::Camera& anchor,const good_render::Camera& now) {
    const auto& a=anchor.front;
    const auto& b=now.front;
    if(!(std::hypot(a[0],a[2])>.2f && std::hypot(b[0],b[2])>.2f)) return -1;
    auto y=57.295779513f*std::atan2(a[2]*b[0]-a[0]*b[2],a[0]*b[0]+a[2]*b[2]);
    return std::isfinite(y)?(y<0?360.f+y:y):-1.f;
}
// Fit a common orbit pivot along two measured camera rays. Reject
// nearly parallel views, implausible zoom and major camera translation.
inline float orbitRange(const good_render::Camera& a,const good_render::Camera& b) {
    CameraDelta d;
    if(!relativeCamera(a,b,d) || d.rotation[8]>-.45f) return 0;
    float x=0,y=0;
    for(int i=0;i<3;++i) {
        const float f=a.front[i]-b.front[i];
        x+=(b.position[i]-a.position[i])*f;
        y+=f*f;
    }
    const float range=x/y;
    if(!(range>=1 && range<=25.f)) return 0;
    float residual=0;
    for(int i=0;i<3;++i) {
        const float delta=b.position[i]-a.position[i]-range*(a.front[i]-b.front[i]);
        residual+=delta*delta;
    }
    return residual<=std::max(4.f,.09f*range*range)?range:0.f;
}
inline void moveObserver(Eye& eye,float metres) {
    if(!(metres>0 && metres<=18.f)) return;
    // Translate in the initial camera frame, independently of head yaw.
    eye.position[2]-=metres;
    eye.position[1]-=.20f*metres;
}
inline bool nearStart(const good_render::Camera& anchor,const good_render::Camera& current) {
    float distance{};
    const auto turn=AngleSweep::separation(anchor,current,distance);
    return turn>=0 && turn<10 && distance<3.f;
}
struct OrbitGate {
    good_render::Camera origin{},candidate{};
    unsigned saved{},sector{};
    float yaw{},offset{},distance{};
    uint64_t since{},last{};
    bool begin(const good_render::Camera& c) {
        CameraDelta d;
        if(orbitYaw(c,c)<0 || !relativeCamera(c,c,d)) return false;
        origin=c;saved=1;
        return true;
    }
    bool observe(const good_render::Camera& camera,uint64_t now) {
        yaw=orbitYaw(origin,camera);
        if(yaw<0 || !saved || AngleSweep::separation(camera,origin,distance)<0 || distance>42.f) {
            since=0;return false;
        }
        sector=unsigned(std::round(yaw/90.f))%4;
        offset=std::remainder(yaw-90.f*sector,360.f);
        if((saved&(1u<<sector)) || std::abs(offset)>13.f) {since=0;return false;}
        float motion{};
        if(!since || now<last || now-last>200 || AngleSweep::separation(camera,candidate,motion)>.8f || motion>.15f) {
            since=now; candidate=camera;
        }
        last=now;
        return now-since>=400;
    }
    unsigned views() const {return (saved&1)+((saved>>1)&1)+((saved>>2)&1)+((saved>>3)&1);}
};
#ifdef GW2VR_SIM_PAN
// The XR worker can keep a private scene pair while the producer is
// calibrating the same observation. No COM pointer crosses this boundary.
struct OrbitSignals {
    std::atomic<unsigned> requested{},colors{},meshes{},finished{},submitted{};
};
inline OrbitSignals orbit;
#endif
}
