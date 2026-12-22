#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// The runtime may pace in either xrWaitFrame or xrEndFrame. A packet
// arriving during drawing is already too late to change this pair. Only
// start its async builder ahead of a repeatedly blocking EndFrame when
// measured CPU work leaves a margin. Never wait for a packet or a fence.
class ImportWindow {
    uint64_t generation_{};
    double last_{},cooldown_{};
    unsigned blocked_{},uploads_{};
    float period_{},cost_{};
public:
    bool open(uint64_t generation,double now,float displayMs,float cpuMs,float uploadMs) noexcept {
        if(!generation || !std::isfinite(now) || !(displayMs>=4 && displayMs<=250)) {
            *this={};
            return false;
        }
        if(generation!=generation_ || now<last_ || now-last_>500) {
            *this={};
            generation_=generation;
        }
        // Missed display intervals are not spare CPU time.
        if(displayMs<=22.3f) period_=period_?std::min(period_,displayMs):displayMs;
        if(!period_)period_=1000.f/60;
        if(uploadMs>0) {
            if(!std::isfinite(uploadMs) || uploadMs>period_*.5f) {
                cost_=0;uploads_=0;
                cooldown_=now+1200;
            } else {
                cost_=uploads_?cost_*.72f+uploadMs*.28f:uploadMs;
                uploads_=std::min(3u,uploads_+1);
            }
        }
        return blocked_>=3 && uploads_>=3 && now>=cooldown_ &&
            cost_<=period_*.33f && cpuMs>=0 && cpuMs+cost_<=period_*.72f;
    }
    void finish(double submitted,float submitMs,float launchMs) noexcept {
        if(!generation_ || !std::isfinite(submitted) || !(submitMs>=0 && submitMs<=500)) {
            *this={};
            return;
        }
        last_=submitted;
        if(launchMs>period_*.40f)cooldown_=submitted+2000;
        if(submitMs>=1.25f*period_)blocked_=std::min(blocked_+1,4u);
        else if(submitMs<period_*.75f)blocked_=0;
        else if(blocked_)--blocked_;
    }
};
} // namespace vr
