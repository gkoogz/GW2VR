#pragma once
#include <algorithm>
#include <cmath>

namespace vr {
// The game's keyboard turn comes in steps (often 4.8 degrees). Preserve
// those exact inputs and their body feedback. Reconstruct only the view
// between the steps, from the horizontal mouse travel that caused them.
class PresentedTurn {
    static constexpr float deg=.01745329252f;
    float offset_{},rate_{},requested_{},acknowledged_{};
    double began_{},response_{},moved_{},last_{};
    bool active_{};
public:
    float bias() const noexcept {return offset_;}
    float speed(float raw) const noexcept {return raw && raw*rate_>=0 ? rate_ : 0;}
    void sample(double seconds,float amount,float confirmed) noexcept {
        const double ms=seconds*1000.;
        if(!std::isfinite(ms)) {*this={};return;}
        double dt=last_ ? ms-last_ : 0.;
        if(!dt && !amount && !confirmed) {last_=ms;return;}
        if(dt<0 || !std::isfinite(amount) || !std::isfinite(confirmed)) {
            *this={};last_=ms;return;
        }
        if(dt>100) {
            // Keep continuity through the same 100 ms as CameraTrack.
            // Discard a pre-hitch estimate. A new stroke has already
            // passed capture checks and still deserves its first frame.
            *this={};dt=0;confirmed=0;
        }
        last_=ms;
        if(amount) {
            if(!active_) began_=ms;
            if(ms-moved_>100.)requested_=offset_;
            active_=true;moved_=ms;
        }
        if(!active_) return;
        const float before=offset_;
        // Before the first body response show at most one coarse
        // movement tick. Let a confirmed drag span uneven key updates.
        // Keep the reserve over two slow acknowledgement intervals.
        // Lose it gradually and restore the one-tick limit by 237 ms.
        if(confirmed) {
            response_=ms;
            acknowledged_+=std::abs(confirmed);
        }
        const auto age=ms-response_;
        const float recent=response_>0 ? std::clamp(float((237.-age)/68.),0.f,1.f) : 0.f;
        // The first few steps of a fast flick often outrun the turn
        // keys. Expand only for a sustained drag, never on its first tick.
        const float sustained=std::clamp(float((ms-began_-120.)/100.),0.f,1.f);
        const float travel=std::clamp((acknowledged_/deg-9.f)/8.f,0.f,1.f);
        const float bound=(4.8f+3.6f*recent*sustained+5.8f*travel*recent)*deg;
        // Don't discard the mouse counts between two body samples
        // when the visible preview reaches its travel limit. Keep this
        // balance for presentation only. Counter-steering wins immediately.
        if(amount*(requested_-offset_)<0) requested_=offset_;
        constexpr float inFlight=(15.f+2*4.8f)*deg;
        requested_=std::clamp(requested_+amount-confirmed,-inFlight,inFlight);
        const float direct=before+amount-confirmed;
        // Limit reconciliation of temporarily clipped input to 23 deg/s.
        const float catchUp=float(dt)*.023f*deg;
        offset_=std::clamp(direct+std::clamp(requested_-direct,-catchUp,catchUp),-bound,bound);
        if(ms-moved_>50.) {
            // Blend out the final sub-tick difference while the game
            // finishes the turn. Do not wait and then snap back at rest.
            const float t=std::clamp(float((ms-moved_-50.)/87.),0.f,1.f);
            offset_*=1-t*t*(3-2*t);
            if(t==1.f) {
                active_=false;
                response_=acknowledged_=requested_=0;
            }
        }
        if(dt>=2.0) {
            const float velocity=std::clamp(float((offset_-before+confirmed)*1000/dt),-3.2f,3.2f);
            const double lag=velocity*rate_<=0 ? 9. : 21.;
            rate_+=float(dt/(lag+dt))*(velocity-rate_);
        }
        if(!active_) rate_=0;
    }
};
} // namespace vr
