#pragma once
#include "Observer.h"
#include <algorithm>
#include <cmath>

namespace vr {
// Fixed relative to the recentered seat. The curved surface is a sphere
// about the viewer. Inverse Mercator preserves the shape of small icons
// along both axes. Rotate the whole lower patch around the eyes, so its
// outer buttons also face the user when looking down.
struct HudPlacement {
    static constexpr float rad=.017453292519943295f;
    static constexpr float distance=2.2f;
    static constexpr float minDrop=32.f,maxDrop=67.f;
    static constexpr float minSize=70.f,maxSize=130.f;
    static constexpr float defaultDrop=58.5f;
    static constexpr float defaultCurve=100.f;
    float halfWidth{},halfHeight{},sine{},cosine{},pivot=.5f;
    float angleX{},angleY{},arcSine{},arcCosine{},curve{};

    static HudPlacement frame(float aspect,float size,float curvature=defaultCurve) noexcept {
        if(!(aspect>=.25f && aspect<=6.f && std::isfinite(size) && std::isfinite(curvature)))return {};
        const float half=std::min(.78f,1.055f/aspect)*std::clamp(size,minSize,maxSize)*.01f;
        // Keep the original horizontal field at the centre row. The
        // curved corners now have the same radius as the centre.
        const float span=std::atan(half*aspect);
        return {half*aspect,half,0,1,.45f,span,span/aspect,0,1,std::clamp(curvature,0.f,100.f)*.01f};
    }
    static HudPlacement fit(float aspect,float size,float drop,float curvature=defaultCurve) noexcept {
        if(!(aspect>=.25f && aspect<=6.f && std::isfinite(size) && std::isfinite(drop) &&
             std::isfinite(curvature)))return {};
        constexpr float center=.945f;
        const float half=.53f*std::clamp(size,minSize,maxSize)*.01f;
        const float bottom=std::clamp(drop,minDrop,maxDrop)*rad;
        const float tilt=bottom-std::atan(2*(1-center)*half);
        // Preserve the size of the skill icons and avoid wrapping an
        // ultrawide XP strip around the back of the head.
        const float arc=std::min(half,1.19f/aspect);
        const float curvedTilt=bottom-std::atan(std::sinh(2*(1-center)*arc));
        return {half*aspect,half,std::sin(tilt),std::cos(tilt),center,
                arc*aspect,arc,std::sin(curvedTilt),std::cos(curvedTilt),std::clamp(curvature,0.f,100.f)*.01f};
    }
    struct Point { float x,y,z; };
    Point point(float u,float v) const noexcept {
        const float x=2*u-1,y=2*(pivot-v);
        const float up=y*halfHeight;
        const Point plane{x*halfWidth,up*cosine-sine,cosine+up*sine};
        const float horizontal=x*angleX,vertical=y*angleY;
        const float equator=1/std::cosh(vertical);
        const float z=equator*std::cos(horizontal),s=std::tanh(vertical);
        const Point sphere{equator*std::sin(horizontal),s*arcCosine-z*arcSine,
                           z*arcCosine+s*arcSine};
        auto mix=[&](float a,float b){return distance*(a+curve*(b-a));};
        return {mix(plane.x,sphere.x),mix(plane.y,sphere.y),mix(plane.z,sphere.z)};
    }
    // Only the eye offset is scaled back out of GW2's world-scale setting.
    bool matrix(const Eye& input,float scale,float out[16]) const noexcept {
        if(!(halfWidth>0 && halfHeight>0 && scale>0.f && std::isfinite(scale)))return false;
        Eye eye=input;
        for(auto& p:eye.position)p*=scale;
        return eyePointMatrix({{1,1},1,0,.08f},eye,out);
    }
    // Project the exact button centre before building a tangent frame
    // for the wedge's heel. The tangent never sets the tip position.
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
