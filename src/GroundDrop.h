#pragma once
#include "PointerPatch.h"
#include "good_render.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// The game places a ground skill where the line through its cursor meets
// the terrain, and characters are no terrain. With the pointer on the chest
// of an enemy the skill lands metres behind it. On a monitor the pointer has
// no depth and nobody expects better. In the headset it visibly rests on the
// body. So look in the game's depth below the picked point: go straight down
// in the world and find the ground it stands on. A point that already lies on
// the ground, on a crate or on a ledge has a surface in front of everything
// below it and stays where it is.
struct GroundDrop {
    static constexpr float deepest=6.f,body=.12f,step=.03f;
    static constexpr unsigned window=8;
    float metres{};              // from the picked point down to the ground, 0 leaves it
    float local[3]{};            // that point in its camera, metres
    float position[3]{},front[3]{},up[3]{};
    float hidden{};              // a body, and no ground found that far below
    uint64_t generation{};
    explicit operator bool() const noexcept {return metres>0;}

    // World up in the axes of a camera: right, up, front.
    static void vertical(const float* front,const float* up,float (&out)[3]) noexcept {
        out[0]=up[2]*front[0]-up[0]*front[2];out[1]=up[1];out[2]=front[1];
    }
    static float below(const PointerPatch& patch,const good_render::Camera& camera,Lens lens,const float (&p)[3]) noexcept {
        if(!lens.valid() || !patch.pixels || !(p[2]>.3f))return 0;
        float y[3];
        vertical(camera.front,camera.up,y);
        // How far the surface seen at that depth lies in front of the plumb
        // line, and how high it is above the picked point.
        const auto look=[&](float h,float& nearer,float& height) {
            const float q[]{p[0]-h*y[0],p[1]-h*y[1],p[2]-h*y[2]};
            if(!(q[2]>.3f))return false;
            const float inverse=patch.read(.5f+.5f*q[0]/(q[2]*lens.tanX),.5f-.5f*q[1]/(q[2]*lens.tanY));
            if(inverse<0)return false;
            const float k=inverse>0?1/(inverse*q[2]):1000.f; // the sky is far behind
            float up=0,away=0,flat=0,d[3];
            for(int i=0;i<3;++i) {d[i]=(k-1)*q[i];up+=d[i]*y[i];away+=q[i]*y[i];}
            for(int i=0;i<3;++i) {const float g=q[i]-away*y[i];flat+=g*g;}
            flat=std::sqrt(flat);
            if(!(flat>.2f))return false;
            nearer=(1-k)*flat;height=up-h;
            return true;
        };
        float last=0,nearer=0,height=0,past[window]{};
        unsigned n=0,seen=0;
        for(float h=step;h<=deepest && look(h,nearer,height);h+=step,++n) {
            // Ground keeps its height while the plumb line sinks behind it.
            // The side of another body in front comes down with the line.
            // Compare over a hand's breadth: real ground is rough, and a
            // pixel far away is as large as a step.
            const float before=past[n%window];
            past[n%window]=height;
            if(nearer<=body) {last=h;seen=0;continue;}
            // The top of something in front is not what the body stands on.
            const bool level=nearer>.25f && height<=.3f-last && std::abs(height-before)<.65f*window*step;
            seen=level?seen+1:0;
            // What was picked is level itself: the top of a crate may be short.
            if(seen>=(last>.15f?5u:2u))return -height;
        }
        // Nothing below but the body itself, or the edge of what was read.
        return last>.3f?-last:0;
    }
    static GroundDrop find(const PointerPatch& patch,const good_render::Camera& relative,const float* feet,Lens lens,
                           float u,float v,float inverse,uint64_t generation) noexcept {
        GroundDrop d;
        if(!(inverse>0) || !feet)return d;
        const float z=1/inverse;
        d.local[0]=(2*u-1)*lens.tanX*z;d.local[1]=(1-2*v)*lens.tanY*z;d.local[2]=z;
        d.metres=below(patch,relative,lens,d.local);
        if(d.metres<0)d.hidden=-d.metres;
        if(!(d.metres>.12f))d.metres=0;
        for(int i=0;i<3;++i) {d.position[i]=relative.position[i]+feet[i];d.front[i]=relative.front[i];d.up[i]=relative.up[i];}
        d.generation=generation;
        return d;
    }
};
} // namespace vr
