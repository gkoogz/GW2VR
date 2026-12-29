#ifndef GW2VR_MOTION_AUDIT
#define GW2VR_MOTION_AUDIT
#endif
#include "WorldSplit.h"
#include <vector>

#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;} } while(0)
namespace {
using Trial=vr::audit::WorldSplit;
struct TestClock {
    inline static std::chrono::nanoseconds tick{};
    static auto now() noexcept {return tick;}
};
}

int main() {
    Trial totals;
    std::atomic<unsigned> ease{};
    // All optional passes. Only the first eye renders the source.
    const std::vector<unsigned> stages{
        1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,23,21,
        1,7,8,9,10,11,12,13,14,15,16,17,18,19,20,23,21};
    const std::vector<unsigned> sensitive{1,2,4,9,11,13,16,17,21,1,9,11,13,16,17,21};
    const std::vector<unsigned> eyes{21,21};
    for(unsigned level=0;level<=2;++level) {
        totals.arm(level);
        const auto& expected=level==0?stages:level==1?sensitive:eyes;
        std::vector<unsigned> sent;
        Trial::Pair sample(totals.mode.load(),true,ease);
        for(unsigned part:stages) {
            const auto before=sent.size();
            const bool handed=sample.handoff<TestClock>(part,[&] {
                sent.push_back(part);
                TestClock::tick+=std::chrono::nanoseconds(1525);
            });
            CHECK(handed==(sent.size()!=before));
        }
        CHECK(sent==expected);
        totals.add(sample);
        CHECK(totals.totals[Trial::Pairs]==1 && totals.totals[Trial::Guard]==0);
        CHECK(totals.totals[Trial::Calls]==expected.size() && totals.totals[Trial::Marks]==stages.size());
        CHECK(totals.totals[Trial::Ns]==1525*expected.size());
        CHECK(totals.totals[Trial::Detail+21*2]==2 && totals.totals[Trial::Detail+21*2+1]==3050);
        CHECK(totals.totals[Trial::Detail+23*2]==(level?0u:2u));
    }
    totals.arm(Trial::Eyes);
    CHECK(totals.totals[Trial::Calls]==0 && totals.totals[Trial::Ns]==0);
    unsigned called=0;
    const auto flush=[&]{++called;};
    // Missing timestamps and a held picture are ineligible at entry.
    Trial::Pair held(Trial::Eyes,false,ease);
    for(auto part:stages)CHECK(held.handoff(part,flush));
    CHECK(held.sums[Trial::Guard]==1 && called==stages.size());
    totals.add(held);
    // Back off before the next command boundary, for the entire pair.
    Trial::Pair interrupted(Trial::Stages,true,ease);
    CHECK(!interrupted.handoff(3,flush));
    ease=1;
    CHECK(interrupted.handoff(5,flush));
    ease=0;
    CHECK(interrupted.handoff(6,flush));
    CHECK(interrupted.sums[Trial::Guard]==1 && interrupted.sums[Trial::Calls]==2);
    totals.add(interrupted);
    CHECK(totals.totals[Trial::Guard]==2 && totals.totals[Trial::Pairs]==2);
    ease=2;
    Trial::Pair pressured(Trial::Eyes,true,ease);
    ease=0;
    CHECK(pressured.handoff(3,flush) && pressured.sums[Trial::Guard]==1);
    Trial::Pair restored(Trial::Eyes,true,ease);
    CHECK(!restored.handoff(3,flush));
    for(unsigned part:{0u,22u,24u,25u,~0u})CHECK(restored.handoff(part,flush));
    CHECK(restored.sums[Trial::Calls]==5);
    totals.arm(99);
    CHECK(totals.mode==Trial::Ordinary);
    return 0;
}
