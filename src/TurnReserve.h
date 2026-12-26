#pragma once
#include "LiveSwitch.h"
#include <algorithm>
#include <cmath>

namespace vr {
namespace switches {
inline LiveSwitch turnReserve{"turn-reserve",false};
}

// The integrator already estimates travel during a new scene's delivery.
// This can relax its old clipping limit on a sustained turn. It cannot
// create a turn, predict past braking, change the gaze, or spend a larger
// movement budget. Radians, seconds.
struct TurnReserve {
    double duration{},previous{},peak{};
    double allowance(double dt,double rate,double filtered,double age,bool tracking) noexcept {
        constexpr double rad=.017453292519943295;
        if(!tracking || !(dt>=.003 && dt<=.055) ||
           !(age>.025 && age<=.16) || !(std::abs(rate)<=8.) || !(std::abs(filtered)<=8.) ||
           rate*filtered<=0 || std::min(std::abs(rate),std::abs(filtered))<1.5) {
            *this={};
            return 0.;
        }
        const bool same=rate*previous>0;
        if(!same) { duration=0; peak=0; }
        const double magnitude=std::min(std::abs(rate),std::abs(filtered));
        duration=std::min(.080,duration+dt);
        peak=std::max(magnitude,peak*std::exp(-dt/.20));
        previous=rate;
        if(!same) return 0.;
        const double ramp=std::clamp((duration-.025)/.045,0.,1.);
        const double brake=std::clamp((magnitude/peak-.66)/.28,0.,1.);
        const double fast=std::clamp((magnitude-1.5)/2.5,0.,1.);
        return ramp*brake*fast*std::min(6*rad,magnitude*std::min(.062,age-.025));
    }
};
} // namespace vr
