#pragma once
#include "PointerField.h"
#include "PointerPatch.h"
#include "good_render.h"
#include <cstdint>
#include <algorithm>
#include <cmath>

namespace vr {
// Depth is read back asynchronously. The physical mouse position, the
// actual GW2 pick pixel and its camera must travel with the sample. A
// moving handoff starts at that sample and applies the new physical
// delta before reprojecting the pick into the current frame.
struct PointerSample {
    good_render::Camera relative{};
    Lens lens{};
    float mouseX{},mouseY{},u{},v{};
    bool avatar{};
    uint64_t serial{};
    float feet[3]{},arm[3]{};
    static PointerSample capture(good_render::Camera c,Lens lens,const float* position,
                                 float x,float y,float u,float v,
                                 uint64_t serial=0,const float* arm=nullptr) noexcept {
        if(position) for(int i=0;i<3;++i) c.position[i]-=position[i];
        PointerSample s{c,lens,x,y,u,v,position!=nullptr};
        if(position && arm) {
            s.serial=serial;
            std::copy_n(position,3,s.feet);
            std::copy_n(arm,3,s.arm);
        }
        return s;
    }
};

// In Fixed Mode the game camera orbits independently of the observer.
// Express the first pick as a direction from the observer, in the
// original camera's axes. Moving a mouse changes only that direction.
// Subsequent samples can refine range without steering the pointer.
class DeskRay {
    Lens lens_{};
    float u_{},v_{},a_{},b_{};
public:
    explicit operator bool() const noexcept {return lens_.valid();}
    float x(float u) const noexcept {return a_+2*(u-u_)*lens_.tanX;}
    float y(float v) const noexcept {return b_-2*(v-v_)*lens_.tanY;}

    void begin(const float* arm,good_render::Camera& origin,const PointerSample& first,
               float& a,float& b,float& inverse) noexcept {
        if(!arm) return;
        auto seat=origin;
        for(int k=0;k<3;++k) seat.position[k]=arm[k];
        CameraDelta offset{};
        if(!relativeCamera(origin,seat,offset)) return;
        const auto* t=offset.translation;
        // Reject surfaces at or behind the virtual camera.
        const float z=1+t[2]*inverse;
        if(!(z>.2f)) return;
        a_=a=(a+t[0]*inverse)/z;
        b_=b=(b+t[1]*inverse)/z;
        inverse/=z;
        u_=first.mouseX;v_=first.mouseY;lens_=first.lens;
        origin=seat;
    }

    void refine(const good_render::Camera& origin,const PointerSample& read,
                float depthInverse,float& inverse) const noexcept {
        // A depth texel belongs to the camera AND the raw mouse at
        // submission. Solve for range on that ray, never today's ray.
        CameraDelta d{};
        if(!relativeCamera(origin,read.relative,d)) return;
        const auto* t=d.translation;
        const auto* r=d.rotation;
        const float a=x(read.mouseX),b=y(read.mouseY);
        const float direction=a*r[2]+b*r[5]+r[8];
        const float denom=1-t[2]*depthInverse;
        if(!(direction>.15f && denom>.15f && r[8]>.35f)) return;
        // Ignore a clipped pick from a different part of the screen.
        const float z=direction+t[2]*inverse;
        if(!(z>.15f)) return;
        const float u=.5f+.5f*(a*r[0]+b*r[3]+r[6]+t[0]*inverse)/(z*read.lens.tanX);
        const float v=.5f-.5f*(a*r[1]+b*r[4]+r[7]+t[1]*inverse)/(z*read.lens.tanY);
        if(std::abs(u-read.u)>.06f || std::abs(v-read.v)>.07f) return;
        // At an occlusion boundary a full correction can alternate
        // indefinitely between foreground and background. Relax depth
        // alone. Mouse and headset orientation never pass through this.
        const float wanted=direction*depthInverse/denom;
        inverse+=.45f*(wanted-inverse);
        if(inverse<.00001f) inverse=0;
    }
};

// Counter the source orbit in GW2's pick coordinates. A stationary
// mouse has one reference direction, even when the user looks completely
// away. Recomputing from that reference prevents drift across
// a full rotation, a foreground occluder or a short cursor handoff.
class PointerAim {
    good_render::Camera previous_{},origin_{};
    Lens lens_{};
    uint64_t time_{},quietSince_{},lastSample_{};
    float lastDepth_{-1};
    float lastU_{},lastV_{},a_{},b_{},inv_{};
    bool hadAvatar_{},anchored_{};
    PointerField field_{};
    PointerContact contact_{};
    float baseAvatar_[3]{};
    bool measured_{},outside_{};
    DeskRay desk_{};
    static float smooth(float t) noexcept {
        t=std::clamp(t,0.f,1.f);
        return t*t*(3-2*t);
    }
public:
    void reset() noexcept {*this={};}
    PointerField field() const noexcept {return field_;}
    PointerContact contact() const noexcept {return contact_;}
    PointerField update(uint64_t now,const good_render::Camera& camera,Lens lens,
                        const float* avatar,float u,float v,float inverseDepth,bool compensate,
                        const PointerSample* observation=nullptr,const float* arm=nullptr,
                        uint64_t serial=0,const PointerPatch* patch=nullptr) noexcept {
        contact_={};
        if(!(u>=0 && u<1 && v>=0 && v<1 && lens.valid() &&
             std::isfinite(lens.tanX) && std::isfinite(lens.tanY))) {reset();return {};}
        auto current=camera;
        if(avatar) for(int i=0;i<3;++i) current.position[i]-=avatar[i];
        CameraDelta step{};
        // A missed render tick must not snap the cursor to its desktop
        // pixel. Preserve the reference across a short stall only while
        // the lens, coordinate system, heading and camera arm agree.
        // This is independent of the short foreground input deadline.
        const bool continuous=time_ && now>=time_ && now-time_<=500 && lens_.valid() &&
            std::abs(lens.tanX/lens_.tanX-1)<.02f && std::abs(lens.tanY/lens_.tanY-1)<.02f &&
            hadAvatar_==bool(avatar) && relativeCamera(previous_,current,step) && step.rotation[8]>.85f &&
            (now-time_<=180 || std::hypot(step.translation[0],step.translation[1],step.translation[2])<1.f);
        if(!continuous) {field_={};anchored_=false;}
        const bool sameMouse=u==lastU_ && v==lastV_;
        const bool compatible=observation && avatar && observation->avatar && inverseDepth>=0 &&
            observation->lens.valid() &&
            std::abs(lens.tanX/observation->lens.tanX-1)<.02f &&
            std::abs(lens.tanY/observation->lens.tanY-1)<.02f;
        const bool paired=compatible && observation->mouseX==u && observation->mouseY==v;
        const auto moved=[](const float* p,const float* q) {
            return std::hypot(p[0]-q[0],p[1]-q[1],p[2]-q[2]);
        };
        // After a drag, the mouse can move on every sample. Use the
        // last submitted point to establish a desk ray, then apply the
        // entire new delta below. Never reuse its pixel as today's pick.
        const bool movingStart=!anchored_ && !sameMouse && continuous && compatible &&
            compensate && arm && serial>1 && observation->serial==serial-1 && now-time_<=90 &&
            observation->mouseX==lastU_ && observation->mouseY==lastV_ &&
            moved(avatar,observation->feet)<=2.5f && moved(arm,observation->arm)<=.35f &&
            std::abs(u-lastU_)<.08f && std::abs(v-lastV_)<.10f;
        if(anchored_ && measured_ && avatar) {
            const auto distance=[](const float* p){return std::hypot(p[0],p[1],p[2]);};
            if(desk_) {
                // The arm is relative to the feet. Walking is continuous.
                // A teleport, change of camera, or boom contact is not.
                if(!arm || moved(avatar,baseAvatar_)>2.5f || moved(arm,origin_.position)>.35f)
                    anchored_=false;
                else for(int i=0;i<3;++i) baseAvatar_[i]=avatar[i];
            } else if(moved(avatar,baseAvatar_)>.30f ||
                      std::abs(distance(current.position)-distance(origin_.position))>.8f)
                anchored_=false;
        }
        // Remember an off-screen target during a head-only look away.
        // Moving the mouse there starts a pick in the new view instead.
        const bool movingPick=anchored_ && desk_ && compensate && (sameMouse || !outside_) &&
            now-lastSample_<=165 &&
            std::abs(u-lastU_)<.08f && std::abs(v-lastV_)<.10f;
        if(!sameMouse && !movingPick) anchored_=false;
        const bool tracked=movingPick && compatible &&
            std::abs(u-observation->mouseX)<.08f && std::abs(v-observation->mouseY)<.10f;
        if(movingPick) {
            a_=desk_.x(u);b_=desk_.y(v);
            if(tracked) {
                const float prior=inv_;
                desk_.refine(origin_,*observation,inverseDepth,inv_);
                if(patch && observation->serial && moved(avatar,observation->feet)<=.6f) {
                    auto seat=origin_;
                    for(int i=0;i<3;++i) seat.position[i]+=avatar[i]-observation->feet[i];
                    CameraDelta delta{};
                    if(relativeCamera(seat,observation->relative,delta))
                        inv_=patch->resolve(delta,observation->lens,a_,b_,prior,inv_);
                }
            }
        }
        // A loading camera or a moving avatar can leave us anchored to a
        // blade of grass that has long since passed. Renew parallax only
        // after a settled view and two consistent depth samples. Keep
        // the current virtual pixel through this change of basis.
        if(!continuous || !sameMouse || step.rotation[8]<.999999f ||
           std::hypot(step.translation[0],step.translation[1],step.translation[2])>.004f ||
           !(inverseDepth>=0 && lastDepth_>=0) ||
           std::abs(inverseDepth-lastDepth_)>.025f*std::max(.001f,inverseDepth)) quietSince_=now;
        lastDepth_=inverseDepth;
        if(paired || tracked || movingStart) lastSample_=now;
        const bool observing=movingStart || paired || (anchored_ && measured_ && now>=lastSample_ && now-lastSample_<=125);
        if(continuous && (compensate || (sameMouse && observing && step.rotation[8]>.99996f))) {
            if(anchored_ && !measured_ && now-quietSince_>=225) {
                CameraDelta angle{};
                // Keep the original anchor across even a long look away.
                // Reacquiring past the taper would cause return drift.
                if(relativeCamera(origin_,previous_,angle) && angle.rotation[8]>.9925f &&
                   std::abs(field_.x)<.20f && std::abs(field_.y)<.21f) anchored_=false;
                quietSince_=now;
            }
            if(!anchored_) {
                const float x=PointerField::apply(u,field_.x),y=PointerField::apply(v,field_.y);
                origin_=previous_;
                desk_={};
                a_=(2*x-1)*lens_.tanX;b_=(1-2*y)*lens_.tanY;
                inv_=avatar && inverseDepth>0 && inverseDepth<12.5f ? inverseDepth:0;
                measured_=sameMouse && paired;
                anchored_=inverseDepth>=0 && (!observation || measured_);
                if(measured_ || movingStart) {
                    origin_=observation->relative;
                    a_=(2*observation->u-1)*observation->lens.tanX;
                    b_=(1-2*observation->v)*observation->lens.tanY;
                    for(int i=0;i<3;++i) baseAvatar_[i]=avatar[i];
                    desk_.begin(movingStart ? observation->arm : arm,origin_,*observation,a_,b_,inv_);
                    if(movingStart) {
                        if(desk_) {
                            anchored_=measured_=true;
                            a_=desk_.x(u);
                            b_=desk_.y(v);
                        } else {
                            // Behind the seat. Leave the new ray unpinned.
                            origin_=previous_;
                            a_=(2*x-1)*lens_.tanX;
                            b_=(1-2*y)*lens_.tanY;
                        }
                    }
                }
            }
            outside_=true;
            CameraDelta d{};
            if(relativeCamera(origin_,current,d)) {
                const auto* r=d.rotation;
                const auto* t=d.translation;
                auto view=[&](int k){return a_*r[k]+b_*r[3+k]+r[6+k]+t[k]*inv_;};
                const float z=view(2);
                // A surface outside the source frustum cannot be selected.
                // Ease back into normal client coordinates during a large
                // turn, retaining the world point for the return journey.
                const float hold=smooth((r[8]-.10f)/.25f)*smooth((z-.15f)/.14f);
                const float x=.5f+.5f*view(0)/(std::max(z,.15f)*lens.tanX);
                const float y=.5f-.5f*view(1)/(std::max(z,.15f)*lens.tanY);
                outside_=hold<.9999f || !(x>=0 && y>=0 && x<1 && y<1);
                const float tx=hold*PointerField::shift(u,x,PointerField::maxShift);
                const float ty=hold*PointerField::shift(v,y,PointerField::maxShift);
                field_.x=movingPick ? tx : std::clamp(tx,field_.x-.095f,field_.x+.095f);
                field_.y=movingPick ? ty : std::clamp(ty,field_.y-.105f,field_.y+.105f);
                // The depth used for parallax and the depth used in both
                // eyes must name the same point, even when an object
                // crosses the pick ray. Never pin a clipped or stale ray.
                if(anchored_ && measured_ && observing && z>.15f && hold>.9999f)
                    contact_={x,y,inv_>0 ? z/inv_ : -1.f};
            }
        } else if(continuous && step.rotation[8]<.99996f) anchored_=false;
        previous_=current;lens_=lens;time_=now;hadAvatar_=bool(avatar);
        lastU_=u;lastV_=v;
        return field_;
    }
};
} // namespace vr
