#pragma once
#include "Observer.h"
#include <algorithm>
#include <cmath>

namespace vr {
// Rectangular desk surface in recentered metres. Pitch is measured down
// from level at the bottom of the panel, where the skill bar lives.
// Scaling about that edge keeps the controls within the same glance.
struct HudPlacement {
    static constexpr float rad=.017453292519943295f;
    static constexpr float distance=2.2f;
    static constexpr float minDrop=32.f,maxDrop=67.f;
    static constexpr float minSize=70.f,maxSize=130.f;
    static constexpr float defaultDrop=58.5f;
    float halfWidth{},halfHeight{},sine{},cosine{},pivot=.5f;
    // Fit the corners inside the common area of the two eyes. Avoid
    // displacing the whole menu every time the look-down angle changes.
    static HudPlacement frame(float aspect,float size) noexcept {
        if(!(aspect>=.25f && aspect<=6.f && std::isfinite(size)))return {};
        const float half=std::min(.78f,1.055f/aspect)*std::clamp(size,minSize,maxSize)*.01f;
        return {half*aspect,half,0,1,.45f};
    }
    static HudPlacement fit(float aspect,float size,float drop) noexcept {
        if(!(aspect>=.25f && aspect<=6.f && std::isfinite(size) && std::isfinite(drop))) return {};
        // Aim the skill strip at a downward glance. The far edges of
        // the main panel use their own plane and remain in binocular view.
        constexpr float center=.945f;
        const float half=.53f*std::clamp(size,minSize,maxSize)*.01f;
        const float tilt=std::clamp(drop,minDrop,maxDrop)*rad-std::atan(2*(1-center)*half);
        return {half*aspect,half,std::sin(tilt),std::cos(tilt),center};
    }
    struct Point { float x,y,z; };
    Point point(float u,float v) const noexcept {
        const float up=2*(pivot-v)*halfHeight;
        return {distance*(2*u-1)*halfWidth,distance*(up*cosine-sine),distance*(cosine+up*sine)};
    }
    // Normalized client coordinates to clip, shared by all widgets. Only
    // the eye offset is scaled back out of GW2's world-scale setting.
    bool matrix(const Eye& input,float scale,float out[16]) const noexcept {
        if(!(halfWidth>0 && halfHeight>0 && scale>0.f && std::isfinite(scale)))return false;
        Eye eye=input;
        for(auto& p:eye.position)p*=scale;
        float frame[16]{};
        if(!eyePointMatrix({{1,1},1,0,.08f},eye,frame))return false;
        const Point o=point(0,0),right=point(1,0),bottom=point(0,1);
        for(int k=0;k<4;k++) {
            out[k]=(right.x-o.x)*frame[k];
            out[4+k]=(bottom.y-o.y)*frame[4+k]+(bottom.z-o.z)*frame[12+k];
            out[8+k]=0;
            out[12+k]=o.x*frame[k]+o.y*frame[4+k]+frame[8+k]+o.z*frame[12+k];
        }
        return true;
    }
    // The existing wedge consumes clip XY in [-1,1] and w=1 here.
    // Affine conversion keeps its point on the same native client texel
    // as the artwork, including when looking down at the separate bar.
    bool pointer(const Eye& input,float scale,float out[16]) const noexcept {
        float m[16]{};
        if(!matrix(input,scale,m))return false;
        for(unsigned i=0;i<4;++i){
            out[i]=m[i]*.5f;
            out[i+4]=m[i+4]*-.5f;
            out[i+8]=0;
            out[i+12]=m[i+12]+.5f*(m[i]+m[i+4]);
        }
        return true;
    }
};
} // namespace vr
