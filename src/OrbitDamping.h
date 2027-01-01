#pragma once
#include <cmath>
#include <cstdint>

namespace vr {
// Offset from the physical binocular direction to the orbit pivot in
// desk space, in radians. This value travels with the request for both
// eyes. Never rotate a display eye, HUD, pointer or hand by this amount.
struct OrbitOffset {
    float yaw{},pitch{};

    // The camera controller consumes both angles and a quaternion.
    // Rotate about desk vertical, then pitch about the new horizontal
    // right axis. Carry the original roll through the change of basis.
    void apply(float heading,float* q) const noexcept {
        if(!yaw && !pitch)return;
        const float half=.5f*yaw,angle=heading+half;
        const float sp=std::sin(.5f*pitch),cp=std::cos(.5f*pitch);
        const float x=sp*std::cos(angle),y=cp*std::sin(half),z=-sp*std::sin(angle),w=cp*std::cos(half);
        const float a=q[0],b=q[1],c=q[2],d=q[3];
        q[0]=w*a+x*d+y*c-z*b;
        q[1]=w*b+y*d+z*a-x*c;
        q[2]=w*c+z*d+x*b-y*a;
        q[3]=w*d-x*a-y*b-z*c;
    }
    void steer(float& left,float& forward) const noexcept {
        if(!yaw)return;
        const float c=std::cos(yaw),s=std::sin(yaw),l=left;
        left=l*c+forward*s;
        forward=forward*c-l*s;
    }
};

struct OrbitDamping {
    struct Source {
        uint64_t generation{};
        unsigned mode{};
        bool operator==(const Source& other) const noexcept {
            return generation==other.generation && mode==other.mode;
        }
    };
    static constexpr float tau=.075f;
    static constexpr float degree=.01745329252f;
    // A fraction of the gap to the last filtered absolute angle, never
    // a dead band on incremental turns. Quiet errors decay on the XR
    // clock. A deliberate turn bypasses the low pass on that axis.
    static float residual(float gap,float retain) noexcept {
        const float mag=std::abs(gap);
        if(mag>=.60f*degree || mag<.0000005f)return 0;
        const float t=gap/(.19f*degree),v=t*t;
        const float release=mag<.30f*degree ? 1.f:(.60f*degree-mag)/(.30f*degree);
        return retain*gap*release/std::sqrt(1+v*v);
    }
    // Use velocity of the physical pose for the escape condition.
    // Filtered velocity would make the same turn feel different across
    // refresh rates and would allow the filter to slow its own release.
    static float follow(float motion,float dt) noexcept {
        const float speed=std::abs(motion)/(dt*degree);
        if(speed<=7.5f)return 1;
        if(speed>=36.f)return 0;
        const float u=(speed-7.5f)/(36.f-7.5f);
        return 1-u*u*(3-2*u);
    }
    static OrbitOffset step(float fromYaw,float fromPitch,float yaw,float pitch,
                            float previousYaw,float previousPitch,float dt) noexcept {
        if(!(dt>0 && dt<.075f && std::abs(pitch)<1.40f && std::abs(fromPitch)<1.40f) ||
           !std::isfinite(yaw) || !std::isfinite(fromYaw))return {};
        const auto retain=std::exp(-dt/tau);
        const auto dy=std::remainder(previousYaw-yaw,6.28318530718f);
        return {residual(std::remainder(fromYaw-yaw,6.28318530718f),retain*follow(dy,dt)),
                residual(fromPitch-pitch,retain*follow(previousPitch-pitch,dt))};
    }
};
} // namespace vr
