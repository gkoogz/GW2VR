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
    struct Step { int direction{}; float desk{}; bool following{}; float rate{}; float stroke{}; };
    float previous{},remaining{};
    double stamp{},pressed{};
    uint64_t last{},motionAt{},responseAt{},released[2]{};
    unsigned framesSinceUp[2]{};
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
        if(!last || now<last || now-last>125) {
            *this={};previous=body;
        }
        const float measured=std::remainder(body-previous,6.28318530718f);
        if(!(seconds>0)) seconds=.001*now;
        const float dt=stamp && seconds>stamp && seconds-stamp<.125 ? float(seconds-stamp) : 0;
        stamp=seconds;
        previous=body;
        last=now;
        // A release and a direction change can both precede the final
        // movement tick. Never credit an unrelated turn by the game.
        // Reversals may queue the final tick of *either* direction.
        // Keep separate receipts for two slow frames plus clock rounding.
        // A receipt credits measured motion only, never additional input.
        const auto release=released[measured>0];
        // A single slow presentation can span two 40 ms movement ticks.
        // The game may report both together on the next sampled frame.
        // Only count that tail against a recent key-up in the same direction.
        const bool recent=release && (now-release<=85 ||
            (framesSinceUp[measured>0]<2 && now-release<=125));
        const bool coast=recent && std::abs(measured)<=12*rad;
        for(auto& frames:framesSinceUp) if(frames<2) ++frames;
        const bool attributed=std::abs(measured)<22*rad && (measured*down>0 || coast);
        const float desk=attributed ? measured : 0.f;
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
        if(!motionAt || now-motionAt>(down?88u:140u)) {remaining=0;intent=waitingFor=0;}
        // A blocked character must stop turning. Retry only on a fresh
        // physical stroke after a pause or a clear reversal, never on a timer or
        // from accumulated movement during a failed turn.
        const float amount=-float(x)*std::clamp(degreesPerCount,.02f,.50f)*rad;
        if(failed && grip && x) {
            reversal=amount*denied<0 ? reversal+std::abs(amount) : 0.f;
            if(!down && ((motionAt && now-motionAt>=160) ||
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
            if(down) {released[down>0]=now;framesSinceUp[down>0]=0;}
            down=requested;
            if(down) {pressed=seconds;sincePress=0;}
            if(down && down!=waitingFor) {waitingFor=down;responseAt=now;}
        }
        if(dt>0 && grip && !failed) {
            const float lag=std::abs(amount)<.5f*std::abs(strokeRate)*dt ? .012f : .035f;
            strokeRate=std::clamp((strokeRate*lag+amount)/(lag+dt),-3.2f,3.2f);
        }
        const bool live=grip && !failed && acknowledged && now-acknowledged<70 && now-motionAt<48;
        const auto releasedAt=std::max(released[0],released[1]);
        return {down,desk,down!=0 || (releasedAt && now-releasedAt<=65),live?strokeRate:0.f,grip && !failed ? amount:0.f};
    }
};

// A preceding left orbit can leave the desk and body facing different
// directions. Close that initial offset once on a new, deliberate grip.
// Only the view moves. Never turn the avatar to "correct" a strafe, copy
// the user's head yaw, or chase later animation or movement changes.
struct GripAlignment {
    float left{};
    uint64_t last{};
    void start(uint64_t now,float body,float desk) noexcept {
        last=now;
        left=std::isfinite(desk) ? std::remainder(body-desk,6.28318530718f) : 0.f;
        if(std::abs(left)<.35f*SplitTurn::rad) left=0;
    }
    float advance(uint64_t now,bool captured,const SplitTurn::Step& turn) noexcept {
        if(!last || now<=last || !left) return 0;
        const float seconds=.001f*float(std::min<uint64_t>(40,now-last));
        last=now;
        if(!captured) return 0;
        // Do not fight deliberate counter-steering. Bound the speed even
        // when resuming on the far side of +/-180 degrees.
        if(turn.direction*left<0 || turn.desk*left<0 || turn.rate*left<0) return 0;
        const float limit=seconds*(turn.following?55.f:115.f)*SplitTurn::rad;
        const float amount=std::min(limit,std::abs(left)<.4f*SplitTurn::rad ?
            std::abs(left) : std::abs(left)*(1.f-std::exp(-seconds/.064f)));
        const float delta=std::copysign(amount,left);
        left-=delta;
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
