#pragma once
#include "HudFrame.h"
#include "PanelLocator.h"

namespace vr {
// Tiny single-frame witness for the central globe. The same two concentric
// squares recur through its backing, glass, health paint and frame. A
// cooldown icon or a single round picture is not sufficient evidence.
struct HudGlobe {
    struct Ring {float x{},y{},size{};unsigned repeats{};};
    static constexpr unsigned limit=48,step=512;
    Ring rings[8]{};
    unsigned n{};
    void offer(unsigned w,unsigned h,const panels::Box& a) noexcept {
        const float x=(a.l+a.r)*.5f,y=(a.t+a.b)*.5f,s=a.width();
        if(!(w && h && s>=40 && s<w*.28f && s<h*.33f &&
            std::abs(s-a.height())<=1.1f && std::abs(x-.5f*w)<=std::max(2.f,.014f*s) &&
            y>h*.70f && y<h && h-y>s*.24f && h-y<s*.83f))return;
        for(unsigned j=0;j<n;++j) {
            auto& b=rings[j];
            if(std::abs(x-b.x)<=1.1f && std::abs(y-b.y)<=1.1f && std::abs(s-b.size)<=1.1f){
                ++b.repeats;
                return;
            }
        }
        if(n<std::size(rings))rings[n++]={x,y,s,1};
    }
    void apply(HudFrame& f) const noexcept {
        if(f.modal || !f.width || !f.height)return;
        for(unsigned i=0;i<n;++i)for(unsigned j=0;j<n;++j){
            const auto& a=rings[i];const auto& b=rings[j];
            if(a.repeats>=2 && b.repeats>=2 && a.size>=b.size*1.11f && a.size<=b.size*1.20f &&
               std::abs(a.x-b.x)<1.6f && std::abs(a.y-b.y)<1.6f) {
                const float r=.435f*b.size;
                f.detail.add(f.width,f.height,HudDetail::Globe,b.x,b.y,r,r);
                return;
            }
        }
    }
};
} // namespace vr
