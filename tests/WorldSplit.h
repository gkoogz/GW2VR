#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only for the guarded motion host"
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include "../src/WorldHandoff.h"

namespace vr::audit {
// Test the actual phase of head-view submissions. All history belongs
// to the display thread. A worker only needs the next deadline. Missing
// or stale data always falls back to ordinary driver submission.
struct DisplayBeat {
    std::atomic<double> next{};
    double last{},period{};
    unsigned stable{};
    void reset() noexcept {
        next.store(0.,std::memory_order_relaxed);
        last=period=0.;stable=0;
    }
    void sent(double time,double interval) noexcept {
        if(!(time>0 && std::isfinite(time) && interval>=4 && interval<=25)) {
            reset();return;
        }
        if(last>0 && period==interval && std::abs(time-last-period)<1.5) {
            if(stable<3)++stable;
        } else stable=0;
        period=interval;last=time;
        next.store(stable==3 ? time+period : 0.,std::memory_order_relaxed);
    }
    bool nearSubmission(double time) const noexcept {
        const double t=next.load(std::memory_order_relaxed);
        return t>0 && time>=t-2. && time<t+.75;
    }
};
// Only the world worker's optional stage handoffs. The event and final
// Flush1, timestamps, commands and ownership of the two eyes stay separate.
class WorldSplit {
public:
    using Value=unsigned long long;
    enum Level : unsigned { Ordinary, Stages, Eyes, Phased, PhasedStages, Large, Guarded };
    enum Field : unsigned { Pairs, Guard, Marks, Calls, Ns, Detail };
    static constexpr unsigned parts=24;
    static constexpr unsigned fields=Detail+2*parts;
    static constexpr bool known(unsigned part) noexcept {
        return WorldHandoff::known(part);
    }
    static constexpr bool keep(unsigned level,unsigned part) noexcept {
        // Unknown, desktop and headset markers always get a handoff.
        if(!known(part) || part==21)return true;
        if(level==Eyes)return false;
        if(level==Large || level==Guarded)return WorldHandoff::boundary(part);
        if(level!=Stages && level!=PhasedStages)return true;
        // Acquire, neutral replay, light tiles, solid, recovery, light,
        // glass and effects. Marker 21 also ends each eye in this mode.
        return part==1 || part==2 || part==4 || part==9 || part==11 ||
               part==13 || part==16 || part==17;
    }
    struct Pair {
        std::array<Value,fields> sums{};
        const std::atomic<unsigned>* pressure{};
        const DisplayBeat* beat{};
        unsigned level{};
        Pair(unsigned requested,bool healthy,const std::atomic<unsigned>& ease,const DisplayBeat* clock=nullptr) noexcept
            :pressure(&ease),beat(clock),level(requested) {
            sums[Pairs]=1;
            if(!healthy || ease.load(std::memory_order_relaxed))backOff();
        }
        void backOff() noexcept {
            if(level!=Ordinary) {
                level=Ordinary;
                sums[Guard]=1;
            }
        }
        template<class Clock=std::chrono::steady_clock,class Flush>
        bool handoff(unsigned part,Flush flush) noexcept {
            ++sums[Marks];
            // Once the display asks for relief, keep every remaining
            // handoff of this pair, even if it recovers by the right eye.
            if(level && pressure->load(std::memory_order_relaxed))backOff();
            if(!keep(level,part))return false;
            const auto start=Clock::now();
            if((level==Phased || level==PhasedStages) && beat && known(part) && part!=21 &&
               beat->nearSubmission(std::chrono::duration<double,std::milli>(start.time_since_epoch()).count()))
                return false;
            flush();
            const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
            const Value elapsed=ns>0 ? static_cast<Value>(ns) : 0;
            ++sums[Calls];
            sums[Ns]+=elapsed;
            if(known(part)) {
                ++sums[Detail+part*2];
                sums[Detail+part*2+1]+=elapsed;
            }
            return true;
        }
    };

    // One producer. Publish local totals once per completed pair. The
    // motion host arms a new take after joining the previous worker.
    std::atomic<unsigned> mode{};
    unsigned choice{},cross{};
    DisplayBeat beat;
    std::array<std::atomic<Value>,fields> totals{};
    void arm(unsigned level,unsigned swap=0) noexcept {
        for(auto& n:totals)n.store(0,std::memory_order_relaxed);
        beat.reset();
        choice=level<=Guarded?level:Ordinary;
        cross=choice && swap<=2?swap:0;
        mode=cross?Ordinary:choice;
    }
    // Four two-arm comparisons during the two camera-turn frequencies.
    // Hold a single decision for both eyes. Keep totals continuous.
    void update(double seconds) noexcept {
        if(!cross)return;
        bool trial=false;
        if(seconds>=9.75 && seconds<25.75) {
            const unsigned step=unsigned((seconds-9.75)*.5);
            trial=(((step^(step>>1))&1u)+1u)==cross;
        }
        mode.store(trial?choice:Ordinary,std::memory_order_relaxed);
    }
    void add(const Pair& pair) noexcept {
        for(unsigned i=0;i<fields;++i)if(pair.sums[i])
            totals[i].fetch_add(pair.sums[i],std::memory_order_relaxed);
    }
    static void header(FILE* f) noexcept {
        std::fputs(" sfExperiment sfCross sfMode sfPairs sfGuard sfMarks sfCalls sfUs",f);
        for(unsigned i=0;i<parts;++i)if(known(i))std::fprintf(f," sfCalls%u sfUs%u",i,i);
    }
    void record(FILE* f) const noexcept {
        const auto read=[&](unsigned i){return totals[i].load(std::memory_order_relaxed);};
        std::fprintf(f," %u %u %u %llu %llu %llu %llu %llu",choice,cross,mode.load(),read(Pairs),read(Guard),
                     read(Marks),read(Calls),read(Ns)/1000);
        for(unsigned i=0;i<parts;++i)if(known(i))
            std::fprintf(f," %llu %llu",read(Detail+i*2),read(Detail+i*2+1)/1000);
    }
};
inline WorldSplit worldSplit;
} // namespace vr::audit
