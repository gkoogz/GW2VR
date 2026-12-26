#include "CameraDrive.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include <deque>

namespace {
using vr::CameraDrive;
using vr::HeadSampleFeed;
using vr::LiveSwitch;
constexpr double rad=CameraDrive::rad;
constexpr double pi=CameraDrive::pi;
constexpr uint64_t origin=30000;
void check(bool value,const char* msg) {if(!value) throw std::runtime_error(msg);}

void gates() {
    vr::TurnReserve r{};
    for(int i=0;i<100;++i)
        check(r.allowance(.015,5.,-4.,.075,true)==0,"Opposite rates created a lead");
    check(r.allowance(.015,5.,5.,.075,true)==0,"One sample extended a turn");
    vr::TurnReserve observed;
    for(unsigned i=0;i<10;++i) {
        check(observed.correction(.016,5.,5.,.075,true,.7,false)==0,"Missing view earned a lead");
        check(observed.correction(.016,5.,5.,.075,true,-.3,true)==0,"Camera ahead of gaze earned a lead");
    }
    for(unsigned i=0;i<10;++i) observed.correction(.016,5.,5.,.075,true,.7,true);
    check(observed.correction(.016,5.,5.,.075,true,.7,true)>5*rad,"No response to observed shortfall");
    check(observed.correction(.016,5.,5.,.075,true,0,true)==0,"Aligned camera aimed farther");
    check(observed.correction(.016,5.,5.,.075,true,.7,false)==0,"Stale evidence survived");
    for(int i=0;i<10;++i) r.allowance(.015,5.,5.,.075,true);
    const auto held=r.allowance(.015,5.,5.,.075,true);
    check(held>5*rad && held<=6*rad,"Sustained lead missing or excessive");
    check(r.allowance(.015,2.,4.8,.075,true)==0,"Braking extended a turn");
    check(r.allowance(.015,-5.,-5.,.075,true)==0,"Reversal used stale lead");
    check(r.allowance(.015,0.,5.,.075,true)==0,"Stationary pose extended a turn");
    check(!r.allowance(.05,6.,6.,.1,true),"One long sample changed the limit");
    for(double dt:{0.,.002,.075,-.03}) check(r.allowance(dt,6.,6.,.08,true)==0,"Broken clock");
    for(int i=0;i<10;++i) r.allowance(.015,-5.,-5.,.075,true);
    check(r.allowance(.015,-5.,-5.,.075,false)==0,"Extrapolated after response stopped");
    check(r.allowance(.015,-5.,-5.,.075,true)==0,"Unconfirmed history survived");
    for(int i=0;i<100;++i)
        check(r.allowance(.015,-5.,-5.,.020,true)==0,"No latency, but extended a turn");
}

struct Result {
    double sum{},worst{},past{},rest{},last{},mean{},above{},count{};
    std::vector<double> error;
    double p95() const {
        auto p=error;
        std::sort(p.begin(),p.end());
        return p[size_t(.95*p.size())];
    }
};

Result oscillate(bool extra,double magnitude,double period,int game,int display,double age,
                 double timeConstant,int stop,double side,int cadence=1) {
    check(LiveSwitch::set("turn-reserve",extra),"Unknown switch");
    constexpr double gain=.2394*rad;
    const double home=174*rad;
    HeadSampleFeed feed;
    feed.enable(true);
    const auto ticket=feed.ticket();
    CameraDrive drive;
    const double halt=stop ? 2*period+stop*.0005*period : 2.25*period;
    auto angle=[&](double t) {
        if(t<=0) return 0.;
        return side*magnitude*rad*(1-std::cos(2*pi*std::min(t,halt)/period));
    };
    auto stamp=[](double t) {return origin+16*uint64_t(std::floor((t+1.e-8)*1000/16));};
    int id=0;
    auto publishUntil=[&](double t) {
        while(double(id)/display<=t+1.e-8) {
            const double at=double(id)/display;
            const double a=.5*angle(at);
            feed.publish(ticket,stamp(at),0,0,float(std::sin(a)),0,float(std::cos(a)),
                         1000000000ll+std::llround(at*1.e9));
            ++id;
        }
    };
    publishUntil(0);
    check(drive.start(home,home,0.,-gain,-gain,origin,feed.read()),"Drive did not start");
    drive.filtered=drive.x.calibrated=drive.y.calibrated=true;
    double cam=0,pending=0;
    unsigned tick=0;
    Result result;
    std::deque<vr::SceneClock::Sample> delivered;
    for(double t=0;t<halt+.55;) {
        double step=1./game;
        if(cadence>1) step*=std::array<double,6>{.85,1.3,.75,.95,1.35,.8}[tick%6];
        t+=step;
        publishUntil(t);
        const auto h=feed.read();
        const double delta=pending*std::min(1.,step/timeConstant);
        pending-=delta;
        cam+=delta;
        const auto now=stamp(t);
        if(!(tick%cadence)) delivered.push_back({now,float(CameraDrive::wrap(home+cam)),0});
        while(delivered.size()>1 && delivered[1].at+age<=now) delivered.pop_front();
        const auto packet=delivered.front().at+age<=now?delivered.front():vr::SceneClock::Sample{};
        auto out=drive.update(h,now,++tick,CameraDrive::wrap(home+cam),0.,home,age,0.,50.+t,packet);
        if(out.failure) {
            std::fprintf(stderr,"Lost camera at %.3f game=%d hz=%d age=%.1f tau=%.4f policy=%d: %s\n",
                         t,game,display,age,timeConstant,int(extra),out.failure);
            throw std::runtime_error("Drive lost a responding turn");
        }
        check(std::abs(out.dx)<=48 && !out.dy,"Unbounded yaw or stray tilt command");
        pending-=out.dx*gain;
        if(t>=.25 && t<halt && (tick%cadence)==0) {
            // A camera view observed at t becomes visible only at delivery.
            const double jump=std::abs(CameraDrive::wrap(angle(t+age*.001)-cam))/rad;
            result.sum+=jump;
            result.count++;
            result.above+=jump>25;
            result.error.push_back(jump);
            result.worst=std::max(result.worst,jump);
            if(!stop) result.past=std::max(result.past,(std::abs(cam)/rad-2*magnitude));
        }
        if(t>=halt) {
            result.rest=std::max(result.rest,std::abs(CameraDrive::wrap(cam-angle(t)))/rad);
            result.last=std::abs(CameraDrive::wrap(cam-angle(t)))/rad;
        }
    }
    result.mean=result.sum/result.count;
    return result;
}

#include "InterruptedTurnTests.inl"

void replay() {
    unsigned n=0,wins=0,regress=0;
    double before=0,after=0,old95=0,new95=0,slow=0,lead=0,last=0,back=0,snap=0;
    for(int hz:{72,80,90}) for(int game:{48,60,72}) for(int cadence:{1,2})
    for(double age:{60.,84.}) for(double tc:{.035,.05}) for(double side:{-1.,1.})
    for(double span:{88.5,176.}) {
        auto pass=[&](bool extra,int stop) {
            return oscillate(extra,span,span/54.,game,hz,age,tc,stop,side,cadence);
        };
        const auto a=pass(false,0),b=pass(true,0);
        ++n;
        wins+=a.mean>b.mean;
        regress+=a.mean+.25<b.mean;
        before+=a.mean;after+=b.mean;
        old95+=a.p95();new95+=b.p95();
        slow+=a.above;lead+=b.above;
        last=std::max(last,b.last);
        back=std::max(back,b.past-a.past);
        const auto x=pass(false,450),y=pass(true,450);
        snap=std::max(snap,y.rest-x.rest);
        last=std::max(last,y.last);
    }
    std::printf("%u sweeps, %u improve and %u regress >.25 deg. Mean %.2f -> %.2f, mean p95 %.2f -> %.2f, >25 %.0f -> %.0f. Added reversal %.2f, hard stop %.2f, last %.2f.\n",
                n,wins,regress,before/n,after/n,old95/n,new95/n,slow,lead,back,snap,last);
    check(wins>=n*9/10 && !regress && after<.75*before && new95<.8*old95 && lead<.7*slow,
          "No repeatable improvement through both directions");
    // Even an instantaneous stop at peak angular speed must leave the
    // source camera inside the tested correction budget. XR never moves.
    check(last<.5 && back<1. && snap<8.,"Excess movement at an end or stop");
}
}

int main() try {
    gates();
    interruptedTurn();
    replay();
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
