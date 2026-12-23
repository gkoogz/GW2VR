#pragma once
#include <cmath>
#include <limits>

namespace vr {
// Source-thread control. The XR pose is never folded into the desk axis.
// Use absolute measured yaw to avoid accumulated mouse gain and wrap drift.
enum class DeskDrag { Disabled, Follow, FreeLook, Relative };
struct DeskTurn {
    static constexpr float unset=std::numeric_limits<float>::quiet_NaN();
    float yaw=unset,previous=unset;
    // One ownership decision for the real game and the message-queue
    // replay. A captured mouse drives a separate view. A native drag
    // contributes only its measured delta, never an XR steering stroke.
    static DeskDrag mode(bool enabled,bool captured,bool nativeDrag,bool tracking) noexcept {
        if(!enabled)return DeskDrag::Disabled;
        return captured || (tracking && !nativeDrag) ? DeskDrag::FreeLook:DeskDrag::Relative;
    }
    void reset() noexcept {yaw=previous=unset;}
    // No measured delta spans a gap in the same world's camera stream.
    void suspend() noexcept {previous=unset;}
    void steer(float delta) noexcept {
        if(std::isfinite(yaw) && std::isfinite(delta) && delta!=0.f)
            yaw=std::remainder(yaw+delta,6.28318530718f);
    }
    float sample(DeskDrag drag,float x,float z) noexcept {
        if(drag==DeskDrag::Disabled){reset();return unset;}
        const auto length=std::hypot(x,z);
        if(!(length>.05f && length<=1.025f)) return yaw;
        // Follow the final GW2 heading, including any camera smoothing.
        // No per-frame button polling or expiry window can drop a turn.
        const float actual=-std::atan2(x,z);
        if(!std::isfinite(yaw) || drag==DeskDrag::Follow) yaw=actual;
        else if(drag==DeskDrag::Relative && std::isfinite(previous))
            yaw=std::remainder(yaw+(actual-previous),6.28318530718f);
        previous=actual;
        return yaw;
    }
    // Exactly one commit per game frame. The presentation preview makes
    // the first mouse counts visible while the avatar catches up, but
    // must never enter the next game-side heading or be added twice.
    struct Output {float angle;bool pan;};
    Output present(DeskDrag drag,const float* front,float confirmed,float preview,bool pan) noexcept {
        steer(confirmed);
        if(!front) {
            if(drag==DeskDrag::Disabled)reset();
            return {unset,false};
        }
        float angle=sample(drag,front[0],front[2]);
        if(drag!=DeskDrag::FreeLook || !std::isfinite(angle))return {angle,false};
        if(std::isfinite(preview) && preview)angle=std::remainder(angle+preview,6.28318530718f);
        return {angle,pan};
    }
};
}
