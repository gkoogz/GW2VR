#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace vr::hud {
struct ModalBounds {
    unsigned l{},t{},r{},b{};
    explicit operator bool() const noexcept { return l<r && t<b; }
};

// Call only after broadInterface accepts a spatially coherent dimmer
// and controls. stats is the second tile plane, pitch in uint32_t words.
// Failure keeps the original full-screen modal input and flat drawing.
inline ModalBounds modalBounds(const std::uint32_t* stats,unsigned pitch,
                               unsigned width,unsigned height,unsigned peak) noexcept {
    if(!stats || width<64 || height<64 || width>8192 || height>8192 ||
       peak>=64 || !(peak&31u))return {};
    const unsigned w=(width+3)/4,h=(height+3)/4,shift=(peak&32u)?21:16;
    if(pitch<w)return {};
    auto solid=[&](unsigned x,unsigned y) {
        const auto word=stats[std::size_t(y)*pitch+x];
        const unsigned n=(word>>shift)&31u;
        // Same votes as the parent's 'inside'. The other layer, faint
        // ink sentinel, name mask, empty tiles and all veil codes abstain.
        return !(word>>26) && n>=12 && n<=16;
    };
    struct Span {
        unsigned lo,hi;
        unsigned size() const { return hi-lo; }
    };
    // Vote across a line, so a neutral patch in a dark dialog cannot
    // stop the scan on the first dimmer-like tile. Never join islands
    // across a missing line. A thin attached control has too few votes.
    auto support=[&](bool rows,unsigned at,Span across) {
        const unsigned n=(std::min)(31u,across.size());
        unsigned hits=0;
        for(unsigned i=0;i<n;++i) {
            const unsigned p=across.lo+(2*i+1)*across.size()/(2*n);
            hits+=rows ? solid(p,at) : solid(at,p);
        }
        return n ? hits*100/n : 0u;
    };
    auto span=[&](bool rows,Span across) {
        const unsigned end=rows?h:w,mid=end/2;
        if(support(rows,mid,across)<=50)return Span{mid,mid};
        unsigned lo=mid,hi=mid+1;
        while(lo && support(rows,lo-1,across)>50)--lo;
        while(hi<end && support(rows,hi,across)>50)++hi;
        return Span{lo,hi};
    };
    const unsigned half=(std::min)(15u,(std::max)(4u,w/20));
    Span y=span(true,{w/2-half,w/2+half});
    Span x=span(false,y);
    y=span(true,x);
    x=span(false,y);
    const unsigned dx=x.size(),dy=y.size();
    // A compact central prompt, with four independently supported edges.
    // Keep a margin for probing the immediately adjacent exterior.
    if(dx<20 || dy<9 || dx*3>w*2 || dy*5>h*3 || dx*5<dy*6 || dx>dy*8 ||
       !x.lo || !y.lo || x.hi>=w || y.hi>=h ||
       w/2-x.lo<dx/4 || x.hi-w/2<dx/4 || h/2-y.lo<dy/4 || y.hi-h/2<dy/4)return {};
    auto edges=[&](bool rows,Span axis,Span across) {
        return support(rows,axis.lo,across)>=66 && support(rows,axis.hi-1,across)>=66 &&
               support(rows,axis.lo-1,across)<=33 && support(rows,axis.hi,across)<=33;
    };
    if(!edges(true,y,x) || !edges(false,x,y))return {};
    unsigned fill=0;
    for(unsigned i=0;i<15;++i)fill+=support(true,y.lo+(2*i+1)*dy/30,x);
    if(fill<15*75)return {};
    return {4*x.lo,4*y.lo,4*x.hi,4*y.hi};
}
} // namespace vr::hud
