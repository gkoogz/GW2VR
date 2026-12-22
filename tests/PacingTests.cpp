#include "Pacing.h"
#include "ImportWindow.h"
#include "StereoPacing.h"
#include "OrbitCapture.h"
#include <iostream>
namespace {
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
            if(r.held200!=3 || r.maxHold!=500 || r.launched!=1 || r.maxLaunch!=2.5f)return false;
        } else if(i==100) {
            return r.held100==46 && !r.held200 && r.maxHold==600 && !r.launched &&
                   r.poseChanges==47 && r.poseIntervals==50;
        } else return false;
    }
    return false;
}
}
int main() {
    if(!importTiming())return 31;
    if(!cadence())return 32;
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
