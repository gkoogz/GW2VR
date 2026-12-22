#pragma once
#include <array>

namespace vr {
// Each bit is a small region checked against the CURRENT desktop frame.
// Remember only rejected sites, never permission to start a drag.
class OrbitSites {
    unsigned rejected{},chosen{};
public:
    struct Offset {int x,y;};
    // A crowd can cover the entire inner grid with moving nameplates.
    // The remaining rows stay in the middle third, away from permanent
    // edge controls. No site is usable until the current frame agrees.
    static constexpr unsigned count=21;
    static constexpr std::array<Offset,count> pattern(int width,int height) noexcept {
        const int step=height<640?height/10:64;
        const int a=width/12,b=height/8,x=width/7,y=height/6;
        return {{{0,0},{0,-step},{0,step},{-step,0},{step,0},
                 {-step,-step},{step,-step},{-step,step},{step,step},
                 {0,-b},{0,b},{-a,-b},{a,-b},{-a,b},{a,b},
                 {0,-y},{0,y},{-x,-y},{x,-y},{-x,y},{x,y}}};
    }
    static constexpr bool contains(int width,int height,int x,int y) noexcept {
        for(auto q:pattern(width,height))if(q.x==x && q.y==y)return true;
        return false;
    }
    unsigned choose(unsigned clear) noexcept {
        if(!clear) {chosen=0;return 0;}
        if(!(clear&~rejected)) rejected=0;
        const unsigned fresh=clear&~rejected;
        chosen=fresh&(~fresh+1u);
        return chosen;
    }
    void missed() noexcept {rejected|=chosen;chosen=0;}
    void reset() noexcept {rejected=chosen=0;}
};
}
