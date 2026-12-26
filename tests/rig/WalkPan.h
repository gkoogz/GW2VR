#pragma once
#include "../../src/SplitTurn.h"
#include <atomic>
#include <chrono>

// One attended simulation of a hand moving the desk view while walking.
// Lives only in the desk rig. Does not create a grip, button, movement,
// turn request or input event. A physical hand always wins. The simulated
// head and the real game camera keep their normal paths.
namespace rig {
inline std::atomic<double> walkPanStart{};
inline double secondsForPan() noexcept {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct WalkPan {
    struct Sample {float delta{},rate{};bool active{};};
    vr::SplitTurn follow{};
    double start{},last{};
    int count{};
    bool finished{};
    Sample update(double request,double now,bool blocked) noexcept {
        if(!(request>0) || !std::isfinite(now) || !std::isfinite(request)) return {};
        if(request!=start) {
            *this=WalkPan{};
            start=request;
        }
        const auto dt=now-request;
        // Never "catch up" a missed swing after a stall or a focus loss.
        if(blocked || dt<0 || dt>1.35 || (!last && dt>.22) || (last && (now-last>.12 || now<last)))
            finished=true;
        if(finished || now==last) return {};
        last=now;
        // A zero velocity start and finish. One reversal in each direction.
        const double u=std::clamp((dt-.080)/1.100,0.,1.);
        const double s=std::sin(6.283185307179586*u);
        const int x=int(std::lround(70*s*s*s));
        const auto delta=vr::SplitTurn::strokeAngle(x-count,.22f);
        count=x;
        const auto response=follow.update(now,0,0,false,delta);
        if(dt>=1.18) finished=true;
        return {delta,response.rate,true};
    }
};
} // namespace rig
