#pragma once
#include "CaptureStorage.h"
#ifdef GW2VR_FRAME_AUDIT
#include "BoomClearance.h"
#include "CameraTrack.h"
#include <cstdio>
#include <cstring>

namespace vr::audit {
// Optional, local simulator evidence. Keep both sides of the asynchronous
// collision query. A repeated display pose is not a second GPU witness.
// One record is 8 bytes of ticks, 7 floats (origin, unit axis, length) and
// 65 x 65 floats of reverse depth. No scene colour, UI or physical input.
struct MotionSources {
    static bool enabled() noexcept {
        static const bool on=GetFileAttributesA(GW2VR_AUDIT_DIR "motion-sources")!=INVALID_FILE_ATTRIBUTES;
        return on;
    }
    struct Depth {
        static constexpr auto side=BoomRay::side;
        uint64_t stamp{};
        float ray[7]{};
        float values[side*side]{};
        void read(const BoomRay& source,uint64_t tick,const void* bytes,unsigned pitch) noexcept {
            if(!enabled() || !tick || !bytes || pitch<side*sizeof(float))return;
            const auto data=static_cast<const unsigned char*>(bytes);
            for(unsigned i=0;i<3;++i){ray[i]=source.pivot[i];ray[i+3]=source.axis[i];}
            ray[6]=source.length;
            for(unsigned y=0;y<side;++y)std::memcpy(values+y*side,data+y*pitch,sizeof(float)*side);
            stamp=tick;
        }
        void save() noexcept {
            static unsigned count=0;
            if(!stamp || count>=4096 || !storage::reserve(sizeof stamp+sizeof ray+sizeof values))return;
            FILE* f=nullptr;
            if(!fopen_s(&f,GW2VR_AUDIT_DIR "sweeps.bin","ab") && f) {
                std::fwrite(&stamp,sizeof stamp,1,f);
                std::fwrite(ray,sizeof ray,1,f);
                std::fwrite(values,sizeof values,1,f);
                std::fclose(f);
                ++count;
            }
            stamp=0;
        }
    };
    static void path(uint64_t tick,const BoomRay& ray,uint64_t field,float hit,float limit) noexcept {
        static unsigned count=0;
        if(!enabled() || count>=24000)return;
        FILE* f=nullptr;
        if(!fopen_s(&f,GW2VR_AUDIT_DIR "paths.tsv","a") && f) {
            if(!count)std::fprintf(f,"tick field x y z dx dy dz length hit limit\n");
            std::fprintf(f,"%llu %llu %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
                         tick,field,ray.pivot[0],ray.pivot[1],ray.pivot[2],
                         ray.axis[0],ray.axis[1],ray.axis[2],ray.length,hit,limit);
            ++count;
            std::fclose(f);
        }
    }
    static void early(double ms,uint64_t world,const float* p) noexcept {
        static unsigned count=0;
        if(!enabled() || !p || count>=24000)return;
        FILE* f=nullptr;
        if(!fopen_s(&f,GW2VR_AUDIT_DIR "motion-step.tsv","a") && f) {
            if(!count)std::fprintf(f,"ms world x y z\n");
            std::fprintf(f,"%.4f %llu %.9g %.9g %.9g\n",ms,world,p[0],p[1],p[2]);
            ++count;
            std::fclose(f);
        }
    }
    static void source(double ms,uint64_t tick,uint64_t world,const good_render::Camera& c,
                       const float* p,float desk,float turn,bool pan) noexcept {
        static unsigned count=0;
        if(!enabled() || !p || count>=24000)return;
        FILE* f=nullptr;
        if(!fopen_s(&f,GW2VR_AUDIT_DIR "motion-input.tsv","a") && f) {
            if(!count)std::fprintf(f,"ms tick world cx cy cz fx fy fz x y z desk turn pan\n");
            std::fprintf(f,"%.4f %llu %llu %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %d\n",
                ms,tick,world,c.position[0],c.position[1],c.position[2],c.front[0],c.front[1],c.front[2],
                p[0],p[1],p[2],desk,turn,int(pan));
            ++count;
            std::fclose(f);
        }
    }
    static void pair(double ms,uint64_t tick,uint64_t world,uint64_t scene,unsigned seq,
                     const TrackedView& v,const WalkAvatar& original,const WalkAvatar& feet,
                     float yaw) noexcept {
        static unsigned count=0;
        if(!enabled() || !feet.valid || count>=24000)return;
        FILE* f=nullptr;
        if(!fopen_s(&f,GW2VR_AUDIT_DIR "motion-pair.tsv","a") && f) {
            if(!count)std::fprintf(f,"ms tick world scene seq src rawX rawY rawZ x y z yaw\n");
            std::fprintf(f,"%.4f %llu %llu %llu %u %llu %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
                ms,tick,world,scene,seq,v.sourceTick,
                original.position[0],original.position[1],original.position[2],
                feet.position[0],feet.position[1],feet.position[2],yaw);
            ++count;
            std::fclose(f);
        }
    }
};
} // namespace vr::audit
#endif
