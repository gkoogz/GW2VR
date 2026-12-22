#pragma once
#include "ReferenceAim.h"
#include "PointerAim.h"
#include "PointerDepth.h"
#include "PointerPlanes.h"
#include <cstdio>

namespace vr::audit {
// Simulator only. Sample a small grid of virtual cursors on
// the very same camera and depth used by the visible wedge. None of these
// rays go to the window, input queue, or either submitted eye. Carry the
// source serial across the asynchronous depth read. Never wait for a
// delayed sample, or pair a previous depth with a newer transformation.
class PointerAudit {
    PointerPick ray_[18];
    PointerPicker<ReferenceAim> control_[9];
    PointerPlanes planes_;
    int enabled_=-1;
    bool moving_{},restart_{};
    int previousX_{};
    unsigned serial_{};
public:
    void sample(unsigned ms,ID3D11Device* device,const Bridge::PendingRay& scene,
                const float* avatar,bool compensate,int width,int height,const float* arm,bool orbit=false,
                const PointerView* headset=nullptr) {
        if(!ms || !scene.depth || !avatar || !device || width<=0 || height<=0 || serial_>=4000) return;
        if(enabled_<0) {
            enabled_=GetFileAttributesA(GW2VR_AUDIT_DIR "pointer-study")!=INVALID_FILE_ATTRIBUTES;
            moving_=GetFileAttributesA(GW2VR_AUDIT_DIR "pointer-motion")!=INVALID_FILE_ATTRIBUTES;
            restart_=moving_ && GetFileAttributesA(GW2VR_AUDIT_DIR "pointer-restart")!=INVALID_FILE_ATTRIBUTES;
        }
        if(!enabled_) return;
        FILE* fp=nullptr;
        if(fopen_s(&fp,GW2VR_AUDIT_DIR "mouse-rays.tsv","a") || !fp) return;
        const auto tick=GetTickCount64();
        if(!serial_) std::fprintf(fp,"id tick ms k steer x y tx ty fx fy input measured inv metres ax ay az cx cy cz dx dy dz ux uy uz pinned tipX tipY w h first\n");
        ++serial_;
        planes_.sample(device,scene,serial_);
        // Optional second and third grids follow identical paths with
        // and without seat-relative projection. Keep the original nine
        // stationary probes for the head-only regression check.
        const float t=ms>1000 ? (ms-1000)*.001f : 0;
        const float wave=std::sin(std::min(t,10.f)*3.14159265f);
        const float rise=std::sin(std::min(t*.8f,8.f)*3.14159265f);
        int dx=int(std::round(width/2560.f*(t<2 ? 2: t<6 ? 21:108)*wave));
        // Exercise reacquisition without a single still mouse frame.
        if(restart_ && serial_>1 && dx==previousX_) ++dx;
        previousX_=dx;
        const int dy=int(std::round(height/1440.f*12*rise));
        auto observe=[&](unsigned k,auto& r) {
            const unsigned first=restart_ && k>=9 ? 1+((serial_-1)/40)*40 : 1;
            if(first==serial_) r.clear();
            const int px=int((.295f+.205f*float(k%3))*width)+(k>=9?dx:0);
            const int py=int((.295f+.22f*float(k%9/3))*height)+(k>=9?dy:0);
            const float u=(px+.5f)/width,v=(py+.5f)/height;
            r.update(device,scene,tick,avatar,px,py,width,height,compensate,k<18 ? arm:nullptr,k<18 && orbit,
                     k<18 ? headset:nullptr);
            const float x=(r.px+.5f)/width;
            const float y=(r.py+.5f)/height;
            const auto& c=scene.camera;
            std::fprintf(fp,"%u %llu %u %u %u %.9g %.9g %.9g %.9g %.9g %.9g %.9g %u %.9g %.9g"
                            " %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %d %d %u\n",
                serial_,tick,ms,k,unsigned(compensate),u,v,x,y,scene.lens.tanX,scene.lens.tanY,
                r.inverse,unsigned(r.depth.received),r.depth.measured(),r.depth.measured()>0?1.f/r.depth.measured():0.f,
                avatar[0],avatar[1],avatar[2],c.position[0],c.position[1],c.position[2],
                c.front[0],c.front[1],c.front[2],c.up[0],c.up[1],c.up[2],r.contact.z,
                r.contact.z?r.contact.x:x,r.contact.z?r.contact.y:y,width,height,first);
        };
        for(unsigned k=0;k<(moving_?18u:9u);++k) observe(k,ray_[k]);
        if(moving_) for(unsigned k=18;k<27;++k) observe(k,control_[k-18]);
        std::fclose(fp);
    }
};
} // namespace vr::audit
