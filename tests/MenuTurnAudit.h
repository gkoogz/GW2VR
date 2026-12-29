#pragma once
// Only linked into the guarded simulator. One stationary head sweep with
// the real Settings overlay. No game commands, saved preferences or images.
#include "MotionAudit.h"
#include "PanelAudit.h"
#include <cstdio>

namespace vr::audit {
class MenuTurnAudit {
    FILE* out{};
    uint64_t start{},next{};
    bool checked{},enabled{},opened{},placed{};
    unsigned samples{};
    void finish() noexcept {
        if(out) {fake::setHead({});std::fclose(out);out=nullptr;}
        enabled=false;
    }
public:
    ~MenuTurnAudit(){finish();}
    void step(bool ready,bool& visible,bool shared,bool hover,bool tracking,
              float heading,int camera,float scale,const void* mumble,const char* reason) noexcept {
        if(!checked) {
            checked=true;
            enabled=PanelAudit::requested() &&
                GetFileAttributesA(GW2VR_AUDIT_DIR "menu-turns")!=INVALID_FILE_ATTRIBUTES;
        }
        if(!enabled)return;
        const auto now=GetTickCount64();
        if(!start) {
            if(!ready || !mumble)return;
            if(!storage::reserve(1000000) || fopen_s(&out,GW2VR_AUDIT_DIR "menu-turns.tsv","wx") || !out)
                return finish();
            std::fprintf(out,"ms ready open shared hover tracking origin scale pose pitch desk camera tilt body status\n");
            start=now;
        }
        if(storage::stopped() || samples>=1500 || now-start>=20300)return finish();
        const unsigned t=unsigned(now-start);
        if(t>=1100 && ready && !opened){opened=true;visible=true;}
        // Exercise the captured-mouse path too. Position the simulator's
        // logical pointer once, using the actual layout. No OS movement,
        // physical button state or vehicle input is involved.
        if(t>=1710 && shared && visible && !placed) {
            pane::Menus layout{};
            VrMenu::boxes(layout);
            pane::Box target{};
            auto area=[](pane::Box box){return (box.u1-box.u0)*(box.v1-box.v0);};
            for(unsigned i=0;i<layout.count;++i)
                if(area(layout.boxes[i])>area(target))target=layout.boxes[i];
            RECT r{};
            const auto window=axis::gameWindow.load();
            if(area(target)>.02f && window && GetClientRect(window,&r)) {
                POINT point{LONG(.5f*(target.u0+target.u1)*r.right),
                    LONG((.25f*target.v0+.75f*target.v1)*r.bottom)};
                if(ClientToScreen(window,&point)) {
                    axis::hand.place(window,point);
                    placed=true;
                }
            }
        }
        constexpr MotionCheck::Key keys[]={
            {0,0,0},{2400,0,0},{4550,.96f,.16f},{5900,.96f,.16f},
            {9150,-.92f,-.15f},{10500,-.92f,-.15f},{14000,-2.99f,.12f},
            {15400,-2.99f,.12f},{19000,0,0},{20300,0,0}
        };
        fake::setHead(MotionCheck::path(t,keys));
        if(!mumble || now<next)return;
        next=now+25;
        float f[3]{},b[3]{};
        const auto* link=static_cast<const std::byte*>(mumble);
        std::memcpy(b,link+20,sizeof b);
        std::memcpy(f,link+568,sizeof f);
        const auto h=headSample.read();
        std::fprintf(out,"%u %u %u %u %u %u %d %.2f %.5f %.5f %.5f %.5f %.5f %.5f %.96s\n",
            t,unsigned(ready),unsigned(visible),unsigned(shared),unsigned(hover),unsigned(tracking),
            camera,scale,h.yaw,h.pitch,heading,-std::atan2(f[0],f[2]),std::atan2(f[1],std::hypot(f[0],f[2])),
            -std::atan2(b[0],b[2]),reason?reason:"");
        if(++samples%8==0)std::fflush(out);
    }
};
}
