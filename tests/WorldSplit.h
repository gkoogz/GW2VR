#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only for the guarded motion host"
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>

namespace vr::audit {
// Only the world worker's optional stage handoffs. The event and final
// Flush1, timestamps, commands and ownership of the two eyes stay separate.
class WorldSplit {
public:
    using Value=unsigned long long;
    enum Level : unsigned { Ordinary, Stages, Eyes };
    enum Field : unsigned { Pairs, Guard, Marks, Calls, Ns, Detail };
    static constexpr unsigned parts=24;
    static constexpr unsigned fields=Detail+2*parts;
    static constexpr bool known(unsigned part) noexcept {
        return (part>=1 && part<=21) || part==23;
    }
    static constexpr bool keep(unsigned level,unsigned part) noexcept {
        // Unknown, desktop and headset markers always get a handoff.
        if(!known(part) || part==21)return true;
        if(level==Eyes)return false;
        if(level!=Stages)return true;
        // Acquire, neutral replay, light tiles, solid, recovery, light,
        // glass and effects. Marker 21 also ends each eye in this mode.
        return part==1 || part==2 || part==4 || part==9 || part==11 ||
               part==13 || part==16 || part==17;
    }
    struct Pair {
        std::array<Value,fields> sums{};
        const std::atomic<unsigned>* pressure{};
        unsigned level{};
        Pair(unsigned requested,bool healthy,const std::atomic<unsigned>& ease) noexcept
            :pressure(&ease),level(requested) {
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
    std::array<std::atomic<Value>,fields> totals{};
    void arm(unsigned level) noexcept {
        for(auto& n:totals)n.store(0,std::memory_order_relaxed);
        mode=level<=Eyes?level:Ordinary;
    }
    void add(const Pair& pair) noexcept {
        for(unsigned i=0;i<fields;++i)if(pair.sums[i])
            totals[i].fetch_add(pair.sums[i],std::memory_order_relaxed);
    }
    static void header(FILE* f) noexcept {
        std::fputs(" sfMode sfPairs sfGuard sfMarks sfCalls sfUs",f);
        for(unsigned i=0;i<parts;++i)if(known(i))std::fprintf(f," sfCalls%u sfUs%u",i,i);
    }
    void record(FILE* f) const noexcept {
        const auto read=[&](unsigned i){return totals[i].load(std::memory_order_relaxed);};
        std::fprintf(f," %u %llu %llu %llu %llu %llu",mode.load(),read(Pairs),read(Guard),
                     read(Marks),read(Calls),read(Ns)/1000);
        for(unsigned i=0;i<parts;++i)if(known(i))
            std::fprintf(f," %llu %llu",read(Detail+i*2),read(Detail+i*2+1)/1000);
    }
};
inline WorldSplit worldSplit;
} // namespace vr::audit
