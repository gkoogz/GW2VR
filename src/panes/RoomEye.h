#pragma once
#include "Types.h"

namespace vr::pane {
// A session-local opt-in. The compositor supplies the room. This control
// never reads a camera, changes a setting on disk or starts a desktop hook.
class RoomEye {
    bool on_{},pressed_{};
    uint64_t pressedAt_{};
public:
    static constexpr float width=4.4f; // degrees at the centre
    bool on() const noexcept {return on_;}
    bool pressed() const noexcept {return pressed_;}
    void cancel() noexcept {pressed_=false;}
    void reset() noexcept {*this={};}

    // A press on another surface followed by a release over the eye is
    // not consent. A lost release, switcher, or obsolete scene cancels it.
    bool take(const Event& e,bool available,uint64_t now) noexcept {
        using Kind=Event::Kind;
        if(e.kind!=Kind::Press && e.kind!=Kind::Release && e.kind!=Kind::Cancel)return false;
        const bool eye=e.hit.part==Part::RoomEye;
        const bool was=pressed_;
        cancel();
        // When a window drag ends over this control, pass the release
        // back to the window that actually owns it (and vice versa).
        const bool ours=e.kind==Kind::Press?eye:was;
        if(!eye || !available || !e.time || (now>e.time && now-e.time>500))return ours;
        if(e.kind==Kind::Press) {pressed_=true;pressedAt_=e.time;}
        if(e.kind==Kind::Release && was && e.time>=pressedAt_ && e.time-pressedAt_<=3000)on_=!on_;
        return ours;
    }

    // Travel along the outward angular normal of the *finished* lower
    // edge. A fixed v offset would shrink with distance and rotate into
    // the image on a bowed screen. Face the disc back towards the seat.
    static Pane place(const Pane& sheet) noexcept {
        if(!sheet.valid())return {};
        const auto outside=[&](float u,float v,float du,float dv,float gap) {
            const auto p=sheet.point(u,v),a=sheet.point(u-du,v-dv),b=sheet.point(u+du,v+dv);
            const Point d{b.x-a.x,b.y-a.y,b.z-a.z};
            const Point normal{d.y*p.z-d.z*p.y,d.z*p.x-d.x*p.z,d.x*p.y-d.y*p.x};
            const float distance=std::hypot(p.x,p.y,p.z),n=std::hypot(normal.x,normal.y,normal.z);
            if(!(n>1.e-7f && distance>.05f))return Pane{};
            const float k=std::tan(gap*HudPlacement::rad)*distance/n;
            float yaw,pitch;
            direction({p.x+normal.x*k,p.y+normal.y*k,p.z+normal.z*k},yaw,pitch);
            if(!(std::abs(pitch)<(Limits::reach-.5f*width)*HudPlacement::rad))return Pane{};
            float x,y,r;
            if(sheet.meets({{},yaw,pitch},x,y,r) && Box{0,0,1,1}.holds(x,y))return Pane{};
            return Pane::window(yaw,pitch,std::max(.55f,distance),width,1,0);
        };
        if(auto button=outside(.075f,1,.005f,0,3.45f);button.valid())return button;
        // At an extreme downward tilt the lower edge can be beyond the
        // pointer's pitch stop. Stay near that corner on the left rim.
        for(float v:{.95f,.85f,.70f})
            if(auto button=outside(0,v,0,.005f,3.45f);button.valid())return button;
        return {};
    }
};
} // namespace vr::pane
