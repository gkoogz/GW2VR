#include "CameraTrack.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
void check(bool ok,const char* what) {
    if(!ok)throw std::runtime_error(what);
}
struct Stats {
    std::vector<float> speeds,errors,age,changes,stop;
    int delays{},pauses{},pairs{},samples{};
    float longest{},peak{},tail{};
    void add(double tick,float speed,float error,float lag,float previous,float real) {
        ++pairs;
        pauses+=speed<.01;
        speeds.push_back(speed);
        errors.push_back(std::abs(error));
        changes.push_back(std::abs(speed-previous));
        age.push_back(lag);
        peak=std::max(peak,speed/real);
        longest=std::max(float(tick),longest);
    }
    static float q(std::vector<float>& rows,float portion=.95f) {
        const auto age=rows.size()*double(portion);
        const size_t i=std::min(rows.size()-1,size_t(age));
        auto nth=rows.begin()+i;
        std::nth_element(rows.begin(),nth,rows.end());
        return *nth;
    }
    void report(unsigned hz) {
        std::printf("%3u Hz: %d pairs, %d pauses (%.2f%%); p95 speed error %.3f m/s, change %.3f m/s, peak %.2fx, "
                    "travel lag %.1f/%.1f ms, p95 settle %.1f, max %.1f. First misses %d/%d.\n",hz,pairs,pauses,
            100.*pauses/pairs,q(errors),q(changes),peak,q(age,.5f),q(age),q(stop),tail,delays,samples);
    }
};
// Independent physics, game and display clocks. Repeated coordinates,
// short and long frames and skipped physics steps are all intentional.
// Neither the ground-truth speed nor the tick phase enters CameraTrack.
void strafe(Stats& s,unsigned hz,int phase,unsigned pattern,float rate,int direction) {
    constexpr unsigned states=31;
    constexpr float sequence[states]={.56f,1.64f,.90f,1.55f,.45f,1.11f,.65f,1.21f,.82f,
        1.17f,.70f,1.07f,.76f,1.32f,.84f,.76f,.90f,1.56f,.71f,1.74f,.65f,.66f,1.2f,.78f,
        .62f,1.5f,.67f,.72f,1.07f,.85f,1.f};
    const bool irregular=pattern!=0;
    const double pump=1000./hz;
    const double interval=40.;
    const double start=1000.+phase,end=start+2400.;
    const double step=rate*.001*interval;
    const float sign=float(direction);
    vr::CameraTrack track;
    double game=500.,first=0,done=0,lastPair=0,stop=0;
    double shown=0,previous=0;
    float speed=0,latest=0;
    bool began=false;
    unsigned row=phase,eye=0;
    for(double t=600;t<end+280;) {
        while(game<=t) {
            const double raw=std::clamp(std::floor((game-start)/interval)*step,0.,60*step);
            latest=float(raw);
            if(raw>0 && !first)first=game;
            if(raw>=60*step && !done)done=game;
            const auto yaw=float(.6*std::sin(game*.004));
            const auto head=float(.28*std::cos(game*.006));
            float p[]{-92.f+sign*latest,22.f+.07f*latest,345.f};
            float front[]{-std::sin(yaw+head),0,std::cos(yaw+head)};
            float camera[]{p[0]-front[0]*18.f,p[1]+2,p[2]-front[2]*18.f};
            track.record(2,game,camera,yaw,.4f,.73f,p,uint64_t(game),front,true);
            double dt=pump*(irregular?sequence[row%states]:1.);
            if(pattern==2 && row%37==0)dt=82;
            game+=dt;++row;
        }
        auto v=track.at(2,t);
        check(v.valid && v.hasFeet,"valid eyes lost while strafing");
        check(v.x==.4f && v.y==.73f,"locomotion filtered the hand");
        shown=sign*(v.feet[0]+92);
        if(shown>latest+.00003 || shown+.00003<previous) {
            std::printf("invalid motion t %.1f p %.5f shown %.5f latest %.5f\n",t,previous,shown,latest);
            check(false,"observer overshot or moved backward");
        }
        if(!began && shown>.0001) {
            ++s.samples;
            s.delays+=t-first>(pattern?45.:20.);
            began=true;
        }
        const float velocity=float((shown-previous)*1000./(t-lastPair));
        if(t>start+360 && t<end-80)
            s.add(t-lastPair,velocity,velocity-rate,float(t-start-shown*1000/rate),speed,rate);
        if(done && !stop && latest-shown<.00003)stop=t;
        speed=velocity;
        previous=shown;
        lastPair=t;
        t+=pattern==2?12.5*sequence[(eye++*7)%states]*1.67:12.5;
    }
    check(stop>0 && done>0,"movement never settled");
    s.stop.push_back(float(stop-done));
    s.tail=std::max(s.tail,float(stop-done));
}
void cuts() {
    vr::CameraTrack t;
    float feet[]{2,0,8},camera[]{2,4,0};
    t.record(2,1000,camera,0,.25f,.45f,feet,6);
    feet[0]+=.18f;
    check(!t.earlyStep(3,1010,camera,feet) && !t.earlyStep(2,995,camera,feet),
          "wrong generation or clock admitted");
    const float far[]{10,3,5};
    check(!t.earlyStep(2,1010,camera,far),"opaque callback moved through teleport");
    check(t.earlyStep(2,1030,camera,feet),"matching early movement lost");
    const auto v=t.at(2,1040);
    check(v.hasFeet && v.feet[0]>2 && v.feet[0]<feet[0] && v.sourceTick==6 &&
          v.x==.25f && v.y==.45f && v.desk==0,"early movement stole camera or input");
    t.record(2,1040,camera,.13f,.45f,.64f,feet,7);
    check(t.at(2,1040).feet[0]==v.feet[0],"late duplicate caused a jump");
    const auto done=t.at(2,1060);
    check(std::abs(done.feet[0]-feet[0])<.00001f && done.x==.45f && done.y==.64f &&
          done.sourceTick==7,"late duplicate restarted walking or lost input");
    check(!t.earlyStep(2,1141,camera,feet),"step crossed a stale world");
    t.record(3,1144,camera,0,.25f,.45f,far,8);
    check(t.at(3,1144).feet[0]==far[0],"new map shared an old path");
    t.record(3,1160,camera,0,.25f,.45f);
    check(!t.at(3,1165).hasFeet && !t.earlyStep(3,1170,camera,feet),
          "missing player retained movement");
}
void reversals() {
    // The latest seated view can be between steps when a counter-strafe
    // or an abrupt turn arrives. Never spend the old velocity on it.
    for(int hz:{30,48,60,80,120})for(int phase=1;phase<40;phase+=3) {
        vr::CameraTrack track;
        float last[3]{},fastest=0;
        double game=1000;
        int sample=0;
        for(int ms=1000;ms<5100;++ms) {
            if(ms>=game) {
                const int u=std::max(0,std::min(80,(ms-1300+phase)/40));
                const float f=.18f*(10-std::abs(10-(u%20)));
                const float feet[]{u<40?f:0,0,u>=40?f:0};
                const float camera[]{feet[0],4,feet[2]-12};
                const auto before=track.at(1,ms);
                track.record(1,ms,camera,.18f*std::sin(.009f*ms),.31f,.68f,feet,ms,nullptr,true);
                const auto after=track.at(1,ms);
                for(int k=0;k<3;++k)if(before.hasFeet)
                    check(std::abs(before.feet[k]-after.feet[k])<.00001f,"turn packet stepped observer");
                game+=1000./hz*(++sample%11==0?1.6:sample%11==1?.43:1.);
            }
            const auto pose=track.at(1,ms);
            check(pose.valid && pose.hasFeet,"reversal lost view");
            fastest=std::max(fastest,1000*std::hypot(last[0]-pose.feet[0],last[2]-pose.feet[2]));
            for(int k=0;k<3;++k) {
                last[k]=pose.feet[k];
                check(last[k]>=-.00001f && last[k]<1.80001f,"corner beyond known positions");
            }
        }
        check(fastest<16.f && last[0]==0 && last[2]==0,"unbounded reversal");
    }
}
void segmentBounds() {
    using vr::MotionSegment;
    auto trace=[](MotionSegment curve) {
        const float end=curve.distance(),duration=curve.duration();
        check(end!=0 && duration>0,"segment lost a step");
        const float sign=end<0?-1.f:1.f;
        float prior=0;
        for(int i=0;i<=240;++i) {
            const auto t=i*duration/240;
            const auto point=curve.at(t);
            check(point.speed*sign>=0 && point.offset*sign>=prior-.000001f &&
                  (point.offset-end)*sign<=.000001f,"segment reversed or overshot");
            check(point.offset==curve.at(t).offset,"motion depended on read order");
            prior=point.offset*sign;
        }
        const auto done=curve.at(duration+1);
        check(done.speed==0 && done.offset==end,"segment drifted beyond endpoint");
    };
    for(float step:{.001f,.1f,1.f})for(float speed:{0.f,.01f,.1f})for(float ramp:{3.f,19.f,37.f}) {
        trace(MotionSegment::timed(step,speed,ramp,0,0));
        trace(MotionSegment::timed(-step,-speed,ramp,9,12));
        trace(MotionSegment::timed(-step,speed,ramp,9,12));
        trace(MotionSegment::paced(step,speed,.005f,ramp,9));
    }
    const float a[]{0,0,0},b[]{.09f,0,0};
    vr::FootTrack t;
    t.record(100,a,a,false);t.record(120,b,b,true);
    float first[3]{},repeat[3]{};
    t.position(125,first);t.record(120,b,b,true);t.position(125,repeat);
    check(first[0]==repeat[0] && first[0]>0 && first[0]<b[0],"duplicate timestamp restarted feet");
}
// Sweep into and out of the short-step braking region. The flight path
// at a fixed time should vary continuously with nearby reported positions,
// even when the next tick arrives just as the previous glide has ended.
void turnContinuity() {
    float worst=0;
    for(float scale:{.15f,.35f,1.f,1.5f})for(int gap:{19,20,40,57,60,64,68})
    for(int another:{0,3,16}) {
        vr::FootTrack base;
        for(int n=0;n<=4;++n) {
            const float p[]{.28f*n,0,0};
            base.record(1000+(n==4?120+gap:40*n),p,p,n>0);
        }
        float prev[7][3]{};
        for(int n=0;n<=1800;++n) {
            auto track=base;
            const float angle=n*(3.14159265f/1800);
            float p[]{1.12f+.28f*scale*std::cos(angle),0,.28f*scale*std::sin(angle)};
            track.record(1200,p,p,true);
            if(another) {
                p[0]+=.28f*scale;
                track.record(1200+another,p,p,true);
            }
            int i=0;
            for(int offset:{4,8,14,20,28,40,100}) {
                float a[3];
                track.position(1200+another+offset,a);
                if(n)worst=std::max(worst,std::hypot(a[0]-prev[i][0],a[2]-prev[i][2]));
                if(offset==100)check(std::hypot(a[0]-p[0],a[2]-p[2])<.00001f,"turn never settled");
                std::copy_n(a,3,prev[i++]);
            }
        }
    }
    std::printf("Neighbouring turn paths, 0.1 degree, maximum separation %.6f m.\n",worst);
    check(worst<.002f,"tiny angle change moved the observer");
}
void heldSeat() {
    vr::SeatPose seat;
    vr::TrackedView v{};
    v.desk=1.2f;v.valid=true;v.sourceTick=1050;v.position[0]=15;
    v.arm.valid=true;v.hasFeet=true;v.arm.reach=11;
    seat.sample(true,5,2,1020,v);
    seat.sample(true,5,2,1040,{});
    check(seat.desk==1.2f && seat.arm.valid && seat.arm.reach==11 && seat.position[0]==15,
          "stale transfer rewound the displayed orbit");
    auto compare=[&](bool active,uint64_t world,unsigned mode,uint64_t tick){
        auto copy=seat;
        copy.sample(active,world,mode,tick,{});
        check(!std::isfinite(copy.desk) && !copy.arm.valid,"seat crossed a discontinuity");
    };
    compare(false,5,2,1040);compare(true,6,2,1040);
    compare(true,5,0,1040);compare(true,5,2,1051);
    v.desk=.2f;v.sourceTick=1030;seat.sample(true,5,2,1010,v);
    check(seat.desk==1.2f,"regressing late sample changed heading");
}
void run() {
    heldSeat();segmentBounds();cuts();reversals();turnContinuity();
    for(auto hz:{30u,48u,60u,80u,120u}) {
        Stats s;
        for(unsigned pattern:{0u,1u,2u})for(int phase=0;phase<40;phase+=3)
            for(float speed:{2.4f,4.56f,7.f})for(int direction:{-1,1})
                strafe(s,hz,phase,pattern,speed,direction);
        s.report(hz);
        check(!s.delays && s.pauses*100<s.pairs && s.peak<2.4f,"stops or bursts inside steady travel");
        check(Stats::q(s.errors)<1.65f && Stats::q(s.changes)<1.8f,"irregular speed while strafing");
        check(Stats::q(s.age)<93 && s.tail<108,"travel or stopping delay");
    }
}
}
int main() {
    try {run();return 0;}
    catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
}
