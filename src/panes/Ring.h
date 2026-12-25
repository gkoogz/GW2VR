#pragma once
#include "Types.h"

// Where the free pointer points. Headset thread. Package D.
namespace vr::pane {
// Turning the head alone never moves the pointer. Out of view it waits at
// the rim of the lenses, and the first movement takes it from there, because
// that is where the player sees it. During a drag the rim carries it, so a
// window goes right round him by turning the head.
class Ring{
public:
    void tick(const Hand& hand,const View& view,const Pane& sheet,bool dragging,float dt) noexcept {
        dt=dt>0?std::min(dt,.1f):0.f;
        free_=hand.zone==Zone::Free;
        bool red=false;
        if(free_) {
            if(hand.serial!=serial_) {serial_=hand.serial;yaw_=hand.startYaw;pitch_=hand.startPitch;x_=y_=0;}
            const double dx=hand.x-x_,dy=hand.y-y_;
            const bool stroke=std::hypot(dx,dy)>=.5;
            if(stroke || dragging)view.rim(yaw_,pitch_);     // it starts where he sees it
            if(stroke || dragging || seen_ || !view.valid()) {
                steer(yaw_,pitch_,dx,dy);
                x_=hand.x;y_=hand.y;
            }
            if(stroke || dragging)view.rim(yaw_,pitch_);     // nor can the mouse push it out of view
            seen_=view.sees(yaw_,pitch_,1.f);
            atYaw_=yaw_;atPitch_=pitch_;
            view.rim(atYaw_,atPitch_);
            float u,v,range;
            red=!sheet.meets(sight(),u,v,range) || !Box{0,0,1,1}.holds(u,v);
        }
        red_+=std::clamp((red?1.f:0.f)-red_,-dt/.12f,dt/.12f);
    }
    Sight sight() const noexcept {return {{},atYaw_,atPitch_};}   // as shown
    float red() const noexcept {return red_;}                // 0..1, eased
    bool seen() const noexcept {return free_ && seen_;}      // false: dimmed at the rim, a click does nothing
    void fill(Scene& scene) const noexcept {                 // handSerial, ring*
        scene.handSerial=free_?serial_:0;
        scene.ringYaw=atYaw_;scene.ringPitch=atPitch_;
        scene.ringX=x_;scene.ringY=y_;
        scene.ringSeen=seen();
    }
private:
    float yaw_{},pitch_{},atYaw_{},atPitch_{},red_{};        // at: as shown, which can be the rim
    double x_{},y_{};                                        // the travel that is already in it
    uint32_t serial_{};
    bool free_{},seen_{};
};
} // namespace vr::pane
