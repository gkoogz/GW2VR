#pragma once
#include "PointerField.h"
#include "Observer.h"
#include "good_render.h"
#include <cstdint>
#include <algorithm>
#include <cmath>

namespace vr {
// Depth is read back asynchronously. The physical mouse position, the
// actual GW2 pick pixel and its camera must travel with the sample. A
// delayed read from before the last mouse move cannot pin the new ray.
struct PointerSample {
    good_render::Camera relative{};
    Lens lens{};
    float mouseX{},mouseY{},u{},v{};
    bool avatar{};
    static PointerSample capture(good_render::Camera c,Lens lens,const float* position,
                                 float x,float y,float u,float v) noexcept {
        if(position) for(int i=0;i<3;++i) c.position[i]-=position[i];
        return {c,lens,x,y,u,v,position!=nullptr};
    }
};

// Counter the source orbit in GW2's pick coordinates. A stationary
// mouse has one reference ray and one depth, even when the user looks
// completely away. Recomputing from that reference prevents drift across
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
    bool measured_{};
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
                        const PointerSample* observation=nullptr) noexcept {
        contact_={};
        if(!(u>=0 && u<1 && v>=0 && v<1 && lens.valid())) {reset();return {};}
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
        if(!sameMouse) anchored_=false;
        const bool paired=observation && avatar && observation->avatar && inverseDepth>=0 &&
            observation->mouseX==u && observation->mouseY==v && observation->lens.valid() &&
            std::abs(lens.tanX/observation->lens.tanX-1)<.02f &&
            std::abs(lens.tanY/observation->lens.tanY-1)<.02f;
        // A stationary player can turn or look away without giving up
        // the original target. Walking, zooming or moving the mouse
        // changes that target, so remeasure it on the current surface.
        if(anchored_ && measured_ && avatar) {
            const auto distance=[](const float* p){return std::hypot(p[0],p[1],p[2]);};
            if(std::hypot(avatar[0]-baseAvatar_[0],avatar[1]-baseAvatar_[1],
                          avatar[2]-baseAvatar_[2])>.30f ||
               std::abs(distance(current.position)-distance(origin_.position))>.8f)
                anchored_=false;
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
        if(paired) lastSample_=now;
        const bool observing=paired || (anchored_ && measured_ && now>=lastSample_ && now-lastSample_<=125);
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
                a_=(2*x-1)*lens_.tanX;b_=(1-2*y)*lens_.tanY;
                inv_=avatar && inverseDepth>0 && inverseDepth<12.5f ? inverseDepth:0;
                measured_=sameMouse && paired;
                anchored_=inverseDepth>=0 && (!observation || measured_);
                if(measured_) {
                    origin_=observation->relative;
                    a_=(2*observation->u-1)*observation->lens.tanX;
                    b_=(1-2*observation->v)*observation->lens.tanY;
                    for(int i=0;i<3;++i) baseAvatar_[i]=avatar[i];
                }
            }
            CameraDelta d{};
            if(relativeCamera(origin_,current,d)) {
                const auto* r=d.rotation;
                const auto* t=d.translation;
                auto view=[&](int k){return a_*r[k]+b_*r[3+k]+r[6+k]+t[k]*inv_;};
                const float z=view(2);
                // A surface outside the source frustum cannot be selected.
                // Ease back into normal client coordinates during a large
                // turn, retaining the world point for the return journey.
                const float hold=smooth((r[8]-.29f)/.60f)*smooth((z-.15f)/.32f);
                const float x=.5f+.5f*view(0)/(std::max(z,.15f)*lens.tanX);
                const float y=.5f-.5f*view(1)/(std::max(z,.15f)*lens.tanY);
                const float tx=hold*PointerField::shift(u,x,PointerField::maxShift);
                const float ty=hold*PointerField::shift(v,y,PointerField::maxShift);
                field_.x=std::clamp(tx,field_.x-.095f,field_.x+.095f);
                field_.y=std::clamp(ty,field_.y-.105f,field_.y+.105f);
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
