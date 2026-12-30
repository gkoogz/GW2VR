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
    static auto now() noexcept {return std::chrono::steady_clock::time_point(tick);}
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
    const std::vector<unsigned> large{2,9,13,21,9,13,21};
    for(unsigned level:{0u,1u,2u,5u}) {
        totals.arm(level);
        const auto& expected=level==0?stages:level==1?sensitive:level==2?eyes:large;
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
    totals.arm(Trial::Phased);
    auto& beat=totals.beat;
    beat.sent(10,12.5);beat.sent(22.5,12.5);beat.sent(35,12.5);
    CHECK(!beat.nearSubmission(47));
    beat.sent(47.5,12.5);
    CHECK(beat.nearSubmission(58) && beat.nearSubmission(60.5));
    CHECK(!beat.nearSubmission(57.99) && !beat.nearSubmission(60.75));
    Trial::Pair paced(Trial::Phased,true,ease,&beat);
    TestClock::tick=std::chrono::milliseconds(59);
    CHECK(!paced.handoff<TestClock>(1,flush));
    CHECK(paced.handoff<TestClock>(21,flush) && paced.handoff<TestClock>(99,flush));
    TestClock::tick=std::chrono::milliseconds(61);
    CHECK(paced.handoff<TestClock>(4,flush));
    TestClock::tick=std::chrono::milliseconds(59);
    ease=1;
    CHECK(paced.handoff<TestClock>(4,flush));
    ease=0;
    CHECK(paced.handoff<TestClock>(4,flush));
    beat.sent(72.5,12.5);
    CHECK(!beat.nearSubmission(85));
    beat.sent(85,12.5);beat.sent(97.5,12.5);beat.sent(110,12.5);
    CHECK(beat.nearSubmission(122));
    beat.sent(122.5,11.);
    CHECK(!beat.nearSubmission(133));
    beat.sent(133.5,11);beat.sent(144.5,11);beat.sent(155.5,11);
    CHECK(beat.nearSubmission(166));
    totals.arm(Trial::Ordinary);
    CHECK(!beat.nearSubmission(166));
    for(unsigned phase:{1u,2u}) {
        totals.arm(Trial::Eyes,phase);
        CHECK(totals.mode==Trial::Ordinary && totals.cross==phase);
        const unsigned order[]={1,2,2,1,1,2,2,1};
        for(unsigned i=0;i<8;++i) {
            totals.update(9.75+i*2);
            CHECK(totals.mode==(order[i]==phase?Trial::Eyes:Trial::Ordinary));
        }
        totals.update(25.75);CHECK(totals.mode==Trial::Ordinary);
        totals.update(0);CHECK(totals.mode==Trial::Ordinary);
    }
    totals.arm(Trial::Stages);
    totals.update(9.75);CHECK(totals.mode==Trial::Stages && !totals.cross);
    using Gate=vr::WorldHandoff;
    Gate display;
    Gate::Pair commands;
    CHECK(!display.allowed(0) && !display.allowed(71));
    CHECK(Gate::fits(1821,1821) && Gate::fits(2048,2048));
    CHECK(!Gate::fits(0,1821) && !Gate::fits(1821,2049) && !Gate::fits(2049,12));
    for(auto part:stages)CHECK(commands.handoff(part));
    double sent=10,deadline=1910;
    auto push=[&](double dt=12.5,double step=12.5,bool live=true,uint64_t epoch=71,float hzMs=12.5f) {
        sent+=dt;deadline+=step;
        display.observe(epoch,sent,deadline,hzMs,live);
    };
    auto stable=[&] {
        for(unsigned i=0;i<=Gate::warmup;++i)push();
        return display.allowed(71);
    };
    for(unsigned i=0;i<Gate::warmup;++i)push();
    CHECK(!display.allowed(71));
    push();CHECK(display.allowed(71) && !display.allowed(70));
    display.outstanding(1,false);
    CHECK(display.allowed(71));
    commands.begin(display,ease,71,true);
    CHECK(!commands.handoff(5));
    display.outstanding(2,false);
    CHECK(!display.allowed(71) && commands.handoff(5));
    for(unsigned i=0;i<4;++i){push();CHECK(!display.allowed(71));}
    push();CHECK(display.allowed(71) && commands.handoff(5));
    display.outstanding(0,true);
    CHECK(!display.allowed(71) && stable());
    commands.begin(display,ease,71,false);
    CHECK(commands.handoff(8));
    commands.begin(display,ease,71,true);
    for(auto part:stages)CHECK(commands.handoff(part)==Trial::keep(Trial::Guarded,part));
    CHECK(!commands.handoff(8) && commands.handoff(9) && commands.handoff(22));
    push(17);CHECK(commands.handoff(10) && !display.allowed(71));
    CHECK(stable() && commands.handoff(10)); // no recovery in a partially drawn pair
    commands.begin(display,ease,71,true);
    CHECK(!commands.handoff(4));ease=1;
    CHECK(commands.handoff(4));ease=0;
    CHECK(commands.handoff(4));
    push(12.5,25);CHECK(!display.allowed(71) && stable());
    push(12.5,12.5,false);CHECK(!display.allowed(71) && stable());
    push(12.5,12.5,true,72);CHECK(!display.allowed(71) && !display.allowed(72) && stable());
    push(0);CHECK(!display.allowed(71) && stable());
    push(12.5,0);CHECK(!display.allowed(71) && stable());
    push(11,11,true,71,11);CHECK(!display.allowed(71) && stable());
    for(unsigned i=0;i<100;++i)push(8,8,true,71,8);
    CHECK(!display.allowed(71));
    push(NAN);CHECK(!display.allowed(71));
    return 0;
}
