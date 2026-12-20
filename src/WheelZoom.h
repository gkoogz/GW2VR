#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// Third-person camera displacement in the game's orbit frame, in metres.
// Horizontal projection discards shoulder offset. Dividing by cos(pitch)
// removes the orbit arc, so looking up does not look like zooming in.
struct OrbitSample {
    float reach{},rise{},side{};
    bool valid{};
    static OrbitSample read(const float* position,const float* front,const float* avatar) noexcept {
        const float flat=std::hypot(front[0],front[2]);
        if(!(flat>.05f)) return {};
        const float dx=position[0]-avatar[0],dz=position[2]-avatar[2];
        const float back=-(dx*front[0]+dz*front[2])/flat;
        const float arm=back/flat;
        OrbitSample s{arm,position[1]-avatar[1]+arm*front[1],
                      (dx*front[2]-dz*front[0])/flat,true};
        if(!(arm>=-.25f && std::hypot(arm,s.rise,s.side)<=42.f)) return {};
        return s;
    }
};

// Fixed Mode keeps a measured distance in metres. A wheel packet only
// authorizes a short measurement window. Windows may deliver both raw
// and translated wheel messages, so never count notches or multiply
// distance ratios. Native zoom limits and GW2 sensitivity still apply.
class WheelZoom {
    OrbitSample target_{};
    uint64_t last_{},gesture_{},moving_{},paused_{};
    int pending_{};
    void cancel() noexcept {gesture_=moving_=0;pending_=0;}
public:
    OrbitSample target() const noexcept {return target_;}
    void reset() noexcept {*this={};}
    // A return from a menu or lost focus must keep the previous distance.
    // Forget any gesture already in flight, including a delayed packet.
    void pause(uint64_t now=0) noexcept {
        paused_=std::max(now,last_);
        last_=0;
        cancel();
    }
    void observe(OrbitSample orbit,uint64_t now,uint64_t wheel) noexcept {
        if(last_ && (now<last_ || now-last_>250)) pause(last_);
        if(gesture_ && (now<gesture_ || now-gesture_>700 ||
           (moving_ ? now-moving_>145 : now-gesture_>225))) cancel();
        if(wheel && wheel>=paused_ && wheel<=now && now-wheel<=200) {
            gesture_=wheel;
            moving_=0;
        }
        // A skipped world sample need not lose the next real scroll.
        if(!orbit.valid || !(orbit.reach>=-.25f &&
           std::hypot(orbit.reach,orbit.rise,orbit.side)<=42.f)) return;
        last_=now;
        if(!target_.valid) {target_=orbit;return;}
        if(!gesture_) return;
        // Compare with our last confirmed orbit, never the transient
        // radius after switching focus or passing close to a wall.
        const float diff=orbit.reach-target_.reach;
        if(std::abs(diff)<std::max(.025f,.003f*target_.reach)) {pending_=0;return;}
        const int direction=diff>0?1:-1;
        if(!moving_ && direction!=pending_) {pending_=direction;return;}
        target_=orbit;
        moving_=now;
        pending_=0;
    }
};

// Ease only a verified change of zoom. Both eyes share one value.
// Use a high-resolution frame clock, independent of the scene packet rate.
class ZoomSmoothing {
    OrbitSample value_{};
    double last_{};
public:
    OrbitSample pair(OrbitSample target,double ms) noexcept {
        if(!target.valid) {*this={};return {};}
        if(!value_.valid || ms<last_ || ms-last_>250) value_=target;
        else if(ms>last_) {
            const float alpha=float(-std::expm1((last_-ms)/42.));
            const auto step=[&](float& value,float goal) {
                value+=(goal-value)*alpha;
                if(std::abs(value-goal)<.0001f) value=goal;
            };
            step(value_.reach,target.reach);
            step(value_.rise,target.rise);
            step(value_.side,target.side);
        }
        last_=ms;
        return value_;
    }
};
} // namespace vr
