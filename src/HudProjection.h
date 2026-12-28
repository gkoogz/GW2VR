#pragma once
#include "HudPlacement.h"

namespace vr {
// Layout of Placement in HudDraw.hlsl. The theater's game, measured
// lettering and controls use the same mesh in the same physical space.
struct HudProjection {
    float desk[16],world[16];
    struct Patch {float flat[4],arc[4];} panel;
    float shape[4],grid[4],atlas[4],name[4],observer[4];
    float cover[16],coverEye[4],coverSize[4];
    float eye[4],baseline[4];
    static constexpr unsigned columns=96,rows=64;

    bool place(const HudPlacement& q,const Eye& seat,float scale,const float* center=nullptr) noexcept {
        // Theater eyes and their midpoint already use physical metres.
        if(!q.matrix(seat,center?1.f:scale,desk))return false;
        panel={{q.halfWidth,q.halfHeight,q.sine,q.cosine},
               {q.angleX,q.angleY,q.curve>0?1.f/q.curve:0.f,q.bulge}};
        shape[0]=HudPlacement::flatPivot;
        shape[2]=q.metres;shape[3]=q.curve;
        grid[0]=float(columns);grid[1]=1.f/columns;
        if(center){
            shape[1]=q.metres+q.forward;
            for(int i=0;i<3;++i){
                const float sign=i==2?-1.f:1.f;
                eye[i]=sign*seat.position[i];
                baseline[i]=sign*(seat.position[i]-center[i]);
            }
            eye[1]-=q.lift;
            eye[2]-=q.forward;
            eye[3]=1.f/scale;
            baseline[3]=float(rows);
        }
        return true;
    }
};
static_assert(sizeof(HudProjection)%16==0);
} // namespace vr
