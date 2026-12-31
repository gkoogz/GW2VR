#pragma once
#include "PointerAim.h"
#include "HeadSample.h"
#include "PlayerCamera.h"
#include "GroundDrop.h"

namespace vr {
// Keep one physical frame of reference for the game queue and both
// eyes. All positions are in metres. The last completed XR locate owns
// the pose. The most recent game camera still owns the clickable image.
struct PointerRig {
    float arm[3]{},origin[3]{};
    float desk{},yaw{},pitch{},q[4]{},deskPitch{};
    PointerFrustum bounds{};
    PointerPanel ui{};
    uint64_t time{},epoch{},generation{};
    bool orbit{};
    // A published rig is always the eyes. The message consumer can shift
    // a private copy to a tracked hand and drop it on the next mouse input.
    uint64_t handSurface{};
    float handScale{};
    bool hiddenPanel{};

    static PointerRig locate(const HeadPoseSample& physical,const Eye& left,const Eye& right,
                             float heading,const float* seat,const float* avatar,
                             bool orbit,uint64_t generation,PlayerCamera tuning={}) noexcept {
        const auto pose=tuning.look(physical);
        if(!pose.valid || !pose.stamp || !pose.epoch || !generation ||
           !std::isfinite(heading) || !seat || !avatar) return {};
        PointerRig r;
        r.bounds=PointerFrustum::tangents(left,right);
        if(!r.bounds.valid()) return {};
        r.time=pose.stamp;r.epoch=pose.epoch;r.generation=generation;r.orbit=orbit;
        r.desk=heading;r.yaw=pose.yaw;r.pitch=pose.pitch;
        r.deskPitch=tuning.degrees*.01745329252f;
        std::copy_n(pose.orientation,4,r.q);
        // The eye pair is in recentered XR coordinates before alignment.
        // Convert the centre to GW2 coordinates. Neither eye by itself is
        // the origin of the pointer, even with asymmetric eye positions.
        const float s=std::sin(heading),c=std::cos(heading);
        const auto mid=[&](int i) {return .5f*(left.position[i]+right.position[i]);};
        float centre[]{mid(0),mid(1),mid(2)};
        float identity[]{0,0,0,1};
        tuning.tilt(identity,centre);
        const float x=centre[0],y=centre[1],z=-centre[2];
        const float shift[]{x*c-z*s,y,x*s+z*c};
        for(int i=0;i<3;++i) {
            r.arm[i]=seat[i]-avatar[i];
            r.origin[i]=seat[i]+shift[i];
            if(!std::isfinite(r.arm[i]) || !std::isfinite(r.origin[i])) return {};
        }
        return r;
    }
    const float* current(uint64_t now,bool mode,uint64_t world,uint64_t tracking) const noexcept {
        return time && now>=time && now-time<=120 && generation==world &&
               epoch==tracking && orbit==mode ? arm:nullptr;
    }
    void bindPanel(const HudPlacement& panel,const Eye& left,const Eye& right,float scale,
                   bool visible,uint64_t surface) noexcept {
        ui=(visible || surface) ? PointerPanel::locate(panel,left,right,scale):PointerPanel{};
        hiddenPanel=!visible;
        handSurface=surface;handScale=scale;
    }
    // Emitter and HUD work in metres, +Z forward. Re-express the offset
    // once in GW2 world units. The head lean, seat lift and pivot are
    // already in origin. Never add them again when extending the ray.
    bool fromHand(HudPlacement::Point hand) noexcept {
        if(!ui || !handSurface || !(handScale>0 && std::isfinite(handScale)) ||
           !(std::hypot(hand.x,hand.y,hand.z)<4))return false;
        const auto p=ui.panel.local(hand);
        const float x=(p.x-ui.centre.x)/handScale;
        const float up=(p.y-ui.centre.y)/handScale;
        const float forward=(p.z-ui.centre.z)/handScale;
        const float cp=std::cos(deskPitch),sp=std::sin(deskPitch);
        const float y=up*cp+forward*sp,z=forward*cp-up*sp;
        const float c=std::cos(desk),s=std::sin(desk);
        if(!std::isfinite(x+y+z+c+s))return false;
        origin[0]+=x*c-z*s;origin[1]+=y;origin[2]+=x*s+z*c;
        ui.centre=p;
        hiddenPanel=false;
        return true;
    }
    PointerView view(const float* feet) const noexcept {
        auto v=PointerView::direction(desk+yaw,pitch);
        v.orient(desk,q,bounds);v.deskPitch=deskPitch;
        v.orbit=orbit;v.epoch=epoch;
        if(!hiddenPanel)v.ui=ui;
        for(int k=0;k<3;++k) v.offset[k]=(origin[k]-feet[k])-arm[k];
        return v;
    }
    PointerProjection projection(const good_render::Camera& source,Lens lens,float inverse) const noexcept {
        if(!time || !lens.valid() || !(inverse>=0 && inverse<=12.5f)) return {};
        // Subtract the camera position first, so the matrix calculation
        // stays in local coordinates even on a large map.
        auto camera=source;
        std::fill_n(camera.position,3,0.f);
        DeskPointer d;
        if(!d.place(view(source.position),camera,lens,arm,false)) return {};
        d.map.inverseMetres=inverse;
        return d.map;
    }
};
inline std::atomic<PointerRig> pointerRig{};

// The pick transform only needs the view basis. Do not carry three
// 4x4 render matrices per input event.
struct PointerCamera {
    float position[3]{},front[3]{},up[3]{};
    static PointerCamera capture(const good_render::Camera& c) noexcept {
        PointerCamera a{};
        std::copy_n(c.position,3,a.position);
        std::copy_n(c.front,3,a.front);
        std::copy_n(c.up,3,a.up);
        return a;
    }
    good_render::Camera camera() const noexcept {
        good_render::Camera c{};
        std::copy_n(position,3,c.position);
        std::copy_n(front,3,c.front);
        std::copy_n(up,3,c.up);
        return c;
    }
    bool operator==(const PointerCamera& b) const noexcept {
        return std::equal(position,position+3,b.position) &&
               std::equal(front,front+3,b.front) && std::equal(up,up+3,b.up);
    }
};

// Compact camera record for the message queue. No D3D pointer, lock on
// the renderer, or button event ever crosses the XR/game boundary.
struct PointerInput {
    PointerMap original{};
    PointerCamera source{};
    uint64_t generation{},epoch{};
    bool orbit{};
    uint64_t travel{};
    GroundDrop drop{}; // of the surface last read under the hand
    bool theater{}; // direct client pixels, never a geometry projection
    static PointerInput screen(uint64_t generation,float u,float v,uint64_t travel) noexcept {
        PointerInput input{};
        input.theater=true;
        input.generation=generation;
        input.epoch=generation; // frame basis changes with the screen, not a head sample
        input.original.field.sourceX=u;
        input.original.field.sourceY=v;
        input.travel=travel;
        return input;
    }
    static PointerInput bind(PointerMap map,const good_render::Camera& camera,const PointerRig& rig) noexcept {
        PointerInput input{map,PointerCamera::capture(camera)};
        input.generation=rig.generation;input.epoch=rig.epoch;input.orbit=rig.orbit;
        return input;
    }
    PointerMap updated(const PointerRig& rig,uint64_t now) const noexcept {
        if(theater)return {};
        if(!generation) return original;
        if(!rig.current(now,orbit,generation,epoch)) return {};
        const auto p=rig.projection(source.camera(),original.projection.game,original.projection.inverseMetres);
        return p ? PointerMap{original.field,p,original.surface}:PointerMap{};
    }
};

// Re-evaluate one measured range from the actual observer for this
// pair. Repeating a source frame must never integrate a previous update.
template<class Frame>
bool locatePointer(Frame& f,const PointerRig& rig,uint64_t now) noexcept {
    const auto& g=f.grid;
    if(!f.mapped || !g || !f.cursorContact.z || !(f.cursorX>=0 && f.cursorY>=0) ||
       !rig.current(now,g.orbit,f.generation,g.epoch)) return false;
    const auto p=rig.projection(f.camera,f.lens,g.inverseMetres);
    const auto contact=p.contact(g.x,g.y);
    if(!contact.z) return false;
    auto next=p.grid(contact,g.x,g.y,g.width,g.height);
    if(!next) return false;
    next.presses=g.presses;next.epoch=g.epoch;next.travel=g.travel;next.steering=g.steering;
    next.inverseMetres=g.inverseMetres;next.orbit=g.orbit;next.route=g.route;
    f.grid=next;f.cursorContact=contact;
    f.cursorX=(int(contact.x*g.width)+.5f)/g.width;
    f.cursorY=(int(contact.y*g.height)+.5f)/g.height;
    return true;
}
} // namespace vr
