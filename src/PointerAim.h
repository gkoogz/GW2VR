#pragma once
#include "PointerProjection.h"
#include "PointerPatch.h"
#include "good_render.h"
#include <cstdint>
#include <algorithm>
#include <cmath>

namespace vr {
// Depth is read back asynchronously. The physical mouse position, the
// sampled pixel and its original camera travel with each depth patch.
// The patch contributes range only. It cannot change the hand position.
struct PointerSample {
    good_render::Camera relative{};
    Lens lens{};
    float mouseX{},mouseY{},u{},v{};
    bool avatar{};
    uint64_t serial{};
    float feet[3]{},arm[3]{};
    PointerRect area(int width,int height) const noexcept {
        if(!(width>0 && height>0 && u>=0 && u<1 && v>=0 && v<1)) return {};
        const int x=int(u*width),y=int(v*height);
        if(!avatar || !serial || !lens.valid()) return PointerRect::around(width,height,x,y,serial!=0);
        // Observer baseline in the source camera basis. The derivative
        // of the projected point w.r.t. inverse depth sets the crop axes.
        float right=0,up=0,front=0;
        for(int k=0;k<3;++k) {
            const int a=(k+1)%3,b=(k+2)%3;
            const float delta=arm[k]-relative.position[k];
            right+=delta*(relative.up[a]*relative.front[b]-relative.up[b]*relative.front[a]);
            up+=delta*relative.up[k];
            front+=delta*relative.front[k];
        }
        const auto box=PointerRect::along(width,height,x,y,
            .5f*width*(right/lens.tanX-(2*u-1)*front),
            .5f*height*(up/lens.tanY-(1-2*v)*front));
        // Plumb lines meet where the camera would look straight down.
        const auto& c=relative;
        const float side=c.up[2]*c.front[0]-c.up[0]*c.front[2],ahead=c.front[1];
        const float px=(2*u-1)*lens.tanX,py=(1-2*v)*lens.tanY;
        const float dx=(-side+px*ahead)/lens.tanX*width,dy=(c.up[1]-py*ahead)/lens.tanY*height;
        if(!(dy>0))return box;
        return box.down(x,y,dx/dy,height/3);
    }
    // Only the image basis changes. Its pixel, lens and the translation
    // reference used by measure() must remain those of the original copy.
    // In particular, never subtract the avatar's *current* position here.
    void fromDraw(good_render::Camera c) noexcept {
        if(avatar)for(int i=0;i<3;++i)c.position[i]-=feet[i];
        relative=c;
    }
    static PointerSample capture(good_render::Camera c,Lens lens,const float* position,
                                 float x,float y,float u,float v,
                                 uint64_t serial=0,const float* arm=nullptr) noexcept {
        PointerSample s{{},lens,x,y,u,v,position!=nullptr};
        if(position)std::copy_n(position,3,s.feet);
        s.fromDraw(c);
        if(position && arm) {
            s.serial=serial;
            std::copy_n(arm,3,s.arm);
        }
        return s;
    }
};

// The measured OpenXR direction can differ markedly from the current
// game camera, especially at the ground stop of a high-pitch orbit.
struct PointerView {
    good_render::Camera head{};
    using Bounds=PointerFrustum;
    Bounds bounds{};
    float deskYaw{},deskPitch{};
    bool recentered{},orbit{};
    uint64_t epoch{};
    // The arm controls framing. Physical lean and the difference
    // between smoothed and source feet affect only the ray origin.
    float offset[3]{};
    PointerPanel ui{};
    static PointerView direction(float heading,float pitch) noexcept {
        PointerView result;
        if(!std::isfinite(heading) || !std::isfinite(pitch)) return result;
        const float c=std::cos(heading),s=std::sin(heading),v=std::cos(pitch),u=std::sin(pitch);
        auto& h=result.head;
        h.front[0]=-s*v;h.front[1]=u;h.front[2]=c*v;
        h.up[0]=s*u;h.up[1]=v;h.up[2]=-c*u;
        return result;
    }
    // Roll rotates the four limits along with the physical headset.
    // The view quaternion is relative to the recentered OpenXR heading.
    void orient(float desk,const float (&q)[4],Bounds limits) noexcept {
        if(!limits.valid() || !std::isfinite(desk)) return;
        const float x=2*(q[0]*q[1]-q[2]*q[3]),z=2*(q[1]*q[2]+q[0]*q[3]);
        const float s=std::sin(desk),c=std::cos(desk);
        head.up[0]=c*x+s*z;
        head.up[1]=1-2*(q[0]*q[0]+q[2]*q[2]);
        head.up[2]=s*x-c*z;
        bounds=limits;
        deskYaw=desk;recentered=true;
    }
};

// Once the two eye frusta and the observer are available, use an
// absolute angular field. The first object under the mouse must have
// no influence on the direction assigned to the middle of the desk.
struct DeskPointer {
    PointerProjection map{};
    uint64_t epoch{},read{},first{};
    float lastRange{-1};
    bool orbit{};

    bool place(const PointerView& view,const good_render::Camera& camera,Lens lens,
               const float* arm,bool continuous) noexcept {
        const float back=std::hypot(arm[0],arm[2]);
        if(!(std::hypot(back,arm[1])<62.f) || !view.bounds.valid()) return false;
        const float heading=view.recentered ? view.deskYaw:std::atan2(arm[0],-arm[2]);
        // Leave the lower tenth below the avatar's feet when framing
        // permits. Orbit's boom is itself a function of head pitch.
        const float pitch=view.orbit ? 0.f:
            std::clamp(std::atan2(-arm[1],back)+std::atan(.8f*lens.tanY),-.34f,0.f);
        auto desk=PointerView::direction(heading,pitch+view.deskPitch).head;
        auto head=view.head;
        for(int k=0;k<3;++k) desk.position[k]=head.position[k]=arm[k]+view.offset[k];
        if(!continuous || !map || epoch!=view.epoch || orbit!=view.orbit) {
            // Use the same initial convergence distance as StereoFraming.
            map.inverseMetres=1.f/20.f;
            read=0;lastRange=-1;
        }
        epoch=view.epoch;orbit=view.orbit;
        map.bounds=view.bounds;
        map.game=lens;
        const float half=std::min(view.bounds.left,view.bounds.right);
        map.desk={std::min(lens.tanX,.88f*half),lens.tanY};
        if(!relativeCamera(desk,camera,map.seat) || !relativeCamera(head,camera,map.head)) return false;
        map.ui=view.ui;
        if(map.ui) {
            // HUD pitch is set by HudPlacement, independent of the
            // downward bias applied to ordinary ground aiming.
            auto level=PointerView::direction(heading,view.deskPitch).head;
            std::copy_n(desk.position,3,level.position);
            if(!relativeCamera(level,camera,map.deskFrame))return false;
        }
        map.alignDesk();
        return true;
    }

    // Intersect the CURRENT desk ray with a patch from the camera that
    // measured it. This includes rays guided around the edge of the visor.
    // Only range is filtered. The two threads evaluate the same direction.
    void measure(float u,float v,const PointerView& view,const float* arm,const float* feet,
                 float inverse,const PointerSample& sample,const PointerPatch* patch) noexcept {
        if(!sample.serial || sample.serial<first || sample.serial<=read ||
           !(inverse>=0 && inverse<12.5f)) return;
        read=sample.serial;
        auto eye=view.head;
        for(int i=0;i<3;++i) eye.position[i]=arm[i]+view.offset[i]+(feet[i]-sample.feet[i]);
        CameraDelta old{};
        if(!relativeCamera(eye,sample.relative,old)) return;
        const auto ray=map.direction(u,v);
        auto dot=[&](int i) {
            const auto* r=map.head.rotation+i;
            return r[0]*ray.v[0]+r[1]*ray.v[1]+r[2]*ray.v[2];
        };
        const float z=dot(6);
        if(!(z>.05f && ray.length>.05f)) return;
        const float x=dot(0)/z,y=dot(3)/z;
        const float from=map.inverseMetres*ray.length/z;
        const float forward=x*old.rotation[2]+y*old.rotation[5]+old.rotation[8];
        const float den=1-old.translation[2]*inverse;
        const float wanted=forward>.15f && den>.15f ? forward*inverse/den:from;
        // A lone depth texel can be the very foreground edge we are
        // leaving. Give it less weight than a supported patch hit.
        const float fallback=from+.25f*(wanted-from);
        const float hit=patch ? patch->resolve(old,sample.lens,x,y,from,fallback):fallback;
        // Bound convergence in reciprocal metres. One update changes
        // binocular separation by at most about 0.09 degrees at 64 mm
        // IPD for an unclipped ray. Horizontal and vertical hand motion
        // never goes through this filter. A new surface that agrees on
        // two reads can use the full step, even across a large gap.
        const float prior=map.inverseMetres;
        const float measured=hit*z/ray.length;
        float target=measured;
        if(lastRange>=0 && std::abs(measured-lastRange)>.01f)
            target=std::clamp(target,std::min(prior,lastRange),std::max(prior,lastRange));
        lastRange=measured;
        target=std::clamp(target,prior-.024f,prior+.024f);
        const float next=PointerProjection::refineRange(map.head,map.game,x,y,from,target*ray.length/z,.03f);
        map.inverseMetres=z*next/ray.length;
        if(map.inverseMetres<1.e-6f) map.inverseMetres=0;
    }
};

// A tracked True VR pointer has one calibrated path. If tracking, the
// seat or the world is unavailable, wait for the next coherent sample.
// Never fall through to a raw desktop cursor during a press.
class PointerAim {
    DeskPointer pointer_{};
    good_render::Camera previous_{};
    float feet_[3]{},arm_[3]{},deskYaw_{};
    bool deskRegistered_{};
    PointerField field_{};
    PointerContact contact_{};
    PointerSurface surface_{};
    uint64_t time_{},lastVisible_{},hidden_{};

    static bool sameLens(Lens a,Lens b) noexcept {
        return b.valid() && std::abs(a.tanX/b.tanX-1)<.02f && std::abs(a.tanY/b.tanY-1)<.02f;
    }
    static float distance(const float* a,const float* b) noexcept {
        return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    }
    // The seat follows the desk around the player. Compare boom
    // offsets in a shared heading, or a normal fast turn on a long arm
    // can look like a camera cut and reset the pick to twenty metres.
    bool sameArm(const float* current,const PointerView& view) const noexcept {
        if(view.recentered!=deskRegistered_)return false;
        if(!view.recentered)return distance(current,arm_)<=.35f;
        const float angle=view.deskYaw-deskYaw_;
        const float c=std::cos(angle),s=std::sin(angle);
        if(!(c>.85f))return false;
        const float rotated[]{c*arm_[0]-s*arm_[2],arm_[1],s*arm_[0]+c*arm_[2]};
        return distance(current,rotated)<=.35f;
    }
public:
    void reset() noexcept {*this={};}
    // Only the host knows whether a missing sample was a button
    // capture. Silence alone must not prolong an old depth reading.
    void hidden(uint64_t now) noexcept {hidden_=now;contact_={};}
    // A continuous turn can exceed the cut threshold across a short
    // capture. Follow each real camera sample with the last free mouse
    // coordinate. No input field or contact is published.
    // Keep the expiry tied to the last *visible* pick.
    bool canFollow(uint64_t now) const noexcept {
        return time_ && pointer_.map && now>=time_ &&
               now-time_<=100 && now-lastVisible_<=500;
    }
    void hidden(uint64_t now,const good_render::Camera& camera,Lens lens,const float* avatar,
                const float* arm,const PointerView* headset,float inverseDepth=-1,
                const PointerSample* read=nullptr,uint64_t serial=0,const PointerPatch* patch=nullptr) noexcept {
        hidden(now);
        if(!canFollow(now) || !avatar || !arm) return;
        project(now,camera,lens,avatar,field_.sourceX,field_.sourceY,inverseDepth,true,read,arm,serial,patch,headset);
        hidden(now);
    }
    PointerMap mapping() const noexcept {return {field_,pointer_.map,surface_};}
    uint64_t epoch() const noexcept {return pointer_.epoch;}
    // Predict only where to copy depth from. This never advances hand
    // history, consumes a depth reading or publishes an input mapping.
    PointerMap preview(uint64_t now,const good_render::Camera& camera,Lens lens,
                       const float* feet,const float* arm,const PointerView& view) const noexcept {
        if(!canFollow(now) || !feet || !arm || !lens.valid() ||
           view.epoch!=pointer_.epoch || view.orbit!=pointer_.orbit) return {};
        auto relative=camera;
        for(int i=0;i<3;++i) relative.position[i]-=feet[i];
        auto copy=pointer_;
        if(!copy.place(view,relative,lens,arm,true)) return {};
        return {{},copy.map};
    }
    PointerContact contact() const noexcept {return contact_;}
    PointerField update(uint64_t now,const good_render::Camera& camera,Lens lens,
                        const float* avatar,float u,float v,float inverseDepth,bool compensate,
                        const PointerSample* observation=nullptr,const float* arm=nullptr,
                        uint64_t serial=0,const PointerPatch* patch=nullptr,
                        const PointerView* headset=nullptr) noexcept {
        const auto result=project(now,camera,lens,avatar,u,v,inverseDepth,compensate,
                                  observation,arm,serial,patch,headset);
        lastVisible_=time_;
        return result;
    }
private:
    PointerField project(uint64_t now,const good_render::Camera& camera,Lens lens,
                         const float* avatar,float u,float v,float inverseDepth,bool compensate,
                         const PointerSample* observation,const float* arm,
                         uint64_t serial,const PointerPatch* patch,const PointerView* headset) noexcept {
        if(!compensate || !avatar || !arm || !headset || !headset->bounds.valid() ||
           !(u>=0 && u<1 && v>=0 && v<1 && lens.valid() &&
             std::isfinite(lens.tanX) && std::isfinite(lens.tanY))) {
            reset();return {};
        }
        auto current=camera;
        for(int i=0;i<3;++i) current.position[i]-=avatar[i];
        CameraDelta step{};
        const bool resuming=hidden_ && now>=hidden_ && now-hidden_<=100;
        hidden_=0;
        const bool retained=time_ && now>=time_ && now-lastVisible_<=500 &&
            pointer_.epoch==headset->epoch && pointer_.orbit==headset->orbit &&
            sameLens(lens,pointer_.map.game) && distance(avatar,feet_)<=2.5f &&
            (headset->orbit || sameArm(arm,*headset)) &&
            relativeCamera(previous_,current,step) && step.rotation[8]>.85f &&
            (resuming || now-time_<=180 || distance(previous_.position,current.position)<1.f);
        if(!pointer_.place(*headset,current,lens,arm,retained)) {
            reset();return {};
        }
        if(!retained) pointer_.first=serial;
        auto close=[&](float x,float y){return std::abs(u-x)<.08f && std::abs(v-y)<.10f;};
        const bool usable=retained && close(field_.sourceX,field_.sourceY) && observation && observation->avatar &&
           observation->serial<=serial && sameLens(lens,observation->lens) &&
           close(observation->mouseX,observation->mouseY) && distance(avatar,observation->feet)<=.6f;
        if(usable)
            pointer_.measure(u,v,*headset,arm,avatar,inverseDepth,*observation,patch);
        contact_=pointer_.map.contact(u,v);
        surface_={};
        if(usable && patch && inverseDepth>=0 && observation->serial && observation->serial>=pointer_.first) {
            auto frame=camera;
            for(int i=0;i<3;++i)frame.position[i]-=observation->feet[i];
            CameraDelta old{};
            if(relativeCamera(frame,observation->relative,old))
                surface_=PointerSurface::fit(*patch,observation->lens,lens,old,contact_);
        }
        field_={0,0,u,v};
        previous_=current;time_=now;
        std::copy_n(avatar,3,feet_);
        std::copy_n(arm,3,arm_);
        deskRegistered_=headset->recentered;deskYaw_=headset->deskYaw;
        return field_;
    }
};
} // namespace vr
