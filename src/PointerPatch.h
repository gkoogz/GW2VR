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
    // The possible pick on the source image lies on a line through
    // the last pick. Cover a depth change along that line while keeping
    // a full hand-sized patch across it. A matching pair of cameras
    // needs only the original patch.
    static constexpr int maxSide=512,maxRows=800; // more rows for the ground below a body
    static PointerRect along(int w,int h,int x,int y,float dx,float dy) noexcept {
        const auto base=around(w,h,x,y,true);
        if(!base.cols || !std::isfinite(dx) || !std::isfinite(dy)) return base;
        const int pad=std::min(side/2,w/40);
        const float longest=std::max(std::abs(dx),std::abs(dy));
        // Adapt to the parallax of an object at eight metres. Budget
        // one fifth of the source width and at most 512 texels per axis.
        const int room=std::max(0,std::min(w/5,maxSide)-2*pad-1);
        const float scale=longest>0 ? std::min(1.f/8,room/longest):0.f;
        const int cols=std::min(w,2*pad+1+int(std::abs(dx)*scale));
        const int rows=std::min(h,2*pad+1+int(std::abs(dy)*scale));
        return {w,h,std::clamp(x-cols/2,0,w-cols),std::clamp(y-rows/2,0,h-rows),cols,rows};
    }
    // Reach down the image along (dx,dy) as well, to see what a picked body
    // stands on. The first rectangle stays inside, and so does the budget.
    PointerRect down(int x,int y,float slope,int reach) const noexcept {
        if(!cols || !std::isfinite(slope)) return *this;
        const int end=std::clamp(y+reach+6,top+rows,std::min(height,top+maxRows));
        const int side=int(std::clamp(slope*float(end-y),-240.f,240.f));
        const int l=std::max(0,std::min(left,x+side-6)),r=std::min(width,std::max(left+cols,x+side+7));
        if(r-l>maxSide) return {width,height,left,top,cols,end-top};
        return {width,height,l,top,r-l,end-top};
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
        const float horizontal=std::abs(du*box.width),vertical=std::abs(dv*box.height);
        const float scale=std::max(horizontal,vertical);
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
        // The crop can extend farther down than across. Check each axis
        // against its own readback limit, allowing one texel for rounding.
        const float spanX=(hi-lo)*horizontal,spanY=(hi-lo)*vertical;
        if(!(spanX>=0 && spanX<=PointerRect::maxSide+1 &&
             spanY>=0 && spanY<=PointerRect::maxRows+1)) return fallback;
        const float span=std::max(spanX,spanY);
        const auto range=[&](float q){return q*front/(1-t[2]*q);};

        // The inverse depth of a plane is affine in image space. At a
        // supported hit solve for the crossing within its pixel instead
        // of following the stair steps of that pixel's centre. A silhouette
        // or grazing angle cannot turn this into an unbounded correction.
        auto surface=[&](float q) {
            const float u=u0+du*q,v=v0+dv*q;
            if(!(u>=0 && u<1 && v>=0 && v<1))return range(q);
            const float c=read(u,v);
            if(!(c>0 && std::abs(c-q)*scale<1))return range(q);
            const float dx=.5f*(read(u+sx,v)-read(u-sx,v));
            const float dy=.5f*(read(u,v+sy)-read(u,v-sy));
            const float den=1-dx*du*box.width-dy*dv*box.height;
            if(!(den>.25f && std::max(std::abs(dx),std::abs(dy))<.04f*c))return range(q);
            for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i) {
                const float d=read(u+sx*i,v+sy*j);
                if(!(std::abs(d-(c+i*dx+j*dy))<.0018f*c))return range(q);
            }
            const float ex=u*box.width-int(u*box.width)-.5f;
            const float ey=v*box.height-int(v*box.height)-.5f;
            const float exact=q+(c-q+ex*dx+ey*dy)/den;
            return exact>=lo && exact<=hi && std::abs(exact-q)*scale<.75f ? range(exact):range(q);
        };

        // Walk front to back. The true contact projects back onto
        // the same texel, with neighbours on the same surface. A wall
        // behind a character can also satisfy that test. Visit it last.
        const int steps=std::max(1,int(std::ceil(1.5f*span)));
        float hit=-1,quality=2.f;
        for(int i=0;i<=steps;++i) {
            const float q=hi-i*((hi-lo)/steps);
            if(hit>=0 && (hit-q)*scale>2) return surface(hit);
            const float u=u0+du*q,v=v0+dv*q;
            const float depth=read(u,v);
            if(!(depth>0 && t[2]*depth<=.85f && scale*std::abs(q-depth)<=2)) continue;
            const float ex=std::abs((u0+du*depth)*box.width-int(u*box.width)-.5f);
            const float ey=std::abs((v0+dv*depth)*box.height-int(v*box.height)-.5f);
            if(std::max(ex,ey)>.75f) continue;
            int support=0;
            for(int j=-1;j<=1;++j) for(int k=-1;k<=1;++k) {
                const auto adjacent=read(u+sx*k,v+sy*j);
                if(std::abs(adjacent-depth)<=.04f*depth) ++support;
            }
            if(support<8) continue;
            const float residual=ex*ex+ey*ey+(9-support)*.05f;
            if(residual<quality) {quality=residual;hit=depth;}
        }
        if(hit>=0) return surface(hit);

        // At an occlusion gap there may be no exact hit. Compare the
        // depth disagreement in the observer's projection. Penalize
        // unsupported edges and prefer continuity when scores are close.
        float best=.08f*box.width,chosen=fallback;
        const float missing=std::max(2.5f,box.width*.003f);
        auto test=[&](float q) {
            if(!(q>=lo && q<=hi)) return;
            const float u=u0+du*q,v=v0+dv*q;
            const float sample=read(u,v);
            if(sample<0 || t[2]*sample>.85f) return;
            auto error=[&](float inv){return scale*std::abs(inv-sample)/std::max(.3f,1-t[2]*inv);};
            float cost=scale*std::abs(q-sample)/std::max(.3f,1-t[2]*sample)
                       +.04f*scale*std::abs(q-ref);
            if(!(cost<best)) return;
            auto edge=[&](float x,float y){
                const float value=read(x,y);
                return value<0 ? missing:std::min(std::max(1.f,scale*.04f),error(value));
            };
            cost+=.125f*(edge(u+sx,v)+edge(u-sx,v)+edge(u,v+sy)+edge(u,v-sy));
            if(cost<best) {best=cost;chosen=range(q);}
        };
        test(ref);
        test(source(fallback));
        const int n=std::max(1,int(std::ceil(span)));
        for(int i=0;i<=n && best>0;++i) test(hi-(hi-lo)*i/n);
        return chosen;
    }
};
} // namespace vr
