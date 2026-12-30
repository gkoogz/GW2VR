#pragma once
#include "FrameLens.h"
#include <cstdint>

namespace vr::audit {
// Only the first profile is measured hardware. The other two are deliberately
// different stress cases for aspect ratio, asymmetric FOV, IPD and pixel load.
// Never substitute these for the OpenXR views of a player's headset.
struct TimingRig {
    unsigned id=0, width=3036, height=3036;
    unsigned hz=90;
    FrameLens lens[2]{frameLenses[0],frameLenses[1]};
    template<class Marker>
    bool select(Marker has) noexcept {
        *this={};
        const bool compact=has("compact"),tall=has("tall");
        if(compact && tall)return false;
        if(compact) {
            id=1;width=1832;height=1920;
            lens[0]={-1.04f,.93f,-1.06f,1.03f,-.030f};
            lens[1]={-.93f,1.04f,-1.06f,1.03f,.030f};
        } else if(tall) {
            id=2;width=2160;height=2400;
            lens[0]={-1.44f,1.02f,-1.38f,1.21f,-.035f};
            lens[1]={-1.02f,1.44f,-1.38f,1.21f,.035f};
        }
        constexpr struct {const char* tag; unsigned rate;} clocks[]{
            {"sixty",60},{"seventytwo",72},{"eighty",80},{"ninety",90},{"hundred",100},
            {"onetwenty",120},{"onefortyfour",144}};
        unsigned requested{};
        for(const auto& clock:clocks) {
            if(!has(clock.tag))continue;
            if(requested)return false;
            requested=clock.rate;
        }
        if(requested)hz=requested;
        return true;
    }
    // Include the widest rows and fastest clock of the motion-only host.
    static constexpr std::uint64_t paceBytes=20u<<20;
};
}
