#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only for the guarded motion host"
#endif
#include "View.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace vr::audit {
// CPU issue times. Includes any driver stalls on this thread. A frame that
// uses an old scene still draws both eyes, so keep its costs separate.
class PairIssue {
public:
    enum Stage {Start,Prepared,Images,Left,Right,Finalized,Flushed,Length};
    using Value=unsigned long long;
    using Stamps=std::array<double,Length>;
    std::array<std::array<std::atomic<Value>,Length>,2> times{};
    static void header(FILE* f) noexcept {
        for(auto prefix:{"piNew","piAgain"})
            for(auto suffix:{"N","PrepareUs","ImagesUs","LeftUs","RightUs","RetireUs","FlushUs"})
                std::fprintf(f," %s%s",prefix,suffix);
    }
    void record(FILE* f) const noexcept {
        for(const auto& group:times)
            for(const auto& n:group)std::fprintf(f," %llu",n.load(std::memory_order_relaxed));
    }
    void finish(const Stamps& at,bool fresh) noexcept {
        if(!(at[Start]>0 && at[Flushed]-at[Start]<1000))return;
        for(unsigned i=1;i<Length;++i)if(!(at[i]>=at[i-1]))return;
        auto& group=times[fresh?0:1];
        for(unsigned i=1;i<Length;++i)
            group[i].fetch_add(Value((at[i]-at[i-1])*1000+.5),std::memory_order_relaxed);
        group[0].fetch_add(1,std::memory_order_relaxed);
    }
};
inline thread_local PairIssue::Stamps issuing;
struct PairRoomTotals {
    // Only the world worker publishes. The headset records differences.
    using Value=unsigned long long;
    enum Field {Periods,Total,Submit,Flight,Idle,Room,Tail,Useful,Early,Packet,Shift,Count};
    std::array<std::atomic<Value>,Count> data{};
    std::atomic<bool> head{};
    PairIssue issue;
    static void header(FILE* f) noexcept {
        std::fputs(" prPeriods prTotalUs prSubmitUs prFlightUs prIdleUs prRoomUs prTailUs"
                   " prUseful prEarly prPacket prShift",f);
        PairIssue::header(f);
    }
    void record(FILE* f) const noexcept {
        for(const auto& n:data)std::fprintf(f," %llu",n.load(std::memory_order_relaxed));
        issue.record(f);
    }
};
inline PairRoomTotals pairTotals;

// One interval between successful pair starts. A ready fence is the first
// observation on the CPU, not the physical time the GPU became idle.
class PairRoom {
    using S=PairRoomTotals;
    double start_{},submitted_{},done_{},budget_{},deadline_{};
    uint64_t generation_{};
    float period_{};
    Eye eye_{};
    bool active_{};
public:
    static bool moved(const Eye& a,const Eye& b) noexcept {
        // Quaternion sign does not change orientation. About 0.35 degrees
        // or 4 mm of predicted movement. Never spend on an invalid pose.
        float dot=0,offset=0;
        for(unsigned i=0;i<4;++i)dot+=a.orientation[i]*b.orientation[i];
        for(unsigned i=0;i<3;++i) {
            float d=a.position[i]-b.position[i];
            offset+=d*d;
        }
        return std::isfinite(dot) && std::isfinite(offset) &&
               (std::abs(dot)<.9999953f || offset>=.004f*.004f);
    }
    void reset() noexcept {*this={};}
    void begin(double start,double submitted,double budget,double due,uint64_t generation,
               float period,const Eye& eye,bool active) noexcept {
        start_=start;submitted_=submitted;done_=0;budget_=budget;deadline_=due;
        generation_=generation;period_=period;eye_=eye;
        active_=active && generation && start>0 && period>=4 && period<=25 &&
                submitted>=start && due>=budget && budget>=start;
    }
    void complete(double at) noexcept {done_=at;}
    bool eligible(double now,uint64_t generation,float period,const Eye& eye) const noexcept {
        return active_ && generation==generation_ && period==period_ &&
            now>=budget_ && now<deadline_ && done_>=submitted_ && done_<=now &&
            moved(eye_,eye);
    }
    void finish(double now,uint64_t generation,float period,const Eye& eye,
                bool active,bool packet,bool shifted,S& counters=pairTotals) noexcept {
        if(!active_ || !active || generation_!=generation || period!=period_ ||
           !(done_>=submitted_ && now>=done_ && now-start_<=250))return;
        const double room=std::max(0.,std::min(now,deadline_)-std::max(done_,budget_));
        const double tail=std::max(0.,now-std::max(done_,deadline_));
        const auto us=[](double ms){return S::Value(1000*ms+.5);};
        const bool early=now<deadline_;
        S::Value sample[S::Count]{
            1,us(now-start_),us(submitted_-start_),us(done_-submitted_),us(now-done_),
            us(room),us(tail),unsigned(room>.5 && moved(eye_,eye)),unsigned(early),
            unsigned(early && packet),unsigned(early && shifted)
        };
        for(unsigned i=0;i<S::Count;++i)counters.data[i].fetch_add(sample[i],std::memory_order_relaxed);
    }
};
} // namespace vr::audit
