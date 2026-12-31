#pragma once
#include "panes/Place.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// Physical rays are in the recentered room in metres (+Z forward). The
// user controls the same normalized hand used by the mouse. Screen UV is
// a control coordinate, never a replacement for GW2's world pick.
struct HandRay {
    pane::Sight line{};
    bool tracked{},button{},down{};

    static HandRay from(const float* q,pane::Point p,bool button,bool down) noexcept {
        if(!q || !(std::hypot(p.x,p.y,p.z)<4) ||
           !(std::abs(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]-1)<.002f))return {};
        HandRay ray;
        ray.line.from=p;
        // Local -Z of the OpenXR aim pose.
        pane::direction({-2*(q[0]*q[2]+q[3]*q[1]),2*(q[3]*q[0]-q[1]*q[2]),
                         1-2*(q[0]*q[0]+q[1]*q[1])},ray.line.yaw,ray.line.pitch);
        ray.tracked=true;ray.button=button;ray.down=button && down;
        return ray;
    }
    bool intersects(const pane::Pane& panel,float& u,float& v) const noexcept {
        float distance{};
        if(!tracked || !panel.meets(line,u,v,distance) || !(distance>.025f && distance<20.f) ||
           !(u>=0 && u<1 && v>=0 && v<1))return false;
        // Reject the remote reverse side of a curved sheet.
        const auto at=panel.point(u,v);
        const auto traced=pane::along(line,distance);
        return at.z>0 && std::hypot(at.x-traced.x,at.y-traced.y,at.z-traced.z)<.004f;
    }
};

// Recentring invalidates outstanding 3D input even if the mode is
// unchanged. Flat views do not have a live world tracking epoch.
constexpr uint64_t handSurface(unsigned mode,unsigned kind,uint64_t epoch=0) noexcept {
    return (epoch<<8) | ((uint64_t(mode)+1)*16+kind);
}

struct HandContact {
    pane::Sight ray{};
    float u{},v{};
    uint64_t time{},mouse{},surface{};
    unsigned side{}; // 0 mouse, 1 left hand, 2 right hand
    bool down{};
    explicit operator bool() const noexcept {return side!=0;}
    // The shared gold pointer shader uses physical right, down, forward
    // from the head centre. Never transform the controller per eye.
    HudPlacement::Point emitter(const pane::View& head) const noexcept {
        const auto p=ray.from;
        const float a=p.x-head.at.x,b=p.y-head.at.y,c=head.at.z-p.z;
        const auto* q=head.q;
        const float x=q[0],y=q[1],z=q[2],w=q[3];
        return {a*(1-2*(y*y+z*z))+b*2*(x*y+w*z)+c*2*(x*z-w*y),
               -a*2*(x*y-w*z)-b*(1-2*(x*x+z*z))-c*2*(y*z+w*x),
               -a*2*(x*z+w*y)-b*2*(y*z-w*x)-c*(1-2*(x*x+y*y))};
    }
};

// One owner. Observe both hands even when the mouse is active, otherwise
// a controller left on a desk would reclaim the cursor on every frame.
class HandChoice {
    struct History {
        pane::Sight rest{};
        bool valid{},armed{};
        uint64_t since{};
        float movement(const HandRay& h,uint64_t now,bool rebase) noexcept {
            if(!h.tracked) { *this={};return 0; }
            if(rebase || !valid || now<since || now-since>350) {
                rest=h.line;since=now;valid=true;return 0;
            }
            const auto& p=h.line.from;const auto& a=rest.from;
            const float moved=std::hypot(a.x-p.x,a.y-p.y,a.z-p.z)/.016f;
            const float turn=std::remainder(h.line.yaw-rest.yaw,6.28318530718f)*std::cos(h.line.pitch);
            return std::max(moved,std::hypot(turn,h.line.pitch-rest.pitch)/.0192f);
        }
    } history_[2]{};
    HandContact last_{};
    uint64_t lastTime_{},mouse_{},surface_{},guardUntil_{},aimed_{};
public:
    void reset() noexcept {*this={};}
    HandContact choose(const HandRay (&hands)[2],const pane::Pane& panel,uint64_t surface,
                       uint64_t now,uint64_t mouse,bool busy=false) noexcept {
        const bool loss=!lastTime_ || now<lastTime_ || now-lastTime_>160 || surface!=surface_;
        const bool manual=mouse!=mouse_ || busy;
        if(manual || loss) {
            last_={};
            if(manual)guardUntil_=now+90;
            if(loss)history_[0]=history_[1]={};
        }
        lastTime_=now;surface_=surface;mouse_=mouse;
        const bool guard=busy || now<guardUntil_;
        HandContact contact[2]{};
        bool pressed[2]{};
        float movement[2]{};
        for(unsigned i=0;i<2;++i) {
            auto& h=history_[i];
            const auto& ray=hands[i];
            movement[i]=h.movement(ray,now,guard || loss);
            float u{},v{};
            const bool inside=ray.intersects(panel,u,v);
            pressed[i]=inside && ray.down && h.armed && !guard;
            // A trigger held at entry, tracking recovery, panel change,
            // focus return or mouse takeover must come up before use.
            h.armed=ray.tracked && ray.button && !ray.down;
            if(!inside || guard)continue;
            const bool held=last_.side==i+1 && last_.down && ray.down;
            contact[i]={ray.line,u,v,now,mouse,surface,i+1,pressed[i] || held};
        }
        unsigned owner=last_.side;
        if(owner && !contact[owner-1]) {
            if(last_.down)guardUntil_=now+90;
            last_={};return {};
        }
        if(!last_.down) {
            if(pressed[0] || pressed[1])owner=pressed[1]?2:1;
            else if(!owner || (now>=aimed_ && now-aimed_>350)) {
                const auto pick=(contact[1] && (!contact[0] || movement[1]>=movement[0]))?1:0;
                if(contact[pick] && movement[pick]>=1)owner=pick+1;
            }
        }
        if(!owner)return {};
        if(owner!=last_.side || movement[owner-1]>=1 || contact[owner-1].down) {
            aimed_=now;
            for(auto& h:history_)h.valid=false;
        }
        last_=contact[owner-1];
        return last_;
    }
};
}
