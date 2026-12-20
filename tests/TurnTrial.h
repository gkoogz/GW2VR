#pragma once
#include "CameraRelay.h"
#include <sstream>
#include <vector>
namespace vr {
// Attended FASTWALK diagnostic only. GW2's Turn Left rotates the character
// too. Never use this for locomotion or for the real headset product.
struct TurnTrial {
    struct Row {unsigned ms;float head,camera,body,requested;bool down;};
    std::vector<Row> samples;
    bool active{},pressed{};
    ULONGLONG since{},fresh{},lastMove{},pressedAt{};
    CameraReading initial{},last{};
    uint64_t epoch{},sequence{};
    float predictedYaw{};
    float observed{},body{},total{},lastXr{};
    CameraAim predict;
    const char* state="Disabled";
    static constexpr float rad=0.01745329252f,deg=57.295779513f;
    bool available(AddonAPI_t* a) const {
        return a->GameBinds_IsBound && a->GameBinds_Press && a->GameBinds_Release &&
               a->GameBinds_IsBound(GB_MoveTurnLeft);
    }
    void release(AddonAPI_t* a) {
        if(pressed) a->GameBinds_Release(GB_MoveTurnLeft);
        pressed=false;
    }
    void stop(AddonAPI_t* a,const char* why) {
        release(a);
        if(active) {headSample.enable(false);active=false;state=why;}
    }
    void begin(AddonAPI_t* a,ULONGLONG now) {
        if(!available(a) || !initial.read(a)) {state="Turn unavailable";return;}
        samples.reserve(820);
        last=initial;
        active=true;state="Awaiting head";
        since=fresh=lastMove=now;
        headSample.enable(true);
    }
    void tick(AddonAPI_t* a,ULONGLONG now,bool safe,ULONGLONG viewTime) {
        if(!active) return;
        const auto elapsed=now-since;
        if(elapsed>=9900) return stop(a,"Complete");
        if(!viewTime) return stop(a,"No observer anchor");
        CameraReading r;
        if(!safe || !r.read(a) || now-fresh>180 || !available(a)) return stop(a,"Guard");
        if(last.tick==r.tick) return;
        fresh=now;
        const float cameraStep=CameraReading::delta(r.yaw,last.yaw);
        observed+=cameraStep;body+=CameraReading::delta(r.body,last.body);
        last=r;
        if(std::abs(cameraStep)>.54f || observed<-.10f || observed>4.10f*3.14159265f ||
           std::abs(observed-body)>.60f) return stop(a,"Unexpected facing");
        if(std::abs(cameraStep)>.0005f) lastMove=now;
        if(pressed && now-std::max(pressedAt,lastMove)>230) return stop(a,"No key response");
        const auto h=headSample.read();
        const auto readAt=GetTickCount64();
        if(!h.valid || readAt<h.stamp || readAt-h.stamp>100 || (epoch && epoch!=h.epoch)) {
            if(epoch || elapsed>220) return stop(a,"Tracking lost");
            return;
        }
        if(!epoch) {epoch=h.epoch;state="Following";}
        total+=CameraReading::delta(h.yaw,lastXr);lastXr=h.yaw;
        const double age=(viewTime && readAt>=viewTime)?std::min(.08,(readAt-viewTime)*.001):.065;
        if(h.sequence!=sequence) {
            const auto target=predict.target(h.orientation,h.displayTimeNs*1e-9,observed,r.pitch,age,true);
            if(!target.valid) return stop(a,"Invalid head");
            predictedYaw=float(target.yaw);sequence=h.sequence;
        }
        // Two positive-yaw sweeps, each ending in a dwell. Do not issue
        // a third turn through a wrap or try to recover a lost turn.
        const float end=elapsed<5000 ? 360*rad : 720*rad;
        const float wanted=std::clamp(total+CameraReading::delta(predictedYaw,h.yaw),0.f,end);
        const float gap=wanted-observed;
        if(gap>65*rad || gap< -35*rad) return stop(a,"Lost angle");
        if(!pressed && gap>3.2f*rad) {
            a->GameBinds_Press(GB_MoveTurnLeft);
            pressed=true;pressedAt=now;
        } else if(pressed && gap<1.3f*rad) release(a);
        samples.push_back({unsigned(elapsed),total*deg,observed*deg,body*deg,wanted*deg,pressed});
    }
    std::string report() const {
        std::ostringstream out;
        out<<"\nStationary turn | "<<state<<" | samples "<<samples.size()<<" | head "<<total*deg
           <<" | game "<<observed*deg<<" | body "<<body*deg;
        for(auto& s:samples)
            out<<"\nTurn sample "<<s.ms<<' '<<s.head<<' '<<s.camera<<' '<<s.body<<' '<<s.requested<<' '<<s.down;
        return out.str();
    }
};
}
