#pragma once
#include "Bridge.h"
#include "Observer.h"
#include <algorithm>
#include <cmath>

namespace vr {
// Evaluate the geometry actually sent to BOTH eyes, after the late
// observer and physical headset translations. This needs no GPU reads.
// Only cumulative counts and the worst angle leave the stereo thread.
struct PointerPress {
    struct Report {
        unsigned still{},overTwo{},moved{},largeMove{};
        float peak{};
    };
private:
    struct Sample {
        uint64_t time{},generation{},epoch{};
        unsigned presses{};
        int width{},height{};
        float x{},y{},dir[3]{};
    } last_{};
    float left_[3]{};
    bool paired_{};
public:
    bool eye(unsigned index,const Eye& eye,const good_render::Camera& anchor,
             const FrameInfo* f,uint64_t now,Report& report) noexcept {
        if(!f || !f->grid || !f->mapped || !f->cursorContact.z || !f->lens.valid()) {
            paired_=false;last_={};return false;
        }
        if(!index) {
            std::copy_n(eye.position,3,left_);
            paired_=true;
            return false;
        }
        if(!paired_) {last_={};return false;}
        paired_=false;
        const auto& g=f->grid;
        const auto& p=f->cursorContact;
        Sample current{now,f->generation,g.epoch,g.presses,g.width,g.height,g.x,g.y};
        const auto previous=last_;
        // Exclude unpaired presses, map changes, tracking resets and
        // stale observations. Still seed the next comparison.
        const bool press=previous.time && previous.presses+1==g.presses &&
            previous.generation==f->generation && previous.epoch==g.epoch &&
            previous.width==g.width && previous.height==g.height &&
            now>=previous.time && now-previous.time<=100;
        CameraDelta d{};
        if(!relativeCamera(f->camera,anchor,d)) {last_={};return false;}
        const float u=(2*p.x-1)*f->lens.tanX,v=(1-2*p.y)*f->lens.tanY;
        const float inv=p.z>0 ? 1.f/p.z:0;
        const auto* r=d.rotation;
        const auto* up=anchor.up;
        const auto* forward=anchor.front;
        float local[3];
        for(int i=0;i<3;++i) {
            const float centre=(left_[i]+eye.position[i])*(i==2 ? -.5f:.5f);
            local[i]=u*r[i]+v*r[i+3]+r[i+6]+inv*(d.translation[i]-centre);
        }
        for(int i=0;i<3;++i) {
            const int a=(i+1)%3,b=(i+2)%3;
            const float right=up[a]*forward[b]-up[b]*forward[a];
            current.dir[i]=right*local[0]+up[i]*local[1]+forward[i]*local[2];
        }
        const float len=std::hypot(current.dir[0],current.dir[1],current.dir[2]);
        if(!(len>.0001f && std::isfinite(len))) {last_={};return false;}
        for(auto& c:current.dir) c/=len;
        last_=current;
        if(!press) return false;
        const float dx=std::abs(g.x-previous.x),dy=std::abs(g.y-previous.y);
        if(dx*g.width>3.01f || dy*g.height>3.01f) {
            ++report.moved;
            if(dx>.25f || dy>.25f) ++report.largeMove;
        } else {
            const float chord=std::hypot(current.dir[0]-previous.dir[0],current.dir[1]-previous.dir[1],
                                         current.dir[2]-previous.dir[2]);
            const float angle=114.591559f*std::asin(std::min(1.f,.5f*chord));
            ++report.still;
            if(angle>2) ++report.overTwo;
            report.peak=std::max(report.peak,angle);
        }
        return true;
    }
};
} // namespace vr
