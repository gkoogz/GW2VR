#pragma once
#include <algorithm>
#include <cstdint>
#include <cmath>
namespace vr {
struct PointerFlash {
    float x{},y{},light{};
};
// Game-client coordinates. Holding an edge must not pin the decoration
// on screen. Rearm on leaving an edge, with a little room for subpixel
// movement and a separate transition for each adjoining edge.
struct PointerBounds {
    unsigned edges{};
    uint64_t since{},generation{};
    float x{},y{};
    void sample(uint64_t now,uint64_t scene,float u,float v,unsigned w,unsigned h) noexcept {
        if(scene!=generation) {*this={};generation=scene;}
        if(!(u>=0 && u<1 && v>=0 && v<1) || w<16 || h<16) {
            since=0;
            return;
        }
        const float distances[4]={u*w,(1-u)*w,v*h,(1-v)*h};
        unsigned next=0;
        for(unsigned i=0;i<4;i++)
            if(distances[i]<=((edges&(1u<<i))?3.5f:1.1f)) next|=1u<<i;
        if(next&~edges) {
            x=next&1?0.f:next&2?1.f:u;
            y=next&4?0.f:next&8?1.f:v;
            since=now;
        }
        edges=next;
    }
    PointerFlash at(uint64_t now) const noexcept {
        if(!since || now<since || now-since>=1500) return {};
        float t=std::max(0.f,(float(now-since)-100.f)/1400.f);
        return {x,y,1-t*t*(3-2*t)};
    }
};
} // namespace vr
