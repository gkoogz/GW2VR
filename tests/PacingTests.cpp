#include "Pacing.h"
#include "ImportWindow.h"
#include "StereoPacing.h"
#include "GamePostTiming.h"
#include "OrbitCapture.h"
#include "WorldPace.h"
#include "CaptureDeadline.h"
#include "SceneDemand.h"
#include "StereoGpuTime.h"
#include "EarlyFlush.h"
#include "LateImage.h"
#include "OrderTrial.h"
#include <fstream>
#include "CornerLight.h"
#include "FirstUse.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <iostream>
namespace {
bool serviceAccounting() {
    vr::PairService work;
    double now=100;
    auto ask=[&](float ms=12.f,uint64_t gen=1,uint64_t rev=2,float refresh=10.f) {
        now+=42;return work.sample(now,gen,rev,refresh,ms);
    };
    if(ask()!=0)return false;
    for(unsigned i=0;i<7;++i)if(ask(i%4==3?20.f:12.f)!=0)return false;
    if(ask(20)!=14.f || ask(20)!=15.f || ask(12,2) || ask(12,2,3))return false;
    if(ask(0) || ask(NAN) || ask(12,0) || ask(12,1,0))return false;
    for(unsigned i=0;i<9;++i)if(ask()!=(i==8?12:0))return false;
    now+=999;
    if(ask()!=0)return false;
    vr::WorldPace pace;
    vr::GpuParts stage{};
    stage.pairs=stage.runs[0]=16;stage.ms[0]=32;stage.quiet[0]=16;
    if(vr::PairService::interval(32,10,2,pace)!=64.f)return false;
    for(unsigned i=0;i<10;++i)pace.window(stage);
    for(const float period:{4.f,6.94f,8.33f,11.11f,12.5f,13.89f,16.67f,25.f})
        for(unsigned ease=0;ease<3;++ease)for(float span:{5.f,14.f,23.f,32.f,42.f,68.f}) {
            const float offer=vr::PairService::interval(span,period,ease,pace);
            if(offer<span || offer<(2+ease)*period-1.5f || offer>pace.interval(span,period,ease)+.001f)return false;
        }
    return true;
}
bool sceneDemand() {
    using Demand=vr::SceneDemand;
    Demand::Source source;
    for(unsigned i=0;i<4;++i)source.post(1000+i*9.);
    if(source.period())return false;
    source.post(1036);
    if(source.period()!=9)return false;
    Demand::Service worker;
    Demand::Link link;
    for(unsigned n=1;n<=7;n++)
        if(worker.observe(2,n,n*56,n*56+56,n==4?36.:28.).scene)return false;
    const auto p=worker.observe(2,8,448,504,26);
    link.publish(p);
    if(link.read().work!=36 || p.defer(450,8,source.period()) ||
       p.defer(459,8,9) || !p.defer(459,9,9) || p.defer(504,9,9) ||
       p.defer(450,9,20) || !p.defer(450,10,20) ||
       p.defer(450,7,9) || p.defer(450,11,9) || p.defer(445,8,9) ||
       p.defer(560,10,9) || p.defer(450,8,0) || p.defer(450,8,56))return false;
    if(worker.observe(2,8,504,560,28).scene)return false;
    for(unsigned n=9;n<=19;++n)
        if(worker.observe(2,n,n*56+56,n*56+112,26).work!=36)return false;
    if(worker.observe(2,20,1176,1232,26).work!=28 ||
       worker.observe(2,21,1232,1288,60).defer(1232,22,9) ||
       worker.observe(3,22,1288,1344,20).scene)return false;
    source.post(1048);
    if(source.period()!=12)return false;
    source.post(2100);
    if(source.period())return false;
    link.publish({});
    if(link.read().defer(448,8,9))return false;
    for(double unit:{.5,1.,1.6}) {
        // Equal relationships, regardless of rate or GPU speed.
        const Demand::Plan relative{42,100,50*unit,30*unit};
        if(relative.defer(100+unit*5,42,unit*10) ||
           !relative.defer(100+unit*12,43,unit*10) ||
           relative.defer(100+unit*12,43,unit*22))return false;
    }
    return true;
}
bool viewPrediction() {
    vr::WorldLead lead;
    if(lead.ahead(900,10,0,0)!=25 || lead.ahead(900,10,800,20)!=60)return false;
    // The same pair can occupy more than one refresh. Its ideal target
    // lies between them, even when the GPU timestamps are very short.
    for(int i=0;i<120;++i) {
        const double time=1000+10*i;
        lead.observe(time,time-20-10*(i%2),10);
        lead.observe(time,time-60,10); // two eyes contribute one observation
    }
    auto ahead=lead.ahead(2200,10,3,5);
    if(std::abs(ahead-25)>.5f)return false;
    lead.observe(2200,100,10);
    if(lead.ahead(2210,10,3,5)!=ahead)return false;
    if(lead.ahead(2210,20,16,40)!=36 || lead.ahead(2500,10,16,24)!=28)return false;
    lead.observe(2500,2490,10);
    if(lead.ahead(2510,10,90,13)!=10)return false;
    lead.observe(1000,940,10);
    if(lead.ahead(1010,10,12,22)!=60)return false;
    lead.observe(1000,1060,10);
    return lead.ahead(1010,10,12,22)==60;
}
// The owner's session of 24 December, 11:41:00, head thread on, 90 Hz: a
// world pair measured 25.2 ms on the GPU, its stages 24.92 ms in the mean
// and 11.31 ms at their cheapest, and the world came at 18.9 pairs a second.
bool worldPace() {
    const float refresh=11.11f;
    vr::WorldPace pace;
    // Unmeasured, the whole span counts as before: one pair every 50.4 ms.
    if(pace.own()!=1 || std::abs(pace.interval(25.2f,refresh,0)-50.4f)>.01f)return false;
    vr::GpuParts parts;
    const float mean[]{0,.36f,1.46f,.26f,.51f,.05f,.41f,.18f,1.60f,2.72f,.19f,1.00f,.72f,4.91f,1.09f,3.23f,.65f,1.37f,.79f,2.83f,.54f,.03f};
    const float quiet[]{0,.31f,1.16f,.11f,.41f,.05f,0,.03f,.33f,1.98f,.17f,.56f,.54f,4.16f,.05f,.05f,.27f,.22f,.11f,.55f,.22f,0};
    for(unsigned i=0;i<22;++i) {parts.ms[i]=mean[i];parts.quiet[i]=quiet[i];}
    // Too few timed pairs say nothing.
    parts.pairs=7;pace.window(parts);
    if(pace.own()!=1)return false;
    parts.pairs=16;
    for(unsigned i=0;i<6;++i)pace.window(parts);
    // 11.28 of 24.90 ms were its own: a pair every 22.9 ms, not every 50.4.
    if(std::abs(pace.own()-.46f)>.02f)return false;
    const float after=pace.interval(25.2f,refresh,0);
    // Do not assume a particular adapter, eye size or refresh period.
    // Missed slots never reduce the base budget, and a fresh controller
    // must never borrow from an unseen GPU interval.
    for(unsigned hz:{50u,60u,72u,75u,80u,90u,100u,120u,144u,165u,240u}) {
        const float ms=1000.f/hz;
        for(float span:{0.f,.5f,4.f,8.f,14.f,25.2f,37.f,43.f,50.f,68.f,126.f}) {
            const vr::WorldPace cold;
            float last=pace.interval(span,ms,0);
            for(unsigned level=0;level<=2;++level) {
                const auto target=pace.slotInterval(span,ms,level);
                if(target+.001f<last || target>pace.interval(span,ms,level) ||
                   target+.001f<(2+level)*ms-1.5f ||
                   std::abs(cold.slotInterval(span,ms,level)-cold.interval(span,ms,level))>.001f)return false;
                last=target;
            }
        }
    }
    if(pace.slotInterval(43.f,refresh,2)>65.f)return false;
    if(after<22.f || after>24.f)return false;
    if(pace.readyInterval(25.2f,refresh,0)!=after ||
       pace.readyInterval(10,refresh,0)>=pace.interval(10,refresh,0) ||
       pace.readyInterval(10,refresh,0)<1.25f*refresh ||
       pace.readyInterval(0,refresh,0)!=pace.interval(0,refresh,0) ||
       pace.readyInterval(10,refresh,1)!=pace.interval(10,refresh,1))return false;
    // The one-refresh experiment never borrows from the GPU budget,
    // startup or display recovery. The player keeps the standard floor.
    if(pace.readyInterval(10,refresh,0,true)!=refresh ||
       pace.readyInterval(10,refresh,0)!=1.25f*refresh ||
       pace.readyInterval(25.2f,refresh,0,true)!=after ||
       pace.readyInterval(0,refresh,0,true)!=pace.interval(0,refresh,0) ||
       pace.readyInterval(10,refresh,1,true)!=pace.interval(10,refresh,1) ||
       vr::WorldPace{}.readyInterval(8,refresh,0,true)!=vr::WorldPace{}.interval(8,refresh,0))return false;
    // While the headset thread misses refreshes the old interval holds, and
    // half of the room comes back with half of the easing.
    if(std::abs(pace.interval(25.2f,refresh,2)-50.4f)>.5f)return false;
    const float half=pace.interval(25.2f,refresh,1);
    if(half<=after+10.f || half>=50.4f-10.f)return false;
    // A 12 ms setup stage paid only once every 4 pairs costs 3 per
    // pair. Account for that before deciding how much work can fit.
    vr::GpuParts occasional{};
    occasional.pairs=16;
    occasional.ms[2]=3;occasional.quiet[2]=12;occasional.runs[2]=4;
    occasional.ms[9]=17;occasional.quiet[9]=7;occasional.runs[9]=16;
    vr::WorldPace counted;
    for(unsigned i=0;i<12;++i)counted.window(occasional);
    if(std::abs(counted.own()-.5f)>.001f || counted.interval(20,refresh,2)<39.9f)return false;
    occasional.runs[2]=0;
    for(unsigned i=0;i<12;++i)counted.window(occasional);
    if(std::abs(counted.own()-.95f)>.001f)return false;
    // Never sooner than every second refresh, later while the headset
    // thread misses, and never slower than ten pairs a second.
    if(std::abs(pace.interval(8.f,refresh,0)-(2*refresh-1.5f))>.01f ||
       std::abs(pace.interval(8.f,refresh,2)-(4*refresh-1.5f))>.01f ||
       pace.interval(900.f,refresh,0)!=100.f)return false;
    // One window of cheap runs must not be believed beyond the limit, and a
    // GPU the world has to itself counts in full.
    for(auto& v:parts.quiet)v*=.2f;
    for(unsigned i=0;i<12;++i)pace.window(parts);
    if(pace.own()<vr::WorldPace::least-.001f || pace.own()>vr::WorldPace::least+.01f)return false;
    parts.quiet=parts.ms;
    for(unsigned i=0;i<12;++i)pace.window(parts);
    if(pace.own()<.99f)return false;
    // A stage seen in one pair of sixteen is dearer at its cheapest than in
    // the mean. That must never count as more than the whole span.
    parts.quiet[15]=40.f;
    for(unsigned i=0;i<4;++i)pace.window(parts);
    return pace.own()<=1.f && pace.interval(25.2f,refresh,0)<=50.41f;
}
bool worldWakes() {
    using Pace=vr::WorldPace;
    using Turn=Pace::Turn;
    unsigned queries=0;
    bool ready=false;
    const auto packet=[&]{++queries;return ready;};
    const auto turn=[&](double now,bool available=true,bool early=true) {
        return Pace::turn(now,1014.,1021.,available,early,packet);
    };
    // An absent or invalid early window cannot cause a builder poll.
    if(Pace::turn(1019.,NAN,1021.,true,true,packet)!=Turn::Idle ||
       Pace::turn(1021.,1021.,1021.,true,true,packet)!=Turn::Draw || queries)return false;
    // The preceding GPU pair has finished. The builder finishes
    // partway through the first poll in the early window.
    if(turn(1013.9)!=Turn::Idle || queries || turn(1014.)!=Turn::Builder || queries!=1)return false;
    ready=true;
    if(turn(1014.3)!=Turn::Draw || queries!=2)return false;
    // Opposite order: a ready builder cannot bypass a GPU pair still
    // flying, a used request, or a newly eased display.
    if(turn(1016.,false)!=Turn::Idle || turn(1017.,true,false)!=Turn::Idle || queries!=2)return false;
    if(turn(1018.)!=Turn::Draw || queries!=3)return false;
    // A slow builder cannot postpone the ordinary deadline or cause
    // another draw while the preceding pair still owns the device.
    ready=false;
    if(turn(1020.9)!=Turn::Builder || queries!=4)return false;
    return turn(1021.)==Turn::Draw && turn(1022.,false)==Turn::Idle &&
           turn(1023.,true,false)==Turn::Draw && queries==4;
}
bool freshPace() {
    using Pace=vr::WorldPace;
    using Turn=Pace::Turn;
    Pace pace;
    vr::GpuParts parts;
    parts.pairs=16;parts.ms[9]=10;parts.quiet[9]=4;
    for(unsigned i=0;i<8;++i)pace.window(parts);
    const float ordinary=pace.interval(10,10,0),early=pace.readyInterval(10,10,0);
    if(ordinary!=18.5f || early!=12.5f)return false;
    vr::FreshPace timing;
    vr::StereoSampleInterval queries;
    unsigned submitted=0,extra=0;
    bool pending=false;
    for(unsigned i=0;i<=8;++i) {
        const auto now=1000+20*i;
        const float measured=pending?10.f:0.f;
        pending=queries.begin(now,false);
        if(pending)++submitted;
        const bool carry=timing.carry(now,1,10,submitted,measured,true);
        if(carry)++extra;
        if(carry && measured>0)return false;
        const auto first=now+(carry || measured>0?early:ordinary),due=now+ordinary;
        const auto turn=[&](float at,bool available,bool ready) {
            return Pace::turn(at,first,due,available,true,[&]{return ready;});
        };
        // Startup has no measurement. After that, every ready packet
        // may use the same budget, never while a GPU pair is in flight.
        if(turn(now+early,false,true)!=Turn::Idle || turn(now+early-.1f,true,true)!=Turn::Idle ||
           turn(now+early,true,true)!=(i?Turn::Draw:Turn::Idle) ||
           turn(now+early,true,false)!=(i?Turn::Builder:Turn::Idle) ||
           turn(due,true,false)!=Turn::Draw)return false;
    }
    if(extra!=6 || submitted!=3)return false;
    // No result for the pending query, then a late delivery. Neither
    // should earn early starts on the following untimed pairs.
    if(timing.carry(1180,1,10,3,0,true) || timing.carry(1200,1,10,3,10,true) ||
       timing.carry(1220,1,10,3,0,true))return false;
    const auto sample=[](float ms=10) {
        vr::FreshPace p;
        p.carry(1000,7,10,1,0,true);
        p.carry(1020,7,10,1,ms,true);
        return p;
    };
    // Measure expiry from issue, including time spent waiting for a
    // newer packet. Recheck generation and period when it wakes us.
    auto p=sample();
    if(!p.valid(1179.9,7,10) || p.valid(1180,7,10) || p.valid(999,7,10) ||
       p.valid(1040,8,10) || p.valid(1040,7,11) || p.valid(NAN,7,10))return false;
    for(unsigned i=0;i<3;++i)if(!p.carry(1040+20*i,7,10,1,0,true))return false;
    if(p.carry(1100,7,10,1,0,true))return false;
    p=sample();
    if(p.carry(1040,7,10,1,0,false) || p.carry(1060,7,10,1,0,true))return false;
    p=sample();
    if(p.carry(1040,8,10,1,0,true) || p.carry(1060,7,10,1,0,true))return false;
    p=sample();p.reset();
    return !p.carry(1040,7,10,1,0,true) && !sample(NAN).carry(1040,7,10,1,0,true) &&
           !sample(0).carry(1040,7,10,1,0,true) && !sample().carry(1180,7,10,1,0,true);
}
bool enoughSources() {
    vr::SourceRate rate;
    uint64_t source=100;
    double now=1000;
    auto update=[&](unsigned step,double ms=20.,uint64_t gen=1,float period=12.5f) {
        source+=step;now+=ms;
        return rate.observe(now,gen,period,source,true);
    };
    for(unsigned i=0;i<100;++i) if(update(1))return false;
    for(unsigned i=0;i<40;++i)update(i%2==0 ? 2:1);
    if(!rate.ready(now,1,12.5f) || rate.ready(now+51.,1,12.5f) || rate.ready(now,2,12.5f) ||
       rate.ready(now,1,11.1f) || rate.ready(now-1.,1,12.5f))return false;
    for(unsigned i=0;i<36;++i)update(1);
    if(rate.ready(now,1,12.5f))return false;
    auto settle=[&] {
        for(unsigned i=0;i<45;++i)update(2);
        return rate.ready(now,1,12.5f);
    };
    if(!settle() || update(1,51.) || !settle() || update(1,20,2) || !settle() ||
       update(1,20,1,11.1f) || !settle() || update(40) || !settle())return false;
    source=20;
    if(update(1) || !settle() || update(1,-1.) || !settle() ||
       rate.observe(now,1,12.5f,source,false) || rate.ready(now,1,12.5f))return false;
    if(!settle())return false;
    for(unsigned j=0;j<3;++j)update(0);
    if(rate.ready(now,1,12.5f))return false;
    // No burst can open the path if steady rate is slow.
    for(unsigned i=0;i<90;++i) if(update((i%12) ? 1:7,25.))return false;
    return true;
}
bool highSupply() {
    using Rate=vr::SourceRate;
    Rate normal,trial;
    double time=1000;
    uint64_t serial=1;
    auto post=[&](double milliseconds,unsigned step){
        time+=milliseconds;serial+=step;
        normal.observe(time,1,12.5f,serial,true);
        trial.observe(time,1,12.5f,serial,true,Rate::Window::HighSupply);
    };
    auto window=[&](unsigned count,double ms,unsigned extra,bool open,bool high){
        for(unsigned i=0;i<count;++i)post(ms,1+((i+1)*extra/count-i*extra/count));
        return normal.ready(time,1,12.5f)==open && trial.ready(time,1,12.5f)==high;
    };
    post(0,0);
    if(!window(16,22.5,6,false,true) || !window(20,18.,2,false,true) ||
       !window(22,17.,0,false,false))return false;
    if(!window(16,23.,6,false,false) || !window(18,20.,9,true,true) ||
       !window(20,18.,2,false,true))return false;
    post(51,1);
    return !trial.ready(time,1,12.5f) && window(18,20.,0,false,false);
}
bool sustainedSupply() {
    using Rate=vr::SourceRate;
    Rate rate;
    double time=1000.;
    uint64_t serial=1;
    auto post=[&](unsigned step,double ms,float period=12.5f,uint64_t gen=1) {
        time+=ms;serial+=step;
        return rate.observe(time,gen,period,serial,true,Rate::Window::Sustained);
    };
    auto window=[&](unsigned count,unsigned posts,double ms,float period=12.5f) {
        for(unsigned i=0;i<count;++i)post((i+1)*posts/count-i*posts/count,ms,period);
        return rate.ready(time,1,period);
    };
    if(post(1,0.) || window(18,21,20.) || !window(18,22,20.) ||
       !window(18,20,20.) || window(18,19,20.))return false;
    // Active at one steady post per fast pair, closed on falling below
    // that supply even though the game is still producing 60 posts/s.
    if(!window(23,23,16.) || window(23,22,16.) || !window(18,22,20.) ||
       post(1,51.) || !window(18,22,20.) || post(1,20.,12.5f,2))return false;
    // A long display period must not turn 55 posts/s into an opening.
    if(post(1,20.,16.f) || window(18,20,20.,16.f) || !window(18,21,20.,16.f) ||
       post(0,66.,16.f))return false;
    return !window(18,18,20.,16.f);
}
bool displaySupply() {
    using Rate=vr::SourceRate;
    using Window=Rate::Window;
    for(float period:{0.f,8.333f,12.34f,12.5f,1000.f/72,1000.f/60,18.f})
        if(Rate::playerWindow(period)!=Window::Sustained)return false;
    for(float period:{10.f,1000.f/90,12.33f})
        if(Rate::playerWindow(period)!=Window::Display)return false;
    for(unsigned hz:{60u,72u,80u,90u,100u}) {
        const float period=1000.f/hz;
        Rate rate;
        double at=1000.;
        uint64_t serial=1;
        auto post=[&]{return rate.observe(at,1,period,serial,true,Window::Display);};
        if(post())return false;
        // A window slightly over 360 ms, sampled close to the ordinary
        // two-refresh cadence. Some starts see the same source serial.
        const auto count=unsigned(std::ceil(365./(period*2-1.5)));
        auto window=[&](unsigned frames,unsigned samples) {
            for(unsigned i=0;i<samples;++i) {
                serial+=(i+1)*frames/samples-i*frames/samples;
                at+=365./samples;
                post();
            }
            return rate.ready(at,1,period);
        };
        const unsigned enter=unsigned(std::ceil(std::min(hz*.74,58.)*.365));
        const unsigned stay=unsigned(std::ceil(std::min(hz*.66,54.)*.365));
        if(window(enter-1,count) || !window(enter,count) || !window(stay,count) ||
           window(stay-1,count) || !window(enter,count) || window(enter,enter+1))return false;
        // A low pair rate or an old request cannot earn credit merely
        // by encountering a producer burst.
        if(window(24,9) || !window(enter,count))return false;
        at+=4*period+1;
        if(post() || rate.ready(at,1,period))return false;
    }
    return true;
}
bool phaseClock() {
    vr::CaptureDeadline clock;
    if(clock.active(1000.) || clock.due(1000.))return false;
    for(unsigned fps:{32u,45u,60u,72u,80u,90u,120u,165u,240u}) {
        unsigned starts=0;
        double last=0;
        clock.clear();
        for(unsigned i=0;i<10*fps;++i) {
            double now=1000.+i*1000./fps;
            if(!clock.active(now) || clock.due(now)) {
                if(now-last<9.)return false;
                clock.started(now);last=now;++starts;
                if(clock.due(now) || !clock.active(now))return false;
            }
        }
        if(starts>601 || starts<9*std::min(55u,fps))return false;
    }
    clock.started(22000.);
    clock.started(22022.);
    if(!clock.due(22034.) || clock.due(22030.) || clock.active(20000.) ||
       clock.active(22100.))return false;
    clock.started(22090.);
    if(clock.due(22100.) || !clock.due(22107.))return false;
    clock.started(NAN);
    return !clock.active(25000.) && !clock.due(25000.);
}

bool gamePostTiming() {
    vr::GamePostTiming timer;
    if(timer.observe(0,90).intervals || timer.observe(1,100).intervals ||
       timer.observe(1,199).intervals || timer.observe(1,299).intervals)return false;
    auto a=timer.observe(2,499);
    if(a.intervals!=3 || a.elapsed!=399 || a.longest!=200 || a.gaps100!=2 || a.gaps200!=1)return false;
    // A gap in delivery or a paused runtime must not join two worlds.
    if(timer.observe(4,5000).intervals || timer.observe(0,5200).intervals ||
       timer.observe(5,5600).intervals || timer.observe(5,5500).intervals)return false;
    a=timer.observe(6,5520);
    if(a.intervals!=1 || a.longest!=20 || a.elapsed!=20 || a.gaps100 || a.gaps200)return false;
    if(timer.observe(6,NAN).intervals || timer.observe(7,7000).intervals)return false;
    for(unsigned i=1;i<100;++i)timer.observe(7,7000+50*i);
    a=timer.observe(8,12000);
    return a.intervals==100 && a.elapsed==5000 && a.longest==50 && !a.gaps100;
}
bool sceneOpportunity() {
    vr::SceneOpportunity flow;
    bool wider=false,demand=false;
    struct Head {bool active=true,failed=false;unsigned ease{},serial=1;float shown=90,world=40;} h;
    double t=1000;
    const auto post=[&] {return flow.observe(t,true,1000.f/90,h,wider,demand);};
    const auto window=[&](unsigned frames) {
        for(unsigned i=0;i<frames;++i) {post();t+=2000./frames;}
        ++h.serial;
        return post();
    };
    if(post() || window(60) || !window(88) || !window(64) || window(54) || !window(80))return false;
    if(flow.observe(t,false,11,h) || post() || !window(80))return false;
    if(window(170) || !window(80))return false;
    t+=150;
    if(post())return false;
    for(int k=0;k<10;++k) {t+=25.;post();}
    ++h.serial;
    if(post() || !window(80))return false;
    h.ease=1;
    if(post())return false;
    h.ease=0;
    if(post() || !window(80))return false;
    h.shown=78;
    if(post())return false;
    h.shown=90;h.world=22;
    if(window(80))return false;
    h.world=40;
    if(!window(80))return false;
    wider=true;
    if(!window(54) || window(44) || window(52) || !window(64))return false;
    h.world=20;
    if(window(74))return false;
    demand=true;
    if(post() || !window(74))return false;
    h.world=15;
    if(window(74))return false;
    h.world=20;
    if(post() || window(114) || !window(74))return false;
    h.ease=1;
    if(post())return false;
    h.ease=0;
    h.active=false;
    return !post();
}
bool sceneRecovery() {
    vr::SceneOpportunity flow;
    struct Head {bool active=true,failed=false;unsigned ease{},serial=1;float shown=80,world=46;} h;
    double t=1100;
    float period=12.5f;
    const auto post=[&] {return flow.observe(t,true,period,h);};
    const auto window=[&](unsigned frames) {
        for(unsigned i=0;i<frames;++i) {post();t+=2000./frames;}
        ++h.serial;
        return post();
    };
    if(post() || !window(102) || flow.canRecover() ||
       !window(128) || !flow.canRecover() || !window(112) || !flow.canRecover() ||
       !window(100) || flow.canRecover() || !window(112) || flow.canRecover() ||
       !window(124) || !flow.canRecover())return false;
    t+=55;
    if(!post() || flow.canRecover() || !window(126) || flow.canRecover() ||
       !window(126) || !flow.canRecover())return false;
    h.world=37;
    if(!post() || flow.canRecover())return false;
    h.world=42;period=8.3333f;h.shown=120;
    if(!window(128) || flow.canRecover())return false;
    period=12.5f;h.shown=80;
    if(!window(128) || !flow.canRecover())return false;
    return !flow.observe(t,false,period,h) && !flow.canRecover() && !post();
}
bool importTiming() {
    vr::ImportWindow q;
    double ms=1;
    auto opportunity=[&](float upload=2.f,float submit=55.f,float spent=3.f,
                         float early=0.f,unsigned generation=4) {
        const auto b=q.open(generation,ms,12.5f,spent,upload);
        ms+=submit+early;
        q.finish(ms,submit,early);
        ms+=7;
        return b;
    };
    for(int i=0;i<8;i++)if(opportunity(2,.7f))return false; // WaitFrame paced
    if(opportunity() || opportunity() || opportunity() || !opportunity())return false;
    if(opportunity(2,50,10) || !opportunity(2,50,2,8) || opportunity())return false;
    // An expensive launch defers further attempts even after several short uploads.
    for(int i=0;i<12;i++)if(opportunity())return false;
    for(int i=0;i<24;i++)opportunity();
    if(!opportunity() || opportunity(9) || opportunity() || opportunity(2,60,1,0,5))return false;
    if(opportunity() || opportunity() || opportunity() || !opportunity())return false;
    if(!opportunity(2,2) || opportunity())return false;
    return !q.open(0,ms,12.5f,1,1) && !q.open(4,ms,0,1,1);
}
// A blocking runtime that takes a pair when it has finished the last one.
// Pairs become free at the given intervals, whatever the add-on does.
struct Blocking {
    vr::ImportWindow q;
    double free=1000,now=1000;
    unsigned waits{},late{};
    double worst{};
    // Returns the time a scene arriving at 'packet' was imported, or 0.
    double pair(double interval,double packet=0,float drawing=6.f) {
        now+=drawing;
        const double next=free+interval,rendered=now;
        const bool allowed=q.open(4,now,12.5f,drawing,2.f);
        double imported=0;
        float held=0,launch=0;
        if(allowed) {
            const double end=q.until(now);
            if(end>now) {
                ++waits;
                if(packet>now && packet<=end)now=packet;
                else if(!(packet && packet<=now))now=end;
                held=float(now-rendered);
            }
            if(packet && packet<=now) {imported=now;now+=launch=2.f;}
        }
        const double called=now;
        if(called>next) {if(held>0){++late;worst=std::max(worst,called-next);}free=called;}
        else free=next;
        now=free+.3;
        q.finish(now,float(now-called),launch,held);
        return imported;
    }
};
bool boundedWait() {
    {
        // 30 ms apart. The pair is drawn after 6 ms and the next moment
        // the runtime can take it is 24 ms later. A scene 8 ms before
        // that moment makes this frame, and costs it nothing.
        Blocking r;
        for(int i=0;i<20;++i)r.pair(30);
        const double next=r.free+30;
        const double got=r.pair(30,next-8);
        if(!(got>0) || got!=next-8 || r.free!=next || r.late)return false;
        // One that comes too late must not hold the pair.
        const double following=r.free+30;
        if(r.pair(30,following-1) || r.free!=following || r.late)return false;
    }
    {
        // An irregular runtime closes the window.
        Blocking r;
        for(int i=0;i<40;++i)r.pair(i%2?48:24);
        if(r.waits)return false;
    }
    {
        // It suddenly gets faster. One late pair, then no waits for 2 s.
        Blocking r;
        for(int i=0;i<20;++i)r.pair(36);
        if(!r.waits)return false;
        const auto before=r.waits;
        const double at=r.free;
        r.pair(16);
        if(r.late!=1 || r.worst>14)return false;
        while(r.free<at+1900)r.pair(36);
        if(r.waits!=before+1)return false;
    }
    {
        // The block is a fixed cost, not a wait for the last pair. Every
        // wait then only delays, and the window closes for good.
        vr::ImportWindow q;
        double now=1000;
        unsigned waits=0,lately=0;
        for(int i=0;i<900;++i) {
            now+=6;
            const double drawn=now;
            const bool open=q.open(4,now,12.5f,6.f,2.f);
            // A scene is already there for every other pair.
            if(open && i%2)now=q.until(now);
            const float held=float(now-drawn);
            waits+=held>0;
            if(i>=600)lately+=held>0;
            now+=24;
            q.finish(now,24,0,held);
        }
        if(!waits || lately)return false;
    }
    return true;
}
// The owner's session of 24 December, 11:53, as a model: 90 Hz, every pair
// takes two refreshes, xrBeginFrame returns after 4.8 ms, preparing and
// recording take 4.05 ms, so the runtime holds each pair for about 13 ms. A
// scene arrives every 60 ms, its import costs the headset thread 3.1 ms and
// its builder then needs 'build' ms; the eyes can use it from the first pair
// prepared after that. 'mixed': the runtime takes every fourth pair after
// one refresh. 'quickFrom': from that pair on it takes every pair after one.
struct HeldPairs {
    unsigned early{},after{},late{};
    double wait{}; // mean ms from a scene's arrival to the pair that uses it
};
// jitter: xrBeginFrame takes 4.8 ms give or take this much. slowEvery, slow:
// every so many pairs it takes that much longer. With either, a late pair is
// taken at the runtime's next refresh, not at once.
HeldPairs heldPairs(bool mixed,double build,int quickFrom=1<<30,double jitter=0,int slowEvery=0,double slow=0) {
    vr::ImportWindow q;
    HeldPairs r;
    const double period=1000./90,draw=4.05,cost=3.1;
    const bool nextRefresh=jitter>0 || slowEvery>0;
    uint32_t seed=12345;
    double free=1000,now=1000.3,scene=1010,ready=0,arrived=0,sum=0;
    unsigned used=0;
    float upload=0;
    bool building=false;
    for(int i=0;i<4000;++i) {
        seed=seed*1664525u+1013904223u;
        double begin=4.8+jitter*(double(seed>>8)/double(1u<<23)-1.);
        if(slowEvery>0 && i%slowEvery==slowEvery-1)begin+=slow;
        now+=begin;
        if(building && ready<=now) {sum+=now-arrived;++used;building=false;}
        now+=draw;
        const double rendered=now;
        const bool open=q.open(4,now,float(period),float(draw),upload);
        upload=0;
        float launch=0,held=0;
        if(open && !building) {
            const double end=q.until(now);
            if(scene>now && scene<=end)now=scene;
            held=float(now-rendered);
            if(scene<=now) {
                arrived=scene;scene+=60;
                now+=cost;launch=upload=float(cost);
                ready=now+build;building=true;++r.early;
            }
        }
        const double called=now,next=free+((mixed && i%4==3) || i>=quickFrom?period:2*period);
        if(called>next) {++r.late;free=nextRefresh?next+std::ceil((called-next)/period)*period:called;}
        else free=next;
        now=free+.3;
        q.finish(now,float(now-called),launch,held);
        if(!building && scene<=now) {
            arrived=scene;scene+=60;
            now+=cost;upload=float(cost);
            ready=now+build;building=true;++r.after;
        }
    }
    r.wait=used?sum/used:0;
    return r;
}
// Only a deliberately armed player session compares orders. Simulated
// time exercises the complete experiment and the first minute after it.
bool orderTrial() {
    namespace fs=std::filesystem;
    using vr::LateImage;
    if(vr::switches::lateAlternate.on() || vr::switches::lateImage.on()) return false;
    const auto work=fs::temp_directory_path()/(L"GW2VROrder-"+std::to_wstring(GetCurrentProcessId())+
                                             L"-"+std::to_wstring(GetTickCount64()));
    if(!fs::create_directory(work)) return false;
    const auto file=work/"settings.ini",request=work/"image-order-0.9.51.26.once",used=work/"image-order-0.9.51.26.used";
    // Never pick up an unclaimed marker for a previous version.
    const auto old=work/"image-order-0.9.51.12.once";
    std::ofstream(old,std::ios::trunc).close();
    vr::OrderTrial trial;
    trial.prepare(file);
    if(trial.claim(true) || !fs::remove(old)) return false;
    trial.prepare(file);
    if(trial.claim(true)) return false;
    std::ofstream(request)<<"not a marker";
    trial.prepare(file);
    if(trial.claim(true) || !fs::exists(request)) return false;
    std::ofstream(request,std::ios::trunc).close();
    trial.prepare(file);
    if(trial.claim(false) || !fs::exists(request) || !trial.claim(true) || trial.claim(true))return false;
    if(!fs::exists(used) || fs::exists(request))return false;
    trial.prepare(file);
    if(trial.claim(true))return false;
    std::ofstream(request,std::ios::trunc).close();
    trial.prepare(file);
    if(trial.claim(true) || !fs::exists(request))return false;
    fs::remove(request);fs::remove(used);fs::remove(work);
    LateImage first;
    LateImage::trial(true);
    unsigned late=0;
    for(unsigned i=0;i<18*2400;++i) {
        const bool after=i>=16*2400;
        const bool old=!first.next(1000.+25.*i,true);
        if(after && (!old || first.holdsSize()))return false;
        late+=!old;
    }
    LateImage::trial(false);
    LateImage second;
    for(unsigned i=0;i<5*2400;++i)if(second.next(1000.+25.*i,true))return false;
    if(late!=8*2400 || second.take().alternates)return false;
    std::puts("PASS: a single armed headset session, 16 visible minutes at most, no persistent switch.");
    return true;
}
// Old, new, new, old, a minute of shown world each, and only between pairs.
bool imageOrder() {
    using vr::LateImage;
    if(!vr::LiveSwitch::set("late-alternate",true) || !vr::LiveSwitch::set("late-image",false))return false;
    LateImage order;
    double now=1000;
    std::string seen;
    unsigned changes=0,pairs=0;
    for(int window=0;window<96;++window) { // eight minutes in windows of five seconds
        for(int i=0;i<200;++i) {now+=25;const bool late=order.next(now);if(late!=LateImage::late())return false;order.drawn(late,i>=7);}
        const auto w=order.take();
        pairs+=w.oldPairs+w.newPairs;changes+=w.changes;
        if(w.oldPairs && w.newPairs && !w.changes)return false;        // a change that nobody could leave out
        if(window%12==6)seen+=w.newPairs?'n':'o';
        if(!w.alternates || w.failed)return false;
    }
    std::printf("Image order by the minute: %s, %u changes.\n",seen.c_str(),changes);
    if(seen!="onnoonno" || changes!=4 || pairs!=96*200)return false;
    // Three pictures in turn, then two in a row of the same one.
    LateImage chain;
    for(unsigned i=0;i<30;++i)chain.image(i%3,3);
    const auto three=chain.take();
    chain.image(2,3);
    if(three.images!=3 || three.apart!=3 || three.taken[0]!=10 || three.taken[2]!=10 || chain.take().apart!=1)return false;
    // A map, a loading screen or a pause does not count, however long.
    LateImage paused;
    now=1000;
    for(int i=0;i<2000;++i)paused.next(now+=25);                      // 50 s
    now+=600000;
    for(int i=0;i<200;++i)if(paused.next(now+=25))return false;       // 55 s: still the first minute
    for(int i=0;i<400;++i)paused.next(now+=25);
    if(!paused.next(now+=25))return false;
    const auto before=paused.take();
    if(before.background || before.block!=1)return false;
    // Two minutes at 5 Hz while another app is in front. Neither advance
    // the trial nor blame the order for the background frame rate.
    for(int i=0;i<600;++i)if(paused.next(now+=200,true,false))return false;
    const auto away=paused.take();
    if(!away.background || away.ended || away.block!=before.block)return false;
    for(int i=0;i<400;++i)if(!paused.next(now+=25,true,true))return false;
    const auto back=paused.take();
    if(back.background || back.ended || back.block!=before.block)return false;
    // Fixed, as in a rig.
    if(!vr::LiveSwitch::set("late-alternate",false))return false;
    LateImage fixed;
    for(int i=0;i<9000;++i)if(fixed.next(now+=25))return false;
    vr::LiveSwitch::set("late-image",true);
    if(!fixed.next(now+=25) || fixed.take().changes!=1)return false;
    // Fixed, the old one stays wherever the resolution follows the load.
    if(fixed.next(now+=25,true) || !fixed.next(now+=25))return false;
    vr::LiveSwitch::set("late-image",false);
    // Alternating: the size is held in the new blocks and only there. A block that
    // makes the eyes clearly slower ends within seconds, its round stays old, and
    // the next round tries again. A tenth slower, or one long stall, is no reason.
    vr::LiveSwitch::set("late-alternate",true);
    struct Trial {unsigned late{},ended{};double longest{};bool held{true};};
    const auto trial=[](double old,double late,double stall) {
        LateImage order;
        Trial r;
        double at=1000,since=0;
        bool is=false;
        while(at<1000+9*60000) {
            const bool was=is;
            is=order.next(at,true);
            r.held&=order.holdsSize()==is;
            if(is && !was)since=at;
            if(is)r.longest=std::max(r.longest,at-since);
            r.late+=is;
            order.drawn(is);
            at+=is?(stall>0 && int((at-since)/10000)>int((at-since-late)/10000)?stall:late):old;
        }
        r.ended=order.take().ended;
        return r;
    };
    const auto same=trial(24,24,0),tenth=trial(24,26.5,0),jerk=trial(24,24,450),fifth=trial(24,31,0),half=trial(24,48,0);
    std::printf("New blocks: as fast %.0f s, a tenth slower %.0f s, a stall every 10 s %.0f s, a fifth slower ended after %.1f s (%u times), half as fast after %.1f s (%u times).\n",
                same.longest/1000,tenth.longest/1000,jerk.longest/1000,fifth.longest/1000,fifth.ended,half.longest/1000,half.ended);
    if(same.ended || tenth.ended || jerk.ended || same.longest<119000 || tenth.longest<119000 || jerk.longest<119000 ||
       fifth.ended!=2 || fifth.longest>8000 || half.ended!=2 || half.longest>5000)return false;
    for(const auto& t:{same,tenth,jerk,fifth,half})if(!t.held || !t.late)return false;
    vr::LiveSwitch::set("late-alternate",false);vr::LiveSwitch::set("late-image",true);
    // Once failed, always the old one, whatever the switches say.
    LateImage::fail();
    if(fixed.next(now+=25) || LateImage{}.next(now) || !fixed.take().failed)return false;
    vr::LiveSwitch::set("late-alternate",true);vr::LiveSwitch::set("late-image",false);
    for(int i=0;i<9000;++i)if(fixed.next(now+=25))return false;
    return true;
}
bool steadyBlock() {
    if(!vr::LiveSwitch::set("steady-import",false))return false;
    const auto before=heldPairs(false,8),beforeMixed=heldPairs(true,8),beforeQuick=heldPairs(false,4);
    const auto beforeQuicker=heldPairs(false,8,2000);
    const auto beforeUneven=heldPairs(false,8,1<<30,3),beforeSlow=heldPairs(false,8,1<<30,1,15,13);
    if(!vr::LiveSwitch::set("steady-import",true))return false;
    const auto nowQuicker=heldPairs(false,8,2000);
    const auto nowUneven=heldPairs(false,8,1<<30,3),nowSlow=heldPairs(false,8,1<<30,1,15,13);
    std::printf("begin 4.8 +-3 ms: early imports %u of %u -> %u of %u, arrival to use %.1f -> %.1f ms, late pairs %u -> %u\n",
                beforeUneven.early,beforeUneven.early+beforeUneven.after,nowUneven.early,nowUneven.early+nowUneven.after,
                beforeUneven.wait,nowUneven.wait,beforeUneven.late,nowUneven.late);
    std::printf("every 15th pair 13 ms slow, late pairs taken a refresh later: early imports %u -> %u, late pairs %u -> %u of 4000\n",
                beforeSlow.early,nowSlow.early,beforeSlow.late,nowSlow.late);
    // The owner's runtime holds a pair for 9 to 15 ms, not for the same time
    // every pair. An import that ran after the block must not start the
    // count again: most scenes still start early and none makes a pair late.
    if(nowUneven.late>beforeUneven.late || nowUneven.early*2<=nowUneven.early+nowUneven.after ||
       !(nowUneven.wait<beforeUneven.wait-8))return false;
    // A runtime with a slow pair now and then, which takes a late pair one
    // refresh later: no import starts in a pair that is already behind, so
    // none is lost to it, and imports moved into the block no longer make
    // the pair after them late.
    if(nowSlow.late>beforeSlow.late || !nowSlow.early)return false;
    const auto now=heldPairs(false,8),nowMixed=heldPairs(true,8),nowQuick=heldPairs(false,4);
    std::printf("steady block, builder 8 ms: early imports %u of %u -> %u of %u, arrival to use %.1f -> %.1f ms, late pairs %u -> %u\n",
                before.early,before.early+before.after,now.early,now.early+now.after,before.wait,now.wait,before.late,now.late);
    std::printf("steady block, builder 4 ms: early imports %u -> %u, arrival to use %.1f -> %.1f ms, late pairs %u -> %u\n",
                beforeQuick.early,nowQuick.early,beforeQuick.wait,nowQuick.wait,beforeQuick.late,nowQuick.late);
    std::printf("mixed runtime: early imports %u -> %u, late pairs %u -> %u, arrival to use %.1f -> %.1f ms\n",
                beforeMixed.early,nowMixed.early,beforeMixed.late,nowMixed.late,beforeMixed.wait,nowMixed.wait);
    // Before: a block of 1.17 refreshes never opened the window.
    if(before.early || before.late)return false;
    // Now most scenes start their builder inside the block, no pair is late
    // for it, and a scene is in the eyes at least 8 ms sooner on average.
    if(now.late || now.early*2<=now.early+now.after || !(now.wait<before.wait-8))return false;
    if(nowQuick.late || nowQuick.wait>beforeQuick.wait+.5)return false;
    // The runtime gets quicker for good: one pair late at most, then shut.
    if(nowQuicker.late>beforeQuicker.late+1)return false;
    // A runtime that takes some pairs at once keeps the window shut.
    return !nowMixed.early && nowMixed.late==beforeMixed.late;
}
// Speed changes a rig can switch while the game runs. All start on.
bool liveSwitches() {
    std::string names;
    bool allOn=true;
    // Everything ships switched on, but for what the game has not shown yet. A new
    // name here is a decision, not a way around this test.
    const auto unproven=[](const char* name) {
        return !std::strcmp(name,"late-image") || !std::strcmp(name,"double-report-poses") ||
               !std::strcmp(name,"compare-blocks") || !std::strcmp(name,"resident-indices") ||
               !std::strcmp(name,"classify-layout") || !std::strcmp(name,"batched-gain") ||
               !std::strcmp(name,"plain-reference");
    };
    if(vr::switches::compareBlocks.on() || vr::switches::residentIndices.on() ||
       vr::switches::classifyLayout.on() || vr::switches::batchedGain.on() ||
       vr::switches::plainReference.on())return false;
    vr::LiveSwitch::each([&](const char* name,bool on){names+=name;names+=' ';if(!on && !unproven(name)) {allOn=false;std::printf("Switch %s starts off.\n",name);}});
    if(!allOn || names.find("early-flush ")==std::string::npos) return false;
    // The cheap light of the far corners is a switch of its own header and starts as before: full.
    if(names.find("corner-light ")==std::string::npos || !vr::switches::cornerLight.on()) return false;
    if(vr::LiveSwitch::set("no such switch",false) || vr::LiveSwitch::set(nullptr,false)) return false;
    if(!vr::switches::earlyFlush.on() || !vr::LiveSwitch::set("early-flush",false) || vr::switches::earlyFlush.on()) return false;
    // Switched off, the left eye is not handed over early: the context is not touched.
    struct Trap {} trap;
    const bool untouched=vr::EarlyFlush::left(reinterpret_cast<ID3D11DeviceContext*>(&trap))==0;
    bool listedOff=false;
    vr::LiveSwitch::each([&](const char* name,bool on){if(!std::strcmp(name,"early-flush")) listedOff=!on;});
    return untouched && listedOff && vr::LiveSwitch::set("early-flush",true) && vr::switches::earlyFlush.on();
}
// A session that starts later does not report the programs made before it.
bool firstUseStart() {
    vr::FirstUse::count();vr::FirstUse::count();
    vr::FirstUse later;
    if(later.take()!=0) return false;
    vr::FirstUse::count();
    return later.take()==1 && later.take()==0;
}
// The driver's work per pair reaches the log as a mean over the window, and
// a session that starts later does not report earlier calls.
bool driverCalls() {
    vr::DriverCalls::add({1,10,6,4,40,8,2,3});
    vr::DriverCalls session;
    if(session.take().draws) return false;
    vr::DriverCalls::add({0,0,9,9,9,9,9,9});   // a pass without draws is not a pass
    vr::DriverCalls::add({7,1200,900,700,2800,1500,600,300,50});
    vr::DriverCalls::add({1,1200,900,700,2800,1500,600,300,50});
    const auto pair=session.take();
    if(pair.passes!=2 || pair.draws!=2400 || pair.programs!=1800 || pair.textures!=1400 || pair.slots!=5600 ||
       pair.constants!=3000 || pair.uploads!=1200 || pair.other!=600 || pair.blends!=100 || session.take().draws) return false;
    // 2400 draws with these changes: 0.192 + 0.846 + 0.21 + 0.27 + 0.132 ms,
    // other state 0.03 and a hundred blend changes 0.064.
    if(std::abs(pair.estimateMs()-1.744f)>.01f) return false;
    vr::StereoPacing p;
    vr::StereoPacing::Report r;
    for(unsigned i=0;i<=100;++i) {
        vr::StereoPacing::Work w{};
        w.calls=pair;
        if(p.pair(r,1000+50*i,12.5f,1,2,0,0,false,0,w)!=(i==100))return false;
    }
    char line[640];
    const int n=vr::DriverCalls::text(line,sizeof line,r.serial,r.calls,r.intervals);
    return r.calls.draws==2400*r.intervals && n>0 && n<int(sizeof line) &&
        std::strstr(line,"passes 2.0, draws 2400, of them with a program change 1800, texture sets 1400 (5600 slots), constant sets 3000, matrix uploads 1200, other state 600, blend changes 100. By the price list about 1.74 ms.") &&
        std::strstr(line,"about 1.74 ms");
}
// Worlds of three and four pairs by turns. The first pair of each takes 24 ms,
// the second 33, the third 21, a fourth 20. Every tenth world its second takes
// 60. A menu in between forgets the place until the next world comes up.
bool rhythm() {
    using Report=vr::StereoPacing::Report;
    vr::StereoPacing p;
    Report r;
    double ms=1000;
    unsigned scene=1,worlds=0,windows=0;
    for(unsigned world=0;world<420;++world) {
        const unsigned pairs=world%2?4:3;
        if(world==200) {p.cut();ms+=3000;}
        else ++scene;
        for(unsigned i=0;i<pairs;++i) {
            const double took[]{24,world%10==3?60.:33.,21,20};
            ms+=took[i];
            if(!p.pair(r,ms,11.1f,1,scene,0,0,false,0,{})) continue;
            ++windows;
            const auto near2=[](float a,float b,float by) {return std::abs(a-b)<=by;};
            const auto& b=r.beat;
            worlds+=b[Report::First].count;
            if(!near2(b[Report::First].mean,24,.01f) || !near2(b[Report::Third].mean,21,.01f) || !near2(b[Report::Later].mean,20,.01f)) return false;
            // One in ten of 60 ms moves the mean, the slow tenth begins with it.
            if(!near2(b[Report::Second].mean,35.7f,1.2f) || !near2(b[Report::First].slow,24.5f,.01f)) return false;
            // The last pair of a world is its third or its fourth by turns.
            if(!near2(b[Report::Before].mean,20.5f,.1f) || b[Report::Before].slow>21.5f) return false;
            const unsigned all=b[0].count+b[1].count+b[2].count+b[3].count;
            if(all>r.intervals || r.intervals-all>4 || b[Report::Later].count>b[Report::Third].count) return false;
        }
    }
    return windows>4 && worlds>300;
}
bool stepTimes() {
    vr::StereoPacing p;
    vr::StereoPacing::Report r;
    for(unsigned i=0;i<=100;++i) {
        vr::StereoPacing::Work w{};
        w.wait=2;w.begin=.5f;w.prepare=1;w.eyes=4;w.flush=.25f;w.acquire=.125f;
        // One bad frame decides the peak and hardly moves the mean.
        w.submit=i==50?61.f:11.f;
        w.held=i==20?7.f:0.f;
        // Two pairs drew programs new to the driver. Their Flush is kept apart.
        if(i==30) {w.newPrograms=3;w.flush=76.f;}
        if(i==31) {w.newPrograms=1;w.flush=24.f;}
        if(i==70) w.flush=6.f;
        if(p.pair(r,1000+50*i,12.5f,1,2,0,0,false,0,w)!=(i==100))return false;
    }
    return r.submit.mean==11.5f && r.submit.peak==61 && r.maxSubmit==61 && r.wait.mean==2 && r.begin.peak==.5f &&
        r.prepare.mean==1 && r.eyes.mean==4 && r.flush.peak==76 && r.acquire.peak==.125f &&
        r.heldPairs==1 && r.maxHeld==7 &&
        r.firstUse.pairs==2 && r.firstUse.programs==4 && r.firstUse.mean()==50 && r.firstUse.peak==76 && r.firstUse.other==6;
}
bool holdDetails() {
    // A 400 ms absence from the display and eight short repeated pairs
    // have the same total duration but different causes.
    for(bool stillDrawing:{false,true}) {
        vr::StereoPacing clock;
        vr::StereoPacing::Report report;
        for(unsigned i=0;i<=100;i++) {
            if(!stillDrawing && i>12 && i<20)continue;
            vr::StereoPacing::Work work{};
            work.packet.evidence.actor.presented=(i>=12 && i<20 ? 12 : i)+1;
            if(clock.pair(report,4000+50*i,12.5f,1,2,0,0,false,0,work)!=(i==100))return false;
        }
        if(report.maxHold!=400 || report.held200!=1 || report.gapInHold!=(stillDrawing?50:400) ||
           report.repeatsInHold!=(stillDrawing?7u:0u))return false;
    }
    return true;
}
bool cadence() {
    vr::StereoPacing p;
    vr::StereoPacing::Report r;
    for(unsigned i=0;i<=100;i++) {
        vr::StereoPacing::Work w{};
        // Two slow holds, one missing observation, then one crossing
        // a reporting boundary. No double counting or invented change.
        auto tick=i<5?1:i<10?2:i<21?0:i<48?i:i<54?48:i;
        w.packet.evidence.actor.presented=tick;
        w.launch=i==38?2.5f:0.f;
        if(!p.pair(r,1000+i*100.,12.5f,1,1,0,0,false,0,w))continue;
        if(i==50) {
            if(r.held200!=3 || r.maxHold!=500 || r.gapInHold!=100 || r.repeatsInHold!=4 || r.launched!=1 || r.maxLaunch!=2.5f)return false;
        } else if(i==100) {
            return r.held100==46 && !r.held200 && r.maxHold==600 && r.gapInHold==100 && r.repeatsInHold==5 && !r.launched &&
                   r.poseChanges==47 && r.poseIntervals==50;
        } else return false;
    }
    return false;
}
}
// Work of one eye is the main pass plus what the later pass added.
bool eyeDraws() {
    struct Work {unsigned draws,direct,geometry,merged;uint64_t indices;double cpuMs;unsigned eyeCopies,eyeCopiesSaved;};
    vr::scenery::InputEvidence a,sum;
    const Work solids{100,60,30,20,5000,1.5,1,0},all{112,64,37,20,5600,1.9,3,2};
    a.eye[0].issue(solids,Work{},false);
    a.eye[0].issue(all,solids,true);
    sum.add(a);sum.add(a);
    const auto& e=sum.eye[0];
    return e.draws==224 && e.direct==128 && e.geometry==74 && e.retained==40 && e.late==24 && e.indices==11200 && e.copies==6 && e.saved==4 &&
           std::abs(e.record-3.8f)<.001f && std::abs(e.peak-1.9f)<.001f && !sum.eye[1].draws;
}
// One window from a headset run had only three moving pairs out of 204.
static bool motionCosts() {
    vr::scenery::MotionEvidence total,held;
    held.noteEye({80,64,0,1.f});
    if(held.eyes || held.cpuPerPair() || held.perEye(80)) return false;
    for(unsigned i=0;i<204;++i) {
        vr::scenery::MotionEvidence m;
        m.sampled=1;m.pairs=i<3;m.ms=.5f;
        m.noteEye({8,6,0,0.f});m.noteEye({10,6,0,0.f});
        total.add(m);
    }
    total.add(held);
    if(total.pairs!=3 || total.sampled!=204 || total.eyes!=408 ||
       total.cpuPerPair()!=.5f || total.perEye(total.spread.parts)!=9.f ||
       total.perEye(total.spread.bound)!=6.f || total.spread.split) return false;
    vr::scenery::MotionEvidence one;
    one.sampled=1;one.ms=.25f;one.noteEye({7});
    return one.cpuPerPair()==.25f && one.perEye(one.spread.parts)==7.f;
}
int main(int argc,char** argv) {
    if(!sceneDemand())return 75;
    if(!serviceAccounting())return 76;
    // Offline replay of admitted requests, including captured serial jumps.
    // This reports only the source guard. GPU, image and display limits
    // can deny more starts. One trace per invocation, no game dependency.
    if(argc==2 && (!std::strcmp(argv[1],"--supply-trace") || !std::strcmp(argv[1],"--supply-high") ||
                    !std::strcmp(argv[1],"--supply-sustained"))) {
        vr::SourceRate rate;
        const auto window=!std::strcmp(argv[1],"--supply-sustained") ? vr::SourceRate::Window::Sustained :
            !std::strcmp(argv[1],"--supply-high") ?
            vr::SourceRate::Window::HighSupply : vr::SourceRate::Window::Standard;
        uint64_t source=0,generation=0;
        unsigned total=0,active=0;
        double time;
        float period;
        while(std::cin>>time) {
            if(!(std::cin>>generation>>period>>source))return 84;
            ++total;
            if(rate.observe(time,generation,period,source,true,window))++active;
        }
        if(!std::cin.eof() || !total)return 85;
        std::cout<<active<<' '<<total<<'\n';
        return 0;
    }
    if(argc!=1)return 86;
    if(!sceneRecovery())return 83;
    if(!motionCosts())return 53;
    if(!worldPace())return 37;
    if(!worldWakes())return 79;
    if(!freshPace())return 80;
    if(!enoughSources())return 81;
    if(!highSupply())return 87;
    if(!sustainedSupply())return 88;
    if(!displaySupply())return 89;
    if(!phaseClock())return 82;
    if(!viewPrediction())return 78;
    if(!importTiming())return 31;
    if(!boundedWait())return 35;
    if(!steadyBlock())return 48;
    if(!orderTrial())return 50;
    if(!imageOrder())return 49;
    if(!rhythm() || !stepTimes())return 36;
    if(!liveSwitches())return 46;
    if(!firstUseStart())return 47;
    if(!driverCalls())return 52;
    if(!cadence())return 32;
    if(!holdDetails())return 33;
    if(!gamePostTiming())return 34;
    if(!sceneOpportunity())return 41;
    if(!eyeDraws())return 35;
    vr::StereoPacing pace;
    vr::StereoPacing::Report result;
    const auto frame=[&](double ms,unsigned scene,float period=12.5f,uint64_t generation=4) {
        vr::StereoPacing::Work work;
        work.prediction=ms;
        work.age=50;
        work.prepare=ms==1062.5?12.f:1.f;
        work.eyes=5.f;
        work.submit=.5f;
        work.gpu=ms==1062.5?15.f:ms==1075?5.f:0.f;
        if(ms==1062.5 || ms==1075) work.packet={15,2,2,ms==1075?4.f:6.f};
        if(ms==1062.5) work.packet.evidence.fit={15,12,10,0,10,1,.23f,.87f};
        // A scene is taken into use; its builder ran for part of that time.
        if(ms==1087.5) {work.packet.adopt=20.f;work.packet.build=6.f;}
        if(ms==1100) {work.packet.adopt=30.f;work.packet.build=10.f;}
        if(ms==1075) work.packet.evidence.fit={11,11,10,2,10,0,0,0};
        if(ms==1100) work.packet.evidence.held=3;
        return pace.pair(result,ms,period,generation,scene,scene>10?4.f:3.7f,4.f,scene==8,scene*3,work);
    };
    // One long interval includes a new scene. A second uses the same
    // scene. Interruptions, load screens and a mode switch split windows.
    for(int i=0;i<=400;++i) {
        if(i==3 || i==4 || i==9 || i==10) continue;
        if(frame(1000+i*12.5,1+i/4)!=(i==400)) return 20;
    }
    if(result.intervals!=396 || result.fresh!=100 || result.slow!=2 ||
       result.slowFresh!=1 || result.shortened!=4 || result.p95!=13 ||
       result.peak!=37.5 || std::abs(result.reachStep-.3f)>.0001f ||
       result.heightStep!=0 || result.reuses!=300) return 21;
    if(result.predictionGaps!=2 || result.workOver!=1 || result.workOverFresh!=1 ||
       result.gpuSamples!=2 || result.averageGpu!=10.f || result.gpuOver!=1 ||
       result.maxGpu!=15.f || result.maxPrepare!=12.f || result.maxEyes!=5.f ||
       result.maxSubmit!=.5f || result.averageAge!=50.f || result.maxAge!=50.f ||
       result.maxSceneGap!=62.5f || result.imports!=2 || result.averageImport.upload!=5.f ||
       result.maxImport.upload!=6.f || result.averageImport.fence!=15.f || result.serial!=1)
        return 24;
    if(result.adoptions!=2 || result.averageImport.adopt!=25.f || result.maxImport.adopt!=30.f ||
       result.averageImport.build!=8.f || result.maxImport.build!=10.f) return 49;
    if(result.evidence.fit.examined!=26 || result.evidence.supported!=2 || result.evidence.held!=3 ||
       result.evidence.fit.corrected!=1 || result.evidence.fit.degrees!=.87f) return 25;
    if(frame(6010,0) || frame(6009,3) || frame(7000,4,10,5) || frame(8000,5) ||
       frame(9000,6) || frame(10000,7) || frame(11000,8) || frame(12000,9)) return 22;
    pace.cut();
    if(frame(13000,10)) return 23;
    pace.cut();
    // Dynamic predicted periods must not suppress all five-second
    // measurements. Keep elapsed time, per-pair limits and resets honest.
    for(unsigned i=0;i<=400;++i) {
        const float period=i%3==1?25.f:12.5f;
        if(frame(14000+i*12.5,300+i/4,period)!=(i==400)) return 26;
    }
    if(result.serial!=2 || result.elapsedMs!=5000 || result.period!=12.5f ||
       result.maxPeriod!=25.f || result.periodChanges!=267 || result.intervals!=400 ||
       result.fresh!=100 || result.slow || result.predictionGaps) return 27;
    if(frame(19050,400,25) || frame(19100,401,12.5f)) return 28;
    for(unsigned i=1;i<=196;++i)
        if(frame(19100+25*i,401+i,25)!=(i==196)) return 29;
    if(result.serial!=3 || result.intervals!=198 || result.slow!=1 || result.slowFresh!=1 ||
       result.predictionGaps!=2 || result.peak!=50.f || result.elapsedMs!=5000) return 30;
    vr::PosePacer p;
    if(p.next(100,10)!=100 || p.next(104,10)!=110 || p.next(157,10)!=150 || p.next(158,10)!=160) return 1;
    if(p.next(15,10)!=15) return 2;
    if(vr::PosePacer::yaw(5,2,5)!=0 || std::abs(vr::PosePacer::yaw(5,2505,5)-3.14159265)>.00001 ||
       std::abs(vr::PosePacer::yaw(5,9005,5)-6.2831853)>.00001) return 3;
    vr::TurnTiming a;
    for(int n=0;n<=450;++n) a.observe(1000.*n/90,std::fmod(350.+n*.8,360.),1,2,n/3+1,20,500,2,5000,5);
    if(a.pairs!=451 || a.gaps || a.fresh!=151 || std::abs(a.sumAngle-360.)>.001 || a.maxStep>.801) return 4;
    a.observe(5034,352,1,2,151,20,500,2,5000,5);
    if(a.gaps!=1 || a.missed!=2 || a.intervals.percentile(1)<33) return 5;
    vr::OrbitGate gate;
    good_render::Camera cam{};
    cam.front[2]=cam.up[1]=1;
    if(!gate.begin(cam) || gate.observe(cam,100)) return 6;
    cam.front[2]=0;cam.front[0]=1;
    if(gate.observe(cam,200) || gate.observe(cam,350) || gate.observe(cam,500) ||
       !gate.observe(cam,650) || gate.sector!=1 || gate.views()!=1) return 7;
    gate.saved|=1u<<gate.sector;
    if(gate.observe(cam,700) || gate.views()!=2) return 8;
    cam.front[0]=-1;
    cam.position[0]=43;
    if(gate.observe(cam,800) || gate.observe(cam,1300)) return 9;
    cam.position[0]=14;
    if(gate.observe(cam,1350) || gate.sector!=3) return 10;
    cam.front[0]=0;cam.front[2]=-1;cam.position[0]=0;cam.position[2]=30;
    if(std::abs(vr::orbitRange(gate.origin,cam)-15)>.001f || vr::nearStart(gate.origin,cam)) return 11;
    cam.position[0]=11;
    if(vr::orbitRange(gate.origin,cam)!=0) return 12;
    vr::Eye eye{};eye.position[0]=.032f;
    vr::moveObserver(eye,10.f);
    if(eye.position[2]!=-10 || eye.position[1]!=-2 || eye.position[0]!=.032f) return 13;
    std::cout<<"PASS: periodic deadlines, skipped frames, continuous yaw and wrap, timing gaps.\n";
}
