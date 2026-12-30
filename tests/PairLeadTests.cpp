#ifndef GW2VR_TEST_PAIR_TIMELINE
#define GW2VR_TEST_PAIR_TIMELINE
#endif
#include "PairLead.h"
#include <limits>
#include <string>
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"failed at %d: %s\n",__LINE__,#x);return 1;} } while(0)
using namespace vr::audit;
int main() {
    LeadGate state;
    PairLead counters;
    counters.arm(PairLead::Early);
    const PairFlight f{1,4,5,6,7,100.,110.,12.5f,true};
    const auto allowed=[&](unsigned m=PairLead::Tail,double at=124.,bool ok=true) {
        return state.canStart(m,f,4,6,7,12.5f,at,123.5,118.,ok);
    };
    CHECK(!allowed());
    for(unsigned i=0;i<8;++i)state.observe(f,127.,counters);
    CHECK(allowed());
    CHECK(!allowed(PairLead::Ordinary) && !allowed(PairLead::Fence));
    CHECK(!allowed(PairLead::Tail,120.) && allowed(PairLead::Early,120.));
    CHECK(!allowed(PairLead::Early,117.) && !allowed(PairLead::Tail,140.));
    CHECK(!allowed(PairLead::Tail,124.,false));
    CHECK(!allowed(PairLead::Early,std::numeric_limits<double>::quiet_NaN()));
    CHECK(!state.canStart(2,f,3,6,7,12.5f,124.,123.,118.,true));
    CHECK(!state.canStart(2,f,5,6,7,12.5f,124.,123.,118.,true));
    CHECK(!state.canStart(2,f,4,8,7,12.5f,124.,123.,118.,true));
    CHECK(!state.canStart(2,f,4,6,8,12.5f,124.,123.,118.,true));
    CHECK(!state.canStart(2,f,4,6,7,11.1f,124.,123.,118.,true));
    auto stale=f;stale.eligible=false;
    CHECK(!state.canStart(2,stale,4,6,7,12.5f,124.,123.,118.,true));
    stale=f; stale.left=0;
    CHECK(!state.canStart(2,stale,4,6,7,12.5f,124.,123.,118.,true));
    CHECK(counters.totals[PairLead::Observed]==8*27000);
    state.observe(f,146.,counters);
    CHECK(counters.totals[PairLead::Late]==1 && state.cooling(390.) && !state.cooling(399.));
    auto future=f;
    future.started=390.; future.submitted=400.;
    for(unsigned i=0;i<7;++i)state.observe(future,415.,counters);
    CHECK(!state.canStart(2,future,4,6,7,12.5f,416.,413.,406.,true));
    state.observe(future,415.,counters);
    CHECK(state.canStart(2,future,4,6,7,12.5f,416.,413.,406.,true));
    counters.arm(7);
    CHECK(counters.mode==0 && !counters.totals[PairLead::Late]);
    counters.arm(1,4);CHECK(counters.requested==4 && counters.applied==-1);
    counters.arm(0,0);CHECK(!counters.requested);
    counters.arm(0,7);CHECK(counters.requested==2);
    counters.arm(PairLead::Tail,2,true);
    CHECK(counters.prepareOnly);
    unsigned waits{};
    double clock=0.;
    const auto now=[&]{return clock;};
    const auto wait=[&]{++waits;clock+=1.;return true;};
    CHECK(LeadGate::afterPrepare(counters,now,[]{return true;},wait) && waits==0);
    CHECK(LeadGate::afterPrepare(counters,now,[&]{return waits==1;},wait) && waits==1);
    CHECK(!LeadGate::afterPrepare(counters,now,[]{return false;},wait) && waits==3);
    CHECK(!LeadGate::afterPrepare(counters,now,[]{return false;},[&]{clock+=3;return true;}));
    CHECK(counters.totals[PairLead::Preparing]==4 && counters.totals[PairLead::Retired]==2);
    CHECK(counters.totals[PairLead::WaitUs]==6000);
    counters.arm(0);CHECK(!counters.prepareOnly && !counters.totals[PairLead::WaitUs]);
    return 0;
}
