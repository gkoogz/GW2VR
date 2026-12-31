#pragma once
// Decision test only. No player linkage, GPU, real time, game, motion
// replay, or claim that a measured span is exclusive GPU work.
#include "HeadPace.h"
#include "WorldPace.h"
#include <algorithm>
#include <iterator>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace pressure {
inline void check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
constexpr unsigned samples=250; // Two seconds each, AFTER two overload windows
struct Charge {
    static constexpr unsigned limit=1;
    unsigned pairs{8},runs[1]{8};
    float ms[1]{1},quiet[1]{.44f};
};
struct Timing {
    vr::WorldPace pace;
    float period;
    Timing(unsigned hz,float own): period(1000.f/hz) {
        Charge part;
        part.quiet[0]=own;
        for(int i=0;i<32;++i)pace.window(part);
    }
    double spacing(double span,unsigned level) const {
        return pace.interval(float(span),period,level);
    }
};

// Every window ends exactly at its two-second boundary. The first and
// last steps are offered. Uniformly scattered misses leave the last one
// intact, including at non-integral frame periods.
struct Display {
    vr::HeadPace head;
    unsigned hz,frames;
    double last{};
    explicit Display(unsigned rate):hz(rate),frames(2*hz) {
        check(head.shown(0,0,1000.f/hz,true),"Initial display");
    }
    void window(unsigned gaps) {
        check(gaps<frames/3,"Bad display fixture");
        auto before=head.missed();
        for(unsigned k=1;k<=frames;++k){
            if((k*gaps+frames/2)/frames!=((k-1)*gaps+frames/2)/frames)continue;
            const double t=last+(k*1000.)/hz;
            // Fresh versus reused matters only to the redundant-worker
            // check. Keep that unrelated condition false in every policy.
            check(head.shown(t,t,1000.f/hz,k%5==0),"Worker disabled");
        }
        last+=2000.;
        check(head.missed()-before==gaps,"Predicted-step accounting");
    }
};

// Counterfactual only. Compare the two protected rungs. Never go faster
// than level one, never shorten the ordinary refresh floor. Limit the
// change to 5% of level-two spacing in one step. A quiet period alone
// is insufficient if additional pairs reuse the same scene.
struct Probe {
    unsigned step{},best{},quiet{},backoff{},penalty{},lost{},slots{},scenes{},draws{};
    unsigned attempts{},failed{};
    double reference{};
    bool testing{};
    void reset() {quiet=lost=slots=scenes=draws=0;}
    void no(bool full) {
        if(testing)++failed;
        if(full)best=0;
        step=best;
        testing=false;
        penalty=std::min(4u,penalty+1);
        backoff=5u<<penalty;
        reset();
    }
    double wait(double high,double low,unsigned i) const {
        return std::max(low,(1.-.05*i)*high);
    }
    void update(unsigned frames,unsigned gaps,unsigned distinct,unsigned pairs,
                double high,double low) {
        if(backoff)--backoff;
        if(gaps*100>frames*2){
            if(step)no(!testing);
            else reset();
            return;
        }
        lost+=gaps;slots+=frames;scenes+=distinct;draws+=pairs;++quiet;
        if(quiet<10)return;
        const double rate=scenes/20.;
        const bool supplied=draws && scenes*100>=draws*96;
        if(lost*100>slots){
            if(step)no(!testing);
            else reset();
            return;
        }
        if(testing){
            if(rate<=reference*1.015){no(false);return;}
            best=step;testing=false;
        }
        if(!backoff && supplied && wait(high,low,step+1)<wait(high,low,step)-.05){
            reference=rate;testing=true;++attempts;++step;
        }
        reset();
    }
};
enum class Policy { Player, Full, Test, StopEarly };
enum class Site { Independent, Sensitive, Knee, Delayed, Moving, Busy, Clear };
struct Score {
    unsigned trials{},failures{},extra{},maxConsecutive{},
             lost{},pairs{},scenes{},slow{},first{},last{};
    // Counts plus elapsed windows at the first attempted speed-up.
    unsigned beforeLost{},beforePairs{},beforeScenes{},beforeWindows{};
    double atEnd{};
};

// The "border" below is a dimensionless ratio of span to spacing in
// this invented plant. It is NOT an estimate of GPU utilization. Source
// slots give an optimistic upper bound. No queue or GPU completion is
// inferred here. Include a delayed response and a moving load to test
// whether a rule overfits a fixed, immediately visible threshold.
inline Score run(unsigned hz,Site site,Policy policy,double supply=18.,
                 double border=.58,double span=31.2,float own=.44f) {
    const Timing timing(hz,own);
    Display display(hz);
    display.window(hz/5);display.window(hz/5);
    check(display.head.ease()==2,"Should enter full protection before study");
    Probe probe;
    Score result{};
    double built=0,offered=0;
    unsigned hot=0;
    bool enabled=policy==Policy::Test || policy==Policy::StopEarly;
    bool done=false;
    // Score exactly 500 s. Follow a still-active trial for two
    // additional windows to check its response, without admitting
    // new trials or crediting their throughput in the original period.
    for(unsigned w=0;w<samples || (enabled && probe.testing && w<samples+2);++w) {
        const double cost=site==Site::Moving ? span*(1.+.18*std::sin(w*.37)) : span;
        const double full=timing.spacing(cost,2),one=timing.spacing(cost,1);
        const auto level=display.head.ease();
        double dt=timing.spacing(cost,level);
        if(policy==Policy::Full)dt=full;
        if(enabled)dt=probe.wait(full,one,probe.step);
        if(policy==Policy::Full || enabled)
            check(dt>=one && dt<=full,"Trial exceeded the protected range");
        if(dt<full-.001 && !result.first){
            result.first=w+1;result.beforeWindows=w;
            result.beforeLost=result.lost;result.beforePairs=result.pairs;
            result.beforeScenes=result.scenes;
        }
        if(w<samples)result.slow+=std::abs(dt-full)<.001;
        const double ratio=cost/dt;
        bool high=false;
        if(site==Site::Sensitive || site==Site::Delayed)high=dt<full-.001;
        else if(site==Site::Knee)high=ratio>border;
        else if(site==Site::Moving)high=ratio>border+.055*std::cos(w*.13);
        hot=high?hot+1:0;
        result.maxConsecutive=std::max(result.maxConsecutive,hot);
        const unsigned base=site==Site::Clear?0:site==Site::Busy?(hz*2+24)/25:1;
        const unsigned penalty=high && (site!=Site::Delayed || hot>1)?(6*hz*2+99)/100:0;
        const unsigned gaps=std::max(base,penalty);
        display.window(gaps);
        const double next=built+2000./dt;
        const double incoming=offered+2*supply;
        const unsigned pairs=unsigned(next)-unsigned(built);
        const unsigned scenes=std::min(pairs,unsigned(incoming)-unsigned(offered));
        built=next;offered=incoming;
        // This experiment is about persistent marginal loss after a
        // stall. A perfect first window uses unmodified recovery.
        if(w==0 && !gaps)enabled=false;
        if(w>=samples)probe.backoff=2;
        if(enabled && !done){
            probe.update(2*hz,gaps,scenes,pairs,full,one);
            // The fastest possible trial rejection based on one complete
            // result, with no retries until the overload episode ends.
            if(policy==Policy::StopEarly && probe.failed){
                done=true;
                probe.step=0;
            }
        }
        if(w>=samples)continue;
        result.lost+=gaps;result.extra+=gaps-base;
        result.pairs+=pairs;result.scenes+=scenes;
        result.atEnd=ratio;result.last=probe.step;
    }
    result.trials=probe.attempts;result.failures=probe.failed;
    return result;
}
// A negative control has to hold for every fixture, not just the mean.
// Count a repeat of an existing scene as a cost and never as a gain.
inline bool acceptable(const Score& base,const Score& trial) {
    if(trial.scenes<base.scenes)return false;
    if(trial.lost<=base.lost)return true;
    unsigned lost=trial.lost-base.lost,gain=trial.scenes-base.scenes;
    return gain ? 4*lost<=gain : lost<=5;
}
inline void challenge(unsigned hz,double seconds) {
    auto first=run(hz,Site::Sensitive,Policy::StopEarly);
    auto free=run(hz,Site::Independent,Policy::StopEarly);
    auto delayed=run(hz,Site::Delayed,Policy::StopEarly);
    auto limited=run(hz,Site::Independent,Policy::StopEarly,14.);
    check(!limited.trials && limited.slow==samples,"Repeated pairs mistaken for fresh work");
    check(first.beforeWindows==10 && first.beforeWindows==free.beforeWindows &&
          first.beforeLost==free.beforeLost && first.beforePairs==free.beforePairs &&
          first.beforeScenes==free.beforeScenes,"Different history before first trial");
    check(first.trials==1 && first.failures==1 && first.maxConsecutive==1 &&
          delayed.trials==1 && delayed.failures==1 && delayed.maxConsecutive==2,
          "Immediate or delayed overload response");
    for(double border:{.54,.58})for(double supply:{18.,60.}) {
        const auto fixed=run(hz,Site::Knee,Policy::Full,supply,border);
        const auto test=run(hz,Site::Knee,Policy::Test,supply,border);
        check(test.extra>0 && test.maxConsecutive>0 && test.scenes>fixed.scenes,
              "Threshold never crossed or no distinct capacity");
        if(supply==60.)check(test.pairs==test.scenes,"Unexpected source limit");
        if(hz==90)std::printf("control %.2f offer %.0f | %.3f -> %.3f scenes/s, extra steps %u, visits %u\n",
            border,supply,fixed.scenes/seconds,test.scenes/seconds,test.extra,test.failures);
    }
    const auto normal=run(hz,Site::Sensitive,Policy::Player);
    if(hz<=100)check(!acceptable(normal,first),"Expected first-trial harm missing");
    if(hz==90)std::printf("stop at first %u Hz | %u trials, %u extra steps for %d scenes. Limited trials %u\n",
        hz,first.trials,first.extra,int(first.scenes)-int(normal.scenes),limited.trials);
}
inline void report() {
    constexpr unsigned rates[]={60,72,80,90,100,120,144};
    constexpr const char* names[]={"independent","sensitive","knee58","delayed","moving","busy","clear"};
    std::puts("case hz | player scenes/s lost full | protected scenes/s | model scenes/s lost extra peak_hot_s attempts/end");
    constexpr double seconds=2.*samples;
    unsigned rejected{},earlyRejected{};
    for(unsigned hz:rates)challenge(hz,seconds);
    for(unsigned hz:rates)for(unsigned i=0;i<std::size(names);++i) {
        const auto site=static_cast<Site>(i);
        const auto p=run(hz,site,Policy::Player);
        const auto b=run(hz,site,Policy::Full);
        const auto t=run(hz,site,Policy::Test);
        const auto fast=run(hz,site,Policy::StopEarly);
        rejected+=!acceptable(p,t);earlyRejected+=!acceptable(p,fast);
        std::printf("%s %u | %.3f %u %u | %.3f | %.3f %u %u %u %u/%u\n",
                    names[i],hz,p.scenes/seconds,p.lost,p.slow,b.scenes/seconds,t.scenes/seconds,
                    t.lost,t.extra,2*t.maxConsecutive,t.trials,t.last);
        check(b.slow==samples && !b.extra,"Unconditional reference exposure");
        check(t.scenes<=t.pairs && t.scenes<=seconds*18,"Unreal source throughput");
        if(site==Site::Independent){
            if(hz<=100)check(p.slow==samples,"Player recovered on a nonquiet window");
            else check(p.slow==1,"Player failed to recover above 100 Hz");
            check(t.first && t.first<=30 && !t.extra && t.scenes>b.scenes,"No benefit at independent loss");
        }
        if(site==Site::Sensitive || site==Site::Delayed){
            check(t.maxConsecutive<=2 && t.trials==t.failures,"Stayed longer than four seconds at increased loss");
            check(t.extra*200<=seconds*hz,"Tried too often under load");
        }
        if(site==Site::Knee)check(t.atEnd>=.54 && t.atEnd<=.58 && t.scenes>b.scenes,"Failed middle-capacity fixture");
        if(site==Site::Busy)check(!t.trials && t.slow==samples,"Accelerated during genuine overload");
        if(site==Site::Clear)check(t.scenes==p.scenes && t.pairs==p.pairs && t.lost==p.lost,"Changed clear case");
    }
    check(rejected && earlyRejected,"Negative control unexpectedly survived");
    std::printf("Reject both. Failures in 49 comparisons with the player: retry %u, first response %u.\n",
                rejected,earlyRejected);
}
} // namespace pressure
