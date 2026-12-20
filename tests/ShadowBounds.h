#pragma once
#include "CapturedBatch.h"
#include "ShadowAffine.h"
#include <cmath>
#include <iomanip>
#include <sstream>

namespace vr::shadow {
// Convert the fitted shader transform back to light clip coordinates.
// The input basis is level at the walk observer, yaw 180 degrees relative
// to this frame's game heading. Right and forward both reverse. No world
// positions, eye offsets or headset pitch enter the reported coefficients.
struct Bounds {
    double planes[3][4]{};
    bool measure(const CapturedBatch& frame,const Model& model) noexcept {
        const auto anchor=WalkAnchor{}.measure(frame.camera,frame.avatar);
        if(!anchor.valid) return false;
        const auto& t=anchor.local;
        for(unsigned i=0;i<3;++i) {
            const auto* a=model.m[(i+1)%3];
            const auto* b=model.m[(i+2)%3];
            const double c[3]{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
            const auto* r=model.m[i];
            const double det=c[0]*r[0]+c[1]*r[1]+c[2]*r[2];
            if(!std::isfinite(det) || !(std::abs(det)>1.e-14)) return false;
            for(unsigned j=0;j<4;++j) {
                double value=j==3?model.origin[i]:0.;
                for(unsigned k=0;k<3;++k) {
                    const double v=j==3?t.translation[k]-model.center[k]:
                        (j==1?1.:-1.)*t.rotation[3*j+k];
                    value+=v*c[k]/det;
                }
                if(!std::isfinite(value)) return false;
                planes[i][j]=value;
            }
        }
        return true;
    }
};
inline void logBounds(std::ostringstream& out,const CapturedBatch& frame,unsigned tile,const Fit& fit) {
    Bounds bounds;
    if(!fit.valid || !bounds.measure(frame,fit.model)) return;
    const auto precision=out.precision();
    out<<"\nShadow bounds | source "<<frame.sequence<<" | tile "<<tile<<std::setprecision(10);
    for(unsigned i=0;i<3;++i) {
        out<<" | "<<"XYZ"[i];
        for(double v:bounds.planes[i]) out<<" "<<v;
    }
    out.precision(precision);
}
}
