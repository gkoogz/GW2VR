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

// Observe the actual GW2 camera. A wheel packet only opens a short window
// for a *measured* zoom. Never accumulate wheel notches, synthesize input,
// or permanently copy an orbit caused by head look or terrain collision.
class WheelZoom {
    uint64_t last_{},gesture_{},moving_{};
    float previous_{},base_{},expected_{},ratio_=1.f;
    int pending_{};
public:
    float ratio() const noexcept {return ratio_;}
    void reset() noexcept {*this={};}
    void pause() noexcept {
        last_=gesture_=moving_=0;
        pending_=0;
    }
    void observe(OrbitSample orbit,uint64_t now,uint64_t wheel) noexcept {
        if(!orbit.valid || !std::isfinite(orbit.reach)) {pause();return;}
        const float arm=std::max(.5f,orbit.reach);
        if(last_ && (now<last_ || now-last_>250)) pause();
        if(gesture_ && (now-gesture_>700 || (moving_ ? now-moving_>145 : now-gesture_>225))) {
            gesture_=moving_=0;
            pending_=0;
        }
        if(last_ && wheel && wheel<=now && now-wheel<=200) {
            if(!gesture_) {
                // Rebase only if the orbit changed between gestures. Keep a
                // common reference for normal in/out trips to prevent drift.
                if(!base_ || std::abs(previous_-expected_)>std::max(.08f,.01f*expected_))
                    base_=previous_/ratio_;
                expected_=previous_;
            }
            gesture_=wheel;
            moving_=0;
        }
        last_=now;
        previous_=arm;
        if(!gesture_) return;
        const float diff=arm-expected_;
        if(std::abs(diff)<std::max(.025f,.003f*expected_)) {pending_=0;return;}
        // A single bad camera/avatar pair cannot change the seat. While a
        // real zoom is in progress, follow every subsequent game frame.
        const int direction=diff>0 ? 1 : -1;
        if(!moving_ && direction!=pending_) {pending_=direction;return;}
        expected_=arm;
        ratio_=std::clamp(arm/base_,.04f,2.f);
        moving_=now;
        pending_=0;
    }
};

// The XR thread advances the interpolation once per pair, even if the
// current world capture is reused. Never smooth eye pose or desk heading.
class ZoomSmoothing {
    float value_=1.f;
    uint64_t last_{};
public:
    float pair(float target,uint64_t now) noexcept {
        if(!(target>=.04f && target<=2.f)) {*this={};return 1.f;}
        if(!last_ || now<last_ || now-last_>250) value_=target;
        else if(value_!=target) {
            value_+=(target-value_)*(1.f-std::exp(-float(now-last_)/42.f));
            if(std::abs(value_-target)<.0001f) value_=target;
        }
        last_=now;
        return value_;
    }
};
} // namespace vr
