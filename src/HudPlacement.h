#pragma once
#include "Observer.h"
#include <algorithm>
#include <cmath>

namespace vr {
// One seat-relative sheet for panels, skill icons, XP and overlays.
// The lower centre is pinned to the user-selected angle at every size.
// A transverse Mercator grid uses vertical angle as its long axis.
// This keeps the outer columns close without squeezing square icons.
struct HudPlacement {
    static constexpr float rad=.017453292519943295f;
    static constexpr float distance=2.2f;
    static constexpr float minDrop=32.f,maxDrop=67.f;
    static constexpr float minSize=70.f,maxSize=130.f;
    static constexpr float defaultDrop=58.5f,defaultTop=30.f;
    static constexpr float defaultArc=.5f*(defaultDrop+defaultTop)*rad;
    static constexpr float defaultCurve=100.f;
    static constexpr float skillCenter=.945f;
    static constexpr float flatPivot=.5f,arcPivot=1.f;
    float halfWidth{},halfHeight{},sine{},cosine{};
    float angleX{},angleY{},arcSine{},arcCosine{},curve{};

    static HudPlacement fit(float aspect,float size,float drop,float curvature=defaultCurve) noexcept {
        if(!(aspect>=.25f && aspect<=6.f && std::isfinite(size) && std::isfinite(drop) &&
             std::isfinite(curvature)))return {};
        const float scale=std::clamp(size,minSize,maxSize)*.01f;
        const float bottom=std::clamp(drop,minDrop,maxDrop)*rad;
        const float half=std::min(std::tan(defaultArc)*scale,2.30f/aspect);
        const float tilt=bottom-std::atan(2*(1-flatPivot)*half);
        // Scale up from the lower centre at the selected skill bar angle.
        // Flat and curved use the same centre-column limits at 100%.
        // Use the same scale on both axes to preserve square icons.
        const float arc=std::min(defaultArc*scale,2.30f/aspect);
        const float curvedTilt=bottom;
        return {half*aspect,half,std::sin(tilt),std::cos(tilt),
                arc*aspect,arc,std::sin(curvedTilt),std::cos(curvedTilt),std::clamp(curvature,0.f,100.f)*.01f};
    }
    struct Point { float x,y,z; };
    Point point(float u,float v) const noexcept {
        const float x=2*u-1,up=2*(flatPivot-v)*halfHeight;
        const Point plane{x*halfWidth,up*cosine-sine,cosine+up*sine};
        const float t=x*angleX,angle=2*(arcPivot-v)*angleY;
        const float r=1/std::cosh(t),y=std::sin(angle)*r,z=std::cos(angle)*r;
        const Point sphere{std::tanh(t),y*arcCosine-z*arcSine,z*arcCosine+y*arcSine};
        auto mix=[&](float l,float r){return distance*(l+curve*(r-l));};
        return {mix(plane.x,sphere.x),mix(plane.y,sphere.y),mix(plane.z,sphere.z)};
    }
    // The gold wedge rides a uniformly reduced copy of this same
    // surface. Its midpoint stays low in view. Only the displacement
    // from the centre rotates, keeping each tangent parallel to the
    // desktop HUD even when looking down. Use the physical client UV,
    // never the terrain sample or the projected desktop click.
    static constexpr Point neutralEmitter{0,.34f,.76f}; // right, down, forward in metres
    static constexpr float emitterScale=.082f;
    // Bound travel once for the whole near sheet. Clamping individual
    // points would introduce a ridge and a speed change near the edges.
    float handScale() const noexcept {
        const float flat=std::hypot(halfWidth,halfHeight);
        const float arc=std::sqrt(std::max(0.f,2.f-2.f*std::cos(angleY)/std::cosh(angleX)));
        const float extent=distance*(flat+(arc-flat)*curve);
        return extent*emitterScale>.31f ? .31f/extent : emitterScale;
    }
    Point emitter(float u,float v,const Eye& left,const Eye& right) const noexcept {
        if(!(halfWidth>0 && u>=0 && u<=1 && v>=0 && v<=1))return neutralEmitter;
        // Use one head basis for both eyes, including canted displays.
        // Opposite quaternion signs can represent the same rotation.
        Eye head{};
        head.left=head.down=-1;head.right=head.up=1;
        float dot=0,sum=0;
        for(int i=0;i<4;++i)dot+=left.orientation[i]*right.orientation[i];
        for(int i=0;i<4;++i){
            const float a=left.orientation[i]+(dot<0?-1:1)*right.orientation[i];
            head.orientation[i]=a;sum+=a*a;
        }
        if(!(sum>.01f && std::isfinite(sum)))return neutralEmitter;
        const float norm=1/std::sqrt(sum);
        for(auto& a:head.orientation)a*=norm;
        float m[16]{};
        if(!eyePointMatrix({{1,1},1,0,.08f},head,m))return neutralEmitter;
        const auto p=point(u,v),c=point(.5f,.5f);
        const float motion=handScale();
        auto delta=[&](int i) {
            return motion*((p.x-c.x)*m[i]+(p.y-c.y)*m[i+4]+(p.z-c.z)*m[i+12]);
        };
        return {neutralEmitter.x+delta(0),neutralEmitter.y-delta(1),neutralEmitter.z+delta(3)};
    }
    // Only the eye offset is scaled back out of GW2's world-scale setting.
    bool matrix(const Eye& input,float scale,float out[16]) const noexcept {
        if(!(halfWidth>0 && halfHeight>0 && scale>0.f && std::isfinite(scale)))return false;
        Eye eye=input;
        for(auto& p:eye.position)p*=scale;
        return eyePointMatrix({{1,1},1,0,.08f},eye,out);
    }
    // Project the exact contact. The near emitter is positioned separately.
    bool pointer(const Eye& input,float scale,float u,float v,float out[16]) const noexcept {
        float m[16]{};
        if(!(u>=0 && u<=1 && v>=0 && v<=1) || !matrix(input,scale,m))return false;
        constexpr float step=.001f;
        const Point p=point(u,v),l=point(u-step,v),r=point(u+step,v);
        const Point t=point(u,v-step),b=point(u,v+step);
        for(unsigned i=0;i<4;++i){
            auto project=[&](Point a){return a.x*m[i]+a.y*m[i+4]+a.z*m[i+12];};
            out[i]=(project(r)-project(l))/(4*step);
            out[i+4]=(project(t)-project(b))/(4*step);
            out[i+8]=0;
            out[i+12]=project(p)+m[i+8]-(2*u-1)*out[i]-(1-2*v)*out[i+4];
        }
        return true;
    }
};
} // namespace vr
