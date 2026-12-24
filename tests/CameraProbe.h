#pragma once
#include "../src/host/Abi.h"
#include <dxgi.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdio>

namespace vr {
// The simulator can ask for one short, reversible orbit through the Nexus
// game-only message queue. Never move the system cursor or change focus.
// A successful post proves delivery to the queue only. Check the public
// Mumble camera AND avatar direction before considering further motion.
struct CameraReading {
    float yaw{},pitch{},body{};
    uint32_t tick{};
    static float delta(float a,float b) {return std::remainder(a-b,6.28318530718f);}
    bool read(AddonAPI_t* host) {
        auto m=host->DataLink_Get?static_cast<const std::byte*>(host->DataLink_Get(DL_MUMBLE_LINK)):nullptr;
        if(!m) return false;
        float f[3],b[3];
        std::memcpy(&tick,m+4,4);
        std::memcpy(f,m+568,12);
        std::memcpy(b,m+20,12);
        uint32_t after{};
        std::memcpy(&after,m+4,4);
        if(!tick || after!=tick || !(std::abs(std::hypot(f[0],f[1],f[2])-1)<.025f) ||
           !(std::hypot(f[0],f[2])>.1f) || !(std::hypot(b[0],b[2])>.1f)) return false;
        yaw=-std::atan2(f[0],f[2]);
        pitch=std::atan2(f[1],std::hypot(f[0],f[2]));
        body=-std::atan2(b[0],b[2]);
        return std::isfinite(body);
    }
};
struct CameraProbe {
    HWND window{};
    POINT base{};
    bool down{},running{},passed{},right{};
    unsigned step{},updates{};
    CameraReading origin{},last{},horizontal{},vertical{};
    ULONGLONG start{},due{},fresh{};
    char summary[256]{"No camera measurement yet."};
    static constexpr float deg=57.295779513f;
    float maxBody{},maxYaw{},maxPitch{},gainX{},gainY{};
    void begin(ULONGLONG now,bool testRight=false) {
        *this={};
        right=testRight;
        running=true;start=now;due=now+350;
    }
    bool locate(AddonAPI_t* api) {
        auto* swap=static_cast<IDXGISwapChain*>(api->SwapChain);
        DXGI_SWAP_CHAIN_DESC d{};
        RECT rc{};CURSORINFO info{sizeof(CURSORINFO)};
        if(!swap || FAILED(swap->GetDesc(&d)) || !d.OutputWindow || GetForegroundWindow()!=d.OutputWindow ||
           !GetCursorInfo(&info) || info.flags!=CURSOR_SHOWING) return false;
        window=d.OutputWindow;base=info.ptScreenPos;
        return ScreenToClient(window,&base) && GetClientRect(window,&rc) &&
               base.x>=64 && base.y>=64 && base.x+64<rc.right && base.y+64<rc.bottom;
    }
    bool post(AddonAPI_t* api,UINT message,int x=0,int y=0) const {
        const auto state=message==WM_LBUTTONUP ? 0u : (right ? MK_RBUTTON : MK_LBUTTON);
        if(right && message==WM_LBUTTONDOWN) message=WM_RBUTTONDOWN;
        if(right && message==WM_LBUTTONUP) message=WM_RBUTTONUP;
        return window && api->WndProc_SendToGameOnly && api->WndProc_SendToGameOnly(
            window,message,state,MAKELPARAM(base.x+x,base.y+y))!=0;
    }
    bool release(AddonAPI_t* api) {
        if(!down) return true;
        if(!post(api,WM_LBUTTONUP)) return false;
        down=false;
        return true;
    }
    void stop(AddonAPI_t* api,const char* reason) {
        if(!release(api)) {reason="Release failed";passed=false;}
        running=false;
        std::snprintf(summary,sizeof summary,
            "%s | step %u | updates %u | max yaw %.3f pitch %.3f body %.3f | end %.3f %.3f | deg/px %.4f %.4f",
            reason,step,updates,maxYaw*deg,maxPitch*deg,maxBody*deg,
            CameraReading::delta(last.yaw,origin.yaw)*deg,(last.pitch-origin.pitch)*deg,gainX*deg,gainY*deg);
    }
    // Out, dwell, back on each axis. Require a response on X before Y.
    void tick(AddonAPI_t* api,ULONGLONG now,bool safe) {
        if(!running) {release(api);return;}
        CameraReading r;
        auto* swap=static_cast<IDXGISwapChain*>(api->SwapChain);
        if(!safe || !swap || !api->WndProc_SendToGameOnly || !r.read(api) ||
           now-start>3400 || (window && GetForegroundWindow()!=window)) return stop(api,"Cancelled");
        if(!step && now<due) return;
        if(!step) {
            if(!locate(api)) return stop(api,"Free cursor required in game");
            origin=last=r;fresh=now;
            if(!post(api,WM_LBUTTONDOWN)) return stop(api,"Game queue unavailable");
            down=true;step=1;due=now+60;return;
        }
        if(r.tick!=last.tick) {fresh=now;++updates;}
        last=r;
        if(now-fresh>220) return stop(api,"Stale camera");
        maxBody=std::max(maxBody,std::abs(CameraReading::delta(r.body,origin.body)));
        maxYaw=std::max(maxYaw,std::abs(CameraReading::delta(r.yaw,origin.yaw)));
        maxPitch=std::max(maxPitch,std::abs(r.pitch-origin.pitch));
        if(maxBody>.01f || maxYaw>.40f || maxPitch>.32f) return stop(api,"Unexpected motion");
        if(now<due) return;
        if(step==7) {
            horizontal=r;gainX=CameraReading::delta(r.yaw,origin.yaw)/48;
        }
        if(step==13 && right) return stop(api,maxYaw<.001f?"RMB no response":"RMB moves camera");
        if(step==13 && (std::abs(gainX)<.0001f || std::abs(CameraReading::delta(r.yaw,origin.yaw))>.04f ||
                        std::abs(r.pitch-origin.pitch)>.02f)) {
            return stop(api,maxYaw<.001f?"No camera response":"Unstable horizontal response");
        }
        if(step==19) {vertical=r;gainY=(r.pitch-origin.pitch)/36;}
        if(step==25) {
            if(!release(api)) return stop(api,"Release failed");
            ++step;due=now+240;return;
        }
        if(step==26) {
            passed=updates>8 && std::abs(gainY)>.0001f &&
                   std::abs(CameraReading::delta(r.yaw,origin.yaw))<.04f && std::abs(r.pitch-origin.pitch)<.04f &&
                   std::abs(CameraReading::delta(vertical.yaw,origin.yaw))<.04f;
            return stop(api,passed?"Camera responds":"Unstable vertical response");
        }
        const int n=int(step);
        const int dx=n<=12 ? 8*std::min(n,12-n) : 0;
        const int dy=n>12 ? 6*std::min(n-12,24-n) : 0;
        if(!post(api,WM_MOUSEMOVE,dx,dy)) return stop(api,"Move failed");
        due=now+(step%6?24:200);++step;
    }
};
} // namespace vr
