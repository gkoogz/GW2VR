#include "Pacing.h"
#include "OrbitCapture.h"
#include <iostream>
int main() {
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
