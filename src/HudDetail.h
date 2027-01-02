#pragma once
#include "HudPlacement.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vr {

// The art remains on its native page, with no repeated icon, cut edge or
// rectangular cut-out around a slot. The two bytes describe the fractional
// approach towards the viewer at one location on the unraised page. They
// are attached to that exact HUD snapshot, including width and generation.
// The same samples drive the ray tip and the inverse stereo projection.
struct HudDetail {
    enum Kind : unsigned { Globe, Marker, Tab, Item, Kinds };
    struct Pixel {uint8_t desk{},panel{};};
    static_assert(sizeof(Pixel)==2);
    // A step is 1/8000 of the local eye-to-page range. Keep the tallest
    // detail below even the first popup (3%). One encoding for both
    // stereo paths and the tip of the ray, independent of eye resolution.
    static constexpr float unit=1.f/8000.f;
    static constexpr unsigned levels[Kinds]{224,160,200,176}; // 2.8%, 2%, 2.5%, 2.2%
    static_assert(255*unit<.05f);
    static constexpr unsigned maxColumns=1024,maxRows=640;
    unsigned nx{},ny{},count[Kinds]{};
    std::vector<Pixel> field;
    bool active() const noexcept {return nx && ny && field.size()==size_t(nx)*ny;}
    void clear() noexcept {nx=ny=0;for(auto& c:count)c=0;field.clear();}
    // Do not attach relief to an unusually narrow or tiny desk at the same
    // strength as a full-size one. This depends on placement, never gaze.
    static float gain(const HudPlacement& q) noexcept {
        const float span=std::min(q.halfWidth,q.halfHeight*1.4f)*q.metres;
        return span>0?std::min(1.f,span/.9f):0;
    }
    bool ready(unsigned w,unsigned h) noexcept {
        if(!w || !h || w>8192 || h>8192)return false;
        const unsigned x=std::min(maxColumns,(w+3)/4),y=std::min(maxRows,(h+3)/4);
        if(active())return x==nx && y==ny;
        try {field.assign(size_t(x)*y,{});}
        catch(...) {clear();return false;}
        nx=x;ny=y;
        return true;
    }

    // Regions are measured in game pixels, before any headset transform.
    // A cosine-like shoulder keeps the frame of a slot joined to its parent.
    // A gap between adjacent slots is still at the parent's original depth.
    bool add(unsigned w,unsigned h,Kind kind,float x,float y,float rx,float ry) noexcept {
        if(kind>=Kinds || !(x>=0 && y>=0 && x<w && y<h &&
            rx>=4 && ry>=4 && rx<=w*.25f && ry<=h*.25f) || !ready(w,h))return false;
        const float sx=float(nx)/w,sy=float(ny)/h;
        const int l=std::max(0,int((x-rx)*sx)),t=std::max(0,int((y-ry)*sy));
        const int r=std::min(int(nx),int((x+rx)*sx)+1),b=std::min(int(ny),int((y+ry)*sy)+1);
        const bool round=kind==Globe || kind==Marker;
        const float shoulder=kind==Globe?.36f:(kind==Marker?.68f:.55f);
        // Small icons have less room to return to the backing surface.
        // Bound the slope in page space, before any eye or gaze transform.
        const float limit=(kind==Marker?3.f:2.75f)*std::min(rx/w,ry/h);
        const float peak=std::min(float(levels[kind]),limit/unit);
        bool touched=false;
        for(int j=t;j<b;++j)for(int i=l;i<r;++i){
            const float u=std::abs((i+.5f)/sx-x)/rx,v=std::abs((j+.5f)/sy-y)/ry;
            const float distance=round?std::sqrt(u*u+v*v):std::max(u,v);
            const float k=std::clamp((1.f-distance)/shoulder,0.f,1.f);
            auto& texel=field[size_t(j)*nx+i];
            auto& channel=kind>=Tab?texel.panel:texel.desk;
            const auto level=uint8_t(.5f+peak*k*k*(3-2*k));
            if(level>channel){channel=level;touched=true;}
        }
        if(touched)++count[kind];
        return touched;
    }
    // A higher window can completely cover a stamped slot. A later menu
    // on this same page already has its own larger lift. Erase only the
    // relief, never its ink or the coordinates used for input.
    void flatten(float left,float top,float right,float bottom,bool late) noexcept {
        if(!active() || !(left<right && top<bottom))return;
        const int x0=int(std::clamp(left,0.f,1.f)*nx),y0=int(std::clamp(top,0.f,1.f)*ny);
        const int x1=int(std::ceil(std::clamp(right,0.f,1.f)*nx)),y1=int(std::ceil(std::clamp(bottom,0.f,1.f)*ny));
        for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){
            auto& p=field[size_t(y)*nx+x];
            (late?p.panel:p.desk)=0;
        }
    }

    // D3D linear-clamp, evaluated at the cursor's original desktop UV.
    float height(float u,float v,bool late) const noexcept {
        if(!active() || !(u>=0 && u<1 && v>=0 && v<1))return 0;
        const float x=std::max(0.f,u*nx-.5f),y=std::max(0.f,v*ny-.5f);
        const unsigned i=unsigned(x),j=unsigned(y),r=std::min(i+1,nx-1),b=std::min(j+1,ny-1);
        const auto row=[&](size_t a) {
            const auto& p=field[a*nx+i];const auto& q=field[a*nx+r];
            const float l=late?p.panel:p.desk;
            return l+(x-i)*((late?q.panel:q.desk)-l);
        };
        const float top=row(j);
        return unit*(top+(y-j)*(row(b)-top));
    }
};
} // namespace vr
