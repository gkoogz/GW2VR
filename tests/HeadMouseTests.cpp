#include "HeadMouse.h"
#include "HeadCalibration.h"
#include "HeadResponse.h"
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using vr::HeadMouse;
using vr::HeadPoseSample;
constexpr double pi=3.14159265358979323846, rad=pi/180.;
constexpr double nanValue=std::numeric_limits<double>::quiet_NaN();

void require(bool ok,const char* why) {
    if (!ok) throw std::runtime_error(why);
}
void movement(HeadMouse::Motion m,int dx,int dy,const char* why) {
    require(!m.failure && m.dx==dx && m.dy==dy,why);
}
HeadPoseSample pose(uint64_t i,double yawDeg=0.,double pitchDeg=0.) {
    HeadPoseSample h;
    h.valid=true;
    h.epoch=3;
    h.stamp=1000+i*11;
    h.sequence=i+1;
    h.displayTimeNs=int64_t(h.stamp)*1000000;
    const double y=std::remainder(yawDeg,360.)*rad,p=pitchDeg*rad;
    h.yaw=float(y);
    h.pitch=float(p);
    const double cy=std::cos(.5*y),sy=std::sin(.5*y);
    const double cp=std::cos(.5*p),sp=std::sin(.5*p);
    h.orientation[0]=float(cy*sp);
    h.orientation[1]=float(sy*cp);
    h.orientation[2]=float(-sy*sp);
    h.orientation[3]=float(cy*cp);
    return h;
}
HeadMouse::Motion step(HeadMouse& m,HeadPoseSample h,double x=.2,double y=.1,bool invert=false) {
    return m.update(h,h.stamp+2,x,y,invert);
}
void stopped(HeadMouse& m,HeadMouse::Motion out,const char* why) {
    require(!out.dx && !out.dy && out.failure && m.paused(),why);
    const auto another=step(m,pose(40,-10.,12.));
    require(!another.dx && !another.dy && another.failure && m.paused(),"Pause resumed without reset");
    m.reset();
    require(!m.paused(),"Reset failed");
    movement(step(m,pose(41,147.,34.)),0,0,"Jump on resume");
    movement(step(m,pose(42,146.,33.)),5,10,"Resume retained a stale fraction or baseline");
}
void axes() {
    HeadMouse m;
    movement(step(m,pose(0,178.,22.)),0,0,"Jump on enable");
    const auto b=pose(1,-179.,24.);
    movement(step(m,b),-15,-20,"Left through wrap or upward tilt");
    movement(step(m,b),0,0,"Duplicate generated movement");
    auto c=pose(2,179.,21.);
    c.stamp=b.stamp;
    movement(step(m,c),10,30,"Right through wrap with repeated millisecond tick");
    movement(step(m,pose(3,179.,21.)),0,0,"Stationary head moved");
    movement(step(m,pose(4,176.,20.),.2,.1,true),0,0,"Invert change moved camera");
    movement(step(m,pose(5,175.,19.),.2,.1,true),5,-10,"Inverted pitch");
    movement(step(m,pose(6,164.,24.),.05,.25,true),0,0,"Calibration change caused motion");
    movement(step(m,pose(9,165.,27.),.05,.25,true),-20,12,"Skipped samples were not one relative delta");
    m.pause();
    stopped(m,step(m,pose(10)),"Manual pause did not latch");
}
void precision() {
    HeadMouse m;
    constexpr double x=.17, y=.23;
    int dx=0,dy=0;
    // The two axes move less than one count per update. Reverse at the
    // second wrap and return all the way to the original orientation.
    for(int i=0;i<=14400;++i) {
        const double yaw=.1*(i<=7200 ? i : 14400-i);
        const double pitch=8.*std::sin(yaw*rad);
        const auto h=pose(i,yaw,pitch);
        const auto out=step(m,h,x,y);
        require(!out.failure && std::abs(out.dx)<=1 && std::abs(out.dy)<=1,"Subpixel step was not bounded");
        dx+=out.dx;
        dy+=out.dy;
        require(std::abs(dx+yaw/x)<.501 && std::abs(dy+pitch/y)<.501,"Fractional displacement drift");
        movement(step(m,h,x,y),0,0,"Replayed fractional count");
    }
    require(!dx && !dy,"Round trip accumulated drift");
}
void clipping() {
    HeadMouse m;
    movement(step(m,pose(0),.01,.01),0,0,"Initial clip pose");
    movement(step(m,pose(1,-8.,10.),.01,.01),HeadMouse::maxCounts,-HeadMouse::maxCounts,"Count clamp");
    for (int i=2;i<=10;++i)
        movement(step(m,pose(i,-8.,10.),.01,.01),0,0,"Stationary head received catch-up movement");
    movement(step(m,pose(11,-7.99,9.99),.01,.01),-1,1,"Clipped counts leaked into next move");
    movement(step(m,pose(12,0.,0.),.01,.01),-HeadMouse::maxCounts,HeadMouse::maxCounts,"Reverse clamp");
    m.reset();
    movement(step(m,pose(0)),0,0,"Baseline before jump");
    stopped(m,step(m,pose(1,25.,0.)),"Large yaw accepted");
    stopped(m,step(m,pose(43,146.,8.)),"Large pitch accepted");
    stopped(m,step(m,pose(43,162.,49.)),"Large diagonal change accepted");
}
void feedback() {
    using vr::HeadResponse;
    HeadResponse guard;
    constexpr auto grace=HeadResponse::graceMs;
    require(!guard.check(0,0.,0.),"Feedback baseline");
    // Equal and opposite sends cancel net yaw. Pitch responds throughout.
    guard.sent(0,6.,3.);
    require(!guard.check(20,.01,3.),"Premature stall");
    guard.sent(20,-6.,-3.);
    for (uint64_t t=30;t<20+grace;t+=10) {
        const double sign=t%20 ? -1. : 1.;
        require(!guard.check(t,.01*sign,sign*3.),"No feedback grace");
        guard.sent(t,6.*sign,3.*sign);
    }
    require(guard.check(20+grace,0.,3.),"Alternating yaw stall masked by pitch or jitter");
    require(guard.check(21+grace,10.,3.),"Guard resumed without reset");
    guard.reset();
    // Previous motion and continued yaw must not disguise a new pitch stop.
    require(!guard.check(0,0.,0.),"Feedback reset");
    guard.sent(0,1.,15.);
    require(!guard.check(grace,1.,15.),"Late camera feedback rejected");
    guard.sent(grace,0.,-12.);
    require(guard.check(grace*2,30.,15.),"Stationary pitch masked by prior camera movement");
    guard.reset();
    require(!guard.check(100,91.,-25.),"Initial camera movement");
    guard.sent(100,11.,0.);
    require(!guard.check(500,91.,-25.),"Subthreshold motion stopped");
    guard.sent(500,1.,0.);
    require(guard.check(500+grace,91.,-25.),"No-motion frame missed a stall");
    guard.reset();
    // Three frames of lag at 60 Hz, with repeated reversals on both axes.
    auto angle=[](int frame) { return frame<0 ? 0. : ((frame/10)%2 ? 10-frame%10 : frame%10)*5.; };
    for (int frame=0;frame<300;++frame) {
        const uint64_t t=uint64_t(frame)*1000/60;
        require(!guard.check(t,angle(frame-3),-angle(frame-3)),"Delayed live camera stopped");
        const double stepDeg=angle(frame)-angle(frame-1);
        guard.sent(t,stepDeg,-stepDeg);
    }
    require(guard.check(0,0.,0.),"Reversed feedback clock accepted");
    guard.reset();
    require(guard.check(1,nanValue,0.),"Nonfinite camera travel accepted");
    guard.reset();
    guard.sent(2,0.,nanValue);
    require(guard.check(2,0.,0.),"Nonfinite send accepted");
}
void freeLook() {
    vr::FreeLookCheck f;
    // Early MumbleLink samples from the Lion's Arch stationary Turn Left trial.
    // Simulate an active yaw request and reject that camera/body behaviour.
    constexpr struct { unsigned ms; float camera,body; } recorded[]={
        {63,0,0},{125,.228565f,0},{141,.840837f,0},{172,1.90191f,4.8f},
        {188,3.28801f,4.8f},{219,6.87232f,9.59999f}
    };
    for(int sign:{1,-1}) {
        f.begin(float(178*rad));
        for(auto s:recorded) {
            const float body=float(std::remainder((178+sign*s.body)*rad,2*pi));
            require(f.coupled(s.ms,sign*s.camera,body)==(s.ms==219),"Coupled turn not recognized");
            f.sentYaw(s.ms,sign*s.camera);
        }
        f.begin(0.f);
        f.sentYaw(0,0.f);
        for(unsigned i=1;i<=32;++i) {
            // First the camera moves. Half a second of fine corrections
            // later the avatar turns independently. Total angles mimic 08:06.
            const float camera=sign*(6.3f+(i%2 ? .09f : 0.f));
            require(!f.coupled(i*16,camera,i==32 ? sign*13.7f*float(rad) : 0.f),
                "Old camera motion paired with a later avatar turn");
            f.sentYaw(i*16,camera);
        }
        f.begin(0.f);
        f.sentYaw(0,0.f);
        require(f.coupled(32,sign*6.3f,sign*13.7f*float(rad)) && f.ambiguous,
            "Mismatched live sample did not request a guarded recheck");
        f.begin(0.f);
        f.sentYaw(0,0.f);
        bool linked=false;
        for(unsigned i=1;i<90 && !linked;++i) {
            const float yaw=i*.11f*sign;
            linked=f.coupled(i*16,yaw,yaw*float(rad));
            f.sentYaw(i*16,yaw);
        }
        require(linked && !f.ambiguous && !f.independent,"Slow linked steering escaped stop");
        // The physical yaw tally can start at any value. The user's requested
        // turn never accounts for head yaw before it, or in the other direction.
        constexpr double base=167415.25;
        for(int hand:{0,-20,1,19}) {
            f.begin(0.f);
            f.sentYaw(0,0,base);
            require(f.coupled(41,sign*28.f,sign*28.f*float(rad),base+sign*hand) &&
                    std::abs(f.warning.hand-sign*hand)<.001f,
                    "A held, small or opposing mouse stroke hid an actual linked turn");
        }
        f.begin(0.f);
        f.sentYaw(0,0,base);
        require(!f.coupled(65,sign*18.f,sign*20.f*float(rad),base+sign*18) && !f.independent,
                "Matched right-drag movement was used as head-only evidence");
        f.sentYaw(65,sign*18.f,base+sign*18);
        require(f.coupled(89,sign*27.f,sign*29.f*float(rad),base+sign*18),
                "Linked head motion immediately after the hand turn was missed");
        f.begin(0.f);
        f.sentYaw(0,0,base);
        bool creeping=false;
        for(unsigned i=1;i<=150 && !creeping;++i) {
            const double hand=base+sign*.3*i;
            const float total=sign*.37f*i;
            creeping=f.coupled(16*i,total,total*float(rad),hand);
            f.sentYaw(16*i,total,hand);
            if(i<=110)require(!creeping,"Slow shared hand motion spent more than its residual");
        }
        require(creeping,"Continuous mouse movement masked slow linked head yaw");
        f.begin(.5f);
        for(unsigned i=0;i<721;++i) {
            require(!f.coupled(i*16,sign*float(i),.5f),"Free camera or strafe paused");
            f.sentYaw(i*16,sign*float(i));
        }
        require(!f.coupled(12000,sign*750.f,.5f+sign*.3f),"Unrelated turn after release");
        f.sentYaw(12000,sign*750.f);
        require(!f.coupled(12010,sign*770.f,.5f+sign*.3f),"Old movement affected fresh commands");
    }
}
void calibration() {
    vr::HeadCalibration hold;
    auto sample=[&](uint64_t t,float yaw,float pitch) {hold.measure(t,yaw,pitch,.15f,.15f);};
    sample(40,0,0);
    hold.sent(-200,80);
    sample(55,0,0);
    sample(100,40,-20);
    sample(230,40,-20);
    require(!hold.release(240,false).x,"Accepted calibration before feedback settled");
    sample(305,40,-20);
    const auto g=hold.release(312,false);
    require(std::abs(g.x-.2f)<1.e-6f && std::abs(g.y-.25f)<1.e-6f,"Incorrect settled gains");
    require(!hold.release(312,true).y && !hold.release(440,false).x,"Inverted or stale calibration");
    hold.sent(-1,0);
    require(hold.release(313,false).x==g.x,"Sub-degree jitter prevented calibration");
    hold.sent(-20,0);
    require(!hold.release(314,false).x,"Pending motion corrupted calibration");
    hold={};
    hold.sent(110,60);
    sample(410,-22,15);
    sample(620,-22,15);
    require(!hold.release(630,true).x && hold.release(630,true).y==.25f,"Angle threshold or inverted gain");
}
void validation() {
    auto reject=[](HeadPoseSample next,uint64_t now,const char* why) {
        HeadMouse m;
        movement(step(m,pose(2)),0,0,"Initial valid sample");
        stopped(m,m.update(next,now,.2,.1),why);
    };
    auto h=pose(3);
    h.valid=false;
    reject(h,1034,"Tracking loss accepted");
    h=pose(3);
    ++h.epoch;
    reject(h,1034,"Epoch change accepted");
    h=pose(3);
    h.sequence=2;
    reject(h,1034,"Reversed sequence accepted");
    h=pose(3,1.);
    h.sequence=3;
    reject(h,1034,"Incoherent duplicate accepted");
    h=pose(3);
    h.stamp=1021;
    reject(h,1034,"Reversed acquisition time accepted");
    reject(pose(3),1032,"Future pose accepted");
    reject(pose(2),1023,"Reversed consumer clock accepted");
    reject(pose(3),1033+HeadMouse::maxAgeMs+1,"Stale head sample accepted");
    reject(pose(2),1022+HeadMouse::maxAgeMs+1,"Stale duplicate accepted");
    reject(pose(17),1187,"Tracking gap caused catch-up");
    reject(pose(3,0.,90.),1034,"Undefined pole accepted");
    h=pose(3);
    h.yaw=float(nanValue);
    reject(h,1034,"Invalid yaw accepted");
    h=pose(3);
    h.pitch=float(nanValue);
    reject(h,1034,"Invalid pitch accepted");
    h=pose(3);
    h.orientation[0]=float(nanValue);
    reject(h,1034,"Invalid orientation accepted");
    for (double bad:{0.,-1.,nanValue,std::numeric_limits<double>::infinity()}) {
        HeadMouse m;
        stopped(m,step(m,pose(0),bad,.1),"Bad X sensitivity accepted");
        stopped(m,step(m,pose(43),.1,bad),"Bad Y sensitivity accepted");
    }
}
} // namespace

int main() try {
    freeLook();
    calibration();
    axes();
    precision();
    clipping();
    feedback();
    validation();
    std::puts("PASS: headset deltas, tilt, fractional counts, limits, pause, reset, stale input and per-axis response.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
