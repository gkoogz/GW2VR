#pragma once
#include "DeskTurn.h"
#include "WheelZoom.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace vr {
// CPU-only source poses, independent of the texture and mesh queues.
// The depth texture must keep its ORIGINAL lens and camera. Change only
// the observer around it. Never apply filtering to an input pixel.
struct TrackedView {
    float position[3]{};
    float desk=DeskTurn::unset;
    float x=-1,y=-1;
    bool valid{};
    float feet[3]{};
    bool hasFeet{};
    uint64_t sourceTick{};
    // GW2 supplies the zoom, vertical pivot and shoulder displacement.
    // Preserve those lengths across a turn instead of interpolating a
    // chord between two out-of-date world positions.
    OrbitSample arm{};
};

class CameraTrack {
    struct Key {
        double time{};
        TrackedView view;
    };
    Key previous_{},current_{};
    uint64_t generation_{};
    double interval_{};
    // Only the desk angle is reconstructed here. The HMD is always
    // located directly for the current XR display time. A linear ramp
    // stopped between packets and changed speed abruptly on every step.
    // Keep the velocity we already showed, ramp over one game interval,
    // then brake to the known target if a new packet never comes.
    struct Pan {
        float start{},distance{},initial{},peak{},rise{},brake{};
        float velocity{},lead{},silence{};
        struct Sample {float angle,speed;};
        Sample at(float t) const noexcept {
            auto value=segment(t);
            const float hold=std::min(45.f,2.1f*rise);
            if(lead && t>hold) {
                const float u=std::min((t-hold)/50.f,1.f);
                value.angle-=lead*u*u*(3.f-2.f*u);
                value.speed-=lead*6.f*u*(1.f-u)/50.f;
            }
            return value;
        }
        Sample segment(float t) const noexcept {
            if(t>=rise+brake) return {start+distance,0};
            if(t<rise) {
                const auto speed=initial+(peak-initial)*t/rise;
                return {start+.5f*t*(initial+speed),speed};
            }
            const float left=rise+brake-t;
            const float speed=peak*left/brake;
            return {start+distance-.5f*left*speed,speed};
        }
        void begin(float from,float to,double dt,double period,bool warm,float delta,bool steering) noexcept {
            float speed=warm?at(float(dt)).speed:0;
            start=from;
            distance=std::remainder(to-from,6.28318530718f);
            rise=float(period);
            lead=0;
            if(!steering || !warm) velocity=silence=0;
            if(!warm) {
                // No earlier velocity exists on the first segment.
                initial=peak=distance/rise;
                brake=0;
                return;
            }
            // Both captured drags use the same desk trajectory. Clear
            // the velocity estimate on reversal and never extrapolate
            // headset rotation. The lead returns to zero on a lost packet.
            constexpr float brakeRatio=1.6f;
            if(steering) {
                constexpr float degree=.01745329252f;
                const auto rate=delta/float(dt);
                if(rate*velocity<0)velocity=0;
                silence=delta!=0 ? 0.f : silence+float(dt);
                velocity+=float(dt/(dt+26.))*(rate-velocity);
                velocity=std::clamp(velocity,-0.24f*degree,0.24f*degree);
                rise=std::clamp(rise*1.3f,12.f,37.f);
                // A single mouse count should move the next eye image
                // even at low frame rates. Limit the faster start to
                // short strokes from rest. Longer turns keep their ramp.
                if(!speed && delta!=0) {
                    const float initialTime=std::abs(delta)*16.f/degree;
                    rise=std::min(rise,std::max(4.f,initialTime));
                }
                // At uniform speed the ramp covers rise + brake/2.
                // Keep 7 ms of that interval in reserve for a correction
                // and never forecast further than a game movement tick.
                const float horizon=std::min(40.f,rise*(1.f+.5f*brakeRatio)-7.f);
                if(silence<30.f)lead=std::clamp(velocity*horizon,-5.3f*degree,5.3f*degree);
                distance+=lead;
            }
            if(speed*distance<=0) speed=0;
            if(!steering)rise=std::max(10.f,rise);
            brake=rise*(steering?brakeRatio:.75f);
            // Give the first packet and counter-steers immediate weight.
            // With constant speed this is just uniform travel. The two
            // trapezoid areas must sum to exactly the observed turn.
            const float rate=distance/(rise+.5f*brake);
            float blend=.4f*speed+.6f*rate;
            if(steering) {
                const float first=rise<12.f ? distance/rise:rate;
                blend=speed ? .92f*speed+.08f*rate : first;
            }
            initial=std::copysign(std::min(std::abs(blend),2*std::abs(distance)/rise),distance);
            peak=(2*distance-initial*rise)/(rise+brake);
        }
    } pan_;
    struct Foot {
        double time{};
        float p[3]{};
    };
    // MumbleLink can repeat a position across renders. The interval
    // between distinct samples describes walking better than Present.
    Foot from_{},to_{};
    double footInterval_{};
    bool footsteps_{};
    static float distance(const float* a,const float* b) noexcept {
        return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    }
    void positionAt(double ms,float* p) const noexcept {
        const float t=footInterval_>0 ? float(std::clamp(1.-(ms-to_.time)/footInterval_,0.,1.)) : 0.f;
        for(int k=0;k<3;++k) p[k]=to_.p[k]+t*(from_.p[k]-to_.p[k]);
    }
    void footsteps(double ms,const float* p,const float* feet,bool continuous) noexcept {
        if(!feet || !(distance(feet,p)<=42.f)) {
            footsteps_=false;
            footInterval_=0;
            return;
        }
        const auto dt=ms-to_.time;
        const bool join=continuous && footsteps_ && dt>0 && dt<=70;
        const auto step=distance(feet,to_.p);
        if(join && !step) return;
        if(join && step<=.28+.04*dt) {
            positionAt(ms,from_.p);
            footInterval_=std::min(42.,footInterval_ ? footInterval_+.2*(dt-footInterval_) : dt);
        } else footInterval_=0;
        to_={ms,{feet[0],feet[1],feet[2]}};
        footsteps_=true;
    }
public:
    static double now() {
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void record(uint64_t generation,double ms,const float* p,float desk,float x,float y,
                const float* feet=nullptr,uint64_t tick=0,const float* front=nullptr,bool mousePan=false) noexcept {
        if(!generation || !p || !std::isfinite(ms) || !std::isfinite(p[0]) ||
           !std::isfinite(p[1]) || !std::isfinite(p[2])) { *this={};return; }
        const auto& old=current_.view;
        const double dt=ms-current_.time;
        const auto arm=front && feet ? OrbitSample::read(p,front,feet) : OrbitSample{};
        // A long boom can move several metres between two samples of
        // the same turn. A continuous pivot and arm distinguish it from
        // a cut. Never join an avatar teleport even if the camera held.
        const bool pivot=arm.valid && old.arm.valid && footsteps_;
        const bool nearby=distance(p,old.position)<6.f;
        const bool joined=pivot ? distance(feet,to_.p)<6.f && (nearby ||
            std::hypot(arm.reach-old.arm.reach,arm.rise-old.arm.rise,arm.side-old.arm.side)<.5f) : nearby;
        const bool adjacent=generation_==generation && dt>0 && dt<=65 &&
            std::isfinite(old.desk) && std::isfinite(desk) &&
            std::abs(std::remainder(desk-old.desk,6.28318530718f))<.55f && joined;
        // A packet can arrive early, while the displayed view is still
        // travelling. Begin at the point already reached, without a jump
        // to the previous packet or a visible correction on arrival.
        const bool warm=previous_.view.valid;
        previous_=adjacent ? Key{current_.time,at(generation,ms)} : Key{};
        interval_=adjacent ? (interval_?interval_+.12*(dt-interval_):dt) : 0;
        if(adjacent) pan_.begin(previous_.view.desk,desk,dt,std::min(interval_,34.),warm,
                                std::remainder(desk-old.desk,6.28318530718f),mousePan);
        else pan_={};
        footsteps(ms,p,feet,adjacent);
        current_={ms,{{p[0],p[1],p[2]},desk,x,y,true}};
        current_.view.sourceTick=tick;
        if(footsteps_) current_.view.arm=arm;
        generation_=generation;
    }
    TrackedView at(uint64_t generation,double ms) const noexcept {
        const auto age=ms-current_.time;
        if(generation!=generation_ || !(age>=0 && age<=100) || !current_.view.valid) return {};
        auto view=current_.view;
        if(previous_.view.valid) {
            // One source interval of interpolation fills the gaps between
            // game frames with a coherent position and yaw. No extrapolation
            // across stalls, teleports, map loads, or changes of reference.
            const auto& v=previous_.view;
            const auto t=float(std::max(1.-age/std::min(interval_,34.),0.));
            for(int k=0;k<3;++k) view.position[k]+=t*(v.position[k]-view.position[k]);
            if(view.arm.valid && v.arm.valid) {
                view.arm.reach+=t*(v.arm.reach-view.arm.reach);
                view.arm.rise+=t*(v.arm.rise-view.arm.rise);
                view.arm.side+=t*(v.arm.side-view.arm.side);
            }
            view.desk=std::remainder(pan_.at(float(age)).angle,6.28318530718f);
        }
        if(footsteps_) {positionAt(ms,view.feet);view.hasFeet=true;}
        return view;
    }
};
} // namespace vr
