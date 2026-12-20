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
    float feet[3]{};
    bool hasFeet{};
    uint64_t sourceTick{};
};

class CameraTrack {
    struct Key {
        double time{};
        TrackedView view;
    };
    Key previous_{},current_{};
    uint64_t generation_{};
    double interval_{};
    struct Foot {
        double time{};
        float p[3]{};
    };
    // MumbleLink can repeat a position across renders. The interval
    // between distinct samples describes walking better than Present.
    Foot from_{},to_{};
    double footInterval_{};
    bool footsteps_{};
    static float distance(const float* a,const float* b) noexcept {
        return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    }
    void positionAt(double ms,float* p) const noexcept {
        const float t=footInterval_>0 ? float(std::clamp(1.-(ms-to_.time)/footInterval_,0.,1.)) : 0.f;
        for(int k=0;k<3;++k) p[k]=to_.p[k]+t*(from_.p[k]-to_.p[k]);
    }
    void footsteps(double ms,const float* p,const float* feet,bool continuous) noexcept {
        if(!feet || !(distance(feet,p)<=42.f)) {
            footsteps_=false;
            footInterval_=0;
            return;
        }
        const auto dt=ms-to_.time;
        const bool join=continuous && footsteps_ && dt>0 && dt<=70;
        const auto step=distance(feet,to_.p);
        if(join && !step) return;
        if(join && step<=.28+.04*dt) {
            positionAt(ms,from_.p);
            footInterval_=std::min(42.,footInterval_ ? footInterval_+.2*(dt-footInterval_) : dt);
        } else footInterval_=0;
        to_={ms,{feet[0],feet[1],feet[2]}};
        footsteps_=true;
    }
public:
    static double now() {
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void record(uint64_t generation,double ms,const float* p,float desk,float x,float y,
                const float* feet=nullptr,uint64_t tick=0) noexcept {
        if(!generation || !p || !std::isfinite(ms) || !std::isfinite(p[0]) ||
           !std::isfinite(p[1]) || !std::isfinite(p[2])) { *this={};return; }
        const auto& old=current_.view;
        const double dt=ms-current_.time;
        const bool adjacent=generation_==generation && dt>0 && dt<=65 &&
            std::isfinite(old.desk) && std::isfinite(desk) &&
            std::abs(std::remainder(desk-old.desk,6.28318530718f))<.55f &&
            std::hypot(p[0]-old.position[0],p[1]-old.position[1],p[2]-old.position[2])<6.f;
        // A packet can arrive early, while the displayed view is still
        // travelling. Begin at the point already reached, without a jump
        // to the previous packet or a visible correction on arrival.
        previous_=adjacent ? Key{current_.time,at(generation,ms)} : Key{};
        interval_=adjacent ? (interval_?interval_+.12*(dt-interval_):dt) : 0;
        footsteps(ms,p,feet,adjacent);
        current_={ms,{{p[0],p[1],p[2]},desk,x,y,true}};
        current_.view.sourceTick=tick;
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
            const auto t=float(std::max(1.-age/std::min(interval_,34.),0.));
            for(int k=0;k<3;++k) view.position[k]+=t*(v.position[k]-view.position[k]);
            view.desk=std::remainder(view.desk+t*std::remainder(v.desk-view.desk,6.28318530718f),6.28318530718f);
        }
        if(footsteps_) {positionAt(ms,view.feet);view.hasFeet=true;}
        return view;
    }
};
} // namespace vr
