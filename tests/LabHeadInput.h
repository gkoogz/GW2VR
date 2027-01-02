#pragma once
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
#include "HeadMouse.h"
#include "MumbleUi.h"
#include "SplitTurn.h"
#ifdef GW2VR_EYE_AUDIT
#include "MotionAudit.h"
#endif
#include "DragAxis.h"
#include "OrbitSites.h"
#include "CameraDrive.h"
#include "DepthOrbit.h"
#include "PlayerCamera.h"
#include "PlayMode.h"
#include "LeftTurn.h"
#include "HeadResponse.h"
#include "HeadCalibration.h"
#ifdef GW2VR_TEST_ORBIT_CLOCK
#include "OrbitClock.h"
#endif
#include "ConeOverlap.h"
#include "../src/host/Abi.h"
#include "imgui.h"
#include <dxgi.h>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <cstdio>
#include <cmath>

namespace vr::lab {
// Why the game's window does not own the keyboard and mouse right now.
enum class HeadFocus {Ok,Background,Swapped,TextInput,Escape};
inline const char* focusReason(HeadFocus f) noexcept {
    switch(f) {
    case HeadFocus::Background: return "Guild Wars 2 is in the background.";
    case HeadFocus::Swapped: return "Mouse buttons swapped.";
    case HeadFocus::TextInput: return "Text input.";
    case HeadFocus::Escape: return "Escape held.";
    default: return "Menu has mouse input.";
    }
}
// Compile the platform adapter out of the offline hold test. The shipping
// Lab has no run-time override for platform operations or button state.
#ifndef GW2VR_OFFLINE_HEAD_TEST
struct HeadInputWindows {
    static uint32_t pid() {return GetCurrentProcessId();}
    static uint64_t now() {return GetTickCount64();}
    static double seconds() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    static bool held() {return (GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0 && !axis::ours(VK_LBUTTON);}
    static void permit(bool on) {axis::grip.allow(on && axis::grip.send && axis::messages && axis::target);}
    static bool grip(HWND w) {return axis::grip.confirmed(w);}
    static bool preparingGrip(HWND w) {
        // A reserved button can still be a tap. While moving, give the
        // camera time to hide its cursor before a short hold becomes a
        // drag. No turn key or consumed mouse count until confirmation.
        const auto pressed=axis::grip.since.load();
        return axis::grip.holding(w) && now()>=pressed+64;
    }
    static unsigned gripId() {return axis::grip.starts.load();}
    static uint64_t stroke() {return axis::grip.strokeAt.load();}
    static int motion() {return axis::grip.takeMotion();}
    static bool canTurn(HWND w,unsigned id) {return axis::grip.canTurn(w,id);}
    static void turn(int direction,unsigned id=0) {axis::grip.turn(axis::gameWindow.load(),direction,id);}
    static bool canFinish(HWND w) {return axis::grip.canFinish(w);}
    static void finish(int direction) {axis::grip.finish(axis::gameWindow.load(),direction);}
    static unsigned pointerSequence() {return axis::actions.refreshes.load();}
    static bool keyTap() {return axis::keyTap.holds(now());}
    // Ctrl is down and the camera drag the game already has goes on under it.
    static bool underCtrl(HWND w) {return ImGui::GetIO().KeyCtrl && axis::underCtrl(w);}
    static bool targeting(HWND w=axis::gameWindow.load()) {return axis::settleDue || axis::actions.current(w,now());}
    // A ring that waits for a click is treated as an open menu: no new camera
    // press, and no look at the picture for a place to press either.
    static bool menuOpen() {return axis::popup.blocks(now()) || axis::ringHold.holds(now());}
    static bool idleButtons() {
        if(axis::grip.claimed(axis::gameWindow) || axis::grip.arriving(axis::gameWindow)) return true;
        if(axis::manualRecent() || axis::aiming() || axis::turning()) return false;
        for(int key:{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2})
            if((GetAsyncKeyState(key)&0x8000) && !axis::ours(key)) return false;
        return true;
    }
    static bool keep(HWND w) {return axis::keepLook(w);}
    static bool latched(HWND w) {return axis::heldWindow.load()==w;}
    static void release() {axis::releaseLook();}
    // Settings can accept the real pointer while its own host routes
    // camera motion separately. Other hosts and menus remain exclusive.
    static bool captured() {
        return ImGui::GetIO().WantCaptureMouse && !axis::panelCamera(axis::gameWindow.load());
    }
    static HWND window(AddonAPI_t* host) {
        auto* swap=host ? static_cast<IDXGISwapChain*>(host->SwapChain) : nullptr;
        DXGI_SWAP_CHAIN_DESC d{};
        return swap && SUCCEEDED(swap->GetDesc(&d)) ? d.OutputWindow : nullptr;
    }
    static bool turning() {return axis::turning();}
    static bool turnKey() {return axis::held(VK_LEFT) || axis::held(VK_RIGHT);}
    static bool lateralKey() {return axis::held('A')!=axis::held('D');}
    static void leftConfirm(unsigned stamp,bool steering,bool fresh) {axis::leftOrbit.confirm(stamp,steering,fresh);}
    static unsigned leftRead(HWND w,int& count) {return axis::leftOrbit.read(w,count);}
    static bool leftMove(HWND w,unsigned id,int x,int y) {return axis::relative(w,x,y,id);}
    static bool nativeFreeLook(HWND w) {
        return axis::active(w) && axis::hidden() && axis::held(VK_LBUTTON) &&
            !axis::held(VK_RBUTTON) && !axis::orbitWindow && !axis::grip.owns(w) && axis::manualDrag;
    }
    static bool shiftOnly(HWND w) {
        const auto& io=ImGui::GetIO();
        return focused(w) && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper &&
            (io.KeyShift || axis::held(VK_SHIFT)) && !axis::held(VK_RBUTTON);
    }
    static HeadFocus focusState(HWND window) {
        if(!window || GetForegroundWindow()!=window) return HeadFocus::Background;
        if(GetSystemMetrics(SM_SWAPBUTTON)) return HeadFocus::Swapped;
        if(ImGui::GetIO().WantTextInput) return HeadFocus::TextInput;
        return GetAsyncKeyState(VK_ESCAPE)&0x8000 ? HeadFocus::Escape : HeadFocus::Ok;
    }
    static bool focused(HWND window) {return focusState(window)==HeadFocus::Ok;}
    static bool game(HWND window) {
        const auto& io=ImGui::GetIO();
        return focused(window) && (!io.KeyCtrl || axis::underCtrl(window)) && !io.KeyAlt && !io.KeySuper &&
            (axis::grip.claimed(window) || axis::grip.arriving(window) || (!io.KeyShift &&
             (!(GetAsyncKeyState(VK_RBUTTON)&0x8000) || axis::ours(VK_RBUTTON))));
    }
    static bool hidden() {
        CURSORINFO ci{sizeof(CURSORINFO)};
        return GetCursorInfo(&ci) && ci.flags==0;
    }
    static bool visible() {
        CURSORINFO ci{sizeof(CURSORINFO)};
        return GetCursorInfo(&ci) && ci.flags==CURSOR_SHOWING;
    }
    static bool send(INPUT& move) {return SendInput(1,&move,sizeof(move))==1;}
    static bool ready(HWND w) {return axis::orbitReady(w);}
    static bool owns(HWND w) {return axis::orbitWindow.load()==w;}
    static bool orbit(HWND w,int x,int y,bool begin) {return axis::orbit(w,x,y,begin);}
    static bool repeatMove(HWND w,unsigned id,uint64_t through) {
        return visible() && axis::repeatOrbitMove(w,id,through);
    }
    static void cancel() {axis::endOrbit();}
};
#endif

// Interactive physical-headset input only. Never shares the simulator's
// game bindings, calibration probe, timer or synthetic head route.
template<class Platform>
class HeadInputFor {
#ifdef GW2VR_TEST_ORBIT_CLOCK
    audit::OrbitAttempt observed;
    using End=audit::OrbitClock::End;
#endif
    HeadMouse mapper;
    CameraDrive drive;
    DepthOrbitLook theaterLook{};
    float theaterSensitivity=100.f;
    PlayerCamera playerCamera{};
    DepthDrive depthDrive_=DepthDrive::Separate;
    HeadPoseSample steeringPose(HeadPoseSample h) const noexcept {
        h=playerCamera.look(h);
        return depthDrive_==DepthDrive::Head ? playerCamera.steering(h):h;
    }
    float screenPitch{};
    bool inTheater{};
    StereoFraming::Aim framing{};
    StereoFraming::Sweep sweep{};
    bool sticky{},levelDrag{};
    bool automatic{},needPatch{},clearPatch{},starting{},responding{};
    bool poseOnly{}; // read-only XR samples for the pointer during a steering stop
    // Also recognize independent motion under a physical left drag.
    // This is observation only. No synthetic motion tests a stopped guard.
    struct FreeLookEvidence {
        uint32_t map{},tick{};
        uint64_t stamp{};
        float yaw{},body{};
        unsigned ticks{};
        bool seen(uint64_t now,uint32_t world,uint32_t frame,float camera,float avatar) noexcept {
            if(!stamp || world!=map || now<stamp || now-stamp>100 || uint32_t(frame-tick)>=0x80000000u ||
               std::abs(std::remainder(avatar-body,6.28318530718f))>SplitTurn::rad) {
                *this={world,frame,now,camera,avatar,0};
                return false;
            }
            if(frame==tick) return false;
            tick=frame;stamp=now;
            return ++ticks>=3 && std::abs(std::remainder(camera-yaw,6.28318530718f))>=15.f*SplitTurn::rad;
        }
    } evidence;
    FreeLookRecovery recovery;
    uint64_t retryStroke{},retryAfter{};
    uint64_t earliest{},sentAt{},nextPatch{},requestedAt{},settleUntil{},quietSince{};
    uint64_t ownedAt{}; // the last tick our own press still held the game's camera
    OrbitSites sites;
    struct {unsigned timeouts{},lost{},repeated{},accepted{},foreign{};} captures;
    struct CaptureRequest {
        uint32_t tick{};
        uint64_t epoch{},sequence{};
        int64_t displayTimeNs{};
        unsigned retries{};
        bool repeated{};
        uint64_t elapsed(uint64_t asked,uint64_t now,uint32_t frame,const HeadPoseSample& pose) const noexcept {
            if(!asked || now<asked || frame==tick || pose.epoch!=epoch || pose.sequence<=sequence) return 0;
            // The game can hide the cursor on a second frame with the
            // same Windows tick. Use only a new display time in this
            // tracking epoch. No artificial interval on a duplicate pose.
            if(displayTimeNs>0 && pose.displayTimeNs>displayTimeNs) {
                const auto ns=pose.displayTimeNs-displayTimeNs;
                if(ns>=3000000 && ns<=50000000) return std::min<int64_t>(17,(ns+500000)/1000000);
            }
            return std::min<uint64_t>(17,now-asked);
        }
    } request;
    unsigned manualYields{},resumed{},ctrlHolds{};
    bool wasUnderCtrl{};
    bool manualTurn{},splitEnabled{},bodyTurning{},wasGripping{},waitingTick{};
    unsigned lastPointerSequence{};
    ConeOverlap::Activity activity_{};
    SplitTurn split{};
    unsigned gripId{};
    GripTrace trace{},unsteered{};
    uint32_t traceTick{};
    void finishQuiet(AddonAPI_t* host) {
        if(unsteered.count>=12 && unsteered.headChange>=10.f*SplitTurn::rad &&
           std::max(unsteered.maxLateral,unsteered.maxForward)>.5f && host && host->Log) {
            constexpr float deg=57.2957795f;
            char out[310];
            std::snprintf(out,sizeof out,"Free look during right hold. %u frames without turn input. Head swept %.1f, camera %.1f, body %.2f deg. Peak lateral %.2f m, fore/aft %.2f m. Source error mean %.1f peak %.1f deg.",
                unsteered.count,unsteered.headChange*deg,unsteered.cameraChange*deg,unsteered.bodySpan*deg,
                unsteered.maxLateral,unsteered.maxForward,unsteered.sumError*deg/unsteered.count,unsteered.peakError*deg);
            host->Log(LOGL_INFO,"GW2 VR",out);
        }
        unsteered={};
    }
    void finishTrace(AddonAPI_t* host) {
        finishQuiet(host);
        if(trace.count>=3 && host && host->Log) {
            constexpr float deg=57.2957795f;
            char out[330];
            std::snprintf(out,sizeof out,"Split grip. %u frames, turn active %u. Head %.1f, camera %.1f, body change %.1f deg. Source yaw error mean %.1f peak %.1f deg. Lateral %+.2f m, peak fore/aft %.2f m.",
                trace.count,trace.turnSamples,trace.gazeSpan*deg,trace.cameraSpan*deg,trace.bodySpan*deg,
                trace.sumError*deg/trace.count,trace.peakError*deg,trace.lateral,trace.maxForward);
            host->Log(LOGL_INFO,"GW2 VR",out);
            if(trace.measured) {
                std::snprintf(out,sizeof out,"Right hold alignment. Desk to body peak %.2f end %.2f deg. Scene to eye peak %.1f deg. Central overlap min %.1f%% at 20 m, below 95%% on %u/%u samples. Max capture age %u ms (capped at 250). Character answers a turn after %.0f ms at %.0f deg/s.",
                    trace.bodyError*deg,trace.lastBodyError*deg,trace.peakScene*deg,
                    trace.leastCentre*100,trace.below95,trace.measured,trace.oldest,1000*split.lag,split.speed*deg);
                host->Log(LOGL_INFO,"GW2 VR",out);
            }
        }
        trace={};
    }
    float deskMotion{};
    double rightTravel{}; // unwrapped degrees, solely from a confirmed physical right drag
    bool rightPan_{};
    double strokeAt{},finishBy{};
    // The view may lead the game camera while GW2 hides its cursor. Stay
    // within what the last pictures still cover until it follows.
    static constexpr float unseen=30.f*SplitTurn::rad;
    float ahead_{};
    void moveDesk(float delta) {
        if(delta && std::isfinite(deskAxis)) {
            deskMotion+=delta;
            deskAxis=std::remainder(deskAxis+delta,6.28318530718f);
            if(starting || active) drive.origin=deskAxis;
        }
    }
    void stopSplit() {
        Platform::permit(false);
        Platform::turn(0);
        split.halt();bodyTurning=wasGripping=false;
        rightPan_=false;finishBy=ahead_=0;
    }
    float deskAxis=std::numeric_limits<float>::quiet_NaN();
    unsigned misses{};
    HeadResponse response;
    FreeLookCheck facing;
    HeadCalibration calibration;
    HeadCalibration::Result recommended;
    unsigned samples{};
    double closeSum{},distantSum{};
    bool enabled{},armed{},active{},wasHeld{true},invert{},visibleBefore{};
    float scaleX=.15f,scaleY=.15f;
    static constexpr float dragDegrees=.22f;
    float turnGain=dragDegrees;
    HeadCalibration::Result settledGain{};
    unsigned long long started{},fresh{},lastHeld{};
    uint32_t lastTick{},map{};
    float lastYaw{},lastPitch{},stepYaw{},stepPitch{};
    const char* status="Disabled";
    const char* result="Ready for a left drag.";

    // Keep the reason for a failed input sample observable without storing
    // any identity, world positions, input contents or player information.
    uint32_t sampleMap{},sampleUi{};
    struct Reading {
        bool moving{},mounted{};
        uint32_t tick{},map{},ui{};
        float yaw{},pitch{},body{},x{},z{};
        const char* reason="Waiting for fresh game camera data.";
        bool sample(AddonAPI_t* host,bool automatic=false) {
            if(!host || !host->DataLink_Get) return false;
            auto* nexus=static_cast<const NexusLinkData_t*>(host->DataLink_Get(DL_NEXUS_LINK));
            auto* m=static_cast<const std::byte*>(host->DataLink_Get(DL_MUMBLE_LINK));
            if(!nexus || !nexus->IsGameplay || !m) return false;
            moving=nexus->IsMoving;
            float f[3],b[3];
            uint32_t pid{},after{};
            uint8_t type{},mount{};
            // Mumble direction, tick, context and position for aggregate
            // strafe measurements. Never log identity or coordinates.
            std::memcpy(&tick,m+4,4);
            std::memcpy(&x,m+8,4);std::memcpy(&z,m+16,4);
            std::memcpy(b,m+20,12);
            std::memcpy(f,m+568,12);
            constexpr auto context=1108;
            std::memcpy(&map,m+context+28,4);
            std::memcpy(&type,m+context+32,1);
            std::memcpy(&ui,m+context+48,4);
            std::memcpy(&pid,m+context+80,4);
            std::memcpy(&mount,m+context+84,1);
            std::memcpy(&after,m+4,4);
            // MumbleLink uiState. The competitive flag describes the map,
            // independently of keyboard focus. Gate headset look on the
            // player's live inputs. Keep the separate calibration restricted.
            if(const char* why=MumbleUi::blocked(ui)) {reason=why;return false;}
            if(!automatic && (type!=5 || (ui&MumbleUi::competitive))) {reason="Headset calibration requires a public PvE map.";return false;}
            if(!automatic && (ui&MumbleUi::inCombat)) {reason="Headset calibration paused in combat.";return false;}
            mounted=mount!=0;
            if(!automatic && mount) {reason="Headset calibration paused while mounted.";return false;}
            if(!tick || after!=tick || !map || pid!=Platform::pid() ||
               !(std::abs(std::hypot(f[0],f[1],f[2])-1.f)<.025f) || !(std::hypot(f[0],f[2])>.1f)) return false;
            if(!(std::abs(std::hypot(b[0],b[1],b[2])-1.f)<.025f) || !(std::hypot(b[0],b[2])>.1f)) return false;
            body=-std::atan2(b[0],b[2]);
            yaw=-std::atan2(f[0],f[2]);pitch=std::atan2(f[1],std::hypot(f[0],f[2]));
            return true;
        }
    };
    LeftTurn left;
    bool sharingLeft{};
    template<class Window>
    bool shareLeft(const Reading& r,uint64_t now,unsigned age,SceneClock::Sample packet,Window window) {
        if(!levelDrag || !armed || recovery.stopped() || recovery.quiet(now) || map!=r.map ||
           uint32_t(r.tick-lastTick)>=0x80000000u || !Platform::nativeFreeLook(window)) return false;
        int raw=0;
        const auto press=Platform::leftRead(window,raw);
        if(!press) return false;
        const auto h=steeringPose(headSample.camera());
        const bool current=h.valid && now>=h.stamp && now-h.stamp<=85 && now>=fresh && now-fresh<=125;
        const auto offset=current ? sweep.update(framing,h.yaw,h.pitch,h.rateValid?h.yawRate:0.f,h.stamp,h.epoch)
                                  : StereoFraming::Offset{};
        const float sy=settledGain.y>0?settledGain.y:scaleY;
        const auto step=left.sample({press,raw,now,r.tick,Platform::seconds(),r.body,r.yaw,r.pitch,deskAxis,
            settledGain.x*SplitTurn::rad,dragDegrees*SplitTurn::rad,(invert?sy:-sy)*SplitTurn::rad,age,current},
            h,packet,offset);
        if(step.coupled) {
            // The native gesture still belongs to the player. LeftTurn
            // stops sharing it until release, including during a recheck.
            recovery.pause(now,left.check(),r.mounted);
            return false;
        }
        if(!step.steering) return false;
        if(current)recovery.measured(left.check());
        moveDesk(step.desk);
        Platform::leftConfirm(press,true,current);
        if((step.dx || step.dy) && !Platform::leftMove(window,press,step.dx,step.dy))
            left.interrupted();
        return true;
    }
    void endLeft() {
        Platform::leftConfirm(0,false,false);
        left={};
        sharingLeft=false;
    }
    void disengage(const char* why,bool keepPose=false) {
#ifdef GW2VR_TEST_ORBIT_CLOCK
        observed.finish(End::Interrupted);
#endif
        endLeft();
        sites.reset();
        sweep={};
        stopSplit();
        if(armed) result=why;
        if(armed || poseOnly || keepPose) headSample.enable(keepPose);
        poseOnly=keepPose;
        armed=active=false;
        if(sticky) {visibleBefore=false;Platform::release();}
        if(automatic) {
            // A late response to a headset command must not rotate the
            // desk during a feedback retry. Actual mouse input overrides it.
            if(sentAt && !manualTurn) settleUntil=Platform::now()+150;
            Platform::cancel();
            needPatch=clearPatch=starting=responding=false;
            sentAt=requestedAt=quietSince=0;
        }
        mapper.pause();
        status=why;
    }
    // A failed pointer capture is recoverable while the headset is
    // stationary. Recheck a fresh pose, world pixels, camera feedback
    // and focus on every attempt. Confirmed body coupling stays disabled.
    void recoverCamera(const char* why,uint64_t now,bool missed,bool handoff=false) {
#ifdef GW2VR_TEST_ORBIT_CLOCK
        observed.finish(End::Recovered);
#endif
        Platform::turn(0);
        if(missed) misses=std::min(6u,misses+1);
        // A fresh intentional grip needs prompt acquisition even when the
        // previous free cursor did not capture. Bound retries on a truly
        // unresponsive client exactly as before.
        const unsigned backoff=handoff && misses<3 ? 32u :
            wasGripping && misses<4 ? 48u :
            missed ? std::min(2400u,90u<<(misses-1)) : 48u;
        if(sentAt && !manualTurn) settleUntil=now+150;
        Platform::cancel();
        active=starting=responding=clearPatch=needPatch=false;
        quietSince=sentAt=requestedAt=0;
        drive={};calibration={};
        earliest=now+backoff;
        nextPatch=earliest;
        retryStroke=Platform::stroke();
        retryAfter=now+48;
        status=why;
    }
    void measure(const Reading& r,uint64_t now) {
        const auto turn=calibration.yaw+std::remainder(r.yaw-lastYaw,6.28318530718f)*57.2957795f;
        const auto tilt=calibration.pitch+(r.pitch-lastPitch)*57.2957795f;
        stepYaw=turn-calibration.yaw;stepPitch=tilt-calibration.pitch;
        lastYaw=r.yaw;lastPitch=r.pitch;
        calibration.measure(now,turn,tilt,scaleX,scaleY);
    }
public:
    bool on() const {return enabled;}
    bool handsFree() const {return enabled && (sticky || automatic);}
    bool autoAim() const {return enabled && automatic;}
    bool theater() const {return autoAim() && inTheater;}
    bool theaterStopped() const {return theater() && recovery.stopped();}
    void retireGeometry() {
        // A parked scene can expire behind a live theater. Stop every
        // outstanding camera gesture, but keep the theater's own seat.
        if(theater()) disengage("Waiting for the theater world.");
        else stop();
    }
    void heading(float yaw) {deskAxis=yaw;}
    void splitSteering(bool on,float percent=100.f) {
        if(depthDrive_==DepthDrive::Mouse)on=false;
        if(!on && splitEnabled) stopSplit();
        turnGain=dragDegrees*.01f*(std::isfinite(percent)?std::clamp(percent,25.f,200.f):100.f);
        splitEnabled=on;
    }
    bool mousePan() const noexcept {return rightPan_ || sharingLeft;}
    float takeDeskMotion() {const float v=deskMotion;deskMotion=0;return v;}
    OrbitSites& orbitSites() noexcept {return sites;}
    // A skill can return the camera between steering and the readback.
    // Check the target at the probe, and again when the pixels arrive.
    // A blocked press needs neither a GPU read nor a 55 ms retry delay.
    bool needsPatch() const {return automatic && needPatch && !Platform::targeting();}
    // A clear-world decision is a single use result. The caller runs the
    // game/UI checks again immediately, in this same source presentation.
    bool patch(bool clear) {
        const bool requested=needsPatch();
        needPatch=false;
        clearPatch=requested && clear;
        if(requested)nextPatch=Platform::now()+(clearPatch ? 0 : 55);
        return clearPatch;
    }
    bool handlesLeft() const noexcept {return sharingLeft;}
    bool holdsHeading() const {
        // A settling free look can keep moving after head tracking stops.
        // Relative yaw is for native drags. Feeding this residual camera
        // motion back to the desk makes a stationary observer drift.
        return active || (automatic && (starting || bodyTurning ||
            (splitEnabled && !manualTurn) || Platform::now()<settleUntil));
    }
    const char* message() const {return status;}
    HeadCalibration::Result learned() const {return settledGain;}
    const char* lastResult() const {return result;}
    void report(char* text,size_t length) const {
        std::snprintf(text,length,"Cone steering %s. %s Camera yaw %.1f, character yaw %.1f, pitch %.1f deg. Head error %.1f deg, moves %u, samples %u, sensitivity %.3f/%.3f deg per count. Manual yields %u, resumed %u. Map %u, UI 0x%02X. Starts timed out %u, lost %u, retried %u, captured after retry %u, camera still moving at the start left out %u, holds kept under Ctrl %u.",
            active?"tracking":armed?"arming":"idle",status,calibration.yaw,facing.bodyDegrees,calibration.pitch,
            handsFree() && active ? drive.lastError/CameraDrive::rad : -1.,calibration.packets,samples,
            handsFree() && active ? std::abs(drive.x.gain)/CameraDrive::rad : scaleX,
            handsFree() && active ? std::abs(drive.y.gain)/CameraDrive::rad : scaleY,manualYields,resumed,sampleMap,sampleUi,
            captures.timeouts,captures.lost,captures.repeated,captures.accepted,captures.foreign,ctrlHolds);
    }
    void orbitResponse(float percent,PlayerCamera tuning={}) noexcept {theaterSensitivity=percent;playerCamera=tuning;}
    void levelMouse(bool on) {levelDrag=on;}
    float nativePitchGain() const noexcept {
        const float step=settledGain.y>0?settledGain.y:scaleY;
        return invert ? step : -step;
    }
    void frameStereo(StereoFraming::Aim aim) noexcept {framing=aim;}
    bool tracking() const noexcept {return active;}
    ConeOverlap::Activity activity() const noexcept {return activity_;}
    void stop() {
        trace={};unsteered={};deskMotion=0;disengage("Disabled");
        automatic=sticky=enabled=visibleBefore=false;wasHeld=true;
        inTheater=false;theaterLook={};screenPitch=0;depthDrive_=DepthDrive::Separate;
        recommended={};calibration={};samples=0;
    }
    void automaticAim(bool theaterModeOn=false) {
        stop();
        inTheater=theaterModeOn;
        if(inTheater) {
            framing={};
            splitSteering(false);
            levelMouse(false);
        }
        settledGain={};
        captures={};
        automatic=enabled=true;
        status="Automatic cone tracking ready.";
        evidence={};recovery={};rightTravel=0;
        earliest=nextPatch=settleUntil=0;misses=manualYields=resumed=ctrlHolds=0;wasUnderCtrl=false;manualTurn=waitingTick=false;
    }
    void depthCamera(DepthDrive wanted) {
        if(!autoAim() || inTheater || wanted==depthDrive_)return;
        // Retire a virtual grip, its preview, and any borrowed left drag
        // exactly once. Real mouse buttons remain owned by the player.
        automaticAim();
        depthDrive_=wanted;
        if(wanted==DepthDrive::Mouse) {
            splitSteering(false);
            status="Mouse turns the game camera. Head tracking is independent.";
        }
    }
    void theaterTick(AddonAPI_t* host,DepthOrbitRoute route,bool menu) {
        if(!theater())return;
        if(route.live)screenPitch=route.centerPitch;
        // All the usual ownership, camera feedback and clear-start gates
        // still run. Only the source of picture freshness changes.
        const char* pause=menu ? "Menu in use." : !route.live ? "Waiting for the theater world." : nullptr;
        tick(host,pause,{},route.age);
    }
    void follow(AddonAPI_t* host,const char* blocked,ConeOverlap::Reading cone,unsigned age,
                SceneClock::Sample packet={}) {
        const auto window=Platform::window(host);
        const auto now=Platform::now();
        if(window && Platform::owns(window)) ownedAt=now;
        Reading r;
        const bool mouse=!Platform::idleButtons();
        const bool picking=Platform::targeting(window);
        const auto pointerSequence=Platform::pointerSequence();
        const bool handedOff=lastPointerSequence!=pointerSequence;
        lastPointerSequence=pointerSequence;
        const bool shiftWait=!mouse && splitEnabled && window && Platform::shiftOnly(window);
        const bool allowed=clearPatch;
        clearPatch=needPatch=false;
        // A split hold has no game right button. The player steers by
        // mouse X and the existing free-look capture keeps the camera.
        // A native drag or another mouse button still preempts both.
        using Activity=ConeOverlap::Activity;
        bool cameraWaiting=false;
        const char* pause=blocked;
        // A menu or modifier blocks issuing commands. Follow measured
        // native turns while it is open so release cannot undo them.
        const bool observedTheater=inTheater && r.sample(host,true);
        // Late scenes are a result of being in the background. Name the cause.
        const auto focus=Platform::focusState(window);
        if(window && focus==HeadFocus::Background) {
            pause=focusReason(focus);
            activity_=Activity::Inactive;
        } else if(blocked) activity_=Activity::World;
        else if(!window || focus!=HeadFocus::Ok) {
            pause=window?focusReason(focus):"Waiting for game window.";
            activity_=Activity::Inactive;
        } else if(Platform::captured()) {
            pause="Menu has mouse input.";
            activity_=Activity::Panel;
        } else if(!(inTheater?observedTheater:r.sample(host,true))) {
            pause=r.reason;
            activity_=Activity::World;
        } else if(!mouse && !shiftWait && !Platform::game(window)) {
            pause="Modifier key.";
            activity_=Activity::Modifier;
        } else if(!mouse && !shiftWait && !picking && !Platform::ready(window)) {
            // A queued release can briefly own the camera after a cast.
            // Still validate the world, focus and pose on every tick.
            if(armed)cameraWaiting=true;
            else pause="Waiting for game window.";
            activity_=Activity::Inactive;
        } else activity_=mouse ? Activity::Manual : Activity::Resuming;
        sampleMap=r.map;
        sampleUi=r.ui&127u;
        if(observedTheater){
            const bool keys=focus==HeadFocus::Ok && !mouse;
            const bool key=theaterLook.turnKey(keys && Platform::turnKey(),
                keys && Platform::lateralKey(),r.map,r.body,now);
            theaterLook.observe(r.map,r.yaw,r.pitch,now,starting || active,mouse && Platform::turning(),r.body,key);
            // A keyboard turn owns the native camera and character.
            // Yield before interpreting body motion as failed free look.
            if(key && !pause && !mouse)pause="Turning with keyboard.";
        }
        if(pause || !recovery.stopped() || !mouse || !Platform::nativeFreeLook(window)) evidence={};
        else if(evidence.seen(now,r.map,r.tick,r.yaw,r.body)) {
            recovery.nativeProof();
            evidence={};
            if(host && host->Log) host->Log(LOGL_INFO,"GW2 VR","Independent physical free look confirmed. Steering can resume on release.");
        }
        if(pause) {
            finishTrace(host);
            if(armed || poseOnly) disengage(pause);
            else stopSplit();
            status=pause;
            earliest=now+(mouse?0:80);
            return;
        }
        // The pointer also needs the observer's current pose. Bringing it
        // back after a focus or world change confers no input permission.
        if(recovery.stopped() && !armed && !poseOnly) {
            headSample.enable(true);
            poseOnly=true;
        }
        if(mouse) {
#ifdef GW2VR_TEST_ORBIT_CLOCK
            observed.finish(End::Manual);
#endif
            finishTrace(host);
            stopSplit();
            // GetAsyncKeyState can report the press before GW2 dequeues
            // WM_RBUTTONDOWN. A cursor burst or that early poll must not
            // revoke the admission of a genuine drag on the next message.
            if(armed && splitEnabled && !recovery.stopped() && !recovery.quiet(now) && r.map==map) {
                const auto sample=headSample.read();
                if(sample.valid && sample.stamp<=now && now-sample.stamp<=85) Platform::permit(true);
            }
            if(!manualTurn && (starting || active)) ++manualYields;
            if(!manualTurn || starting || active) {
                Platform::cancel();
                drive={};calibration={};
            }
            manualTurn=true;
            const bool shared=shareLeft(r,now,age,packet,window);
            sharingLeft=shared;
            if(!shared) {
                Platform::leftConfirm(0,false,false);
                left.interrupted();
            }
            settleUntil=(shared || !Platform::turning())?now+125:0;
            if(armed && map!=r.map) disengage("Map changed.");
            if(armed) {
                // An enabled sample does not grant permission to move.
                // A fresh tick and a new drive are required on release.
                if(!shared || lastTick!=r.tick) {lastTick=r.tick;fresh=now;}
            }
            active=starting=responding=clearPatch=needPatch=false;
            quietSince=sentAt=requestedAt=earliest=nextPatch=0;
            misses=0;
            status=shared?"Shared left drag.":"Physical mouse in control.";
            return;
        }
        if(sharingLeft) endLeft();
        if(recovery.stopped()) {stopSplit();status="Game steering also turned character.";return;}
        if(now<earliest && !armed) return;
        if(!armed) {
            if(waitingTick && r.map==map && r.tick==lastTick) return;
            waitingTick=false;
            headSample.enable(true);
            poseOnly=false;
            map=r.map;lastTick=r.tick;fresh=started=now;
            armed=true;calibration={};drive={};samples=0;closeSum=distantSum=0;
            status="Waiting for headset direction.";
            return;
        }
        auto h=headSample.camera();
        if(!inTheater)h=steeringPose(h);
        if(inTheater && h.valid && now>=h.stamp && now-h.stamp<=85){
            h.valid=theaterLook.place(h,screenPitch,theaterSensitivity);
            if(h.valid)deskAxis=theaterLook.baseYaw;
        }
        const bool skipped=map==r.map && now>=fresh && now-fresh>125 &&
            now-fresh<=265 && r.tick!=lastTick && uint32_t(r.tick-lastTick)<0x80000000u &&
            h.valid && now>=h.stamp && now-h.stamp<=85;
        if(skipped && drive.ready) {
#ifdef GW2VR_TEST_ORBIT_CLOCK
            observed.finish(End::NewEstimate);
#endif
            // Fresh pose and game tick, stale velocity and camera feedback.
            // Start a new estimate inside the same hidden orbit.
            drive={};
            drive.origin=std::isfinite(deskAxis)?deskAxis:r.yaw;
            calibration={};
            request={r.tick,h.epoch,h.sequence,h.displayTimeNs};
            requestedAt=now;
            quietSince=sentAt=0;
        }
        if(map!=r.map || now<fresh || (now-fresh>125 && !skipped) || uint32_t(r.tick-lastTick)>=0x80000000u) {
            finishTrace(host);
            // A stalled game heartbeat invalidates all outstanding input.
            // Require a new tick and a new XR sample rather than blocking
            // a recovered, still-held drag for another 200 ms.
            waitingTick=map==r.map && now>=fresh && uint32_t(r.tick-lastTick)<0x80000000u;
            disengage("Waiting for fresh game camera.");earliest=waitingTick?now:now+200;return;
        }
        if(lastTick!=r.tick) {lastTick=r.tick;fresh=now;}
        if(!h.valid || now<h.stamp || now-h.stamp>85) {
            activity_=Activity::Pose;
            const bool interruptedGrip=wasGripping;
            finishTrace(host);
            stopSplit();
            if(starting || active) {
                disengage("Tracking paused.");
                waitingTick=interruptedGrip;
                earliest=interruptedGrip?now:now+180;
            }
            return;
        }
        Platform::permit(splitEnabled);
        // A keyboard pick returns only our synthetic left capture. It
        // must not trigger focus-loss backoff or discard the player's
        // right grip. The whole handoff can fit between two frames.
        if((handedOff || picking) && !Platform::owns(window) && (starting || active)) {
#ifdef GW2VR_TEST_ORBIT_CLOCK
            observed.finish(End::Manual);
#endif
            Platform::turn(0);
            drive={};calibration={};
            active=starting=responding=false;
            quietSince=sentAt=requestedAt=earliest=nextPatch=0;
            manualTurn=true;
            settleUntil=now+125;
        }
        if(cameraWaiting) {
            if(starting || active)recoverCamera("Waiting for game window.",now,false,true);
            else {Platform::turn(0);status="Waiting for game window.";}
            return;
        }
        // Shift pressed before right must not revoke grip admission.
        // Do not start a synthetic Shift-click. A confirmed right grip
        // still uses its own verified, in-game free-look path.
        if(shiftWait) {
            activity_=Activity::Modifier;
            if(starting || active) recoverCamera("Waiting for mouse or Shift release.",now,false);
            Platform::turn(0);
            split.halt();bodyTurning=wasGripping=false;
            return;
        }
        if(recovery.quiet(now)) {
            Platform::turn(0);
            Platform::motion(); // Never save up mouse intent during the safety pause.
            return;
        }
        const bool gripping=splitEnabled && Platform::grip(window);
        const unsigned id=gripping?Platform::gripId():0;
        const bool underCtrl=Platform::underCtrl(window);
        if(underCtrl && !wasUnderCtrl)++ctrlHolds;
        wasUnderCtrl=underCtrl;
        // Calibration estimates how the camera responds to a head packet.
        // It must not change the angle requested by a physical mouse stroke.
        const float gain=turnGain;
        const bool newGrip=gripping && (!wasGripping || id!=gripId);
        if(newGrip) {
            // Both edges may have arrived between camera samples.
            if(wasGripping)finishTrace(host);
            split.engage();
            finishBy=ahead_=0;
            gripId=id;
            misses=0;
            earliest=nextPatch=0;
        } else if(gripping && misses && !starting && !active && now<earliest &&
                  now>=retryAfter && Platform::stroke()>retryStroke) {
            // A new physical stroke after a pause merits one prompt retry.
            // Keep the failure count and require the normal clear-world
            // check. Continuous movement cannot defeat capture backoff.
            retryStroke=Platform::stroke();
            earliest=nextPatch=0;
        }
        const double seconds=Platform::seconds();
        if(wasGripping && !gripping)finishBy=seconds+1.6;
        wasGripping=gripping;
        const bool freeCamera=gripping && Platform::owns(window) && Platform::hidden();
        // Mouse X never enters the camera raw stream. Move the view with
        // it on the first frame, one to one. Neither the body, nor GW2
        // hiding its cursor, delays the hand. A second patch check in the
        // same frame finds no counts left to spend twice.
        // A skill being aimed keeps its counts until the shot is away.
        float stroke=gripping && !picking?SplitTurn::strokeAngle(Platform::motion(),gain):0.f;
        if(freeCamera)ahead_=0;
        else if(stroke) {
            const float next=std::clamp(ahead_+stroke,-unseen,unseen);
            stroke=next-ahead_;
            ahead_=next;
        }
        // The current Mumble sample predates this stroke. Only earlier
        // physical intent can explain an observed turn. Never count desk
        // recentering, simulated motion, left drags or headset corrections.
        const double hand=rightTravel;
        if(freeCamera) rightTravel+=stroke/SplitTurn::rad;
        moveDesk(stroke);
        if(stroke)strokeAt=seconds;
        const bool finishing=!gripping && seconds<finishBy && Platform::canFinish(window);
        const bool permitted=(freeCamera && Platform::canTurn(window,id)) || finishing;
        const auto step=split.update(seconds,r.body,std::isfinite(deskAxis)?deskAxis:r.body,permitted,stroke);
        if(finishing)Platform::finish(step.direction);
        else Platform::turn(step.direction,id);
        float deskRate=step.rate;
        double sinceTurn=strokeAt?seconds-strokeAt:1.;
        rightPan_=gripping && sinceTurn<=.130;
#ifdef GW2VR_EYE_AUDIT
        // Test-only view motion is applied after the real key output.
        // Give actual grips precedence and never publish a virtual key.
        if(!gripping && audit::motionCheck.observerOnly.load()) {
            auto& replay=audit::motionCheck.pan;
            const auto sample=replay.advance(audit::motionCheck.ms.load(),seconds);
            moveDesk(sample.desk);
            deskRate=sample.rate;
            rightPan_=sample.desk!=0 || replay.moving();
        }
#endif
        bodyTurning=step.following;
        activity_=ConeOverlap::activity(r.moving,gripping,step.following);
        // The clear-world check can run follow twice on one game tick.
        if(gripping && (!trace.count || traceTick!=r.tick)) {
            traceTick=r.tick;
            trace.put(r.x,r.z,r.body,h.yaw,r.yaw,deskAxis,step.following);
            if(cone.central()) trace.view(cone.angle,cone.centre,age);
            if(freeCamera && !step.following) unsteered.put(r.x,r.z,r.body,h.yaw,r.yaw,deskAxis,false);
            else if(unsteered.count) finishQuiet(host);
        } else if(!gripping && trace.count) finishTrace(host);
        if(picking) {
            needPatch=now>=nextPatch;
            status="Aiming.";
            return;
        }
        if(now<earliest) return;
        auto footprint=sweep.update(framing,h.yaw,h.pitch,h.rateValid?h.yawRate:0.f,h.stamp,h.epoch);
        const auto desiredPitch=inTheater ? h.pitch :
            std::clamp(h.pitch+footprint.pitch,-60.f*StereoFraming::rad,55.f*StereoFraming::rad);
        if(!starting && !active) {
            if(now-started<((manualTurn || gripping)?1u:80u)) return;
            const float origin=std::isfinite(deskAxis)?deskAxis:r.yaw;
            const auto turn=CameraDrive::wrap(origin+h.yaw+footprint.yaw-r.yaw);
            const auto lift=desiredPitch-r.pitch;
            // Only reduce the dead zone for motion that is increasing the
            // angular error. A resting gaze and headset noise stay idle.
            const bool rapidYaw=h.rateValid && std::abs(h.yawRate)>.8f && h.yawRate*turn>0;
            const bool rapidPitch=h.rateValid && std::abs(h.pitchRate)>.65f && h.pitchRate*lift>0;
            const bool prepare=splitEnabled && r.moving && Platform::preparingGrip(window);
            const double yawStart=inTheater?.010:(rapidYaw?.009:.026);
            const double pitchStart=inTheater?.014:(rapidPitch?.018:.052);
            if(!gripping && !prepare && std::abs(turn)<yawStart && std::abs(lift)<pitchStart) {
                if(manualTurn) {++resumed;manualTurn=false;}
                status="Game camera aligned.";return;
            }
            // The first press of a camera drag would close the game's menu.
            // The view keeps moving, only the source camera waits. A real
            // right drag is the player's own decision.
            if(!gripping && Platform::menuOpen()) {
                if(manualTurn) {++resumed;manualTurn=false;}
                status="Game menu open.";return;
            }
            // The release of a tapped skill key would take the press away
            // again a moment later. Ask for no place to press meanwhile:
            // each question reads the game's picture back on its render
            // thread, and the release asks for one anyway.
            if(!gripping && Platform::keyTap()) {status="Aiming.";return;}
            if(!allowed) {
                needPatch=now>=nextPatch;
                status="Waiting for clear world pixels.";return;
            }
            const int dx=std::abs(turn)>(rapidYaw?.008:.01) ? (turn>0?-5:5) : 0;
            const int dy=dx ? 0 : ((lift>0)!=invert?-5:5);
#ifdef GW2VR_TEST_ORBIT_CLOCK
            if(!Platform::visible() || !observed.press(r.yaw,r.pitch,[&]{return Platform::orbit(window,dx,dy,true);})) {
#else
            if(!Platform::visible() || !Platform::orbit(window,dx,dy,true)) {
#endif
                // Ownership can change between ready() and orbit(). The
                // pointer still needs live pose samples while GW2 returns
                // its cursor. A true focus loss ends both paths.
                if(!Platform::focused(window) || Platform::captured())disengage(focusReason(Platform::focusState(window)));
                // After a skill key or a click took our press, the game needs
                // an input tick or two to show its cursor again. That is no
                // failed start: 221 of them in two sessions each cost a pause
                // and a second look, three in a row a third of a second. Ask
                // again on the next frame, for as long as that takes at most.
                else if(now>=ownedAt && now-ownedAt<=125) {needPatch=true;status="Waiting for the game's cursor.";}
                // A cursor the game still hides was never pressed on: no
                // failed press either, or the third look waits 360 ms. After
                // a second it is another mode of the game: the long pauses.
                else recoverCamera("Waiting for camera input.",now,Platform::visible() || now-ownedAt>1000,true);
                return;
            }
            drive.origin=origin;
            requestedAt=now;
            request={r.tick,h.epoch,h.sequence,h.displayTimeNs};
            starting=true;
            status="Starting world orbit.";
            return;
        }
        if(!Platform::owns(window) || !Platform::hidden()) {
            if(!drive.ready && now-requestedAt<135) {
                // A long source frame can consume the down and move together.
                // Retry just the endpoint, even during hands-free head turns.
                // Keep the original deadline and yield to real input.
                if(request.retries<2 && now-requestedAt>=45+50*request.retries &&
                   Platform::owns(window) && Platform::visible()) {
                    ++request.retries;
#ifdef GW2VR_TEST_ORBIT_CLOCK
                    audit::orbitClock.repeated(observed.ticket);
#endif
                    if(Platform::repeatMove(window,id,requestedAt+135) && !request.repeated) {
                        request.repeated=true;
                        ++captures.repeated;
                    }
                }
                return;
            }
            if(drive.ready) ++captures.lost;
            else {
                ++captures.timeouts;
                if(Platform::owns(window) && Platform::visible()) sites.missed();
            }
#ifdef GW2VR_TEST_ORBIT_CLOCK
            observed.finish(End::CaptureLost);
#endif
            recoverCamera("Camera cursor not captured.",now,!responding);return;
        }
        if(!drive.ready) {
            // Start feedback at the actual game angle after the cursor
            // hides. The drag threshold is not a camera rotation.
            const float sx=settledGain.x>0?settledGain.x:scaleX;
            const float sy=settledGain.y>0?settledGain.y:scaleY;
            if(!drive.start(drive.origin,r.yaw,r.pitch,-sx*CameraDrive::rad,
                            (invert?sy:-sy)*CameraDrive::rad,now,h)) {
                disengage("Waiting for tracked camera.");earliest=now+180;return;
            }
            if(request.repeated) ++captures.accepted;
            sites.reset();
            drive.filtered=true;
            drive.x.theater=drive.y.theater=inTheater;
            drive.x.calibrated=settledGain.x>0;
            drive.y.calibrated=settledGain.y>0;
            lastYaw=r.yaw;lastPitch=r.pitch;facing.begin(r.body);
            status="Game camera captured.";
#ifdef GW2VR_TEST_ORBIT_CLOCK
            observed.ready(r.yaw,r.pitch,r.tick);
#endif
            // Confirmation consumed one source frame. Account for that
            // interval now. Do not send anything until GW2 owns a hidden
            // cursor and this is still the same, fresh world view.
            const auto elapsed=request.elapsed(requestedAt,now,r.tick,h);
            if(!elapsed || elapsed>now) return;
            drive.lastAt=now-elapsed;
        }
        measure(r,now);
        // A verified physical steering step intentionally moves the
        // avatar. Resume the free-look coupling check at its new facing.
        if(bodyTurning) facing.begin(r.body);
        else if(facing.coupled(now,calibration.yaw,r.body,hand)) {
            if(host && host->Log) {
                const auto& d=facing.warning;
                char msg[256];
                std::snprintf(msg,sizeof msg,
                    "Free look guard. Map %u, interval %llu ms, camera %+.2f, body %+.2f, physical right drag %+.2f deg, grip %u, independent %u, recheck %u.",
                    r.map,static_cast<unsigned long long>(d.ms),d.camera,d.body,d.hand,
                    unsigned(gripping),unsigned(facing.independent),unsigned(recovery.verifying()));
                host->Log(LOGL_INFO,"GW2 VR",msg);
            }
            finishTrace(host);
            if(recovery.pause(now,facing,r.mounted)) {
                split.halt();rightPan_=false;
                recoverCamera("Rechecking independent camera motion.",now,false);
                settleUntil=nextPatch=earliest=recovery.until();
                return;
            }
            return disengage("Game steering also turned character.",true);
        }
        recovery.measured(facing);
        const auto motion=drive.update(h,now,r.tick,r.yaw,r.pitch,drive.origin,age,deskRate,seconds,packet,footprint);
        captures.foreign+=motion.foreign;
        if(motion.foreign) calibration.stray(stepYaw,stepPitch);
#ifdef GW2VR_TEST_ORBIT_CLOCK
        if(motion.foreign)audit::orbitClock.flag(observed.ticket,audit::OrbitClock::Foreign);
#endif
        if(!responding && sentAt && calibration.answered()) {
#ifdef GW2VR_TEST_ORBIT_CLOCK
            observed.signal(r.tick);
#endif
            responding=active=true;starting=false;misses=0;
            if(manualTurn) {++resumed;manualTurn=false;}
            status="Game camera responding to headset.";
        }
#ifdef GW2VR_EYE_AUDIT
        {
            static unsigned remaining=4200;
            if(remaining) {
                --remaining;
                FILE* fp=nullptr;
                if(audit::motionCheck.ms && !fopen_s(&fp,GW2VR_AUDIT_DIR "response.tsv","a") && fp) {
                    std::fprintf(fp,"%llu %u %llu %lld %d %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f\n",
                        now,r.tick,h.stamp,h.displayTimeNs,drive.x.delay,drive.x.decay,drive.x.smoothedDelay,
                        drive.x.period,drive.captureDelay,drive.interval,drive.origin,r.body,deskRate,
                        h.yawRate,h.pitchRate,drive.x.gain,drive.x.coasting,seconds);
                    std::fclose(fp);
                }
                if(!fopen_s(&fp,GW2VR_AUDIT_DIR "drive.tsv","a") && fp) {
                    std::fprintf(fp,"%llu %u %.4f %.4f %.4f %.4f %d %d %.4f %.4f %.4f %.4f %u %u %u %u\n",
                        now,r.tick,h.yaw,h.pitch,r.yaw,r.pitch,motion.dx,motion.dy,drive.x.pending,drive.y.pending,
                        drive.x.gain,drive.y.gain,drive.x.unconfirmed,drive.y.unconfirmed,age,motion.failure?1u:0u);
                    std::fclose(fp);
                }
            }
        }
#endif
        if(motion.failure || (!responding && sentAt && now-sentAt>210)) {
            if(inTheater && drive.y.unconfirmed>=7 && drive.y.pending*(desiredPitch-r.pitch)>0)
                theaterLook.stoppedPitch(desiredPitch,r.pitch);
#ifdef GW2VR_TEST_ORBIT_CLOCK
            if(sentAt && !responding)observed.finish(End::Unanswered);
#endif
            recoverCamera(motion.failure?motion.failure:"Game camera did not respond.",now,!responding && sentAt);
            return;
        }
        // Keep a high-confidence measured gain across a manual handoff,
        // including when turns are too frequent for a quiet release.
        // A hold that began on a camera still running on teaches nothing:
        // those degrees are in the travel but not in the counts, and the
        // ticks the drive did not leave out bend its own estimate as well
        // (0.79 to 0.90 of the true value, then 2 to 3 degrees past the head).
        if(responding && drive.samples>=10 && !drive.foreign) {
            if(drive.x.calibrated && drive.x.responded) settledGain.x=float(std::abs(drive.x.gain)/CameraDrive::rad);
            if(drive.y.calibrated && drive.y.responded) settledGain.y=float(std::abs(drive.y.gain)/CameraDrive::rad);
        }
        if(cone.valid()) {++samples;closeSum+=cone.close;distantSum+=cone.distant;}
        if(!motion.dx && !motion.dy) {
            // Yield a stationary cursor without suspending pose samples.
            // On the next head turn the same desk heading is still valid.
            // During movement the free-look hold keeps WASD independent.
            // A hold let go under Ctrl could not be taken again until the
            // key is up: keep it, silent, as while walking.
            if(!active || gripping || (r.moving && !inTheater) || step.following || drive.lastError>.012 || underCtrl ||
               std::abs(desiredPitch-r.pitch)>.018 || drive.x.unconfirmed || drive.y.unconfirmed) quietSince=0;
            else if(!quietSince) quietSince=now;
            else if(now-quietSince>=360) {
                // Measure the total angular response, including the tail
                // of GW2's smoothing. Never calibrate on a manual handoff.
                const auto estimate=drive.foreign?HeadCalibration::Result{}:calibration.release(now,invert);
                if(estimate.x>0) settledGain.x=estimate.x;
                if(estimate.y>0) settledGain.y=estimate.y;
                Platform::cancel();
                active=starting=responding=clearPatch=needPatch=false;
                quietSince=sentAt=requestedAt=0;
                drive={};calibration={};
                settleUntil=now+80;
                status="Game camera aligned.";
            }
            return;
        }
        quietSince=0;
#ifdef GW2VR_TEST_ORBIT_CLOCK
        const auto sendMove=[&]{return Platform::orbit(window,motion.dx,motion.dy,false);};
#endif
        if(!Platform::game(window) || !Platform::idleButtons() || Platform::captured() ||
#ifdef GW2VR_TEST_ORBIT_CLOCK
           !(sentAt?sendMove():observed.move(r.yaw,r.pitch,r.tick,sendMove))) {
#else
           !Platform::orbit(window,motion.dx,motion.dy,false)) {
#endif
            if(!Platform::focused(window) || Platform::captured())disengage(focusReason(Platform::focusState(window)));
            else recoverCamera("Camera yielded to mouse.",now,false,true);
            return;
        }
        if(!sentAt) sentAt=now;
        if(inTheater)theaterLook.sent(now);
        if(motion.dx) facing.sentYaw(now,calibration.yaw,hand);
        calibration.sent(motion.dx,motion.dy);
    }
    void setLatch() {
        stop();
        sticky=enabled=true;
        result="Ready for a left drag.";
        status="Close the panel and drag left over empty ground for half a second.";
    }
    void setEnabled(bool on) {
        if(!on) stop();
        else if(!enabled) {enabled=true;wasHeld=true;status="Close the panel and hold left over the world.";}
    }
    // Arm on a deliberate, player-initiated free-look drag only. The
    // normal turn mode never delays a mouse release or sends movement.
    void latchTick(AddonAPI_t* host,const char* blocked,ConeOverlap::Reading cone,unsigned age) {
        const auto window=Platform::window(host);
        Reading r;
        const bool down=Platform::held();
        const char* pause=blocked ? blocked :
            !window || !Platform::game(window) ? "Waiting for game focus and unmodified mouse buttons." :
            Platform::captured() ? "Close menus to aim the game camera." :
            !r.sample(host) ? r.reason : nullptr;
        if(pause) {
            visibleBefore=false;
            if(armed) disengage(pause);
            else if(!blocked && down) result=status=pause;
            return;
        }
        const auto now=Platform::now();
        if(!armed) {
            if(!down) {visibleBefore=Platform::visible() && Platform::idleButtons();return;}
            if(!visibleBefore) {
                if(!Platform::hidden()) result=status="Start with the cursor visible over empty ground.";
                return;
            }
            visibleBefore=false;
            calibration={};recommended={};samples=0;closeSum=distantSum=0;
            headSample.enable(true);
            map=r.map;lastTick=r.tick;fresh=started=lastHeld=now;
            armed=true;active=false;
            status="Waiting for a deliberate free-look drag";
            return;
        }
        const bool latched=Platform::latched(window);
        if(down) lastHeld=now;
        // Hardware polling can observe release before the window drains
        // WM_LBUTTONUP. Do not send input or drop the request in that gap.
        if(!down && !latched && !active && now-started>=350 && now-lastHeld<70) return;
        if((!latched && !down) || (latched && !Platform::idleButtons()))
            return disengage("Released. Start another left drag to resume.");
        // Consume game ticks during the press-to-drag delay as well. The
        // first hidden-cursor frame may be well over 125 ms after the press.
        if(map!=r.map || now<fresh || now-fresh>125 || uint32_t(r.tick-lastTick)>=0x80000000u)
            return disengage("Camera data interrupted.");
        if(lastTick!=r.tick) {lastTick=r.tick;fresh=now;}
        if(!Platform::hidden()) {
            if(active || now-started>1500) disengage("Camera drag ended.");
            return;
        }
        const auto h=headSample.camera();
        if(!active) {
            if(now-started>3000) return disengage("Face forward and start a new left drag.");
            if(!h.valid || now<h.stamp || now-h.stamp>85) {status="Waiting for a tracked headset pose.";return;}
            if(now-started<350) return;
            if(std::abs(h.yaw)>1.4f || std::abs(h.pitch)>1.05f) {status="Look toward the keyboard to begin.";return;}
            if(!Platform::keep(window)) return disengage("Window filter unavailable.");
            if(!latched) {status="Release left to start headset steering";return;}
            if(!drive.start(r.yaw,r.yaw,r.pitch,-scaleX*CameraDrive::rad,
                            (invert?scaleY:-scaleY)*CameraDrive::rad,now,h))
                return disengage("No reliable headset reference.");
            lastYaw=r.yaw;lastPitch=r.pitch;
            facing.begin(r.body);
            active=true;result=status="Headset steering active";
            return;
        }
        if(!Platform::keep(window)) return disengage("Window filter interrupted.");
        measure(r,now);
        if(facing.coupled(now,calibration.yaw,r.body))
            return disengage("Character also turned. Switch to normal mouse controls.");
        const auto motion=drive.update(h,now,r.tick,r.yaw,r.pitch,drive.origin,age);
        if(motion.failure) return disengage(motion.failure);
        if(cone.valid()) {++samples;closeSum+=cone.close;distantSum+=cone.distant;}
        if(!motion.dx && !motion.dy) return;
        INPUT move{};
        move.type=INPUT_MOUSE;
        move.mi.dx=motion.dx;move.mi.dy=motion.dy;move.mi.dwFlags=MOUSEEVENTF_MOVE;
        if(!Platform::latched(window) || !Platform::idleButtons() || !Platform::game(window) || !Platform::hidden() ||
           Platform::captured() || !Platform::send(move))
            return disengage("Camera input interrupted.");
        if(motion.dx) facing.sentYaw(now,calibration.yaw);
        calibration.sent(motion.dx,motion.dy);
    }
    void tick(AddonAPI_t* host,const char* blocked,ConeOverlap::Reading cone,unsigned age=0,
              SceneClock::Sample packet={}) {
        activity_={};
        rightPan_=false;
        if(!enabled) return;
        if(depthDrive_==DepthDrive::Mouse) {
            // The ray still needs the physical pose. Never enter follow(),
            // probe the UI for a click site or claim a native mouse stroke.
            if(!poseOnly) {headSample.enable(true);poseOnly=true;}
            return;
        }
        if(automatic) return follow(host,blocked,cone,age,packet);
        if(sticky) return latchTick(host,blocked,cone,age);
        const bool pressed=Platform::held();
        const bool start=!blocked && pressed && !wasHeld;
        wasHeld=pressed || blocked!=nullptr;
        if(start) {recommended={};calibration={};samples=0;closeSum=distantSum=0.;}
        if(blocked || !pressed) {
            if(!blocked && active) recommended=calibration.release(Platform::now(),invert);
            if(armed) disengage(blocked ? blocked : "Released. Hold again to resume.");
            visibleBefore=!blocked && !pressed && Platform::visible();
            return;
        }
        if(!armed && !start) return;
        const auto window=Platform::window(host);
        Reading r;
        if(!window || !Platform::game(window) || !r.sample(host))
            return disengage("Paused. Check focus and gameplay.");
        const auto now=Platform::now();
        if(start) {
            if(!visibleBefore) return disengage("Start with a visible cursor.");
            if(Platform::captured()) return disengage("Start away from menus.");
            headSample.enable(true);
            mapper.reset();
            response.reset();
            map=r.map;lastTick=r.tick;fresh=started=now;
            lastYaw=r.yaw;lastPitch=r.pitch;
            armed=true;active=false;
            status="Waiting for free look";
            return;
        }
        if(map!=r.map || now-fresh>125 || uint32_t(r.tick-lastTick)>=0x80000000u)
            return disengage("Camera data interrupted.");
        if(lastTick!=r.tick) {lastTick=r.tick;fresh=now;}
        const auto h=headSample.camera();
        if(!active) {
            if(now-started>1500) return disengage("Free look or tracking was unavailable.");
            if(!Platform::hidden() || !h.valid || now-started<90) return;
            active=true;status="Tracking";
            facing.begin(r.body);
            lastYaw=r.yaw;lastPitch=r.pitch;
        }
        if(!Platform::hidden()) return disengage("Game cursor visible.");
        measure(r,now);
        if(facing.coupled(now,calibration.yaw,r.body))
            return disengage("Character also turned. Release and check the mouse settings.");
        if(const char* why=response.check(now,calibration.yaw,calibration.pitch)) return disengage(why);
        auto m=mapper.update(h,Platform::now(),scaleX,scaleY,invert);
        if(levelDrag) m.dy=0;
        if(m.failure) return disengage(m.failure);
        if(cone.valid()) {++samples;closeSum+=cone.close;distantSum+=cone.distant;}
        if(!m.dx && !m.dy) return;
        // The player supplies every delta, the left-button hold and release.
        // Never send a click, key, absolute position or focus change.
        INPUT move{};
        move.type=INPUT_MOUSE;
        move.mi.dx=m.dx;move.mi.dy=m.dy;move.mi.dwFlags=MOUSEEVENTF_MOVE;
        if(!Platform::held() || !Platform::game(window) || !Platform::hidden() || !Platform::send(move))
            return disengage("Input stopped. Release and try again.");
        response.sent(now,m.dx*scaleX,m.dy*scaleY);
        if(m.dx) facing.sentYaw(now,calibration.yaw);
        calibration.sent(m.dx,m.dy);
    }
    void panel(bool available) {
        if(automatic) return;
        if(!available && !enabled) return;
        if(!enabled) return;
        if(!sticky) ImGui::TextWrapped("Turn off Use either mouse button to change direction. Face forward and recenter. Hold left over the world, pause briefly and turn your head. Release to stop.");
        ImGui::TextWrapped("Public PvE only, on foot and out of combat. Use standard mouse buttons. If a capture exceeds 250 ms, release and try again with 18 updates per second.");
        ImGui::TextWrapped("%s",status);
        if(calibration.packets) ImGui::Text("Camera %.1f deg   Character %.1f deg   Pitch %.1f deg",
                                            calibration.yaw,facing.bodyDegrees,calibration.pitch);
        if(samples) ImGui::Text("Mean overlap last hold    5 m  %.0f%%    100 m  %.0f%%",
                                100.*closeSum/samples,100.*distantSum/samples);
        if(ImGui::TreeNode("Headset sensitivity")) {
            ImGui::TextWrapped("Lower values turn GW2 farther. Try a slow 45 degree turn, pause, then release to estimate sensitivity.");
            ImGui::SliderFloat("Yaw degrees per count",&scaleX,.02f,.5f,"%.3f",ImGuiSliderFlags_AlwaysClamp);
            if(recommended.x) {
                if(ImGui::Button("Use measured yaw")) scaleX=recommended.x;
                ImGui::SameLine(); ImGui::Text("%.3f",recommended.x);
            }
            ImGui::SliderFloat("Pitch degrees per count",&scaleY,.02f,.5f,"%.3f",ImGuiSliderFlags_AlwaysClamp);
            if(recommended.y) {
                if(ImGui::Button("Use measured pitch")) scaleY=recommended.y;
                ImGui::SameLine(); ImGui::Text("%.3f",recommended.y);
            }
            if(ImGui::Checkbox("Match inverted camera pitch",&invert)) recommended.y=0;
            ImGui::TreePop();
        }
    }
};
#ifndef GW2VR_OFFLINE_HEAD_TEST
using HeadInput=HeadInputFor<HeadInputWindows>;
#endif
}
#endif
