#include "CameraDrive.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using vr::CameraDrive;
using vr::HeadPoseSample;
constexpr double pi=3.14159265358979323846, rad=pi/180.;
constexpr double nanValue=std::numeric_limits<double>::quiet_NaN();
constexpr uint64_t startMs=10000;
constexpr double anchor=174.*rad;

void require(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
}
double wrap(double a) {return std::remainder(a,2.*pi);}
uint64_t clockMs(int frame) {return startMs+uint64_t(std::llround(frame*1000./60.));}
HeadPoseSample head(int frame,double degrees=0.,double tilt=0.) {
    const double yaw=wrap(degrees*rad),pitch=tilt*rad;
    const double s=std::sin(yaw*.5),c=std::cos(yaw*.5);
    const double sp=std::sin(pitch*.5),cp=std::cos(pitch*.5);
    HeadPoseSample h;
    h.valid=true;
    h.stamp=clockMs(frame)-3;
    h.sequence=100+frame;
    h.epoch=5;
    h.displayTimeNs=1000000000LL+std::llround(frame*1.e9/60.);
    h.yaw=float(yaw);
    h.pitch=float(pitch);
    h.orientation[0]=float(c*sp);
    h.orientation[1]=float(s*cp);
    h.orientation[2]=float(-s*sp);
    h.orientation[3]=float(c*cp);
    return h;
}

void quiet(CameraDrive::Motion m,const char* why) {
    require(!m.dx && !m.dy && !m.failure,why);
}
void stopped(CameraDrive& d,CameraDrive::Motion m,const char* why) {
    require(!m.dx && !m.dy && m.failure && !d.ready,why);
    const auto again=d.update(head(20,30),clockMs(20),200,anchor,0,anchor,20);
    require(!again.dx && !again.dy && again.failure && !d.ready,"Failure did not latch until restart");
}
CameraDrive begin(double x=-.002,double y=.0017) {
    CameraDrive d;
    require(d.start(anchor,anchor,0.,x,y,startMs,head(0)),"Fresh drive failed to start");
    return d;
}

// The feedback camera sees only commands sent N frames ago. No OS input,
// game state, graphics device, or OpenXR runtime is used by this test.
struct Camera {
    CameraDrive drive;
    int delay;
    double gainX,gainY,turn{},pitch{};
    uint32_t lastTick{20};
    uint64_t lastTime{startMs};
    double observedYaw{anchor},observedPitch{};
    std::array<CameraDrive::Motion,3> queue{};
    explicit Camera(int frames,int sign=1):drive(begin(-.002*sign,.0017*sign)),delay(frames),
            gainX(-.002*sign),gainY(.0017*sign) {}

    void frame(int i,double yawDeg,double tiltDeg,bool missed=false) {
        auto& pending=queue[size_t(i%delay)];
        turn+=pending.dx*gainX;
        pitch+=pending.dy*gainY;
        if (!missed) {
            lastTick=uint32_t(20+i);
            observedYaw=wrap(anchor+turn);
            observedPitch=pitch;
        }
        pending=drive.update(head(i,yawDeg,tiltDeg),clockMs(i),lastTick,
                             observedYaw,observedPitch,anchor,delay*1000./60.);
        if(missed) {
            quiet(pending,"Stale camera feedback moved a turning camera");
            return;
        }
        if (pending.failure) {
            std::fprintf(stderr,"step %d, lag %d, head %.2f/%.2f, observed %.2f/%.2f, pending %.2f/%.2f: %s\n",
                         i,delay,yawDeg,tiltDeg,turn/rad,pitch/rad,drive.x.pending/rad,drive.y.pending/rad,pending.failure);
            throw std::runtime_error("Simulated camera unexpectedly stopped");
        }
        require(std::abs(pending.dx)<=48 && std::abs(pending.dy)<=48,"Pixel cap exceeded");
        const double dt=std::min(.033,(clockMs(i)-lastTime)*.001);
        lastTime=clockMs(i);
        require(std::abs(pending.dx*gainX)<=250*rad*dt+.5*std::abs(gainX)+1.e-7 &&
                std::abs(pending.dy*gainY)<=150*rad*dt+.5*std::abs(gainY)+1.e-7,"Angular rate cap exceeded");
    }
};

void sweep(int lag,int steps,int sign) {
    Camera c(lag,sign);
    double maximum=0.,sum=0.,peakTurn=0.,peakTilt=0.;
    for (int i=1;i<=2*steps+36;++i) {
        const double yaw=sign*360.*std::max(0,std::min(i,2*steps-i))/steps;
        const double pitch=i<=2*steps ? 12.*std::sin(2*pi*i/steps) : 0.;
        c.frame(i,yaw,pitch);
        const double error=std::abs(wrap(c.turn-yaw*rad))/rad;
        sum+=error;
        maximum=std::max(maximum,error);
        peakTurn=std::max(peakTurn,sign*c.turn/rad);
        peakTilt=std::max(peakTilt,std::abs(pitch-c.pitch/rad));
    }
    const double average=sum/(steps*2+36);
    std::printf("60 Hz, lag %d, signed speed %.1f deg/s, mean %.3f, peak %.3f, max tilt error %.3f deg\n",
                lag,sign*21600./steps,average,maximum,peakTilt);
    require(peakTurn>356. && peakTurn<371.,"Did not travel through a full circle");
    // At an instantaneous reversal the head travels at the new velocity
    // while an entire queue can still be travelling the other way. Allow
    // one extra command pixel per delayed sample for integer rounding.
    const double reversalLimit=2.*lag*360./steps+lag*std::abs(c.gainX)/rad;
    require(average<2.5 && maximum<reversalLimit && peakTilt<4.,"Tracking error bound exceeded");
    require(std::abs(c.turn)<.6*rad && std::abs(c.pitch)<.6*rad,"Failed to settle after reversal");
}

void tiltLimits() {
    Camera c(3);
    for (int i=1;i<=210;++i) {
        c.frame(i,0.,i<=80 ? 79. : -79.);
        require(std::abs(c.turn)<.01 && c.pitch<=56.*rad && c.pitch>=-61.*rad,"Tilt leaked to yaw or exceeded clamp");
        if (i==80) require(std::abs(c.pitch/rad-55.)<.6,"Upper clamp did not settle");
    }
    require(std::abs(c.pitch/rad+60.)<.6,"Lower clamp did not settle");
}

void movingDropouts() {
    Camera c(3);
    for (int i=1;i<=215;++i) {
        const double yaw=std::min(i,180)*.75;
        const double pitch=i<180 ? 8.*std::sin(i*pi/90.) : 0.;
        c.frame(i,yaw,pitch,i==34 || i==88 || i==89 || i==144);
    }
    require(c.drive.samples==211 && std::abs(c.turn/rad-135.)<.5 && std::abs(c.pitch/rad)<.5,
            "Intermittent game ticks prevented a moving camera from settling");
}

void wrapAndDeadband() {
    CameraDrive d;
    require(d.start(179.*rad,-179.*rad,0.,.002,.002,startMs,head(0)),"Wrapped start failed");
    const auto step=d.update(head(1,3.),clockMs(1),1,-179.*rad,0.,-181.*rad,0.);
    require(!step.failure && step.dx>0 && step.dx<=9 && !step.dy,"Long way around wrap boundary");
    auto stable=begin();
    for(int i=1;i<=60;++i)
        quiet(stable.update(head(i,.1,-.13),clockMs(i),uint32_t(i),anchor,0.,anchor,0.),"Motion within deadband");
    require(stable.ready && !stable.commands,"Standing still generated commands");
}

// A fresh camera can be almost opposite the current view after a fast
// swipe. Prediction alone must not put its first step on the other side.
void halfTurnLead() {
    unsigned wrong=0;
    double worst=0;
    constexpr double gain=-.24*rad;
    for(int sign:{-1,1}) for(bool byHead:{false,true}) for(double angle:{170.,179.,180.,181.,190.}) {
        CameraDrive d;
        double camera=wrap(anchor-sign*angle*rad);
        require(d.start(anchor,camera,0.,gain,gain,startMs,head(0,byHead?-4.*sign:0.)),
                "Could not start displaced camera");
        d.filtered=d.x.calibrated=true;
        for(int i=1;i<=60;++i) {
            auto h=head(i);
            h.rateValid=true;
            h.yawRate=byHead && i==1 ? 4.f*sign:0.f;
            const double deskRate=!byHead && i==1 ? 4.*sign:0.;
            const auto step=d.update(h,clockMs(i),i,camera,0.,anchor,180.,deskRate);
            require(!step.failure && !step.dy && std::abs(step.dx)<=48,"Invalid near half-turn command");
            // Only at exactly half a turn are the two routes tied.
            if(i==1) {
                const int direction=angle<=180 ? sign:-sign;
                if(step.dx*gain*direction<=0)++wrong;
                const double rate=byHead && step.dx*gain*h.yawRate>0 ? 460.:250.;
                require(std::abs(step.dx*gain)<=rate*rad*(clockMs(i)-startMs)*.001+.5*std::abs(gain),
                        "Half-turn correction exceeded the normal start rate");
            }
            camera=wrap(camera+step.dx*gain);
        }
        worst=std::max(worst,std::abs(wrap(anchor-camera))/rad);
    }
    // Pending counts from the previous tick must not delay a real
    // crossing or its immediate reversal. Keep the camera fixed for
    // three ticks while the measured desk moves 179 -> 181 -> 179.
    for(int sign:{-1,1}) {
        auto d=begin(gain,gain);
        d.filtered=true;
        for(int i=1;i<=3;++i) {
            d.origin=wrap(anchor+sign*(i==2?181.:179.)*rad);
            const auto m=d.update(head(i),clockMs(i),i,anchor,0.,d.origin,180.,sign*(i==3?-4.:4.));
            require(!m.failure && !m.dy && std::abs(m.dx)<=48,"Invalid reversal command");
            if(m.dx*gain*(i==2?-sign:sign)<=0)++wrong;
        }
    }
    std::printf("20 half-turns and two reversals. Wrong directions %u, worst settled error %.2f deg.\n",wrong,worst);
    require(!wrong && worst<.5,"Prediction reversed a measured turn or left the source off target");
}

void safety() {
    CameraDrive d;
    const auto h=head(0);
    for (double bad:{0.,.00009,.0091,nanValue,std::numeric_limits<double>::infinity()}) {
        require(!d.start(anchor,anchor,0.,bad,.002,startMs,h) && !d.ready,"Invalid horizontal calibration");
        require(!d.start(anchor,anchor,0.,.002,bad,startMs,h) && !d.ready,"Invalid vertical calibration");
    }
    require(!d.start(anchor,nanValue,0.,.002,.002,startMs,h) &&
            !d.start(anchor,anchor,pi/2,.002,.002,startMs,h) &&
            !d.start(anchor,anchor,0.,.002,.002,startMs+100,h),"Bad game or head state accepted at start");
    const auto reject=[](HeadPoseSample q,uint32_t tick,double yaw,double pitch,double origin,double age) {
        auto f=begin();
        stopped(f,f.update(q,clockMs(1),tick,yaw,pitch,origin,age),"Invalid sample produced a live drive");
    };
    auto invalid=head(1,20.);
    invalid.valid=false;
    reject(invalid,5,anchor,0.,anchor,15.);
    invalid=head(1,20.);
    ++invalid.epoch;
    reject(invalid,5,anchor,0.,anchor,15.);
    invalid=head(1,20.);
    invalid.stamp=clockMs(1)+1;
    reject(invalid,5,anchor,0.,anchor,15.);
    invalid.stamp=clockMs(1)-86;
    reject(invalid,5,anchor,0.,anchor,15.);
    invalid=head(1,20.);
    invalid.orientation[3]=std::numeric_limits<float>::quiet_NaN();
    reject(invalid,5,anchor,0.,anchor,15.);
    reject(head(1,20.,90.),5,anchor,0.,anchor,15.);
    reject(head(1),5,nanValue,0.,anchor,15.);
    reject(head(1),5,anchor,nanValue,anchor,15.);
    reject(head(1),5,anchor,0.,anchor+.003,15.);
    reject(head(1),0,anchor,0.,anchor,15.);
    for(double age:{-.01,250.1,nanValue}) reject(head(1),5,anchor,0.,anchor,age);
}

void timing() {
    auto d=begin();
    quiet(d.update(head(1),clockMs(1),20,anchor,0.,anchor,15.),"Initial rest failed");
    const auto count=d.samples;
    quiet(d.update(head(1),clockMs(2),21,anchor,0.,anchor,15.),"Repeated XR sample used");
    quiet(d.update(head(3,10.),clockMs(3),20,anchor,0.,anchor,15.),"Repeated game tick used");
    require(d.samples==count && d.ready,"Short feedback gap changed state");
    const auto resumed=d.update(head(4,10.),clockMs(4),22,anchor,0.,anchor,15.);
    require(!resumed.failure && resumed.dx && !resumed.dy,"Failed to resume after brief feedback gap");
    stopped(d,d.update(head(12),clockMs(12),22,anchor,0.,anchor,15.),"Frozen camera retained drive");
    for(bool rewindSequence:{true,false}) {
        auto f=begin();
        quiet(f.update(head(1),clockMs(1),1,anchor,0.,anchor,15.),"Initial rest failed");
        auto h=head(2,10.);
        if (rewindSequence) h.sequence=head(0).sequence;
        else h.displayTimeNs=head(1).displayTimeNs;
        stopped(f,f.update(h,clockMs(2),2,anchor,0.,anchor,15.),"Regressing headset clock accepted");
    }
}

void ticks() {
    auto f=begin();
    quiet(f.update(head(1),clockMs(1),UINT32_MAX,anchor,0.,anchor,15.),"High game tick rejected");
    quiet(f.update(head(2),clockMs(2),1,anchor,0.,anchor,15.),"Game tick rollover rejected");
    require(f.samples==2,"Rollover skipped a valid sample");
    quiet(f.update(head(3),clockMs(3),14,anchor,0.,anchor,15.),"Game tick advance failed");
    stopped(f,f.update(head(4,20.),clockMs(4),13,anchor,0.,anchor,15.),"Backwards game tick accepted");
}

void stalls() {
    for (bool tilt:{false,true}) {
        auto f=begin();
        int moved=0;
        for (int i=1;i<=11;++i) {
            auto m=f.update(head(i,tilt?0.:12.,tilt?-18.:0.),clockMs(i),uint32_t(i),anchor,0.,anchor,20.);
            if (m.failure) {
                stopped(f,m,"Motion after a stall");
                break;
            }
            moved+=tilt ? (m.dy!=0) : (m.dx!=0);
        }
        require(moved>0 && !f.ready,tilt?"Vertical feedback stall escaped":"Horizontal feedback stall escaped");
    }
}

void partialDelivery() {
    // A single unconsumed step used to abort a perfectly live orbit.
    for (bool tilt:{false,true}) {
        auto f=begin(-.15*rad,-.15*rad);
        double yaw=0,pitch=0;
        bool lost=false;
        for(int i=1;i<=120;++i) {
            const double amount=i<65?43.:-17.;
            const auto step=f.update(head(i*2,tilt?0.:amount,tilt?-amount:0.),clockMs(i*2),
                                     uint32_t(i),wrap(anchor+yaw*rad),pitch*rad,anchor,18.);
            if(step.failure) std::fprintf(stderr,"Partial step %d, tilt %d, remaining %.2f/%.2f: %s\n",
                i,int(tilt),f.x.pending/rad,f.y.pending/rad,step.failure);
            require(!step.failure,"A short last camera step restarted a responsive orbit");
            const auto delta=tilt?step.dy:step.dx;
            if(i>6 && !lost && std::abs(delta)>11) {lost=true;continue;}
            yaw-=step.dx*.15;pitch-=step.dy*.15;
            if(i==64 || i==120)
                require(std::abs((tilt?-pitch:yaw)-amount)<.5,"Unconsumed travel kept camera off target");
        }
        require(lost,"Lost camera command was not exercised");
    }
}

void manual() {
    auto f=begin();
    stopped(f,f.update(head(1),clockMs(1),2,wrap(anchor+24*rad),0.,anchor,20.),"Camera jump ignored");
    f=begin();
    stopped(f,f.update(head(1),clockMs(1),2,anchor,-21.*rad,anchor,20.),"Tilt jump ignored");
    f=begin();
    const auto turn=f.update(head(1,12.),clockMs(1),2,anchor,0.,anchor,20.);
    require(!turn.failure && turn.dx<0,"Expected a calibrated left command");
    // Three ticks may be the camera running on by itself. Nothing is sent
    // into them, and movement that goes on is somebody else's camera.
    double yaw=anchor;
    for(int i=2;i<=4;++i) {
        yaw-=4.*rad;
        const auto left=f.update(head(i,12.),clockMs(i),i+1,yaw,0.,anchor,20.);
        require(!left.dx && !left.dy && !left.failure && left.foreign,"Steered into a camera that moves by itself");
    }
    stopped(f,f.update(head(5,12.),clockMs(5),6,yaw-4.*rad,0.,anchor,20.),"Opposite manual movement ignored");
}
// A turn key took the resting camera along with the character. The game has
// our button now, but its camera runs on for a few frames against the way
// back. Without the allowance (as before) that ended the orbit at once.
void movingAtStart(double blend) {
    constexpr double gain=.2394,first=8.;
    const double tail[]{0,0,5.5,3.2,1.2,.4};
    int stoppedAt[2]{},left=0;
    double final=0;
    for(const bool allowed:{false,true}) {
        CameraDrive d;
        require(d.start(anchor,wrap(anchor+first*rad),0.,-gain*rad,-gain*rad,startMs,head(0)),"Displaced drive failed to start");
        d.filtered=true;
        if(!allowed) d.foreign=3;
        double camera=first,queue=0;
        for(int i=1;i<=90 && !stoppedAt[allowed];++i) {
            const double delta=queue*blend; queue-=delta;camera+=delta;
            if(i<6) camera+=tail[i];
            const auto m=d.update(head(i),clockMs(i),i,wrap(anchor+camera*rad),0,anchor,67.);
            if(m.failure) {stoppedAt[allowed]=i;break;}
            require(!m.foreign || (!m.dx && !m.dy),"Sent counts into a camera that moves by itself");
            queue-=m.dx*gain;
        }
        if(allowed) {left=int(d.foreign);final=camera;}
    }
    std::printf("Camera still turning at the start, blend %.3f. Before: orbit ended at tick %d. Now: %d ticks left out, ended %d, final error %.2f deg.\n",
                blend,stoppedAt[0],left,stoppedAt[1],final);
    require(stoppedAt[0]>=2 && stoppedAt[0]<=4,"The old failure is no longer reproduced");
    require(!stoppedAt[1] && left>=1 && left<=3 && std::abs(final)<.6,"Orbit did not survive a camera that ran on at the start");
}

void gainMismatch() {
    for(double gain:{.05,.08,.10,.125,.15,.18,.20,.25,.30}) for(int delay:{1,2,3}) {
        CameraDrive d;
        double yaw=0,pitch=-29;
        std::array<CameraDrive::Motion,3> q{};
        require(d.start(0,0,pitch*rad,-.15*rad,-.15*rad,startMs,head(0)),"Failed initial tilt");
        double error=0;
        for(int i=1;i<=480;++i) {
            auto& step=q[size_t(i%delay)];
            yaw-=step.dx*gain;pitch-=step.dy*gain;
            const double look=std::clamp(double(i-60),0.,90.)-std::clamp(double(i-200),0.,180.);
            if(i>60) error+=std::abs(look-yaw);
            step=d.update(head(i,look,-10.),clockMs(i),uint32_t(i),yaw*rad,pitch*rad,0,55.);
            require(!step.failure,"Stopped on a responsive camera with different sensitivity");
        }
        require(error/420.<2. && std::abs(yaw+90.)<.6 && std::abs(pitch+10.)<.6,
                "Tracking did not settle at measured sensitivity");
    }
}

void smoothedOrbit(bool delayed) {
    // GW2 applied about a third of each turn on the next sample and
    // distributed the rest across later frames in the live sweep.
    constexpr double gain=.2394;
    auto d=begin(-gain*rad,-gain*rad);
    d.filtered=d.x.calibrated=d.y.calibrated=true;
    double camera=0,remaining=0,mean=0,reverse=0;
    std::array<double,9> history{};
    for(int i=1;i<=500;++i) {
        double delta=remaining*.32;
        camera+=delta;remaining-=delta;
        double yaw=std::min(360.,(i-i%2)*50./60);
        const int ageFrames=delayed?4+i%4:0;
        history[i%history.size()]=camera;
        const double presented=history[(i+history.size()-ageFrames)%history.size()];
        auto step=d.update(head(i,yaw),clockMs(i),uint32_t(i),
                           wrap(anchor+camera*rad),0.,anchor,ageFrames*1000./60.);
        require(!step.failure,"Smoothed turn lost the camera");
        remaining-=step.dx*gain;
        if(i<=432) {mean+=std::abs(presented-yaw);reverse=std::max(reverse,-delta);}
    }
    std::printf("Smoothed full orbit: mean %.2f deg, largest backward step %.2f deg, final %.2f deg.\n",
                mean/432,reverse,camera);
    require(mean/432<2 && reverse<.6 && std::abs(camera-360)<.5,"Smoothed camera oscillated");
}

// A smoothed camera responds incrementally. Simulate a missed queue
// delivery and sensitivity drift during a sustained scan followed by
// a stationary gaze. The stopping rule must still apply to a real stall.
void interruptedSweep(double gain,double blend) {
    auto d=begin(-.2394*rad,-.2394*rad);
    d.filtered=d.x.calibrated=d.y.calibrated=true;
    double cam=0,tilt=0,remaining=0,rise=0,worst=0,mean=0;
    int settled=0;
    for(int i=1;i<=370;++i) {
        const auto dx=remaining*blend;
        const auto dy=rise*blend;
        remaining-=dx;rise-=dy;
        cam+=dx;tilt+=dy;
        const auto yaw=std::min(360.,1.2*i);
        const auto pitch=std::sin(std::min(300,i)*pi/100.)*8.;
        const auto r=d.update(head(i,yaw,pitch),clockMs(i),uint32_t(i),
                             wrap(anchor+cam*rad),tilt*rad,anchor,65.);
        if(r.failure) std::fprintf(stderr,"step %d, camera %.1f, tilt %.1f pending %.2f %.2f, %s\n",i,cam,tilt,d.x.pending/rad,d.y.pending/rad,r.failure);
        require(!r.failure,"A moving camera lost tracking after partial delivery");
        require(std::abs(r.dx)<=48 && std::abs(r.dy)<=48 &&
                std::abs(d.x.pending)<=14*rad && std::abs(d.y.pending)<=12*rad,
                "Unbounded command after delayed delivery");
        if(i%29!=4 && i%29!=5) {remaining-=gain*r.dx;rise-=gain*r.dy;}
        if(i<=300) {
            const auto error=std::abs(wrap((cam-yaw)*rad))/rad;
            mean+=error;worst=std::max(worst,error);
        } else if(!settled && std::abs(cam-360)<.7 && std::abs(tilt)<.7) settled=i-300;
    }
    std::printf("Interrupted orbit %.4f, blend %.2f. Mean %.2f, worst %.2f, settled in %d ticks, final %.2f / %.2f deg.\n",
                gain,blend,mean/300,worst,settled,cam,tilt);
    require(mean/300<6 && worst<13 && settled && settled<=18 &&
            std::abs(cam-360)<.5 && std::abs(tilt)<.5,"Persistent travel debt after under-delivered orbit");
}

// Consecutive 49 degree turns that peak near 320 deg/s. Simulate a
// 60 Hz game reading an independently paced 75 Hz headset and GW2's
// measured delayed response. Do not let a fast turn weaken the stall guard.
void firstTurn(double gain,double blend) {
    auto d=begin(-.15*rad,-.15*rad);
    d.filtered=true;
    double camera=0,queue=0,mean=0,peak=0;
    for(int i=1;i<=175;++i) {
        const double delta=queue*blend; queue-=delta;camera+=delta;
        const double yaw=49.85*(.5-.5*std::cos(std::min(1.,i/66.)*pi));
        auto h=head(i,yaw);
        auto m=d.update(h,clockMs(i),i,wrap(anchor+camera*rad),0,anchor,67.);
        if(m.failure) std::fprintf(stderr,"First turn %.3f blend%.3f %.2f stopped at %d pending%.2f: %s\n",
                                    gain,blend,camera,i,d.x.pending/rad,m.failure);
        require(!m.failure,"False failure during a cold look");
        queue-=m.dx*gain;
        const auto err=std::abs(camera-yaw);
        mean+=err;peak=std::max(peak,err);
    }
    std::printf("First look %.3f blend %.3f learned %.3f mean %.2f peak %.2f final %.2f\n",
                gain,blend,-d.x.gain/rad,mean/175,peak,camera);
    require(d.x.calibrated && std::abs(gain+d.x.gain/rad)<.003 && std::abs(camera-49.85)<.5 && mean/175<3 && peak<12,"First look did not converge");
}
void fastLook(double blend,unsigned stride) {
    constexpr double gain=.2394;
    auto d=begin(-gain*rad,-gain*rad);
    d.filtered=d.x.calibrated=d.y.calibrated=true;
    double cam=0,pending=0,mean=0,worst=0,overshoot=0;
    int settled=0;
    for(int i=1;i<=156;++i) {
        const auto observed=pending*blend;
        cam+=observed;pending-=observed;
        auto ramp=[](double t){return .5-.5*std::cos(pi*std::clamp(t/.24,0.,1.));};
        const int k=i-i%int(stride);
        const double yaw=.85/rad*(ramp(k/60.-.25)-ramp(k/60.-1.45));
        const auto at=clockMs(i)-clockMs(i)%16;
        auto h=head(k,yaw);h.stamp=std::min(h.stamp,at);
        if(stride==1) h.displayTimeNs=1000000000ll+int64_t(std::floor(double(i)*75/60.)*1e9/75.);
        auto m=d.update(h,at,i,wrap(anchor+cam*rad),0,anchor,80);
        require(!m.failure,"Lost tracking during a fast turn");
        require(std::abs(m.dx)<=48 && !m.dy,"Unbounded fast turn");
        pending-=m.dx*gain;
        if(i>=15 && i<=52) {
            mean+=std::abs(yaw-cam);
            worst=std::max(worst,std::abs(yaw-cam));
            overshoot=std::max(overshoot,cam-.85/rad);
            if(i>=30 && !settled && std::abs(cam-yaw)<3.) settled=i-29;
        }
    }
    std::printf("Fast look, blend %.3f, samples %u. Mean %.2f, peak %.2f, overshoot %.2f, settled %d ticks, final %.2f.\n",
                blend,stride,mean/38,worst,overshoot,settled,cam);
    require(settled && settled<=5 && std::abs(cam)<.5 && overshoot<3.1 &&
            worst<(stride==1?10.:17.5) && mean/38<(stride==1?3.:4.5),
            "Lost too much of a rapid turn or continued past its endpoint");
}

void batchedFeedback() {
    // Simulate a busy game which updates at 30 Hz and applies multiple
    // requests together. Keep real stalls and opposite movement fatal.
    auto f=begin(-.15*rad,-.15*rad);
    double yaw=0.,pitch=0.,inFlight=0.,tilt=0.;
    for(int i=1;i<=120;++i) {
        if(i%3==1) {yaw+=inFlight; pitch+=tilt; inFlight=tilt=0.;}
        auto motion=f.update(head(2*i,85.,-35.),clockMs(2*i),uint32_t(i),
                             wrap(anchor+yaw*rad),pitch*rad,anchor,45.);
        require(!motion.failure,"Batched walking camera response triggered a false stall");
        inFlight-=motion.dx*.15;tilt-=motion.dy*.15;
        require(std::abs(f.x.pending)<14*rad && std::abs(f.y.pending)<12*rad,"Unbounded queue");
    }
    require(std::abs(yaw-85)<.6 && std::abs(pitch+35)<.6,"Camera failed to settle after queued updates");
}
// At 120+ game frames per second, a single display pose can span
// several updates. Keep the observed movement but never issue two commands
// for the same pose or forgive a genuinely unresponsive camera.
void duplicateFeedback() {
    auto f=begin(-.2394*rad,-.2394*rad);
    f.filtered=true;
    const auto pose=head(1,65,-32);
    const auto now=clockMs(1);
    const auto first=f.update(pose,now,77,anchor,0,anchor,48.,0.,1.);
    require(!first.failure && first.dx && first.dy,"Expected first camera command");
    const auto dx=f.x.pending*.62,dy=f.y.pending*.62;
    const auto count=f.commands;
    quiet(f.update(pose,now+5,78,wrap(anchor+dx),dy,anchor,48.,0.,1.005),
          "Duplicate display pose issued a command");
    require(f.commands==count && f.samples==1 && f.lastTick==78 &&
            std::abs(f.x.pending)<std::abs(dx) && std::abs(f.y.pending)<std::abs(dy) &&
            f.fresh==now && f.lastAt==now,"Duplicate discarded feedback or extended the feed");
    const double remain=f.x.pending;
    quiet(f.update(pose,now+6,78,wrap(anchor+dx),dy,anchor,48.,0.,1.006),
          "Repeated camera tick issued a command");
    require(f.x.pending==remain,"Repeated camera tick consumed motion twice");
    // The start of an orbit allows three such ticks, with nothing sent.
    double away=dx;
    for(uint32_t tick=79;tick<82;++tick) {
        away-=7*rad;
        const auto m=f.update(pose,now+11+(tick-79)*5,tick,wrap(anchor+away),dy,anchor,48.,0.,1.011+(tick-79)*.005);
        require(!m.dx && !m.dy && !m.failure && m.foreign && f.commands==count,"Independent turn was answered with counts");
    }
    stopped(f,f.update(pose,now+26,82,wrap(anchor+away-7*rad),dy,anchor,48.,0.,1.026),
            "Independent turn while reusing a pose escaped detection");

    auto stalled=begin();
    stalled.filtered=true;
    for(unsigned i=1;i<20;++i) {
        auto h=head(int(i),90);
        const auto gameMs=clockMs(int(i));
        auto m=stalled.update(h,gameMs,3*i,anchor,0,anchor,48.,0.,gameMs*.001);
        if(m.failure) {
            require(i<=8,"No feedback for more than seven display ticks");
            return;
        }
        for(unsigned k=1;k<3;++k)
            quiet(stalled.update(h,gameMs+k*5,3*i+k,anchor,0,anchor,48.,0.,gameMs*.001+k*.005),
                  "Duplicate posed as a separate input opportunity");
    }
    require(false,"Unresponsive camera was kept alive by duplicate poses");
}

void timeBasedResponse() {
    for(bool linear:{false,true}) {
        vr::CameraSmoothing fit;
        double queue=0,gain=0,tail=0;
        const double duration=linear?.050:.009*std::pow(1.16,10);
        const double scale=1.596;
        for(int i=0;i<80;++i) {
            const double dt=(i%7==3?.061:i%3==1?.011:.022);
            const double sent=rad*(1.7+std::cos(.44*i));
            const double arrived=(queue+scale*sent)*(linear?std::min(1.,dt/duration):1.-std::exp(-dt/duration));
            queue+=scale*sent-arrived;
            if(i==3) {
                require(fit.explains(dt,sent,arrived,.15*rad),"First long response rejected");
                require(!fit.explains(dt,sent,-arrived,.15*rad) &&
                        !fit.explains(dt,sent,8*arrived,.15*rad),"Unrelated motion accepted as a slow frame");
            }
            if(!fit.measure(dt,sent,arrived,gain,tail)) continue;
            require(fit.linear==linear && std::abs(fit.period-duration)<1e-7 &&
                    std::abs(gain-scale)<1e-5 && std::abs(tail-queue)<1e-6,
                    "Learned an incorrect time response");
            break;
        }
        require(fit.period>0,"No time response learned");
        require(!fit.measure(.150,rad,rad,gain,tail) && fit.count==0 && !fit.period,
                "Invalid interval retained old response");
        for(int i=0;i<100;++i)
            require(!fit.measure(.012,rad,rad,gain,tail),"Uniform intervals selected a time model");
    }
}

// The rolling model must explain the measured response, including
// repeated and skipped source ticks. Timing alone can never select it.
void cadenceResponse() {
    vr::CameraCadence cadence;
    vr::CameraSmoothing fit;
    double dtHistory[9]{};
    double pending=0,ratio=0,tail=0;
    int samples=0;
    for(int i=0;i<132;++i) {
        const int ticks=i%7==3?2:1;
        const double dt=i%3==0?.013:i%3==1?.018:.022;
        double decay=1;
        for(int n=0;n<ticks;++n) {
            dtHistory[(samples++)%9]=dt;
            double total=0;
            for(double x:dtHistory) total+=x;
            decay*=1.-20.*total/std::min(9,samples);
        }
        fit.clockDecay=cadence.observe(ticks*dt,ticks);
        if(samples<9) {
            require(fit.clockDecay<0,"Cadence guessed before it had enough history");
            continue;
        }
        require(std::abs(decay-fit.clockDecay)<1e-8,"Collapsed two ticks into one camera response");
        const double sent=rad*(1.7+std::cos(.4*i))*(i%8<4?1:-1);
        const double total=pending+sent*1.15;
        pending=total*decay;
        fit.measure(ticks*dt,sent,total-pending,ratio,tail);
    }
    require(fit.averaged && std::abs(ratio-1.15)<1.e-5 && std::abs(tail-pending)<1.e-6,
            "No agreement on measured camera interval and gain");
    require(cadence.observe(.18,2)<0 && cadence.observe(.016,1)<0 &&
            cadence.observe(.012,0)<0 && cadence.observe(.060,5)<0,
            "Camera timing survived a discontinuity");
    // A weak initial gain can understate input energy. The four earlier
    // receipts and their timing still have to predict the hitch precisely.
    vr::CameraSmoothing initial;
    pending=0;
    const int moves[]={2,3,3,0};
    const double ms[]={20,18,10,11};
    for(int i=0;i<4;++i) {
        const auto total=pending+moves[i]*.32*rad;
        const auto observed=total*ms[i]/50;
        pending=total-observed;
        initial.measure(.001*ms[i],moves[i]*.15*rad,observed,ratio,tail);
    }
    const auto step=11*.15*rad,arrived=pending+11*.32*rad;
    require(initial.explains(.054,step,arrived,.15*rad) &&
           !initial.explains(.054,step,-arrived,.15*rad) &&
           !initial.explains(.054,step,arrived*1.12,.15*rad) &&
           !initial.explains(.016,step,arrived,.15*rad),
            "Small initial turn accepted inconsistent feedback or lost the hitch");
}

void refineResponse() {
    for(double start:{0.,.045}) {
        CameraDrive::Axis axis;
        axis.gain=.22*rad;
        axis.delay=0;axis.calibrated=true;
        axis.period=start;axis.elapsed.linear=start>0;
        double queue=0;
        for(int i=0;i<64;++i) {
            const double dt=i%4==0?.010:i%4==1?.021:.017;
            const int sent=i%9<5?10:-10;
            axis.recent[0]=sent*axis.gain;
            queue+=sent*.2394*rad;
            const auto movement=queue*dt/.050;
            queue-=movement;
            axis.observed(movement,13.9*rad,dt);
        }
        require(axis.elapsed.linear && std::abs(axis.period-.05)<1e-6 &&
                std::abs(axis.gain/rad-.2394)<1e-5,"First timing estimate survived independent evidence");
        axis.recent[0]=12*axis.gain;
        const double afterHitch=queue+axis.recent[0];
        require(axis.expected(afterHitch,.058) && !axis.expected(afterHitch+18*rad,.058),
                "Misclassified queued motion after a hitch");
        require(std::abs(axis.timedTravel(.058)-afterHitch)<1e-5,
                "Changed gain left predictors in old angle units");
    }
    // A regular sequence of strokes can look like an extra two
    // frames of delay. Once the timing varies, require an independent
    // measurement before replacing that initial calibration.
    CameraDrive::Axis axis;
    axis.gain=.2673*rad;axis.calibrated=true;axis.delay=2;
    double pending=0;
    for(int i=0;i<64;++i) {
        const double dt=i%4==0?.010:i%4==1?.021:.017;
        const int sent=i%9<5?10:-10;
        for(int j=3;j>0;--j) axis.recent[j]=axis.recent[j-1];
        axis.recent[0]=sent*axis.gain;
        pending+=sent*.105*rad;
        const double movement=pending*dt/.050;
        pending-=movement;
        axis.observed(movement,13.9*rad,dt);
        if(i<23) require(axis.delay==2,"Replaced delay on weak evidence");
    }
    require(axis.delay==0 && axis.elapsed.linear && std::abs(axis.period-.05)<1.e-6 &&
            std::abs(axis.gain/rad-.105)<.0001,"Stuck in a false delayed response");
}

// A short series of movements can agree with a fixed response per
// frame until one slow game update empties the whole queue.
void delayedReceipt() {
    for(double sign:{-1.,1.}) for(int frames:{2,5,16}) {
        CameraDrive::Axis a;
        a.gain=-.15*rad;
        const double sent=sign*1.2*rad;
        double tail=0.,ratio=0.,unused=0.;
        for(int i=0;i<frames;++i) {
            const double dt=(i%2?.014:.016);
            const double total=tail+sent*1.6;
            const double step=total*dt/.050;
            a.elapsed.measure(dt,sent,step,ratio,unused);
            a.previousMotion=step;
            tail=total-step;
        }
        a.calibrated=frames>2;
        a.delay=a.calibrated?0:-1;
        a.recent[0]=a.pending=sent;
        a.recent[1]=sent;
        const auto arrive=tail+sent*1.6;
        require(a.expected(arrive,.055),"Fresh camera receipts lost an ongoing drag");
        require(!a.expected(-arrive,.055) && !a.expected(arrive*1.7,.055) && !a.expected(arrive,.013),
                "Hitch check admitted motion in the wrong direction, size or frame interval");
        if(frames>2) {
            const auto room=a.elapsed.headroom(sign,a.gain,13.9*rad,19.*rad);
            require(room>0 && room<13.9*rad && room*1.6+std::abs(tail)<19.01*rad,
                    "Early estimates queued a jump beyond the remaining camera range");
            require(a.elapsed.headroom(-sign,a.gain,5.*rad,19.*rad)==5.*rad,
                    "Outstanding angle restricted an opposite movement");
            a.recent[0]=a.pending=0;
            require(a.expected(tail,.055),"Idle display sample lost the final response");
            a.recent[1]=0;
            require(!a.expected(tail,.055),"A stale response survived an empty queue");
        }
    }
}

void brakingAfterQueue() {
    for(double sign:{-1.,1.}) for(int lag:{0,1,2}) {
        CameraDrive::Axis axis;
        axis.gain=.2394*rad;
        axis.delay=lag;
        axis.calibrated=true;
        axis.decay=.665;
        axis.previousMotion=sign*3.397*rad;
        const double step=axis.decay*axis.previousMotion;
        require(!axis.expected(step,.033),"Unconfirmed camera movement was accepted");
        axis.coasting=step/(1.-axis.decay);
        require(axis.expected(step,.033),"Lost a matching turn after the fourth command aged out");
        require(!axis.expected(-step,.033) && !axis.expected(1.35*step,.033),
                "An independent camera jump was accepted as braking");
        require(axis.command(step,0,0,13.9*rad,true,.033)==0 &&
                std::abs(axis.coasting-axis.decay*step/(1.-axis.decay))<1e-9,
                "Braking did not consume the measured motion exactly once");
        axis.command(0,0,0,13.9*rad,true,.033);
        require(!axis.coasting && !axis.expected(step,.033),"Silent interval kept stale braking credit");
    }
}

void driftAfterRest() {
    auto f=begin();
    for (int i=1;i<=60;++i)
        quiet(f.update(head(i),clockMs(i),uint32_t(i),anchor,0.,anchor,20.),"Standing drive moved");
    stopped(f,f.update(head(61),clockMs(61),61,wrap(anchor+4.*rad),0.,anchor,20.),
            "Fought uncommanded yaw after standing still");
    require(f.start(anchor,anchor,0.,.002,.002,clockMs(62),head(62)),"Restart after manual override failed");
    for (int i=63;i<=90;++i)
        quiet(f.update(head(i),clockMs(i),uint32_t(i),anchor,0.,anchor,20.),"Restart retained previous motion");
    // A slow drift is below the individual jump threshold. Continuous
    // commands that receive no matching feedback must still time out.
    for (int i=91;i<=102 && f.ready;++i) {
        const auto m=f.update(head(i),clockMs(i),uint32_t(i),wrap(anchor+(i-90)*.4*rad),0.,anchor,20.);
        if (m.failure) stopped(f,m,"Failed to disengage safely after drift");
    }
    require(!f.ready,"Kept fighting continuous yaw drift");
}
} // namespace

int main() {
    int failures=0;
    const auto test=[&](const char* name,auto run) {
        try {run();}
        catch(const std::exception& e) {++failures;std::fprintf(stderr,"FAIL %s: %s\n",name,e.what());}
    };
    for (int lag:{1,2,3}) for(int steps:{198,144}) for(int sign:{-1,1})
        test("sweep",[=]{sweep(lag,steps,sign);});
    test("tilt limits",tiltLimits);
    test("moving dropouts",movingDropouts);
    test("wrap and rest",wrapAndDeadband);
    test("half-turn prediction",halfTurnLead);
    test("safety",safety);
    test("clock and interruption",timing);
    test("game tick order",ticks);
    test("feedback between poses",duplicateFeedback);
    test("frame-dependent camera response",timeBasedResponse);
    test("rolling camera response",cadenceResponse);
    test("refining a variable game rate",refineResponse);
    test("early turn across a late frame",delayedReceipt);
    test("settling beyond the command queue",brakingAfterQueue);
    test("feedback stall",stalls);
    test("partial delivery after a turn",partialDelivery);
    test("camera sensitivity mismatch",gainMismatch);
    test("manual override",manual);
    for(double blend:{.29,.335,.46}) test("camera still turning at the start",[&]{movingAtStart(blend);});
    test("batched camera updates",batchedFeedback);
    for(double gain:{.09,.15,.2394,.28}) for(double blend:{.27,.335,.46,1.})
        test("first turn",[&]{firstTurn(gain,blend);});
    for(unsigned stride:{1u,2u}) for(double blend:{.29,.335,.46})
        test("fast turn",[&]{fastLook(blend,stride);});
    for(double gain:{.182,.2394,.28}) for(double blend:{.29,.335,.46})
        test("interrupted orbit",[&]{interruptedSweep(gain,blend);});
    test("smoothed orbit with fresh poses",[]{smoothedOrbit(false);});
    test("smoothed orbit with delayed captures",[]{smoothedOrbit(true);});
    test("drift after rest",driftAfterRest);
    test("measured game camera phase",[]{
        vr::SceneClock c;
        for(unsigned i=0;i<16;++i) {
            const auto now=uint64_t(5000+33*i);
            const float heading=3.10f+i*.02f;
            c.record(now,heading,.32);
            const auto receipt=now+32;
            const vr::SceneClock::Sample p{receipt,std::remainder(heading,6.2831853f),.32f};
            const auto result=c.offset(now+90,p);
            if(i<2) require(!result,"Trusted a single orientation match");
            if(i>=6) require(std::abs(result-.032)<.001,"Failed to measure game preparation time");
            require(result==c.offset(now+91,p),"Same capture advanced confidence");
        }
        require(!c.offset(6500,{}),"Expired feedback still steered");
        c={};
        for(unsigned i=0;i<20;++i) {
            const uint64_t now=6000+33*i;
            c.record(now,.02,.3);
            require(!c.offset(now+70,{now+32,.02f,.3f}),"Stationary camera matched an arbitrary tick");
            require(!c.offset(now+70,{now+36,.02f,.6f}),"Ignored mismatched pitch");
            require(!c.offset(now+70,{now+80,.02f,.3f}),"Future feedback");
        }
    });
    test("new stereo pairs during delayed rendering",[]{
        require(CameraDrive::progressAge(1050,1000,390)==50,"New slow capture rejected");
        require(CameraDrive::progressAge(1251,1000,480)>250,"Repeated display extended movement");
        require(CameraDrive::progressAge(1200,1190,651)>250,"Stale capture accepted");
        require(CameraDrive::progressAge(1200,1201,20)>250,"Future progress accepted");
        require(CameraDrive::progressAge(1200,0,20)>250,"Missing progress accepted");
    });
    std::printf("Camera drive tests: %d failures, simulated feedback only.\n",failures);
    return failures ? 1 : 0;
}
