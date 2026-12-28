#pragma once
#include "CameraDrive.h"
#include "HeadResponse.h"

namespace vr {
// Native left drag stays in the game. Keep the seated player's heading
// independent of the headset, even while both turn in opposite directions.
// Only the source camera needs feedback, latency compensation and extra X/Y.
class LeftTurn {
    CameraDrive camera{};
    FreeLookCheck facing{};
    unsigned gesture{};
    double scale{},speed{},seconds{},origin{},count{},travel{};
    float previous{},yawDegrees{};
    bool blocked{};

    // When the first action is a plain drag with a level, stationary
    // headset, leave it completely native. We can estimate the user's
    // sensitivity from that single, unassisted stroke before sharing it.
    double estimate(double yaw,double known,double fallback) const noexcept {
        if(known>0 && CameraDrive::sane(known)) return -known;
        if(std::abs(count)>=48 && std::abs(count)>=.75*travel) {
            const double measured=CameraDrive::wrap(yaw-origin)/count;
            if(measured<0 && CameraDrive::sane(measured)) return measured;
        }
        return -fallback;
    }
public:
    struct Input {
        unsigned press;
        int x;
        uint64_t now;
        uint32_t tick;
        double seconds;
        float body,yaw,pitch,desk;
        float calibratedX,fallbackX,vertical;
        unsigned age;
        bool fresh;
    };
    struct Step {
        float desk{};
        int dx{},dy{};
        bool steering{},coupled{};
    };
    const FreeLookCheck& check() const noexcept {return facing;}
    void interrupted() noexcept {camera.ready=false;speed=seconds=0;}
    Step sample(const Input& in,const HeadPoseSample& h,SceneClock::Sample packet,
                StereoFraming::Offset offset) noexcept {
        if(!in.press || !std::isfinite(in.desk)) return {};
        if(gesture!=in.press) {
            *this={};
            gesture=in.press;origin=previous=in.yaw;
            facing.begin(in.body);
        }
        if(blocked) return {};
        const bool tracked=in.fresh && h.valid && in.now>=h.stamp && in.now-h.stamp<=85;
        if(!scale) {
            if(!tracked) return {};
            if(!in.calibratedX && std::abs(h.yaw)<.012 && std::abs(h.pitch-in.pitch)<.035) {
                count+=in.x;
                travel+=std::abs(double(in.x));
                return {};
            }
            scale=estimate(in.yaw,in.calibratedX,in.fallbackX);
            if(!CameraDrive::sane(scale)) {scale=0;return {};}
        }
        // Freeze mouse sensitivity throughout this gesture. Neither late
        // camera feedback nor a head movement can alter the desk angle.
        Step result{float(scale*in.x),0,0,true};
        if(!tracked) {
            interrupted();
            return result;
        }
        if(!camera.ready) {
            if(!camera.start(in.desk,in.yaw,in.pitch,scale,in.vertical,in.now,h)) return result;
            camera.filtered=true;
            previous=in.yaw;
            yawDegrees=0;
            facing.begin(in.body);
        }
        yawDegrees+=float(CameraDrive::wrap(in.yaw-previous)/CameraDrive::rad);
        previous=in.yaw;
        if(facing.coupled(in.now,yawDegrees,in.body)) {
            blocked=true;
            return {0,0,0,false,true};
        }
        const double dt=in.seconds-seconds;
        seconds=in.seconds;
        speed=dt>.002 && dt<.085 ? std::clamp((speed*.025+result.desk)/(.025+dt),-3.2,3.2):0.;
        camera.origin=in.desk;
        const auto adjust=camera.update(h,in.now,in.tick,in.yaw,in.pitch,in.desk,in.age,speed,
                                        in.seconds,packet,offset);
        if(adjust.failure) {
            interrupted();
            return result;
        }
        // The same native movement already reaches the game. Include it
        // in the expected response once, never send those counts a second time.
        camera.x.recent[0]+=camera.x.gain*in.x;
        camera.x.pending+=camera.x.gain*in.x;
        if(adjust.dx) facing.sentYaw(in.now,yawDegrees);
        result.dx=adjust.dx;result.dy=adjust.dy;
        return result;
    }
};
}
