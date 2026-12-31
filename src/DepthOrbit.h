#pragma once
#include "HeadSample.h"
#include "PlayMode.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {

// Receipt for a submitted *theater world*. Resubmitting the same picture
// updates when we saw it but never when it was captured. A pending source,
// a flat slide, or a formerly active geometry pair cannot grant input.
struct TheaterPicture {
    uint64_t generation{},captured{},submitted{};
    float centerPitch{};
    bool current(uint64_t now,uint64_t source) const noexcept {
        return std::isfinite(centerPitch) && generation && generation==source && captured && captured<=submitted &&
               submitted<=now && now-submitted<150 && now-captured<=250;
    }
};

// This is evaluated on the XR worker after a successful submission.
// The regular geometry renderer and the fallback projection are also
// stereo. Neither proves that the fixed theater reached both eyes.
struct TheaterSubmission {
    Mode mode{};
    bool seated{},world{},presenting{},foreground{},source{};
    TheaterPicture issue(TheaterPicture pair) const noexcept {
        return mode==Mode::DepthOrbit && seated && world && presenting && foreground && source
            ? pair:TheaterPicture{};
    }
};

// Game-thread decision shared with the queue rehearsal. The normal theater
// hands the raw mouse straight to the game. An orbiting theater must instead
// keep the physical hand separate from a borrowed drag, but still use the
// identical native client pixel. No observer transform, no geometry pick.
struct DepthOrbitRoute {
    bool selected{},live{};
    unsigned age{};
    float centerPitch{};
    // A temporary whole-screen view is a pause. Preserve a running
    // controller's center without arming one or granting input.
    static bool parked(Mode mode,bool geometry,bool running,bool immersive) noexcept {
        return mode==Mode::DepthOrbit && !geometry && running && !immersive;
    }
    static DepthOrbitRoute match(Mode mode,bool geometry,bool immersive,bool world,
                                  TheaterPicture pair,uint64_t now,uint64_t generation,uint64_t lastWorld) noexcept {
        if(mode!=Mode::DepthOrbit || geometry || !immersive)return {};
        const bool ok=world && pair.current(now,generation) && lastWorld && lastWorld<=now && now-lastWorld<150;
        return {true,ok,ok?unsigned(now-pair.captured):0u,ok?pair.centerPitch:0.f};
    }
};

// Keep physical buttons on one route through a single late Present.
// This lease never authorizes motion. Every camera command still needs
// a current stereo receipt, pose, focus, heartbeat and world sample.
struct TheaterHand {
    uint64_t seen{},source{};
    bool use(DepthOrbitRoute route,bool inGame,uint64_t generation,uint64_t now) noexcept {
        if(!route.selected || !inGame || !generation) {*this={};return false;}
        if(route.live){seen=now;source=generation;return true;}
        if(seen && now>=seen && now-seen<300 && source==generation)return true;
        *this={};return false;
    }
};

// A direction inside the game, independent of the position of the screen.
// Only the copy sent to CameraDrive is changed. The view and both eyes
// continue to use the original OpenXR poses, including roll and translation.
struct DepthOrbitLook {
    static constexpr float deg=.017453292519943295f;
    static float turn(float radians) noexcept {return std::remainder(radians,360*deg);}
    struct Response {float angle{},velocity{};};
    static Response response(float angle,float velocity,float gain,float cap) noexcept {
        // Ignore a small resting movement, then ease continuously into
        // half-speed turns. Keep the response bounded past the screen edge.
        constexpr float rest=1.5f*deg,ramp=3.f*deg;
        const float x=std::abs(angle)-rest;
        if(!(x>0))return {};
        const float u=std::min(1.f,x/ramp);
        const float distance=gain*(u*x-.5f*ramp*u*u);
        return {std::copysign(std::min(distance,cap),angle),distance<cap?gain*u*velocity:0.f};
    }
    uint32_t world{};
    uint64_t observed{},coastUntil{};
    float baseYaw{},basePitch{},lastYaw{},lastPitch{},lastBody{};
    // A wall is evidence for one direction of one look. Forget it as
    // soon as the user turns back or the game moves past the limit.
    float edgePitch{};
    int edge{},attempt{};
    void stoppedPitch(float requested,float measured) noexcept {
        if(std::abs(requested-measured)<.5f*deg)return;
        const int direction=requested>measured?1:-1;
        if(attempt==direction && std::abs(measured-edgePitch)<.65f*deg)edge=direction;
        attempt=direction;
        edgePitch=measured;
    }
    bool placed{};
    bool lateralTurn{},bodyTurn{};
    bool turnKey(bool arrow,bool lateral,uint32_t map,float body,uint64_t now) noexcept {
        // A and D may instead be strafe. Seeing either key alone must
        // never disable head tracking. The camera by itself is no proof
        // of intent either. Require physical input AND avatar rotation.
        if(!lateral || !placed || map!=world || now<observed || now-observed>150)lateralTurn=false;
        else {
            const auto step=std::abs(turn(body-lastBody));
            const auto threshold=std::max(.12f,.02f*float(now-observed))*deg;
            if(step>threshold && step<25*deg)lateralTurn=true;
        }
        return arrow || lateralTurn;
    }
    // A press, a wheel tick or a new tracking epoch says nothing about
    // where the player wants forward. Carry only measured native travel
    // into the seat. The interval covering our last command can include
    // queued feedback even if the game missed several camera samples.
    void sent(uint64_t now) noexcept {coastUntil=now+150;}
    void observe(uint32_t map,float yaw,float pitch,uint64_t now,bool owned,bool drag,
                 float body=0,bool key=false) noexcept {
        if(!map || !std::isfinite(yaw) || !std::isfinite(pitch))return;
        if(map!=world || now<observed) {
            *this={};world=map;
        }
        if(!key || drag)bodyTurn=false;
        else if(placed && std::abs(turn(body-lastBody))>.05f*deg)bodyTurn=true;
        if(placed && bodyTurn){
            // One witness for the whole gesture. Switching back to the
            // camera mid-turn counts its delayed response a second time.
            baseYaw=turn(baseYaw+turn(body-lastBody));
            coastUntil=now+150;
        } else if(placed && (drag || (!owned && observed>=coastUntil))){
            baseYaw=turn(baseYaw+turn(yaw-lastYaw));
            basePitch=std::clamp(basePitch+pitch-lastPitch,-83*deg,83*deg);
            if(drag)edge=attempt=0;
        }
        lastYaw=yaw;lastPitch=pitch;lastBody=body;observed=now;
    }
    bool place(HeadPoseSample& h,float centerPitch=0,float sensitivity=100.f) noexcept {
        if(!world || !h.valid || !h.epoch || std::abs(h.yaw)>90*deg || std::abs(h.pitch)>80*deg ||
           !std::isfinite(h.yaw) || !std::isfinite(h.pitch))return false;
        // The XR sample is already relative to the recentered screen.
        // Preserve the current game view on entry or a map change.
        const float scale=std::isfinite(sensitivity)?std::clamp(sensitivity,25.f,200.f)*.01f:1.f;
        const auto x=response(h.yaw,h.yawRate,.55f*scale,36*deg);
        // Use the actual stationary sheet, including height and forward
        // translation. Never derive the neutral point from a moving eye.
        if(!std::isfinite(centerPitch))return false;
        const auto y=response(h.pitch-centerPitch,h.pitchRate,.5f*scale,24*deg);
        if(!placed){
            baseYaw=turn(lastYaw-x.angle);
            basePitch=std::clamp(lastPitch-y.angle,-83*deg,83*deg);
            placed=true;
        }
        h.yaw=x.angle;
        // Limit only the extra tilt we supply. A native view can be much
        // steeper. Do not level it when the player rests or lets go.
        h.pitch=std::clamp(basePitch+y.angle,std::min(-60*deg,basePitch),std::max(55*deg,basePitch));
        if(attempt && (attempt*(h.pitch-edgePitch)<-.35f*deg ||
                       attempt*(lastPitch-edgePitch)>.65f*deg))edge=attempt=0;
        if(edge && edge*(h.pitch-edgePitch)>0)h.pitch=edgePitch;
        h.yawRate=x.velocity;
        h.pitchRate=h.pitch==basePitch+y.angle?y.velocity:0;
        const float c=std::cos(.5f*h.yaw),s=std::sin(.5f*h.yaw);
        const float a=std::cos(.5f*h.pitch),b=std::sin(.5f*h.pitch);
        h.orientation[0]=c*b;h.orientation[1]=s*a;h.orientation[2]=-s*b;h.orientation[3]=c*a;
        return true;
    }
};
} // namespace vr
