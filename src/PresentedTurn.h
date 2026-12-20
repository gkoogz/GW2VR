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
    double moved_{},last_{};
    bool active_{};
public:
    float bias() const noexcept {return offset_;}
    float speed(float raw) const noexcept {return raw && raw*rate_>=0 ? rate_ : 0;}
    void sample(double seconds,float amount,float confirmed) noexcept {
        const double ms=seconds*1000.;
        if(!std::isfinite(ms)) {*this={};return;}
        const double dt=last_ ? ms-last_ : 0.;
        if(!dt && !amount && !confirmed) {last_=ms;return;}
        if(!(dt>=0 && dt<=85) || !std::isfinite(amount) || !std::isfinite(confirmed)) {
            *this={};last_=ms;return;
        }
        last_=ms;
        if(amount) {active_=true;moved_=ms;}
        if(!active_) return;
        const float before=offset_;
        offset_=std::clamp((offset_+amount-confirmed)*float(std::exp(-dt/410.)),-4.8f*deg,4.8f*deg);
        if(ms-moved_>32.) {
            offset_*=float(std::exp(-dt/45.));
            if(std::abs(offset_)<.02f*deg || ms-moved_>230.) {offset_=0;active_=false;}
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
