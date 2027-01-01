#pragma once
#include "WheelZoom.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {

// A chain of observed native camera steps. The mouse predictor must drop
// its clock after a long post. The pictures themselves can still describe
// an ordinary turn. Never predict a camera or use XR poses to fill the gap.
class NativeSweep {
public:
    static constexpr uint64_t lifetime=500;
    struct Mark {
        double first{},sample{},clock{};
        unsigned index{};
        uint64_t chain{};
        OrbitSample arm{};
        float front[3]{};
        bool matches(double actualClock,const OrbitSample& placed,const float* axis) const noexcept {
            // A late matrix vote can replace the reported pose. The
            // witness does not cover an unrelated draw camera.
            return index && first>0 && first<=sample && actualClock==clock &&
                   arm.valid && placed.valid && axis &&
                   std::hypot(arm.reach-placed.reach,arm.rise-placed.rise,arm.side-placed.side)<.75f &&
                   std::hypot(front[0]-axis[0],front[1]-axis[1],front[2]-axis[2])<.30f;
        }
        bool reaches(const Mark& next,uint64_t ticks) const noexcept {
            if(!index || !chain || chain!=next.chain || first!=next.first ||
               index>=next.index || ticks>=lifetime)return false;
            const double t=next.sample-sample;
            // The coarse game clock can advance by one scheduler tick
            // either side of a render callback. Validate both clocks.
            return t>0 && t<lifetime && std::abs(t-double(ticks))<20. &&
                   t<=100.*double(next.index-index);
        }
    };
private:
    Mark at_{};
    uint64_t generation_{},serial_{};
    float feet_[3]{};
    static float gap(const float* a,const float* b) noexcept {
        return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    }
public:
    // The first callback after a reset can share a timestamp with the
    // previous one. Only consecutive samples carry a common chain.
    void clear() noexcept {at_={};generation_=0;}
    Mark record(uint64_t world,double ms,double clock,const float* pos,const float* front,
                const float* feet) noexcept {
        if(!world || !(clock>0 && ms>=clock && std::isfinite(ms)) || !pos || !front || !feet ||
           !(std::abs(std::hypot(front[0],front[1],front[2])-1.f)<.01f)){
            clear();return {};
        }
        const auto arm=OrbitSample::read(pos,front,feet);
        if(!arm.valid || !(arm.reach>.05f)){clear();return {};}
        const double dt=ms-at_.sample;
        // A long camera arm has large tangential speed. Test its radial
        // component separately. A sideways jump cannot masquerade as zoom.
        const bool joined=generation_==world && at_.index && dt>0 && dt<=100 &&
            gap(front,at_.front)<.54f && gap(feet,feet_)<.42f+.020f*float(dt) &&
            std::abs(arm.reach-at_.arm.reach)<.42f+.020f*float(dt) &&
            std::hypot(arm.side-at_.arm.side,arm.rise-at_.arm.rise)<.75f+.004f*float(dt);
        if(!joined)++serial_;
        at_={joined?at_.first:ms,ms,clock,joined?at_.index+1:1u,serial_,arm};
        std::copy_n(front,3,at_.front);
        std::copy_n(feet,3,feet_);
        generation_=world;
        return at_;
    }
};
// The old decision and its result are separate. Count a rescue only
// after both eyes bind. No positions or user input leave the process.
enum class SweepGate : unsigned { Geometry, Source, Clock, Gap, Pivot, Arm, Room, Count };
struct SweepResult {
    SweepGate gate=SweepGate::Geometry;
    bool extended{};
};
struct SweepCounts {
    uint64_t kept[unsigned(SweepGate::Count)]{};
    uint64_t lost[unsigned(SweepGate::Count)]{};
    void add(SweepResult reason,bool success) noexcept {
        if(unsigned(reason.gate)>=unsigned(SweepGate::Count))return;
        if(!success)++lost[unsigned(reason.gate)];
        else if(reason.extended)++kept[unsigned(reason.gate)];
    }
};
} // namespace vr
