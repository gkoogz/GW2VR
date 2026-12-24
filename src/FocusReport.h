#pragma once
// Log lines about the game in the background. They hold counts and times,
// never the name of another program.
#include "FocusWatch.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <vector>

namespace vr {
// Game thread, once per present. A game that stopped drawing altogether
// still gets its line, because the headset thread kept the time.
class FocusReport {
public:
    bool step(const FocusWatch::State& s,uint64_t now,unsigned shown,char* line,size_t size) noexcept {
        const auto last=last_;
        last_=now;
        if(!s.losses) {begun_=done_=0;return false;}
        if(s.losses!=begun_) {begun_=s.losses;posts_=0;gap_=0;shown_=shown;}
        if(s.losses==done_)return false;
        ++posts_;
        if(last && now>last)gap_=std::max(gap_,now-last);
        if(s.lost)return false;
        done_=s.losses;
        std::snprintf(line,size,"Focus returned after %.1f s. Game frames %u, longest pause %.1f s, new scenes %u, minimized %s.",
            s.lostMs*.001,posts_,gap_*.001,shown>=shown_?shown-shown_:0,s.wasMinimised?"yes":"no");
        return true;
    }
private:
    uint64_t last_{},gap_{};
    unsigned begun_{},done_{},posts_{},shown_{};
};

// How the game asked Windows for the mouse. It decides whether background
// movement can reach the game at all.
inline bool mouseRegistration(char* line,size_t size) noexcept {
    UINT count=0;
    if(GetRegisteredRawInputDevices(nullptr,&count,sizeof(RAWINPUTDEVICE))==UINT(-1) && !count)return false;
    try {
        std::vector<RAWINPUTDEVICE> all(count);
        if(count && GetRegisteredRawInputDevices(all.data(),&count,sizeof(RAWINPUTDEVICE))==UINT(-1))return false;
        // A program that also reads the keyboard this way gets no calls from a
        // keyboard hook of its own. Alt+Tab in VR depends on it.
        bool keys=false;
        for(const auto& d:all)keys|=d.usUsagePage==1 && (d.usUsage==6 || d.usUsage==7);
        for(const auto& d:all)if(d.usUsagePage==1 && d.usUsage==2) {
            std::snprintf(line,size,"Game mouse registration. Flags 0x%lX, own window %s, raw keyboard %s.",d.dwFlags,d.hwndTarget?"yes":"no",keys?"yes":"no");
            return true;
        }
    } catch(...) {return false;}
    std::snprintf(line,size,"Game mouse registration. None.");
    return true;
}
} // namespace vr
