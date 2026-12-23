#pragma once
#include "EyeResolution.h"

namespace vr {
// Single writer on the OpenXR device. Adapt the two world passes together.
// SteamVR's predicted period may grow in multiples when we miss frames.
// Remember the fastest valid period so missed frames don't raise our budget.
class WorldBudget {
    EyeSizePair output_{},world_{};
    unsigned percent_=100,minimum_=100,high_{},low_{};
    uint64_t generation_{},revision_{},lastPair_{},lastSample_{},changed_{},quiet_{};
    unsigned unanswered_{};
    float period_=0;
    bool enabled_{};
    void clearVotes() noexcept { high_=low_=0; quiet_=0; }
    void select(unsigned percent,uint64_t now) noexcept {
        clearVotes();
        lastPair_=lastSample_=0;
        unanswered_=0;
        percent_=std::clamp(percent,minimum_,100u);
        changed_=now;
        world_=output_;
        for(auto& eye:world_.eye) {
            eye.width=unsigned((uint64_t(eye.width)*percent_+50)/100);
            eye.height=unsigned((uint64_t(eye.height)*percent_+50)/100);
        }
        ++revision_;
    }
public:
    uint64_t revision() const noexcept {return revision_;}
    unsigned percent() const noexcept {return percent_;}
    const EyeSizePair& world() const noexcept {return world_;}
    float period() const noexcept {return period_;}
    void configure(const EyeSizePair& output,const EyeLimits& limits,bool active,uint64_t generation,
                   uint64_t now) noexcept {
        active=active && generation && limits.known() && output.eye[0].valid() && output.eye[1].valid();
        if(output_.sameSize(output) && generation_==generation && enabled_==active)return;
        const bool resume=active && enabled_ && output_.sameSize(output);
        output_=output;
        enabled_=active;
        generation_=generation;
        minimum_=active ? 1u : 100u;
        if(active) for(unsigned i=0;i<2;++i) {
            // Never reduce a small custom target. The floor is expressed
            // against the recommended size, not against supersampling.
            auto floor=[&](unsigned n,unsigned recommended){
                const unsigned pixels=std::max(1024u,recommended*2/5);
                const unsigned pct=unsigned(std::min<uint64_t>(100,(uint64_t(pixels)*100+n-1)/n));
                minimum_=std::max(minimum_,((pct+4)/5)*5);
            };
            floor(output.eye[i].width,limits.recommended[i].width);
            floor(output.eye[i].height,limits.recommended[i].height);
        }
        if(!resume) period_=0;
        select(resume ? percent_ : 100u,now);
    }
    // GPU timestamps arrive asynchronously. Only samples belonging to the
    // active dimensions can vote. No timers, sleeps or CPU/GPU fences here.
    void sample(uint64_t now,float displayMs,float gpuMs,uint64_t tag) noexcept {
        if(!enabled_ || minimum_==100 || now<changed_)return;
        // This is called on every projected pair, including the ones
        // without a query result. Separate an actual gap in presentation
        // from a timestamp which naturally spans several slow pairs.
        if(lastPair_ && (now<lastPair_ || now-lastPair_>1200)) {
            clearVotes();lastSample_=0;unanswered_=0;
        }
        lastPair_=now;
        unanswered_=std::min(unanswered_+1,9u);
        if(displayMs>=4.f && displayMs<=22.3f)
            period_=period_ ? std::min(period_,displayMs) : displayMs;
        // An overloaded runtime may only report missed intervals for
        // several seconds at startup. Start conservatively at 60 Hz
        // until the runtime supplies a faster display period.
        else if(!period_ && displayMs>22.3f && displayMs<=1000.f)period_=1000.f/60;
        if(!period_ || tag!=revision_ || !(gpuMs>=.05f && gpuMs<=500.f))return;
        if(lastSample_ && now-lastSample_>1200) {
            // Never raise resolution on sparse evidence. Keep at most
            // one earlier overload vote for a bounded number of pairs.
            low_=0;quiet_=0;
            if(unanswered_>8 || now-lastSample_>4200)high_=0;
        }
        unanswered_=0;
        lastSample_=now;
        const float budget=.74f*period_;
        if(gpuMs>1.12f*budget) {
            low_=0;quiet_=0;
            if(percent_<=minimum_ || ++high_<2 || now-changed_<330)return;
            const float factor=std::clamp(std::sqrt(budget/gpuMs),.55f,.94f);
            select(unsigned(std::floor(percent_*factor/5.f))*5,now);
        } else {
            high_=0;
            // Require sustained headroom, including the *next* step. Avoid
            // pumping texture LOD when a scene is close to the threshold.
            const float step=float(percent_+5)/percent_;
            if(percent_==100 || gpuMs*step*step>.88f*budget){quiet_=0;low_=0;return;}
            if(!quiet_)quiet_=now;
            if(++low_>=10 && now-quiet_>=2700 && now-changed_>=3500)select(percent_+5,now);
        }
    }
};
} // namespace vr
