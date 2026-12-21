#pragma once
#include <algorithm>
#include <cmath>

namespace vr {
// The game's keyboard turn comes in steps (often 4.8 degrees). Preserve
// those exact inputs and their body feedback. Reconstruct only the view
// between the steps, from the horizontal mouse travel that caused them.
class PresentedTurn {
    static constexpr float deg=.01745329252f;
    float offset_{},rate_{};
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
        if(dt>85) {
            // Discard a pre-hitch estimate. A new stroke has already
            // passed capture checks and still deserves its first frame.
            *this={};dt=0;confirmed=0;
        }
        last_=ms;
        if(amount) {
            if(!active_) began_=ms;
            active_=true;moved_=ms;
        }
        if(!active_) return;
        const float before=offset_;
        // Before the first body response show at most one coarse
        // movement tick. Let a confirmed drag span uneven key updates.
        // Lose the extra range gradually if the game stops answering.
        if(confirmed) response_=ms;
        const auto age=ms-response_;
        const float recent=response_>0 ? std::clamp(float((195.-age)/108.),0.f,1.f) : 0.f;
        // The first few steps of a fast flick often outrun the turn
        // keys. Expand only for a sustained drag, never on its first tick.
        const float sustained=std::clamp(float((ms-began_-120.)/100.),0.f,1.f);
        const float bound=(4.8f+3.6f*recent*sustained)*deg;
        // A confirmed long pan should follow the mouse, without pulling
        // toward every keyboard step. Still enforce the per-grip bounds.
        offset_=std::clamp((offset_+amount-confirmed)*float(std::exp(-dt/3000.)),-bound,bound);
        if(ms-moved_>42.) {
            offset_*=float(std::exp(-dt/55.));
            if(std::abs(offset_)<.02f*deg || ms-moved_>230.) {offset_=0;active_=false;response_=0;}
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
