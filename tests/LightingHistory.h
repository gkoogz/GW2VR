#pragma once
#include "Bridge.h"
#include "Observer.h"
#include <cmath>

namespace vr {
// Keep immutable source observations, never a previous eye image. A new
// pose on the same capture (including the other eye) must not age the set.
class LightingHistory {
    struct Observation {
        FrameInfo info{};
        ComPtr<ID3D11ShaderResourceView> color,depth;
    } current_,recent_,baseline_;
    static float distance(const FrameInfo& a,const FrameInfo& b) {
        const auto& p=a.camera.position;
        const auto& q=b.camera.position;
        return std::hypot(p[0]-q[0],p[1]-q[1],p[2]-q[2]);
    }
    static bool usable(const FrameInfo& f,const Observation& old) {
        const auto& b=old.info;
        return old.color && old.depth && b.sequence<f.sequence && b.capturedMs<=f.capturedMs &&
            f.capturedMs-b.capturedMs<=750 && f.generation==b.generation && f.map==b.map &&
            f.width==b.width && f.height==b.height && distance(f,b)<6;
    }
public:
    struct alignas(16) Transform {
        float columns[3][4]{};
        float projection[4]{};
    };
    void prepare(const Sample& source,Transform (&out)[2],ID3D11ShaderResourceView* (&views)[4]) {
        for(auto& t:out) t={};
        for(auto& v:views) v=nullptr;
        const auto& f=source.info;
        if(!f.capturedMs || !f.sequence || !source.separated || !source.world || !source.depth ||
           !f.lens.valid() || !(f.zFar>0) || !std::isfinite(f.zFar)) {
            *this={};return;
        }
        if(f.sequence!=current_.info.sequence || source.world!=current_.color || source.depth!=current_.depth ||
           f.capturedMs!=current_.info.capturedMs || f.generation!=current_.info.generation || f.map!=current_.info.map) {
            if(!usable(f,current_)) *this={};
            if(!usable(f,baseline_) || (recent_.color &&
               distance(f,recent_.info)>distance(f,baseline_.info)+.1f)) baseline_=recent_;
            recent_=std::move(current_);
            current_={f,source.world,source.depth};
        }
        const Observation* saved[]={&recent_,&baseline_};
        for(int i=0;i<2;++i) {
            const auto& o=*saved[i];
            const auto& b=o.info;
            CameraDelta delta;
            if(!usable(f,o) || !relativeCamera(f.camera,b.camera,delta)) continue;
            auto& t=out[i];
            for(int j=0;j<3;++j) {
                for(int k=0;k<3;++k) t.columns[j][k]=delta.rotation[3*k+j];
                t.columns[j][3]=delta.translation[j];
            }
            t.projection[0]=.5f/b.lens.tanX;
            t.projection[1]=-.5f/b.lens.tanY;
            t.projection[2]=b.zFar;
            t.projection[3]=1;
            views[2*i]=o.color.Get();
            views[2*i+1]=o.depth.Get();
        }
    }
};
}
