#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr {
// The runtime may pace in either xrWaitFrame or xrEndFrame. A packet
// arriving during drawing is already too late to change this pair. Only
// start its async builder ahead of a repeatedly blocking EndFrame when
// measured CPU work leaves a margin. Never wait for a fence.
//
// A runtime that blocks takes this pair only when it has finished the last
// one. A scene that arrives before that moment can still be imported at no
// cost. until() bounds such a wait by the shortest of the recent intervals.
// Replaying 15,766 recorded intervals of a blocking session, a mean based
// limit ended too late for 44% of the pairs it was used on, this one for
// 0.14%, by 2.2 ms at most.
class ImportWindow {
    uint64_t generation_{};
    double last_{},cooldown_{};
    unsigned blocked_{},uploads_{};
    float period_{},cost_{};
    static constexpr unsigned recent=16;
    static constexpr float margin=5.f,longest=20.f;
    std::array<float,recent> between_{};
    unsigned returns_{};
    double shut_{};
    // Mean interval of pairs with and without a wait, and how many.
    float held_{},plain_{};
    unsigned heldPairs_{},plainPairs_{};
    bool useless_{}; // true for the rest of the session
    void reset() noexcept {
        const bool keep=useless_;
        *this={};
        useless_=keep;
    }
public:
    // The latest moment to keep waiting for a scene, or now for no wait.
    // Ask only while open() allows an import for this pair.
    double until(double now) const noexcept {
        if(useless_ || returns_<8 || now<shut_ || now<last_)return now;
        const unsigned n=std::min(returns_,recent);
        float low=between_[0],sum=0,spread=0;
        for(unsigned i=0;i<n;++i) {low=std::min(low,between_[i]);sum+=between_[i];}
        for(unsigned i=0;i<n;++i)spread+=std::abs(between_[i]-sum/n);
        if(spread/n>6.f)return now;
        const double end=std::min(last_+low-margin-cost_,now+longest);
        return end>now+1 ? end : now;
    }
    bool open(uint64_t generation,double now,float displayMs,float cpuMs,float uploadMs) noexcept {
        if(!generation || !std::isfinite(now) || !(displayMs>=4 && displayMs<=250)) {
            reset();
            return false;
        }
        if(generation!=generation_ || now<last_ || now-last_>500) {
            reset();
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
    void finish(double submitted,float submitMs,float launchMs,float heldMs=0) noexcept {
        if(!generation_ || !std::isfinite(submitted) || !(submitMs>=0 && submitMs<=500)) {
            reset();
            return;
        }
        const float interval=float(submitted-last_);
        if(last_>0 && interval>0 && interval<=150)between_[returns_++%recent]=interval;
        else returns_=0;
        // The runtime was still busy with the last pair if it blocks now.
        // No block means we were late. Then stop waiting for a while. A
        // runtime whose block does not shrink by our wait gains nothing.
        if(returns_) {
            auto& mean=heldMs>0?held_:plain_;
            auto& n=heldMs>0?heldPairs_:plainPairs_;
            n=std::min(n+1,64u);
            mean+=(interval-mean)/float(n);
            if(heldPairs_>=16 && plainPairs_>=16 && held_>plain_+1.f)useless_=true;
        }
        if(heldMs>0 && submitMs<1.f)shut_=submitted+2000;
        last_=submitted;
        if(launchMs>period_*.40f)cooldown_=submitted+2000;
        // Our own wait comes out of the time the runtime would have blocked.
        const float blockedMs=submitMs+std::max(heldMs,0.f);
        if(blockedMs>=1.25f*period_)blocked_=std::min(blocked_+1,4u);
        else if(blockedMs<period_*.75f)blocked_=0;
        else if(blocked_)--blocked_;
    }
};
} // namespace vr
