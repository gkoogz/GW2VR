#pragma once
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_CAPTURE_ROOT)
#error Only the explicitly armed motion host can record camera data
#endif
#include "CameraMotionPose.h"
#include "CaptureStorage.h"
#include <cstdio>
#include <cstdint>
#include <cmath>

namespace vr::audit::motion {
// Display worker only. No images, window information, inputs, map identity
// or global player coordinates. Distances are relative to the static avatar
// or the camera that supplied this particular geometry packet.
class CameraObservation {
    static constexpr unsigned limit=4096;
    static constexpr size_t bytes=1024;
    FILE* file_{};
    unsigned rows_{};
public:
    bool failed() const noexcept {return !file_ || rows_>=limit || storage::stopped();}
    void close() noexcept {
        if(file_)std::fclose(file_);
        file_=nullptr;
        rows_=0;
        cameraTest=false;
    }
    bool open(unsigned sample) noexcept {
        close();
        char path[MAX_PATH]{};
        if(sample<1 || sample>6 || !storage::reserve((limit+1)*bytes) ||
           sprintf_s(path,GW2VR_AUDIT_DIR "camera-%02u.tsv",sample)<0 ||
           fopen_s(&file_,path,"wx") || !file_)return false;
        if(std::fprintf(file_,"t orbit scene serial held delayed desk "
                  "sourceX sourceY sourceZ fx fy fz ux uy uz fov aspect "
                  "viewerX viewerY viewerZ lx ly lz rx ry rz qx qy qz qw "
                  "gameX gameY gameZ gx gy gz px py pz seq "
                  "left right down up targetYaw targetPitch targetRoll leanX leanY leanZ\n")<0) {
            close();return false;
        }
        cameraTest=true;
        return true;
    }
    template<class Pair,class Frame,class Eyes,class Observer>
    void observe(double t,const Pair& pair,const Frame& frame,const Eyes& eyes,
                 const Observer& observer,float desk) noexcept {
        if(failed() || !std::isfinite(t) || t<0. || !observer.valid)return;
        const auto& source=pair.seat.source;
        const auto& eye=eyes[0];
        const auto& right=eyes[1];
        const auto& other=frame.camera;
        // An absent camera must never turn a relative offset into an
        // absolute location. Drop incomplete samples before subtraction.
        if(!frame.sequence || !(source.fov>0.f) || !(other.fov>0.f))return;
        const auto p=cameraPose(t);
        const auto* a=observer.avatar;
        const auto* s=source.position;
        const auto* g=other.position;
        const auto* v=observer.pos;
        const float info[]{
            desk,s[0]-a[0],s[1]-a[1],s[2]-a[2],source.front[0],source.front[1],source.front[2],
            source.up[0],source.up[1],source.up[2],source.fov,source.aspect,
            v[0]-a[0],v[1]-a[1],v[2]-a[2],eye.position[0],eye.position[1],eye.position[2],
            right.position[0],right.position[1],right.position[2],
            eye.orientation[0],eye.orientation[1],eye.orientation[2],eye.orientation[3],
            g[0]-a[0],g[1]-a[1],g[2]-a[2],other.front[0],other.front[1],other.front[2],
            other.up[0],other.up[1],other.up[2]
        };
        for(float value:info)if(!std::isfinite(value) || std::abs(value)>128)return;
        char line[bytes]{};
        int n=std::snprintf(line,bytes,"%.6f %d %u %llu %d %d",t,int(pair.seat.orbit.valid),
                            pair.sequence,(unsigned long long)pair.serial,int(pair.held),int(pair.seat.delayed));
        if(n<0 || size_t(n)>=bytes)return;
        for(float value:info) {
            const auto left=bytes-size_t(n);
            const int used=std::snprintf(line+n,left," %.8g",value);
            if(used<0 || size_t(used)>=left)return;
            n+=used;
        }
        const int used=std::snprintf(line+n,bytes-size_t(n),
            " %llu %.8g %.8g %.8g %.8g %.8g %.8g %.8g %.8g %.8g %.8g\n",
            (unsigned long long)frame.sequence,eye.left,eye.right,eye.down,eye.up,
            p.yaw,p.pitch,p.roll,p.x,p.y,p.z);
        if(used<0 || size_t(used)>=bytes-size_t(n))return;
        const auto count=size_t(n)+size_t(used);
        if(std::fwrite(line,1,count,file_)!=count){rows_=limit;return;}
        if(!(++rows_%128) && std::fflush(file_))rows_=limit;
    }
};
inline CameraObservation cameraObservation;
} // namespace vr::audit::motion
