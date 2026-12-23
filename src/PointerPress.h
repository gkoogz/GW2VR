#pragma once
#include "Bridge.h"
#include "Observer.h"
#include "HudPlacement.h"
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
        unsigned panels{},changedSurface{},afterJump{},afterMove{},resumed{};
        unsigned withoutMotion{},firstMotionJump{},delayed{};
        unsigned turnEdges{},turnPairs{},turnShifts{},turnReleaseShifts{},freeShifts{};
        float turnPeak{},freePeak{};
    };
private:
    struct Sample {
        uint64_t time{},generation{},epoch{};
        unsigned presses{};
        int width{},height{};
        float x{},y{},dir[3]{};
        bool panel{};
        uint64_t travel{},steering{};
    } last_{},watch_{},hand_{};
    bool gap_{};
    static float difference(const Sample& a,const Sample& b) noexcept {
        const float chord=std::hypot(a.dir[0]-b.dir[0],a.dir[1]-b.dir[1],a.dir[2]-b.dir[2]);
        return 114.591559f*std::asin(std::min(1.f,.5f*chord));
    }
    float left_[3]{};
    bool paired_{},panel_{};
public:
    bool eye(unsigned index,const Eye& eye,const good_render::Camera& anchor,
             const FrameInfo* f,uint64_t now,Report& report,const HudPlacement* control=nullptr) noexcept {
        if(!f || !f->grid || !f->mapped || (!control && (!f->cursorContact.z || !f->lens.valid()))) {
            // A pair with no pointer is an interruption. Never compare
            // across a one-eyed pointer or mix two different surfaces.
            if(index && paired_) {last_={};watch_={};hand_={};}
            gap_=true;paired_=false;return false;
        }
        if(!index) {
            std::copy_n(eye.position,3,left_);
            paired_=true;panel_=control!=nullptr;
            return false;
        }
        if(!paired_ || panel_!=(control!=nullptr)) {paired_=false;last_={};watch_={};hand_={};return false;}
        paired_=false;
        const auto& g=f->grid;
        const auto& p=f->cursorContact;
        Sample current{now,f->generation,g.epoch,g.presses,g.width,g.height,g.x,g.y};
        current.travel=g.travel;
        current.steering=g.steering;
        const auto previous=last_;
        // Exclude unpaired presses, map changes, tracking resets and
        // stale observations. Still seed the next comparison.
        auto matches=[&](const Sample& a,uint64_t age) {
            return a.time && a.generation==current.generation && a.epoch==current.epoch &&
                   a.width==g.width && a.height==g.height && now>=a.time && now-a.time<=age;
        };
        const bool press=previous.presses+1==g.presses && matches(previous,gap_?150:100);
        current.panel=panel_;
        if(control) {
            // Panel contacts are in seated coordinates. They can be
            // unrelated to the terrain ray passing through this pixel.
            const auto tip=control->point(g.x,g.y);
            current.dir[0]=tip.x;current.dir[1]=tip.y;current.dir[2]=tip.z;
        } else {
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
        }
        const float len=std::hypot(current.dir[0],current.dir[1],current.dir[2]);
        if(!(len>.0001f && std::isfinite(len))) {last_={};return false;}
        for(auto& c:current.dir) c/=len;
        const bool resumed=gap_;
        gap_=false;
        last_=current;
        // An angular comparison is meaningful only over a short time.
        // Keep a separate check on the actual client grid through a
        // slow capture/release, even across a temporary missing ray.
        bool updated=false;
        // The head, desk and game cameras can all turn while the
        // controlling hand stays at the same normalized pixel. Inspect
        // that hand across every observed right edge, including a brief
        // missing pair and the first pair after the turn.
        if(matches(previous,500)) {
            const bool edge=current.steering!=previous.steering;
            const bool turn=edge || (g.steering&1);
            if(edge){++report.turnEdges;updated=true;}
            if(previous.travel==current.travel) {
                const float px=std::max(std::abs(g.x-previous.x)*g.width,std::abs(g.y-previous.y)*g.height);
                if(turn) {
                    ++report.turnPairs;
                    report.turnPeak=std::max(report.turnPeak,px);
                    if(px>3.01f) {
                        ++report.turnShifts;
                        if(edge && !(g.steering&1))++report.turnReleaseShifts;
                    }
                    updated=true;
                } else if(px>3.01f) {
                    ++report.freeShifts;
                    report.freePeak=std::max(report.freePeak,px);
                    updated=true;
                }
            }
        }
        if(press)hand_=current;
        else if(!matches(hand_,1000) || hand_.presses!=g.presses)hand_={};
        else {
            const float dx=std::abs(g.x-hand_.x),dy=std::abs(g.y-hand_.y);
            const bool moved=hand_.travel!=g.travel;
            if(moved || dx*g.width>3.01f || dy*g.height>3.01f) {
                if(!moved || std::max(dx,dy)>.125f) {
                    if(moved)++report.firstMotionJump;
                    else ++report.withoutMotion;
                    if(now-hand_.time>150)++report.delayed;
                    updated=true;
                }
                hand_={};
            }
        }
        if(!press) {
            // Inspect the release and first visible pair after a press,
            // not just the down edge. Count at most once per click.
            if(!matches(watch_,150) || watch_.presses!=g.presses) {watch_={};return updated;}
            const float x=std::abs(g.x-watch_.x),y=std::abs(g.y-watch_.y);
            if(x>.25f || y>.25f)++report.afterMove;
            else if(x*g.width>3.01f || y*g.height>3.01f) {watch_={};return updated;}
            else if(current.panel!=watch_.panel)++report.changedSurface;
            else if(difference(current,watch_)>2.f)++report.afterJump;
            else return updated;
            watch_={};
            if(resumed)++report.resumed;
            return true;
        }
        watch_=current;
        if(resumed)++report.resumed;
        if(current.panel)++report.panels;
        const float dx=std::abs(g.x-previous.x),dy=std::abs(g.y-previous.y);
        if(dx*g.width>3.01f || dy*g.height>3.01f) {
            ++report.moved;
            if(dx>.25f || dy>.25f) ++report.largeMove;
        } else if(current.panel!=previous.panel) {
            ++report.changedSurface;
        } else {
            const float angle=difference(current,previous);
            ++report.still;
            if(angle>2) ++report.overTwo;
            report.peak=std::max(report.peak,angle);
        }
        return true;
    }
};
} // namespace vr
