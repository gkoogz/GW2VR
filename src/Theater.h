#pragma once
#include "View.h"
#include "WorldStereo.h"
#include "Settings.h"
#include <algorithm>
#include <cmath>

namespace vr {
// Fit the rectangle using head-relative optics. Project it with the
// original LOCAL eyes in recentered metres, so looking aside, leaning
// or rolling the head does not move the screen in the room.
struct Theater {
    Eye eyes[2]{};
    Lens aperture{};
    HudPlacement panel{};
    float center[3]{};
    // Convert only the reconstructed world's Z to viewing distance.
    // At depth Z the extra disparity comes from 1 / (Z * sceneScale).
    // The eye positions, opening, HUD and infinity stay physical. Labels
    // and the world contact on the ray must use this same conversion.
    float sceneScale=1.f;
    float head[4]{0,0,0,1};
    static constexpr float distance=2.f;
    struct Vector { float x,y,z; };
    static Vector rotate(const float* q,Vector a) {
        const float x=q[0],y=q[1],z=q[2],w=q[3];
        const float u=2*(y*a.z-z*a.y), v=2*(z*a.x-x*a.z), t=2*(x*a.y-y*a.x);
        return {a.x+w*u+y*t-z*v,a.y+w*v+z*u-x*t,a.z+w*t+x*v-y*u};
    }
    bool fit(const Eye& left,const Eye& right,float scale,float aspect,
             const Settings::DepthLayout& layout={}) {
        aperture={};
        panel={};
        if(!(aspect>.05f && aspect<=16 && scale>0 && std::isfinite(scale))) return false;
        sceneScale=scale/WorldStereo::gain(layout.stereoDepth);
        const auto* a=left.orientation;
        const auto* b=right.orientation;
        const float sign=a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3]<0?-1.f:1.f;
        float inv[4]{},squared=0;
        for(int j=0;j<4;++j) {inv[j]=a[j]+sign*b[j];squared+=inv[j]*inv[j];}
        if(!(squared>.01f && std::isfinite(squared))) return false;
        const float r=1/std::sqrt(squared);
        for(int j=0;j<4;++j) {
            head[j]=inv[j]*r;
            inv[j]*=j==3?r:-r;
        }
        const float x=inv[0],y=inv[1],z=inv[2],w=inv[3];
        // Intersect the four aperture corners with all eight eye
        // half-spaces. Use the binocular overlap, including the IPD.
        float halfHeight=1.6f;
        for(int i=0;i<2;++i) {
            const auto& in=i?right:left;
            eyes[i]=in;
            for(int k=0;k<3;++k) {
                eyes[i].position[k]*=scale;
                if(!std::isfinite(eyes[i].position[k])) return false;
                center[k]=.5f*scale*(left.position[k]+right.position[k]);
            }
            Eye e=in;
            const float* q=in.orientation;
            e.orientation[0]=w*q[0]+x*q[3]+y*q[2]-z*q[1];
            e.orientation[1]=w*q[1]+y*q[3]+z*q[0]-x*q[2];
            e.orientation[2]=w*q[2]+z*q[3]+x*q[1]-y*q[0];
            e.orientation[3]=w*q[3]-x*q[0]-y*q[1]-z*q[2];
            auto offset=[&](int j) {return (right.position[j]-left.position[j])*(i?.5f:-.5f)*scale;};
            const auto p=rotate(inv,{offset(0),offset(1),offset(2)});
            e.position[0]=p.x;e.position[1]=p.y;e.position[2]=p.z;
            const Vector normals[]={{1,0,e.left},{-1,0,-e.right},{0,1,e.down},{0,-1,-e.up}};
            for(auto n:normals) {
                n=rotate(e.orientation,n);
                const float clearance=-n.x*p.x-n.y*p.y-n.z*(distance+p.z);
                const float span=distance*(std::abs(n.x)*aspect+std::abs(n.y));
                if(!(span>.0001f && clearance>.001f)) return false;
                halfHeight=std::min(halfHeight,clearance/span);
            }
        }
        halfHeight*=.93f; // the 100% flat preset includes the outermost HUD pixels
        const float size=std::clamp(layout.size,HudPlacement::minSize,HudPlacement::maxSize);
        const auto limit=Settings::DepthLayout::limit;
        panel=HudPlacement::shape(aspect,halfHeight*(.01f*size),
            std::clamp(layout.down,-limit,limit)*HudPlacement::rad,layout.curve,layout.forward,distance,false,
            layout.lift,layout.bulge);
        aperture={panel.halfWidth,panel.halfHeight};
        return aperture.valid();
    }
};
} // namespace vr
