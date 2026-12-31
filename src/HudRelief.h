#pragma once
#include "HudPlacement.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace vr {
// Owned by the completed HUD transfer. Coordinates are always native desktop
// pixels, half open, with the same origin as the unmodified game hit test.
// There is deliberately no object, label, or tooltip string in this packet.
struct HudRelief {
    static constexpr unsigned limit=4;
    static constexpr unsigned columns=96,rows=64;
    static constexpr float menuRise=.030f,dialogRise=.045f;
    struct Area {
        unsigned l{},t{},r{},b{};
        float rise{}; // positive for the late window strip, negative for the base page
        bool shortcut{}; // proven action rows, never a tooltip, dimmer or search box
    };
    Area regions[limit]{};
    unsigned count{};
    void clear() noexcept {*this={};}
    bool add(unsigned l,unsigned t,unsigned r,unsigned b,float strength,bool late,bool shortcut=false) noexcept {
        if(l>=r || t>=b || r>8192 || b>8192 || !(strength>0 && strength<=.05f))return false;
        for(unsigned i=0;i<count;++i){
            auto& a=regions[i];
            if(a.l==l && a.t==t && a.r==r && a.b==b && (a.rise>0)==late) {
                if(std::abs(a.rise)<strength)a.rise=late?strength:-strength;
                a.shortcut|=late && shortcut;
                return true;
            }
        }
        if(count>=limit)return false;
        regions[count++]={l,t,r,b,late?strength:-strength,late && shortcut};
        return true;
    }
    bool popup(unsigned l,unsigned t,unsigned r,unsigned b) noexcept {
        return add(l,t,r,b,menuRise,true);
    }
    bool modal(unsigned l,unsigned t,unsigned r,unsigned b,bool late) noexcept {
        return add(l,t,r,b,dialogRise,late);
    }
    // Normalized patch constants are shared by the submitted artwork and
    // contact. The shoulder joins a baked-in parent without cutting holes or
    // duplicating ink. It extends just over one mesh cell beyond the frame.
    // Negative entries address base art, never a label or its hidden page.
    struct Profile {
        float box[limit][4]{};
        float rise[limit]{};
        bool active() const noexcept {return rise[0]!=0;}
        // A very small panel, lifted and bowed close to the head, can
        // turn a joining triangle edge-on during a normal seated lean.
        // Estimate the clearance at each corner, midside and centre.
        // The guard depends only on placement. It never pumps with
        // head movement or makes a different choice for the second eye.
        Profile seated(const HudPlacement& panel) const noexcept {
            using P=HudPlacement::Point;
            const auto sub=[](P a,P b){return P{a.x-b.x,a.y-b.y,a.z-b.z};};
            const auto dot=[](P a,P b){return a.x*b.x+a.y*b.y+a.z*b.z;};
            const auto cross=[](P a,P b){return P{a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};};
            // P, P+u, P+v are a local cell. A plane at distance D from
            // the seat can change winding only for eyes at least D away.
            // In reciprocal range, k=r/(1-r), the plane normal becomes
            // (1+k)N + dk/du (v x P) + dk/dv (P x u). For r<=5%,
            // k<=1.053r and the shoulder slope is <=1.2r/.95^2 per cell.
            const auto allowance=[&](float x,float y){
                constexpr float eyeRadius=.36f;
                const auto p=panel.placed(x,y);
                const auto u=sub(panel.placed(x+1.f/columns,y),p);
                const auto v=sub(panel.placed(x,y+1.f/rows),p);
                const auto n=cross(u,v),a=cross(v,p),b=cross(p,u);
                const float norm=std::sqrt(dot(n,n));
                const float gradient=std::sqrt(dot(a,a)+dot(b,b)+2*std::abs(dot(a,b)));
                if(!(norm>0))return 0.f;
                return (std::abs(dot(p,n))/eyeRadius-norm)/(1.053f*norm+1.33f*gradient);
            };
            float gain=1;
            for(unsigned i=0;i<limit && rise[i]!=0;++i){
                const auto& a=box[i];
                const float l=std::max(0.f,a[0]-2.f/columns),t=std::max(0.f,a[1]-2.f/rows);
                const float r=std::min(1.f-1.f/columns,a[2]+2.f/columns);
                const float bottom=std::min(1.f-1.f/rows,a[3]+2.f/rows);
                for(float x:{l,(l+r)*.5f,r})for(float y:{t,(t+bottom)*.5f,bottom})
                    gain=std::min(gain,allowance(x,y)/std::abs(rise[i]));
            }
            if(!(gain>0))return {};
            auto result=*this;
            if(gain<1)for(float& value:result.rise)value*=gain;
            return result;
        }
        // +1 window strip, -1 primary sheet, 0 combined detector diagnostic.
        // The shader also evaluates vertices exactly on the right/bottom edge.
        float strength(float u,float v,int page) const noexcept {
            float value=0;
            for(unsigned i=0;i<limit && rise[i]!=0;++i){
                const auto& a=box[i];
                const float dx=std::max(a[0]-u,u-a[2])*columns;
                const float dy=std::max(a[1]-v,v-a[3])*rows;
                float wall=std::clamp(1-.8f*std::max(dx,dy),0.f,1.f);
                const float amplitude=page ? page*rise[i]:std::abs(rise[i]);
                value=std::max(value,amplitude*wall*wall*(3-2*wall));
            }
            return value;
        }
        float scale(float u,float v) const noexcept {
            return u>=0 && u<1 && v>=0 && v<1 ? 1-strength(u,v,0):1.f;
        }
        // HudDraw::partition clips global columns and splits each source
        // band into integer-height strips. Interpolate the actual homogeneous
        // coefficient on the TR--BL triangle, not the continuous shoulder.
        template<class Rect>
        float contact(float u,float v,unsigned w,unsigned h,Rect a,int page) const noexcept {
            if(!w || !h || a.l>=a.r || a.t>=a.b || a.r>w || a.b>h ||
               !(u>=float(a.l)/w && u<float(a.r)/w && v>=float(a.t)/h && v<float(a.b)/h))return 1;
            constexpr float step=1.f/columns;
            const unsigned col=std::min(unsigned(u*columns),columns-1);
            const float x0=std::max(float(a.l)/w,col*step),x1=std::min(float(a.r)/w,(col+1)*step);
            const unsigned span=a.b-a.t,n=(span*rows+h-1)/h;
            const unsigned row=std::clamp(unsigned(v*h),a.t,a.b-1)-a.t;
            const unsigned j=((row+1)*n-1)/span;
            const float y0=float(a.t+span*j/n)/h,y1=float(a.t+span*(j+1)/n)/h;
            if(!(x1>x0 && y1>y0))return 1;
            const float x=std::clamp((u-x0)/(x1-x0),0.f,1.f),y=std::clamp((v-y0)/(y1-y0),0.f,1.f);
            const auto offset=[&](float s,float t) {
                const float k=strength(s,t,page);
                return k/(1-k); // same seatOrigin multiplier as HudDraw.hlsl
            };
            const float tr=offset(x1,y0),bl=offset(x0,y1);
            const float d=x+y<=1 ? (1-x-y)*offset(x0,y0)+x*tr+y*bl :
                                   (1-y)*tr+(1-x)*bl+(x+y-1)*offset(x1,y1);
            return 1.f/(1.f+d);
        }
    };
    Profile profile(unsigned w,unsigned h,unsigned extra,bool late) const noexcept {
        Profile out{};
        if(!count || count>limit || !w || !h || w>8192 || h>8192 || extra>h)return out;
        unsigned used=0;
        for(unsigned i=0;i<count;++i){
            const auto& a=regions[i];
            if(a.r>w || a.b>h || a.l>=a.r || a.t>=a.b ||
               (a.rise>0 && (!late || !extra || a.t+extra<h)) ||
               !(std::abs(a.rise)>0 && std::abs(a.rise)<=.05f) ||
               (a.r-a.l>.85f*w && a.b-a.t>.85f*h))continue;
            auto& box=out.box[used];
            box[0]=float(a.l)/w;box[1]=float(a.t)/h;box[2]=float(a.r)/w;box[3]=float(a.b)/h;
            out.rise[used++]=a.rise;
        }
        return out;
    }
};
static_assert(sizeof(HudRelief::Profile)==80);
} // namespace vr
