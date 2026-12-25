#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "LiveSwitch.h"

namespace vr {
namespace switches {
// On: a runtime that holds every pair for most of a refresh, twelve pairs
// in a row, also counts as blocking (see ImportWindow::finish). Off: only a
// block of one and a quarter refreshes does, as before.
inline LiveSwitch steadyImport{"steady-import"};
}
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
    unsigned blocked_{},steady_{},uploads_{};
    float period_{},cost_{};
    // An import that ran after the last block, in this pair's own time, and
    // whether the upload the next open() hears of was ours inside the block.
    float after_{};
    bool early_{};
    static constexpr unsigned recent=16;
    static constexpr float margin=5.f,longest=20.f;
    static constexpr unsigned steadyPairs=12;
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
    // The steady rule's own safeguard. A runtime that takes a late pair only
    // at its next refresh still blocks, so finish() cannot see that an
    // import made a pair late. Therefore no import in a pair that is behind
    // already: with the import and the margin it must end before the
    // shortest of the recent intervals is over. (The owner's own sessions
    // have 6 to 8 late pairs in 100 without any early import, so closing
    // the window after every late pair would keep it shut for good.)
    bool inTime(double now) const noexcept {
        if(returns_<8)return false;
        const unsigned n=std::min(returns_,recent);
        float low=between_[0];
        for(unsigned i=1;i<n;++i)low=std::min(low,between_[i]);
        return now-last_+cost_+margin<=low;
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
        after_=uploadMs>0 && std::isfinite(uploadMs) && !early_?uploadMs:0.f;
        early_=false;
        if(uploadMs>0) {
            if(!std::isfinite(uploadMs) || uploadMs>period_*.5f) {
                cost_=0;uploads_=0;
                cooldown_=now+1200;
            } else {
                cost_=uploads_?cost_*.72f+uploadMs*.28f:uploadMs;
                uploads_=std::min(3u,uploads_+1);
            }
        }
        return (blocked_>=3 || (steady_>=steadyPairs && inTime(now))) && uploads_>=3 && now>=cooldown_ &&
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
        // A pair of two refreshes whose drawing fills most of the first is
        // held for a little over one refresh: 9 to 15 ms at 90 Hz in the
        // owner's sessions, where the rule above let 0 to 5 of 80 scenes in
        // five seconds start early. An import costs cost_ and must leave
        // the margin; a single shorter block starts the count again, so a
        // runtime that sometimes takes a pair at once stays closed.
        // Our own early import, like our own wait, came out of the block.
        // So did an import that ran after the last block: it made this
        // pair's own work longer by its cost. Without it one scene in every
        // few pairs started the count again and the window hardly opened
        // (a model with the owner's timings and 3 ms of jitter: 9 % of the
        // scenes early instead of 60 %).
        const float room=blockedMs+(launchMs>0?launchMs:0.f)+after_;
        after_=0;
        early_=launchMs>0;
        if(switches::steadyImport.on() && uploads_>=3 && room>=period_*.75f &&
           room>=cost_+margin+2.f)steady_=std::min(steady_+1,steadyPairs);
        else {
            // No block left after our own early import: it made the pair
            // late. Leave such a runtime alone for a while.
            if(steady_>=steadyPairs && blocked_<3 && launchMs>0 && submitMs<1.f)cooldown_=submitted+2000;
            steady_=0;
        }
    }
};
} // namespace vr
