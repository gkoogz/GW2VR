#pragma once
#include "Observer.h"
#include "PointerField.h"

namespace vr {
struct PointerFrustum {
    float left{},right{},up{},down{};
    // Both eyes must be able to see the point. FOV angles can be
    // quite asymmetric even on headsets with square swapchains.
    template<class Fov> static PointerFrustum common(const Fov& l,const Fov& r) noexcept {
        const float a=-std::max(l.left,r.left),b=std::min(l.right,r.right);
        const float c=std::min(l.up,r.up),d=-std::max(l.down,r.down);
        for(float angle:{a,b,c,d})
            if(!(angle>.20f && angle<1.52f)) return {};
        // Reserve room for the body of the wedge at the lens rim.
        return {std::tan(a-.025f),std::tan(b-.025f),std::tan(c-.025f),std::tan(d-.025f)};
    }

    bool valid() const noexcept {
        for(float v:{left,right,up,down})
            if(!(v>0 && std::isfinite(v))) return false;
        return true;
    }
    // Leave normal desk motion alone. As a held ray leaves the visible
    // area, ease it into the outer margin of the visor. The original desk
    // direction is never modified. Return through exactly the same arc.
    bool guide(const float* r,float* ray,float& inverse,Lens lens,float u,float v,
               float margin=.16f) const noexcept {
        auto dot=[&](int i){return ray[0]*r[i]+ray[1]*r[i+1]+ray[2]*r[i+2];};
        const float x=dot(0),y=dot(3),z=dot(6);
        const bool calibrated=left>0;
        const float horizontal=x<0?left:right,vertical=y<0?down:up;
        const float side=calibrated ? std::max(std::abs(x)/horizontal,std::abs(y)/vertical) : std::hypot(x,y);
        // Share the correction over the outer part of the image. A
        // narrow band pins the whole edge to every small head movement.
        const float inside=calibrated?1.f-margin:.90f,soft=calibrated?margin:.15f;
        if(side<=inside*z) return false;
        const float miss=side-inside*z;
        const float radius=inside+soft*miss/(miss+soft*side);
        // Behind the player azimuth is singular. Blend back onto the
        // physical mouse before crossing the antipode, with zero endpoint
        // velocity. Never wrap the pointer through the opposite edge.
        float f=std::clamp((.3f-z/std::max(.0001f,side))/1.6f,0.f,1.f);
        f=f*f*(3-2*f);
        const float gain=(1-f)*radius/std::max(.0001f,side);
        const float width=calibrated?std::min(lens.tanX,u<.5f?left:right):lens.tanX;
        const float height=calibrated?std::min(lens.tanY,v<.5f?up:down):lens.tanY;
        const float a=x*gain+f*(2*u-1)*width,b=y*gain+f*(1-2*v)*height;
        for(int k=0;k<3;++k) ray[k]=a*r[k]+b*r[k+3]+r[k+6];
        inverse*=gain;
        return true;
    }
};

// Intersect the whole ray from the seat with the reachable portion
// of GW2's frustum. In inverse seat depth, every plane test is
// linear. When a turn leaves no exact intersection, choose the
// least squared miss across all planes instead of changing anchors.
struct PointerWindow {
    float left,right,top,bottom;
    static PointerWindow around(const PointerField& field,float u,float v,float step) noexcept {
        const float x=PointerField::apply(u,field.x),y=PointerField::apply(v,field.y);
        const float s=PointerField::maxShift;
        return {std::max(x-step,PointerField::apply(u,-s)),std::min(x+step,PointerField::apply(u,s)),
                std::max(y-step,PointerField::apply(v,-s)),std::min(y+step,PointerField::apply(v,s))};
    }

    float reachable(const float* t,Lens lens,const float* ray,float wanted) const noexcept {
        const float x0=(2*left-1)*lens.tanX,x1=(2*right-1)*lens.tanX;
        const float y0=(1-2*bottom)*lens.tanY,y1=(1-2*top)*lens.tanY;
        struct Plane {float c,g;};
        const Plane planes[]={
            {ray[0]-x0*ray[2],t[0]-x0*t[2]},{x1*ray[2]-ray[0],x1*t[2]-t[0]},
            {ray[1]-y0*ray[2],t[1]-y0*t[2]},{y1*ray[2]-ray[1],y1*t[2]-t[1]},
            {ray[2]-.08f,t[2]},{ray[2],t[2]-.30f}};
        const float maxQ=std::max(.6f,wanted);
        float lo=0,hi=maxQ;
        for(auto p:planes) {
            if(p.g>0) lo=std::max(lo,-p.c/p.g);
            else if(p.g<0) hi=std::min(hi,-p.c/p.g);
            else if(p.c<0) {hi=-1;break;}
        }
        if(lo<=hi) return std::clamp(wanted,lo,hi);
        lo=0;hi=maxQ;
        for(unsigned i=0;i<20;++i) {
            const float q=.5f*(lo+hi);
            float slope=.01f*(q-wanted);
            for(auto p:planes) slope+=p.g*std::min(0.f,p.c+p.g*q);
            if(slope>0) hi=q;
            else lo=q;
        }
        return lo;
    }
};

// One immutable transform for a game frame. The game thread may receive
// an entire sweep, including its button down, before the next render.
// Evaluate the actual hand position in that transform, even at the edges.
// No depth map or graphics context crosses into the message queue.
struct PointerProjection {
    Lens game{},desk{};
    CameraDelta seat{},head{};
    PointerFrustum bounds{};
    float inverseMetres{};
    explicit operator bool() const noexcept {return game.valid() && desk.valid() && bounds.valid();}

    struct Ray {float v[3]{}; float length{};};
    Ray direction(float u,float v) const noexcept {
        const auto* r=seat.rotation;
        const float x=(2*u-1)*desk.tanX,y=(1-2*v)*desk.tanY;
        Ray ray;
        for(int i=0;i<3;++i) ray.v[i]=x*r[i]+y*r[i+3]+r[i+6];
        float unused=0;
        bounds.guide(head.rotation,ray.v,unused,game,u,v);
        ray.length=std::hypot(ray.v[0],ray.v[1],ray.v[2]);
        return ray;
    }

    PointerContact contact(float u,float v) const noexcept {
        if(!*this || !(u>=0 && u<1 && v>=0 && v<1)) return {};
        const auto ray=direction(u,v);
        const auto* t=seat.translation;
        // The mouse spans the binocular view. A desktop corner can be
        // behind the observer. Do not force the first or last mouse pixel
        // onto a desktop edge the player cannot see.
        constexpr float end=1.f-0x1p-24f;
        // The old displacement cap was relative to an unrelated client
        // pixel. Every part of the game image is a legal intersection.
        constexpr PointerWindow window{0,end,0,end};
        const float q=window.reachable(t,game,ray.v,ray.length*inverseMetres);
        const float z=std::max({ray.v[2]+t[2]*q,.08f,.30f*q});
        const float x=.5f+.5f*(ray.v[0]+t[0]*q)/(z*game.tanX);
        const float y=.5f-.5f*(ray.v[1]+t[1]*q)/(z*game.tanY);
        if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(q)) return {};
        return {std::clamp(x,window.left,window.right),std::clamp(y,window.top,window.bottom),
                q>0 ? z/q:-1.f};
    }

    // A different depth can move the pick a long way across the
    // desktop even though both depths are on the same observer ray.
    // Limit that change along the projected line, before the divide.
    // Do not low-pass the hand, the direction or the camera rotation.
    static float refineRange(const CameraDelta& d,Lens lens,float a,float b,
                             float from,float to,float step) noexcept {
        if(from==to || !(to>=0 && to<12.5f)) return from;
        const auto* r=d.rotation;
        const auto* t=d.translation;
        auto dir=[&](int i){return a*r[i]+b*r[i+3]+r[i+6];};
        const float z0=dir(2)+from*t[2],z1=dir(2)+to*t[2];
        if(!(z0>.15f && z1>.15f)) return from;
        auto delta=[&](int i) {
            return (dir(i)+to*t[i])/z1-(dir(i)+from*t[i])/z0;
        };
        const float distance=std::max(std::abs(delta(0))/lens.tanX,std::abs(delta(1))/lens.tanY)*.5f;
        if(distance<=step) return to;
        const float f=step/distance;
        return from+(to-from)*(f*z0)/((1-f)*z1+f*z0);
    }

    PointerGrid grid(PointerContact tip,float u,float v,int width,int height) const noexcept {
        if(!*this || !tip.z) return {};
        PointerGrid out{};
        out.x=u;out.y=v;out.width=width;out.height=height;
        const float q=tip.z>0 ? 1.f/tip.z:0;
        const auto* t=seat.translation;
        const float x=(2*tip.x-1)*game.tanX-t[0]*q;
        const float y=(1-2*tip.y)*game.tanY-t[1]*q;
        const float z=1-t[2]*q;
        auto forward=[&](const float* r){return x*r[6]+y*r[7]+z*r[8];};
        // When looking back over the shoulder the desk would be
        // edge-on or reversed. Use the visor axes for the edge guide.
        const auto* r=forward(seat.rotation)>.25f*std::hypot(x,y,z) ? seat.rotation:head.rotation;
        const float distance=forward(r);
        if(!(distance>0 && std::isfinite(distance))) return {};
        for(int k=0;k<3;++k) {
            const float scale=2*distance/(k==0 ? game.tanX:k==1 ? game.tanY:1.f);
            out.across[k]=scale*desk.tanX*r[k];
            out.down[k]=-scale*desk.tanY*r[k+3];
        }
        return out;
    }
};

struct PointerMap {
    PointerField field{};
    PointerProjection projection{};
    struct Pixel { int x{},y{}; };
    Pixel pixel(int x,int y,int width,int height) const noexcept {
        if(x<0 || y<0 || x>=width || y>=height) return {x,y};
        const float u=(x+.5f)/width,v=(y+.5f)/height;
        if(projection) {
            const auto hit=projection.contact(u,v);
            if(hit.z) return {std::min(width-1,int(hit.x*width)),std::min(height-1,int(hit.y*height))};
        }
        const auto at=field.at(u,v);
        return {PointerField::pixel(x,width,at.x),PointerField::pixel(y,height,at.y)};
    }
};
} // namespace vr
