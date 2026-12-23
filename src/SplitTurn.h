#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// Only physical mouse X supplies turn intent. There is deliberately no
// headset or camera angle in this interface. The game controls WASD and
// the character's actual angular speed. Desk yaw follows the portion of
// that measured body motion that belongs to a requested turn.
struct SplitTurn {
    static constexpr float rad=.017453292519943295f;
    static float strokeAngle(int x,float degreesPerCount) noexcept {
        return -float(x)*std::clamp(degreesPerCount,.02f,.50f)*rad;
    }
    struct Step { int direction{}; float desk{}; bool following{}; float rate{}; float stroke{}; };
    // Movement can arrive after key-up, or across a long render frame.
    // Keep measured travel separate from the state that can request a key.
    // The two directions may both have a response pending after a reversal.
    struct Travel {
        static constexpr uint64_t limit=265;
        float previous{};
        uint64_t last{},released[2]{};
        unsigned frames[2]{};
        void release(uint64_t now,int key) noexcept {
            if(key) {released[key>0]=now;frames[key>0]=0;}
        }
        float sample(uint64_t now,float body,int held) noexcept {
            const auto gap=now-last;
            const float change=std::remainder(body-previous,6.28318530718f);
            const bool fresh=last && now>=last && gap<=limit;
            if(!fresh) *this={};
            previous=body;
            last=now;
            if(!fresh) return 0;
            const int side=change>0;
            const auto age=now-released[side];
            const bool due=released[side] && (age<=85 ||
                (frames[side]<2 && age<=125+gap));
            for(auto& n:frames) if(n<2) ++n;
            // Allow more than two movement ticks only when a long frame
            // could actually contain them. Reject unrelated facing changes.
            const float bound=std::clamp(.15f*float(gap)+5.f,12.f,36.f);
            if(change*held>0 && std::abs(change)<std::max(22.f,bound)*rad) return change;
            return due && std::abs(change)<=bound*rad ? change:0.f;
        }
    } travel;
    float remaining{};
    double stamp{},pressed{};
    uint64_t motionAt{},responseAt{};
    int down{},intent{},clippedTail{};
    float quantum{};
    float reportedTail{},sincePress{};
    int waitingFor{};
    // A forecast for the source camera only. Keyboard turns are pulses,
    // so use the physical stroke velocity while the game confirms travel.
    float strokeRate{};
    uint64_t acknowledged{};
    uint64_t failedAt{};
    int denied{};
    float reversal{};
    bool failed{},limited{};

    Step update(uint64_t now,float body,bool grip,int x,float degreesPerCount,double seconds=0) noexcept {
        if(!std::isfinite(body) || !std::isfinite(degreesPerCount) || !(degreesPerCount>0)) {
            *this={};return {};
        }
        const auto then=travel.last;
        const float desk=travel.sample(now,body,down);
        if(!then || now<then || now-then>125) {
            auto measured=travel;
            if(then && now>=then && now-then<=Travel::limit) measured.release(now,down);
            *this={};
            travel=measured;
        }
        if(!(seconds>0)) seconds=.001*now;
        const float dt=stamp && seconds>stamp && seconds-stamp<.125 ? float(seconds-stamp) : 0;
        stamp=seconds;
        const bool attributed=desk!=0;
        if(attributed && desk*waitingFor>.05f*rad) waitingFor=0;
        if(attributed && desk*down>.05f*rad) responseAt=now;
        if(attributed && std::abs(desk)>.15f*rad) {
            if(down*desk>0) sincePress+=std::abs(desk);
            const float tick=std::min(std::abs(desk),6.f*rad);
            // Quantify only turns that arrived after key-up.
            if(desk*down<=0) reportedTail+=.35f*(tick-reportedTail);
            quantum=quantum ? quantum+.20f*(tick-quantum) : tick;
        }
        // One keyboard tick is usually larger than one mouse sample.
        // Remember overtravel against the next request in that direction.
        // A negative balance can never press the opposite key.
        if(intent && desk && desk*clippedTail<=0) {
            remaining=std::clamp(remaining-desk,-15.f*rad,15.f*rad);
            clippedTail=0;
        }
        if(!grip) {remaining=0;intent=waitingFor=0;failed=false;}
        if((down || waitingFor) && grip && now-responseAt>200) {
            failed=true;failedAt=now;denied=down ? down : waitingFor;reversal=0;
            waitingFor=0;
        }
        // New mouse counts on a slow frame are still part of this stroke.
        // Without counts a held turn retains the shorter stop deadline.
        if(!motionAt || now-motionAt>(down && !x ? 88u:140u)) {remaining=0;intent=waitingFor=0;}
        // A blocked character must stop turning. Demand fresh physical
        // motion plus a pause, deliberate reversal, or proof the previous
        // turn completed late in that direction. Never replay a backlog.
        const float amount=strokeAngle(x,degreesPerCount);
        if(failed && grip && x) {
            reversal=amount*denied<0 ? reversal+std::abs(amount) : 0.f;
            const bool late=now-failedAt<=125 && desk*denied>.05f*rad && amount*denied>0;
            if(!down && (late || (motionAt && now-motionAt>=160) ||
                         (now-failedAt>=80 && reversal>=1.25f*rad))) failed=false;
            remaining=0;intent=0;motionAt=now;
        }
        if(!intent || failed) {strokeRate=0;acknowledged=0;limited=false;clippedTail=0;}
        if(desk*intent>.05f*rad) acknowledged=now;
        if(grip && x && !failed) {
            if(amount*intent<0) {
                // If the mouse outran the maximum turn rate we already
                // discarded part of the stroke. Do not spend its clipped
                // balance fighting the next deliberate counter-stroke.
                clippedTail=limited && remaining*intent>0 ? intent : 0;
                if(clippedTail) remaining=0;
                strokeRate=0;acknowledged=0;limited=false;
            }
            intent=amount>0?1:-1;
            // A flick cannot leave a long queue of key turns.
            if((remaining+amount)*intent>15.f*rad) limited=true;
            remaining=std::clamp(remaining+amount,-15.f*rad,15.f*rad);
            motionAt=now;
        }
        const float half=quantum ? std::clamp(.5f*quantum,.35f*rad,2.5f*rad) : 1.25f*rad;
        const float threshold=acknowledged ? half : std::min(.85f*rad,half);
        // A small correction needs at most one game turn step. Leave
        // time for a 40 ms poll plus a coarse clock tick, then release
        // instead of stacking more travel while its feedback is in flight.
        // Never issue a key press off an old balance without a new delta.
        const bool outstanding=waitingFor && waitingFor==intent && seconds-pressed>=.040-1e-6;
        const float due=outstanding ? (quantum ? quantum : 4.8f*rad) :
            (acknowledged && down*intent>0 && !waitingFor && dt>0 ?
               reportedTail*std::clamp((dt-.012f)/.026f,0.f,1.f) : 0.f);
        const float tick=quantum?quantum:4.8f*rad;
        const float inFlight=down==intent && down && seconds>pressed ?
            std::clamp(std::floor(float((seconds-pressed+1e-6)/.040))*tick-sincePress,0.f,2*tick) : 0.f;
        const float reserved=seconds-pressed<.040-1e-6?due:std::max(due,inFlight);
        const int requested=grip && !failed && (down || x) && remaining*intent>threshold+reserved ? intent : 0;
        if(requested!=down) {
            travel.release(now,down);
            down=requested;
            if(down) {pressed=seconds;sincePress=0;}
            if(down && down!=waitingFor) {waitingFor=down;responseAt=now;}
        }
        if(dt>0 && grip && !failed) {
            const float lag=std::abs(amount)<.5f*std::abs(strokeRate)*dt ? .012f : .035f;
            strokeRate=std::clamp((strokeRate*lag+amount)/(lag+dt),-3.2f,3.2f);
        }
        const bool live=grip && !failed && acknowledged && now-acknowledged<70 && now-motionAt<48;
        const auto releasedAt=std::max(travel.released[0],travel.released[1]);
        return {down,desk,down!=0 || (releasedAt && now-releasedAt<=65),live?strokeRate:0.f,grip && !failed ? amount:0.f};
    }
};

// A preceding left orbit can leave the desk and body facing different
// directions. Close that initial offset once on a new, deliberate grip.
// Only the view moves. Never turn the avatar to "correct" a strafe, copy
// the user's head yaw, or chase later animation or movement changes.
struct GripAlignment {
    float left{},from{},rate{};
    double last{},elapsed{};
    void start(double seconds,float body,float desk) noexcept {
        *this={};
        last=seconds;
        left=std::isfinite(desk) ? std::remainder(body-desk,6.28318530718f) : 0.f;
        if(std::abs(left)<.35f*SplitTurn::rad) left=0;
        elapsed=-.100;
    }
    // The mouse owns the entire pan. Even same-direction correction
    // would change its sensitivity every time GW2 pulses a turn key.
    // Return only on a quiet right hold, with a smooth velocity ramp at
    // both ends. Use the frame clock so coarse input ticks cannot jerk it.
    float advance(double seconds,bool quiet) noexcept {
        rate=0;
        if(!left || !std::isfinite(seconds)) return 0;
        const double dt=seconds-last;
        last=seconds;
        if(!quiet || dt<0 || dt>.085) {elapsed=-.115;from=0;return 0;}
        elapsed+=dt;
        if(dt<=0 || elapsed<=0) return 0;
        if(!from) from=left;
        constexpr float speed=94.f*SplitTurn::rad,ramp=.135f;
        const float length=std::abs(from);
        const float rise=std::min(ramp,std::sqrt(length*ramp/speed));
        const float top=rise*(speed/ramp);
        const float end=rise+length/top;
        const float t=std::min(float(elapsed),end);
        const float remaining=t<rise ? length-.5f*top*t*t/rise :
            (t<end-rise ? top*(end-t-.5f*rise) : .5f*top*(end-t)*(end-t)/rise);
        const float next=std::copysign(std::clamp(remaining,0.f,std::abs(left)),left);
        const float delta=left-next;
        left=next;
        rate=std::copysign(top*std::min({1.f,t/rise,(end-t)/rise}),from);
        return delta;
    }
};

// Aggregate one grip, keeping coordinates only until the next sample.
// The path is resolved along the avatar's initial right/forward axes.
// Report the excursion too, so a turn that returns to zero stays visible.
struct GripTrace {
    float start{},lastX{},lastZ{};
    float firstLook{},firstCone{},headChange{},cameraChange{},maxLateral{};
    float lateral{},forward{},maxForward{},bodySpan{},gazeSpan{},cameraSpan{},sumError{},peakError{};
    unsigned count{},turnSamples{};
    float bodyError{},lastBodyError{},peakScene{},leastCentre{1.f};
    unsigned measured{},below95{},oldest{};
    void view(float angle,float centre,unsigned ageMs) noexcept {
        if(!(angle>=0.f && angle<=3.141593f && centre>=0.f && centre<=1.f)) return;
        peakScene=std::max(peakScene,angle);
        leastCentre=std::min(leastCentre,centre);
        oldest=std::max(oldest,ageMs);
        below95+=centre<.95f;
        ++measured;
    }
    void put(float x,float z,float body,float gaze,float camera,float desk,bool steering) noexcept {
        if(!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(body) ||
           !std::isfinite(gaze) || !std::isfinite(camera) || !std::isfinite(desk)) return;
        if(!count) {start=body;lastX=x;lastZ=z;firstLook=gaze;firstCone=camera-desk;}
        auto wrap=[](float v){return std::abs(std::remainder(v,6.28318530718f));};
        const float dx=x-lastX,dz=z-lastZ;
        if(dx*dx+dz*dz<4.f) {
            lateral+=dx*std::cos(start)+dz*std::sin(start);
            forward+=dz*std::cos(start)-dx*std::sin(start);
            maxForward=std::max(maxForward,std::abs(forward));
            maxLateral=std::max(maxLateral,std::abs(lateral));
        }
        lastX=x;lastZ=z;
        bodySpan=std::max(bodySpan,wrap(body-start));
        lastBodyError=wrap(body-desk);
        bodyError=std::max(bodyError,lastBodyError);
        headChange=std::max(headChange,wrap(gaze-firstLook));
        cameraChange=std::max(cameraChange,wrap(camera-desk-firstCone));
        gazeSpan=std::max(gazeSpan,wrap(gaze));
        cameraSpan=std::max(cameraSpan,wrap(camera-desk));
        const auto error=wrap(desk+gaze-camera);
        sumError+=error;peakError=std::max(peakError,error);
        ++count;if(steering) ++turnSamples;
    }
};
} // namespace vr
