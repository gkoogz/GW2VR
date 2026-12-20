#pragma once
#include "DeskTurn.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace vr {
// CPU-only source poses, independent of the texture and mesh queues.
// The depth texture must keep its ORIGINAL lens and camera. Change only
// the observer around it. Never apply filtering to an input pixel.
struct TrackedView {
    float position[3]{};
    float desk=DeskTurn::unset;
    float x=-1,y=-1;
    bool valid{};
};

class CameraTrack {
    struct Key {
        double time{};
        TrackedView view;
    };
    Key previous_{},current_{};
    uint64_t generation_{};
    double interval_{};
public:
    static double now() {
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void record(uint64_t generation,double ms,const float* p,float desk,float x,float y) noexcept {
        if(!generation || !p || !std::isfinite(ms) || !std::isfinite(p[0]) ||
           !std::isfinite(p[1]) || !std::isfinite(p[2])) { *this={};return; }
        const auto& old=current_.view;
        const double dt=ms-current_.time;
        const bool adjacent=generation_==generation && dt>0 && dt<=65 &&
            std::isfinite(old.desk) && std::isfinite(desk) &&
            std::abs(std::remainder(desk-old.desk,6.28318530718f))<.55f &&
            std::hypot(p[0]-old.position[0],p[1]-old.position[1],p[2]-old.position[2])<6.f;
        previous_=adjacent ? current_ : Key{};
        interval_=adjacent ? (interval_?interval_+.12*(dt-interval_):dt) : 0;
        current_={ms,{{p[0],p[1],p[2]},desk,x,y,true}};
        generation_=generation;
    }
    TrackedView at(uint64_t generation,double ms) const noexcept {
        const auto age=ms-current_.time;
        if(generation!=generation_ || !(age>=0 && age<=100) || !current_.view.valid) return {};
        auto view=current_.view;
        if(previous_.view.valid) {
            // One source interval of interpolation fills the gaps between
            // game frames with a coherent position and yaw. No extrapolation
            // across stalls, teleports, map loads, or changes of reference.
            const auto& v=previous_.view;
            const auto dt=current_.time-previous_.time;
            const auto t=float(std::clamp((std::min(interval_,24.)-age)/dt,0.,1.));
            for(int k=0;k<3;++k) view.position[k]+=t*(v.position[k]-view.position[k]);
            view.desk=std::remainder(view.desk+t*std::remainder(v.desk-view.desk,6.28318530718f),6.28318530718f);
        }
        return view;
    }
};
} // namespace vr
