#pragma once
#include "Observer.h"
#include <algorithm>
#include <cmath>

namespace vr {
// Small, clipped rectangle in the game's linear depth buffer. The origin
// here is a texel boundary. The cursor can be at any texel in the patch.
struct PointerRect {
    static constexpr int side=129;
    static constexpr int tileSide=128;
    int width{},height{},left{},top{},cols{},rows{};
    // The shared GPU tile keeps a constant extent even at the edges.
    // Slide the crop, never reallocate a texture as the hand moves.
    static PointerRect tile(int w,int h,int x,int y) noexcept {
        if(w<=0 || h<=0 || x<0 || x>=w || y<0 || y>=h) return {};
        const int a=std::min(tileSide,w),b=std::min(tileSide,h);
        return {w,h,std::clamp(x-a/2,0,w-a),std::clamp(y-b/2,0,h-b),a,b};
    }
    bool local(float& u,float& v) const noexcept {
        if(!(width>0 && height>0 && u>=0 && v>=0 && u<1 && v<1)) return false;
        const int x=int(u*width)-left,y=int(v*height)-top;
        if(x<0 || y<0 || x>=cols || y>=rows) return false;
        u=(x+.5f)/cols;v=(y+.5f)/rows;return true;
    }
    static PointerRect around(int w,int h,int x,int y,bool desk) noexcept {
        if(w<=0 || h<=0 || x<0 || x>=w || y<0 || y>=h) return {};
        const int r=desk ? std::min(side/2,w/40) : 0;
        const int l=std::max(x-r,0),t=std::max(y-r,0);
        return {w,h,l,t,std::min(w-x,r+1)+x-l,std::min(h-y,r+1)+y-t};
    }
};

struct PointerPatch {
    PointerRect box{};
    const float* pixels{};
    int stride{}; // in floats
    float farMetres{};

    float read(float u,float v) const noexcept {
        if(!pixels || !(u>=0 && u<1 && v>=0 && v<1)) return -1;
        const int x=int(u*box.width)-box.left,y=int(v*box.height)-box.top;
        if(x<0 || x>=box.cols || y<0 || y>=box.rows) return -1;
        const float f=pixels[y*stride+x];
        if(!(f>=0 && f<=1.01f)) return -1;
        return f>0 && f<.998f && f*farMetres>.08f ? 1.f/(f*farMetres) : 0;
    }

    // Test the observer ray against the *previous* camera's depth.
    // A candidate is useful only if projecting it back into that image
    // finds a surface at the proposed range. This changes depth alone.
    // The ray direction is always supplied by the current physical mouse.
    float resolve(const CameraDelta& d,Lens lens,float a,float b,float prior,float fallback) const noexcept {
        if(!pixels || box.cols<3 || box.rows<3 || stride<box.cols ||
           !(farMetres>.08f) || !lens.valid()) return fallback;
        const auto* r=d.rotation;
        const auto* t=d.translation;
        auto dir=[&](int i){return a*r[i]+b*r[i+3]+r[i+6];};
        const float front=dir(2);
        if(!(front>.15f && r[8]>.35f)) return fallback;

        // Parameterize the epipolar line by inverse *source* depth q.
        // In the source image, (u,v) = (u0,v0) + q*(du,dv).
        const float x=dir(0)/front,y=dir(1)/front;
        const float u0=.5f+.5f*x/lens.tanX,v0=.5f-.5f*y/lens.tanY;
        const float du=.5f*(t[0]-x*t[2])/lens.tanX,dv=-.5f*(t[1]-y*t[2])/lens.tanY;
        const float scale=std::max(std::abs(du*box.width),std::abs(dv*box.height));
        if(!(scale>1 && std::isfinite(scale))) return fallback;
        // Stay in front of both cameras and inside the measured rectangle.
        float lo=0,hi=t[2]>0 ? std::min(12.5f,.85f/t[2]) : 12.5f;
        auto clip=[&](float base,float slope,int edge,int extent,int size) {
            const float first=float(edge)/size,end=float(edge+extent)/size;
            if(!slope) return base>=first && base<end;
            float p=(first-base)/slope,q=(end-base)/slope;
            lo=std::max(lo,std::min(p,q));
            hi=std::min(hi,std::max(p,q));
            return hi>=lo;
        };
        if(!clip(u0,du,box.left,box.cols,box.width) || !clip(v0,dv,box.top,box.rows,box.height)) return fallback;
        auto source=[&](float inv){return inv/std::max(.15f,front+t[2]*inv);};
        const float ref=source(prior);
        const float sx=1.f/box.width,sy=1.f/box.height;
        // Error is in source texels. Prefer supported surfaces near the
        // last result over isolated samples at a silhouette.
        const float budget=std::max(2.f,box.width/128.f);
        float best=budget,chosen=fallback;
        auto test=[&](float q) {
            if(!(q>=lo && q<=hi)) return;
            const float u=u0+du*q,v=v0+dv*q;
            const float sample=read(u,v);
            if(sample<0 || t[2]*sample>.85f) return;
            float cost=scale*(std::abs(q-sample)+.07f*std::abs(q-ref));
            if(!(cost<best)) return;
            auto error=[&](float x,float y){
                const float value=read(x,y);
                return value<0 ? budget : std::min(budget,scale*std::abs(q-value));
            };
            cost+=.2f*(error(u+sx,v)+error(u-sx,v)+error(u,v+sy)+error(u,v-sy));
            if(cost<best) {
                best=cost;
                chosen=q*front/(1-t[2]*q);
            }
        };
        test(ref);
        test(source(fallback));
        // At most 1.25 samples per texel across the longer projected axis.
        const float span=(hi-lo)*scale;
        if(!(span>=0 && span<=PointerRect::side+1)) return fallback;
        const int n=std::max(1,int(std::ceil(1.25f*span)));
        for(int i=0;i<=n && best>0;++i) test(lo+(hi-lo)*i/n);
        return chosen;
    }
};
} // namespace vr
