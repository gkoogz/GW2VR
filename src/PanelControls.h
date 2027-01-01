#pragma once
#include "HudFrame.h"
#include "HudWindows.h"
#include "PanelLocator.h"
#include <cmath>

namespace vr::panels {

// Screen-space controls on the late page. A stationary texture ID, English
// text or a particular character is never required. Each record comes from
// the same ordered draw list as the late-window pixels. Other surfaces
// (world labels, the full map, skills) are not candidates.
struct Controls {
    struct Sprite {Box at{},clip{};unsigned stamp{},w{},h{};};
    static constexpr unsigned limit=1024;
    Sprite drawn[limit]{};
    unsigned used{};
    bool overflow{};
    void record(Box at,Box clip,unsigned order,unsigned w,unsigned h) noexcept {
        if(at.empty() || clip.empty() || !at.meets(clip) || !w || !h)return;
        if(used>=limit){overflow=true;return;}
        drawn[used++]={at,clip,order,w,h};
    }
    static float cx(Box a) noexcept {return (a.l+a.r)*.5f;}
    static float cy(Box a) noexcept {return (a.t+a.b)*.5f;}
    static bool square(Box a,float half) noexcept {
        return a.width()>=half && a.height()>=half && away(a.width(),a.height())<1.75f;
    }
    bool covered(const Sprite& target,float x,float y,float side) const noexcept {
        for(unsigned j=used;j;){
            const auto& a=drawn[--j];
            if(a.stamp<=target.stamp)break;
            if(a.at.width()<2.2f*side || a.at.height()<1.6f*side)continue;
            if(x>=a.at.l && x<a.at.r && y>=a.at.t && y<a.at.b &&
               x>=a.clip.l && x<a.clip.r && y>=a.clip.t && y<a.clip.b)return true;
        }
        return false;
    }
    // A selected tab is the single wide tooth against the discontinuity
    // in the vertical rail. The glyph at its centre can arrive several
    // hundred sprites later. An isolated square never selects a tab.
    bool tab(const Sprite& s,float& x,float& y,float& half) const noexcept {
        const auto a=s.at;
        const float step=a.height();
        if(s.w!=s.h || s.w<512 || !(step>=19 && step<=128 &&
           a.width()>1.70f*step && a.width()<2.04f*step))return false;
        const float tol=std::max(1.6f,step*.05f);
        float axis=0;unsigned matched=0;
        for(unsigned j=0;j<used;++j){
            const auto& d=drawn[j];
            if(d.stamp>=s.stamp)break;
            if(d.w!=512 || d.h!=64 || away(d.at.r,a.r)>tol ||
               away(d.at.width(),step*.96f)>tol)continue;
            if(away(d.at.b,a.t)<=tol)matched|=1;
            if(away(d.at.t,a.b)<=tol)matched|=2;
            axis=cx(d.at);
        }
        if(!matched)return false;
        bool icon=false;int other=0;
        for(unsigned j=0;j<used;++j){
            const auto& d=drawn[j];
            const float size=d.at.width();
            if(d.w!=d.h || d.w<16 || d.w>128 || size<step*.55f ||
               size>step*.9f || !square(d.at,10) || away(cx(d.at),axis)>tol)continue;
            const float i=(cy(d.at)-cy(a))/step;
            if(std::abs(i)<.09f)icon=true;
            else if(std::abs(i-std::round(i))<.1f && std::abs(i)<24)++other;
        }
        if(!icon || !other)return false;
        x=axis;y=cy(a);half=step*.51f;
        return true;
    }

    void apply(HudFrame& f,const uint32_t* votes,unsigned pitch,bool detailed) const noexcept {
        if(overflow || used<3 || f.modal || !f.lowerWindow || !f.width || !f.height ||
           !f.extraRows || f.extraRows>f.height || !votes || pitch<(f.width+3)/4)return;
        const auto bounds=f.windowArea();
        const auto visible=[&](const Sprite& s,float x,float y,float side){
            const float r=.32f*side;
            const Box core{x-r,y-r,x+r,y+r};
            if(!core.inside(s.clip,0) || core.l<bounds.l || core.t<bounds.t ||
               core.r>bounds.r || core.b>bounds.b || covered(s,x,y,side))return false;
            return painted(f,votes,pitch,detailed,unsigned(core.l),unsigned(core.t),
                           unsigned(core.r+.99f),unsigned(core.b+.99f),false);
        };
        // Near-concentric icon, slot, rarity border and shine must travel
        // together. Store the last contributor as the paint-order witness.
        struct Cell {float x{},y{},side{};unsigned layers{},last{};};
        Cell cells[limit];
        unsigned n=0;
        for(unsigned i=0;i<used;++i){
            const auto& d=drawn[i];
            float x=0,y=0,r=0;
            if(tab(d,x,y,r)){
                if(visible(d,x,y,2*r))f.detail.add(f.width,f.height,HudDetail::Tab,x,y,r,r);
                continue;
            }
            const auto a=d.at;
            if(d.w!=d.h || (d.w!=64 && d.w!=128 && d.w!=256) ||
               !square(a,20) || a.width()>170 || !a.inside(d.clip,2))continue;
            x=cx(a);y=cy(a);
            bool known=false;
            for(unsigned j=n;j;){
                auto& e=cells[--j];
                if(away(e.x,x)>1.6f || away(e.y,y)>1.6f)continue;
                ++e.layers;e.last=i;e.side=std::max(e.side,a.width());known=true;
                break;
            }
            if(!known)cells[n++]={x,y,a.width(),1,i};
        }
        for(unsigned i=0;i<n;++i){
            const auto& c=cells[i];
            unsigned neighbours=0;
            float spacing=c.side;
            for(unsigned j=0;j<n;++j){
                if(i==j)continue;
                const auto& d=cells[j];
                if(away(c.side,d.side)>c.side*.22f)continue;
                const float dx=d.x-c.x,dy=d.y-c.y;
                const float pitchPx=std::max(std::abs(dx),std::abs(dy));
                if(std::min(std::abs(dx),std::abs(dy))>c.side*.08f ||
                   pitchPx<c.side*.62f || pitchPx>c.side*1.5f)continue;
                neighbours|=std::abs(dx)>std::abs(dy)?(dx<0?1u:2u):(dy<0?4u:8u);
                spacing=std::min(spacing,pitchPx);
            }
            // Accept a lattice, or a run of layered equipment slots.
            // Reject lone portraits, buttons, scroll bars and lists of text.
            const bool grid=(neighbours&3) && (neighbours&12);
            const bool row=neighbours && c.layers>=2;
            if(!(grid || row) || !visible(drawn[c.last],c.x,c.y,spacing))continue;
            const float r=spacing*.49f;
            f.detail.add(f.width,f.height,HudDetail::Item,c.x,c.y,r,r);
        }
    }
};
} // namespace vr::panels
