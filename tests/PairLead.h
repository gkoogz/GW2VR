#pragma once
#ifndef GW2VR_TEST_PAIR_TIMELINE
#error "For the motion host and its timing tests only"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace vr::audit {
// The current world's last side is still running. Permit only the next
// complete scene, only in the same visit and only after left-eye proof.
// Nothing here grants access to the previous pair's shared textures.
struct PairLead {
    using Value=unsigned long long;
    enum Mode : unsigned { Ordinary, Fence, Tail, Early };
    enum Field : unsigned { Init, Unsupported, Sent, Proven, PriorLeft, Overlap, Blocked, Intervals,
                            Cycle, Submitted, Observed, Late, Backoff, Preparing, Retired, WaitUs, Count };
    std::atomic<bool> prepareOnly{};
    std::atomic<unsigned> mode{};
    std::atomic<int> requested{2},applied{-1};
    std::atomic<Value> displayWaits{},displayUs{};
    std::array<std::atomic<Value>,Count> totals{};
    void arm(unsigned m,int priority=2,bool preparation=false) noexcept {
        for(auto& n:totals)n.store(0,std::memory_order_relaxed);
        prepareOnly=preparation && m==Tail;
        displayWaits=0;displayUs=0;applied=-1;
        requested=(priority==4 || priority==0)?priority:2;
        mode=m<=Early?m:Ordinary;
    }
    static void header(FILE* f) noexcept {
        std::fputs(" tlMode tlInit tlUnsupported tlSent tlProven tlPriorLeft tlOverlap tlBlocked tlIntervals"
                   " tlCycleUs tlSubmittedUs tlObservedUs tlLate tlBackoff"
                   " tlPreparing tlRetired tlWaitUs tlRequested tlApplied tlSwapWaits tlSwapUs",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %u",mode.load(std::memory_order_relaxed));
        for(const auto& n:totals)std::fprintf(f," %llu",n.load(std::memory_order_relaxed));
        std::fprintf(f," %d %d %llu %llu",requested.load(),applied.load(),displayWaits.load(),displayUs.load());
    }
    void add(Field field,Value value=1) noexcept {
        totals[field].fetch_add(value,std::memory_order_relaxed);
    }
    static Value us(double ms) noexcept {
        return ms>=0 && ms<1e5?Value(ms*1e3+.5):0;
    }
};
inline PairLead pairLead;

struct PairFlight {
    unsigned slot{};
    uint64_t left{}, ticket{}, generation{}, serial{};
    double started{}, submitted{};
    float period{};
    bool eligible{};
};
class LeadGate {
    double retry_{};
    unsigned stable_{};
public:
    // At most two one-millisecond worker waits. Recheck the actual
    // timeline after every wake. Never delay publication on the display
    // thread. On a miss the normal bounded two-slot rule still applies.
    template<class Time,class Ready,class Wait>
    static bool afterPrepare(PairLead& report,Time time,Ready ready,Wait wait) {
        const double start=time();
        report.add(PairLead::Preparing);
        bool ok=ready();
        for(unsigned i=0;!ok && i<2 && time()-start<1.6;++i) {
            if(!wait())break;
            ok=ready();
        }
        if(ok)report.add(PairLead::Retired);
        report.add(PairLead::WaitUs,PairLead::us(time()-start));
        return ok;
    }
    void pause(double now) noexcept {
        retry_=now+250;
        stable_=0;
    }
    void observe(const PairFlight& flight,double now,PairLead& report) noexcept {
        const auto delay=now-flight.started;
        report.add(PairLead::Proven);
        report.add(PairLead::Observed,PairLead::us(delay));
        // This is when the world worker saw the fence. A display can
        // already have latched this pair during the following submission.
        if(!flight.eligible || !(flight.period>=4 && flight.period<=25) ||
            !(delay>=0 && delay<=3.5*flight.period)) {
            if(flight.eligible)report.add(PairLead::Late);
            pause(now);
        } else if(now>=retry_)stable_=std::min(8u,stable_+1u);
    }
    bool canStart(unsigned mode,const PairFlight& previous,uint64_t completed,
                  uint64_t generation,uint64_t serial,float period,double now,double first,
                  double earliest,bool healthy) const noexcept {
        if(mode<PairLead::Tail || mode>PairLead::Early || !healthy ||
           !previous.eligible || !previous.left || !(previous.left<=completed && completed<previous.ticket) ||
           !generation || generation!=previous.generation || serial!=previous.serial ||
           period!=previous.period || !(period>=4 && period<=25) ||
           !(now>=retry_ && now>=previous.submitted) || stable_<8)return false;
        const double floor=mode==PairLead::Early ? std::min(first,earliest) : first;
        return now>=floor && now-previous.started>=1.25*period && now-previous.started<=2.5*period;
    }
    bool cooling(double now) const noexcept {return now<retry_;}
};
} // namespace vr::audit
