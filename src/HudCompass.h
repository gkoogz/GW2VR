#pragma once
#include "HudFrame.h"

namespace vr {

// The compass arrives in one opaque draw. Carry three extra votes in the
// already reserved fixed-ink sentinel (17..31) of each compass cell. They
// never occupy the depth, letter, window, coverage, dimmer or click bits.
// Retain compact high-contrast symbols with a dark outline. Do not lift
// a coastline, broad terrain colours, long roads or an entire map.
class HudCompass {
    std::vector<uint8_t> flags_;
    std::vector<unsigned> visits_;
    static constexpr unsigned color=2,edge=4,white=8,seen=16;
public:
    unsigned apply(HudFrame& f,HudFrame::Area a,const uint32_t* first,unsigned pitch,
                   const uint32_t* stats) noexcept {
        if(f.modal || !first || !stats || !f.tileStats || pitch<(f.width+3)/4 ||
           a.l>=a.r || a.t>=a.b || a.r>f.width || a.b>f.height ||
           (a.l|a.t|a.r|a.b)%4!=0)return 0;
        const unsigned w=(a.r-a.l)/4,h=(a.b-a.t)/4;
        const auto pane=f.compass.r && f.lowerWindow?f.windowArea():HudFrame::Area{};
        if(pane.l<=a.l && pane.r>=a.r && pane.t<=a.t && pane.b>=a.b)return 0;
        if(w<8 || h<8 || w>768 || h>768 || f.compassTiles!=w*h)return 0;
        try {flags_.resize(w*h);visits_.resize(w*h);}catch(...){return 0;}
        unsigned seeds=0;
        for(unsigned y=0;y<h;++y){
            const auto offset=size_t(y+a.t/4)*pitch+a.l/4;
            for(unsigned x=0;x<w;++x){
                const unsigned n=(first[offset+x]>>16)&31u;
                if(n!=17 && n!=18)return 0;
                const auto code=(stats[offset+x]>>16)&31u;
                const auto bits=code>=17 && (code&1)?code&14u:0;
                flags_[y*w+x]=uint8_t(bits);
                seeds+=!!(bits&(color|white));
            }
        }
        if(!seeds || seeds>w*h/3)return 0;
        unsigned found=0;
        for(unsigned k=0;k<w*h && found<128;++k){
            if(!(flags_[k]&(white|color)) || (flags_[k]&seen))continue;
            visits_[0]=k;flags_[k]|=seen;
            unsigned count=1,l=k%w,t=k/w,r=l,b=t,colored=0;
            for(unsigned i=0;i<count;++i){
                const auto at=visits_[i],x=at%w,y=at/w;
                l=std::min(l,x);t=std::min(t,y);r=std::max(r,x);b=std::max(b,y);
                colored+=!!(flags_[at]&color);
                for(unsigned yy=y?y-1:0;yy<=std::min(y+1,h-1);++yy)
                for(unsigned xx=x?x-1:0;xx<=std::min(x+1,w-1);++xx){
                    const unsigned z=yy*w+xx;
                    if((flags_[z]&(color|white)) && !(flags_[z]&seen)){
                        flags_[z]|=seen;
                        visits_[count++]=z;
                    }
                }
            }
            const unsigned sx=r-l+1,sy=b-t+1;
            // Both axes must show ink. Thin neutral text and the clock
            // along the lower edge are not location markers.
            if(count<(colored?3u:7u) || sx<2 || sy<2 || sx>12 || sy>12 ||
               std::max(sx,sy)*4>std::min(sx,sy)*7 || count*3<sx*sy ||
               !l || !t || r+1>=w || b+1>=h)continue;
            unsigned dark=0,sides=0;
            for(unsigned y=t-1;y<=b+1;++y)for(unsigned x=l-1;x<=r+1;++x){
                if(!(flags_[y*w+x]&edge))continue;
                dark++;
                if(x<=l)sides|=1;
                if(x>=r)sides|=2;
                if(y<=t)sides|=4;
                if(y>=b)sides|=8;
            }
            if(sides!=15 || dark<std::max(sx,sy))continue;
            const float x=float(a.l+2*(l+r+1)),y=float(a.t+2*(t+b+1));
            const float radius=2.f*std::max(sx,sy)+5;
            if(x-radius<a.l || y-radius<a.t || x+radius>a.r || y+radius>a.b)continue;
            // Never bend a fragment of an icon around the front window.
            // Include a full bilinear footprint in the exclusion.
            const float pad=std::max({4.f,float(f.width)/HudDetail::maxColumns,
                                     float(f.height)/HudDetail::maxRows});
            if(pane.r && x+radius+pad>pane.l && x-radius-pad<pane.r &&
               y+radius+pad>pane.t && y-radius-pad<pane.b)continue;
            found+=f.detail.add(f.width,f.height,HudDetail::Marker,x,y,radius,radius);
        }
        return found;
    }
};
} // namespace vr
