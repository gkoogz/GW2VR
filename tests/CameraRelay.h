#pragma once
#include "CameraProbe.h"
#include "CameraDrive.h"
#include "imgui.h"
namespace vr {
// Optional, run-local experiment. The only writer is the game render
// thread. Any stop requires a new explicit opt-in, even after refocus.
struct CameraRelay {
    CameraProbe probe;
    CameraDrive drive;
    uint32_t map{};
    bool armed{},started{};
    ULONGLONG after{},began{};
    int px{},py{};
    float facing{},drift{};
    const char* reason="Off";
    static bool clearInput() {
        const auto& io=ImGui::GetIO();
        return !io.WantTextInput && !io.KeyCtrl && !io.KeyShift && !io.KeyAlt && !io.KeySuper &&
            !io.MouseDown[0] && !io.MouseDown[1] && !io.MouseDown[2] && !io.MouseDown[3] && !io.MouseDown[4] &&
            !ImGui::IsKeyDown(ImGuiKey_Escape);
    }
    static bool safe(AddonAPI_t* api,uint32_t& id,bool stationary=false) {
        if(!api || !api->DataLink_Get || !api->WndProc_SendToGameOnly) return false;
        auto m=static_cast<const std::byte*>(api->DataLink_Get(DL_MUMBLE_LINK));
        auto l=static_cast<const NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK));
        if(!m || !l || !l->IsGameplay || (stationary && l->IsMoving)) return false;
        // Nexus exposes a complete fixed Mumble::Data record. Its
        // ContextLength is 48 even when the later fields are populated.
        uint32_t ui{},pid{};
        uint8_t mount{},type{};
        m+=1108;
        std::memcpy(&id,m+28,4);
        std::memcpy(&type,m+32,1);
        std::memcpy(&ui,m+48,4);
        std::memcpy(&pid,m+80,4);
        std::memcpy(&mount,m+84,1);
        // Public PvE map, on foot, focused, map closed, no PvP, combat
        // or text input. Do not take over from the user's mouse.
        return id && type==5 && !mount && pid==GetCurrentProcessId() && (ui&121u)==8 && clearInput();
    }
    void stop(AddonAPI_t* api,const char* why) {
        if(armed) headSample.enable(false);
        if(probe.running) probe.stop(api,why);
        if(!probe.release(api)) why="Release failed";
        armed=started=false;
        reason=why;
    }
    void arm(ULONGLONG now,uint32_t id) {
        if(!id || !probe.passed || probe.running || probe.down || armed) return;
        map=id;started=false;armed=true;after=now+350;
        px=py=0;drift=0;drive={};
        headSample.enable(true);
        reason="Waiting for tracking";
    }
    void update(AddonAPI_t* api,bool allowed,double anchor,double ageMs,ULONGLONG limitMs) {
        if(!armed) {if(probe.down && !probe.running) probe.release(api);return;}
        uint32_t id{};
        if(!allowed || !safe(api,id) || id!=map || (started && GetForegroundWindow()!=probe.window))
            return stop(api,"Game, input or focus changed");
        const auto pose=headSample.read();
        const auto now=GetTickCount64();
        if(now<after) return;
        CameraReading reading;
        if(!reading.read(api)) return stop(api,"No camera reading");
        if(!started) {
            if(now>after+1000) return stop(api,"Tracking unavailable");
            if(!pose.valid || !std::isfinite(anchor) || !(ageMs>=0 && ageMs<=250)) return;
            if(!drive.start(anchor,reading.yaw,reading.pitch,probe.gainX,probe.gainY,now,pose) ||
               !probe.locate(api)) return stop(api,"Check camera or cursor");
            if(std::abs(CameraDrive::wrap(pose.yaw+anchor-reading.yaw))>1.)
                return stop(api,"Face forward to begin");
            began=now;facing=reading.body;
            if(!probe.post(api,WM_LBUTTONDOWN)) return stop(api,"No game queue");
            probe.down=started=true;reason="Active";return;
        }
        if(limitMs && now-began>=limitMs) return stop(api,"Trial finished");
        drift=std::max(drift,std::abs(CameraReading::delta(facing,reading.body)));
        if(drift>.025f) return stop(api,"Character changed direction");
        auto r=drive.update(pose,now,reading.tick,reading.yaw,reading.pitch,anchor,ageMs);
        if(r.failure) return stop(api,r.failure);
        if(r.dx || r.dy) {
            px+=r.dx;py+=r.dy;
            if(std::abs(px+probe.base.x)>32000 || std::abs(py+probe.base.y)>32000)
                return stop(api,"End of game drag range");
            if(!probe.post(api,WM_MOUSEMOVE,px,py)) return stop(api,"Game queue failed");
        }
    }
};
}
