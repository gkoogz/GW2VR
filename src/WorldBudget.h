#pragma once
#include "EyeResolution.h"
#include <array>

namespace vr {
// Single writer on the OpenXR device. Adapt the two world passes together.
// SteamVR's predicted period may grow in multiples when we miss frames.
// Remember the fastest valid period so missed frames don't raise our budget.
class WorldBudget {
    EyeSizePair output_{},world_{};
    unsigned percent_=100,minimum_=100,least_=1,high_{};
    uint64_t generation_{},revision_{},lastPair_{},lastSample_{},changed_{},quiet_{};
    float severe_{};
    // Recent timings at the current size. Shader compiles, map streaming
    // and driver work make isolated samples several times the usual cost.
    // Judge the typical pair, so a few spikes can neither lower the world
    // size nor keep it at the floor.
    static constexpr unsigned recentSize=12;
    std::array<float,recentSize> recent_{};
    // The part of each timing that shrinks with the world size. Work of the
    // game and other programs can interrupt any stage, and vertex work stays
    // the same at every size. Neither improves when the picture gets softer.
    std::array<float,recentSize> pixels_{};
    float severePixels_{};
    unsigned blind_{};
    bool informed_{};
    unsigned count_{};
    unsigned unanswered_{};
    float period_=0,share_=.74f;
    bool enabled_{};
    void clearRecent() noexcept { count_=0; quiet_=0; }
    void clearVotes() noexcept { high_=0; clearRecent(); }
    float typical(unsigned n) const noexcept {
        return ranked(recent_,n,n/2);
    }
    float ranked(const std::array<float,recentSize>& from,unsigned n,unsigned rank) const noexcept {
        std::array<float,recentSize> sorted{};
        for(unsigned i=0;i<n;++i)sorted[i]=from[(count_-1-i)%recentSize];
        std::sort(sorted.begin(),sorted.begin()+n);
        return sorted[rank];
    }
    // Interruptions only ever add time, and each hits one stage. The quicker
    // pairs show the real cost, separately for both kinds of work.
    struct Cost {
        float whole{},pixels{};
        float scaled(float area) const noexcept {return whole+pixels*(area-1);}
        // The size factor which would fit, and whether using it saves enough
        // to be worth a softer picture.
        float fit(float budget) const noexcept {
            const float area=(budget-(whole-pixels))/std::max(pixels,.01f);
            return std::clamp(std::sqrt(std::max(0.f,area)),.55f,.94f);
        }
        bool worthwhile(float budget,float share) const noexcept {
            const float f=fit(budget);
            return pixels*(1-f*f)>=share*whole;
        }
    };
    static constexpr float saving=.15f;
    Cost steady() const noexcept {
        auto rest=recent_;
        for(unsigned i=0;i<recentSize;++i)rest[i]-=pixels_[i];
        const float pixels=ranked(pixels_,recentSize,recentSize/4);
        return {ranked(rest,recentSize,recentSize/4)+pixels,pixels};
    }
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
    bool held_{};
public:
    // While held, the size stays as it is and no timing counts. Afterwards only
    // pairs drawn from then on have a vote.
    void hold(bool on,uint64_t now) noexcept {
        if(on==held_)return;
        held_=on;
        clearVotes();
        lastPair_=lastSample_=0;unanswered_=0;
        changed_=now;
        ++revision_;
    }
    uint64_t revision() const noexcept {return revision_;}
    unsigned percent() const noexcept {return percent_;}
    const EyeSizePair& world() const noexcept {return world_;}
    float period() const noexcept {return period_;}
    void configure(const EyeSizePair& output,const EyeLimits& limits,bool active,uint64_t generation,
                   uint64_t now,unsigned least=1,float share=.74f) noexcept {
        // least: never below this percentage of the chosen size.
        // share: of one refresh. The world shrinks when a pair of eyes takes
        // more, so a smaller share leaves the game more of the graphics card.
        least=std::clamp(least,1u,100u);
        share=share>=.3f && share<=.9f ? share : .74f;
        active=active && generation && limits.known() && output.eye[0].valid() && output.eye[1].valid();
        if(output_.sameSize(output) && generation_==generation && enabled_==active && least_==least && share_==share)return;
        const bool resume=active && enabled_ && output_.sameSize(output);
        output_=output;
        least_=least;
        share_=share;
        enabled_=active;
        generation_=generation;
        minimum_=active ? least : 100u;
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
    // pixelMs is the share of gpuMs that depends on the world size, 0 when
    // unknown. Without it every decision rests on the whole time.
    void sample(uint64_t now,float displayMs,float gpuMs,uint64_t tag,float pixelMs=0) noexcept {
        if(!enabled_ || held_ || minimum_==100 || now<changed_)return;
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
            clearRecent();
            if(unanswered_>8 || now-lastSample_>4200)high_=0;
        }
        unanswered_=0;
        lastSample_=now;
        const bool stages=pixelMs>0 && pixelMs<=gpuMs;
        if(stages) {
            if(!informed_)clearVotes();
            informed_=true;blind_=0;
        } else if(informed_) {
            // A pair whose stage times were not ready has no vote.
            if(++blind_<=16)return;
            informed_=false;
            clearVotes();
        }
        const float budget=share_*period_;
        const auto reduce=[&](float cost){
            const float factor=std::clamp(std::sqrt(budget/cost),.55f,.94f);
            select(unsigned(std::floor(percent_*factor/5.f))*5,now);
        };
        if(!count_)quiet_=now;
        pixels_[count_%recentSize]=pixelMs;
        recent_[count_++%recentSize]=gpuMs;
        // Two consecutive pairs far over budget need a prompt answer, even
        // when a struggling runtime returns only a few timings per second.
        // Size the step from the cheaper one.
        if(gpuMs>2.f*budget) {
            severe_=high_ ? std::min(severe_,gpuMs) : gpuMs;
            severePixels_=high_ ? std::min(severePixels_,pixelMs) : pixelMs;
            // Two interruptions in a row look the same. With stage times, ask
            // for more pairs and clear evidence that the size makes them slow.
            if(++high_>=(stages?4u:2u) && percent_>minimum_ && now-changed_>=330) {
                const Cost cost{severe_,severePixels_};
                if(!stages) {reduce(severe_);return;}
                if(cost.worthwhile(budget,2*saving)) {
                    select(unsigned(std::floor(percent_*cost.fit(budget)/5.f))*5,now);
                    return;
                }
            }
        } else high_=0;
        constexpr unsigned few=5;
        if(stages) {
            const auto cost=count_>=recentSize ? steady() : Cost{};
            if(percent_>minimum_ && now-changed_>=330 && cost.whole>1.12f*budget && cost.worthwhile(budget,saving)) {
                select(unsigned(std::floor(percent_*cost.fit(budget)/5.f))*5,now);
                return;
            }
        } else if(count_>=few && percent_>minimum_ && now-changed_>=330) {
            const float cost=typical(few);
            if(cost>1.12f*budget) {reduce(cost);return;}
        }
        // Raise one step after sustained headroom, including the *next*
        // step. Most recent pairs must fit, so a load close to the limit
        // does not pump texture LOD.
        if(percent_==100 || count_<recentSize || now-quiet_<2700 || now-changed_<3500)return;
        const float step=float(percent_+5)/percent_;
        if(stages) {
            // Use the same measure as for lowering, so that one cannot undo
            // the other. A size that saves little is not kept either.
            auto larger=steady();
            larger.whole=larger.scaled(step*step);
            larger.pixels*=step*step;
            if(larger.whole<=.88f*budget || !larger.worthwhile(budget,.7f*saving))select(percent_+5,now);
            return;
        }
        unsigned fits=0;
        for(float ms:recent_)fits+=ms*step*step<=.88f*budget;
        if(fits*4>=recentSize*3)select(percent_+5,now);
    }
};
} // namespace vr
