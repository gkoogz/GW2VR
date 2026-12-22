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

// The measured OpenXR direction can differ markedly from the current
// game camera, especially at the ground stop of a high-pitch orbit.
struct PointerView {
    good_render::Camera head{};
    struct Bounds {
        float left{},right{},up{},down{};
        // Both eyes must be able to see the point. FOV angles can be
        // quite asymmetric even on headsets with square swapchains.
        template<class Fov> static Bounds common(const Fov& l,const Fov& r) noexcept {
            const float a=-std::max(l.left,r.left),b=std::min(l.right,r.right);
            const float c=std::min(l.up,r.up),d=-std::max(l.down,r.down);
            for(float angle:{a,b,c,d})
                if(!(angle>.20f && angle<1.52f)) return {};
            // Reserve room for the body of the wedge at the lens rim.
            return {std::tan(a-.025f),std::tan(b-.025f),std::tan(c-.025f),std::tan(d-.025f)};
        }
    } bounds;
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
        if(!limits.left || !std::isfinite(desk)) return;
        const float x=2*(q[0]*q[1]-q[2]*q[3]),z=2*(q[1]*q[2]+q[0]*q[3]);
        const float s=std::sin(desk),c=std::cos(desk);
        head.up[0]=c*x+s*z;
        head.up[1]=1-2*(q[0]*q[0]+q[2]*q[2]);
        head.up[2]=s*x-c*z;
        bounds=limits;
    }
    // Leave normal desk motion alone. As a held ray leaves the visible
    // area, ease it into the outer margin of the visor. The original desk
    // direction is never modified. Return through exactly the same arc.
    bool guide(const good_render::Camera& camera,float* ray,float& inverse,
               Lens lens,float u,float v) const noexcept {
        CameraDelta basis;
        auto view=head;
        std::copy_n(camera.position,3,view.position);
        if(!relativeCamera(view,camera,basis)) return false;
        const auto* r=basis.rotation;
        auto dot=[&](int i){return ray[0]*r[i]+ray[1]*r[i+1]+ray[2]*r[i+2];};
        const float x=dot(0),y=dot(3),z=dot(6);
        const bool calibrated=bounds.left>0;
        const float horizontal=x<0?bounds.left:bounds.right,vertical=y<0?bounds.down:bounds.up;
        const float side=calibrated ? std::max(std::abs(x)/horizontal,std::abs(y)/vertical) : std::hypot(x,y);
        const float inside=calibrated?.935f:.90f,soft=calibrated?.065f:.15f;
        if(side<=inside*z) return false;
        const float miss=side-inside*z;
        const float radius=inside+soft*miss/(miss+soft*side);
        // Behind the player azimuth is singular. Blend back onto the
        // physical mouse before crossing the antipode, with zero endpoint
        // velocity. Never wrap the pointer through the opposite edge.
        float f=std::clamp((.3f-z/std::max(.0001f,side))/1.6f,0.f,1.f);
        f=f*f*(3-2*f);
        const float gain=(1-f)*radius/std::max(.0001f,side);
        const float width=calibrated?std::min(lens.tanX,u<.5f?bounds.left:bounds.right):lens.tanX;
        const float height=calibrated?std::min(lens.tanY,v<.5f?bounds.up:bounds.down):lens.tanY;
        const float a=x*gain+f*(2*u-1)*width,b=y*gain+f*(1-2*v)*height;
        for(int k=0;k<3;++k) ray[k]=a*r[k]+b*r[k+3]+r[k+6];
        inverse*=gain;
        return true;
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

    // Intersect the whole ray from the seat with the reachable portion
    // of GW2's frustum. In inverse seat depth, every plane test is
    // linear. When a turn leaves no exact intersection, choose the
    // least squared miss across all planes instead of changing anchors.
    struct Window {
        float left,right,top,bottom;
        static Window around(const PointerField& field,float u,float v,float step) noexcept {
            const float x=PointerField::apply(u,field.x),y=PointerField::apply(v,field.y);
            const float s=PointerField::maxShift;
            return {std::max(x-step,PointerField::apply(u,-s)),std::min(x+step,PointerField::apply(u,s)),
                    std::max(y-step,PointerField::apply(v,-s)),std::min(y+step,PointerField::apply(v,s))};
        }
    };
    static float reachable(const CameraDelta& d,Lens lens,float a,float b,
                           Window bounds,float wanted) noexcept {
        const auto* t=d.translation;
        const auto* r=d.rotation;
        auto dir=[&](int k){return a*r[k]+b*r[3+k]+r[6+k];};
        const float x0=(2*bounds.left-1)*lens.tanX,x1=(2*bounds.right-1)*lens.tanX;
        const float y0=(1-2*bounds.bottom)*lens.tanY,y1=(1-2*bounds.top)*lens.tanY;
        struct Plane {float c,g;};
        const Plane planes[]={
            {dir(0)-x0*dir(2),t[0]-x0*t[2]},{x1*dir(2)-dir(0),x1*t[2]-t[0]},
            {dir(1)-y0*dir(2),t[1]-y0*t[2]},{y1*dir(2)-dir(1),y1*t[2]-t[1]},
            {dir(2)-.08f,t[2]},{dir(2),t[2]-.30f}};
        const float maxQ=std::max(.6f,wanted);
        float lo=0,hi=maxQ;
        for(auto p:planes) {
            if(p.g>0) lo=std::max(lo,-p.c/p.g);
            else if(p.g<0) hi=std::min(hi,-p.c/p.g);
            else if(p.c<0) {hi=-1;break;}
        }
        if(lo<=hi) return std::clamp(wanted,lo,hi);
        lo=0;hi=maxQ;
        for(unsigned i=0;i<20;++i) {
            const float q=.5f*(lo+hi);
            float slope=.01f*(q-wanted);
            for(auto p:planes) slope+=p.g*std::min(0.f,p.c+p.g*q);
            if(slope>0) hi=q;
            else lo=q;
        }
        return lo;
    }

    // A different depth can move the pick a long way across the
    // desktop even though both depths are on the same observer ray.
    // Limit that change along the projected line, before the divide.
    // Do not low-pass the hand, the direction or the camera rotation.
    static float refineRange(const CameraDelta& d,Lens lens,float a,float b,
                             float from,float to,float step) noexcept {
        if(from==to || !(to>=0 && to<12.5f)) return from;
        const auto* r=d.rotation;
        const auto* t=d.translation;
        auto dir=[&](int i){return a*r[i]+b*r[i+3]+r[i+6];};
        const float z0=dir(2)+from*t[2],z1=dir(2)+to*t[2];
        if(!(z0>.15f && z1>.15f)) return from;
        auto delta=[&](int i) {
            return (dir(i)+to*t[i])/z1-(dir(i)+from*t[i])/z0;
        };
        const float distance=std::max(std::abs(delta(0))/lens.tanX,std::abs(delta(1))/lens.tanY)*.5f;
        if(distance<=step) return to;
        const float f=step/distance;
        return from+(to-from)*(f*z0)/((1-f)*z1+f*z0);
    }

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
    uint64_t lastRead_{},hidden_{},lastVisible_{};
    uint64_t behind_{};
    struct Motion {uint64_t serial{},when{};float x{},y{};};
    static constexpr uint64_t trailSize=8;
    Motion trail_[trailSize]{};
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
    // Only the host knows whether a missing sample was a button
    // capture. Silence alone must not prolong an old depth reading.
    void hidden(uint64_t now) noexcept {hidden_=now;contact_={};}
    // A continuous turn can exceed the cut threshold across a short
    // capture. Follow each real camera sample with the last free mouse
    // coordinate. No input field or contact is published.
    // Keep the expiry tied to the last *visible* pick.
    bool canFollow(uint64_t now) const noexcept {
        return time_ && anchored_ && measured_ && desk_ && now>=time_ &&
               now-time_<=100 && now-lastVisible_<=500;
    }
    void hidden(uint64_t now,const good_render::Camera& camera,Lens lens,const float* avatar,
                const float* arm,const PointerView* headset,float inverseDepth=-1,
                const PointerSample* read=nullptr,uint64_t serial=0,const PointerPatch* patch=nullptr) noexcept {
        hidden(now);
        if(!canFollow(now) || !avatar || !arm) return;
        project(now,camera,lens,avatar,lastU_,lastV_,inverseDepth,true,read,arm,serial,patch,headset);
        hidden(now);
    }
    PointerField field() const noexcept {return field_;}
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
        const bool resuming=hidden_ && now>=hidden_ && now-hidden_<=100;
        hidden_=0;
        const bool continuous=time_ && now>=time_ && now-lastVisible_<=500 && lens_.valid() &&
            std::abs(lens.tanX/lens_.tanX-1)<.02f && std::abs(lens.tanY/lens_.tanY-1)<.02f &&
            hadAvatar_==bool(avatar) && relativeCamera(previous_,current,step) && step.rotation[8]>.85f &&
            (resuming || now-time_<=180 || std::hypot(step.translation[0],step.translation[1],step.translation[2])<1.f);
        if(!continuous) {field_={};anchored_=false;}
        field_=field_.at(u,v);
        const bool sameMouse=u==lastU_ && v==lastV_;
        const bool compatible=observation && avatar && observation->avatar && inverseDepth>=0 &&
            observation->lens.valid() &&
            std::abs(lens.tanX/observation->lens.tanX-1)<.02f &&
            std::abs(lens.tanY/observation->lens.tanY-1)<.02f;
        const bool paired=compatible && observation->mouseX==u && observation->mouseY==v;
        const auto moved=[](const float* p,const float* q) {
            return std::hypot(p[0]-q[0],p[1]-q[1],p[2]-q[2]);
        };
        // A new gesture can move on every game frame while the GPU is
        // several submissions behind. Accept only a *known* point from
        // this uninterrupted gesture. Applying today's entire physical
        // delta keeps delayed reads from pulling the hand backwards.
        const bool smallMotion=std::abs(u-lastU_)<.08f && std::abs(v-lastV_)<.10f;
        if(!continuous || !compensate || !arm || !avatar || !smallMotion) {
            behind_=0;
            for(auto& point:trail_) point={};
        }
        const auto known=[&] {
            if(!observation->serial || serial<=observation->serial || serial-observation->serial>=trailSize)
                return false;
            const auto& point=trail_[observation->serial%trailSize];
            return point.serial==observation->serial && now>=point.when && now-point.when<=90 &&
                   point.x==observation->mouseX && point.y==observation->mouseY &&
                   std::abs(u-point.x)<.08f && std::abs(v-point.y)<.10f;
        };
        const bool movingStart=!anchored_ && !sameMouse && continuous && compatible &&
            compensate && arm && known() && moved(avatar,observation->feet)<=2.5f &&
            moved(arm,observation->arm)<=.35f;
        if(serial && compensate && arm && avatar) trail_[serial%trailSize]={serial,now,u,v};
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
        // A clipped hover is still the same desk gesture. Re-anchoring
        // with the first one-pixel motion would promote its edge texel
        // (often sky or foreground) to a completely different reference.
        // A visible hand can cross a large fraction of the monitor in
        // one game tick. Keep the desk ray through a fast sweep or a
        // brief button capture. Only a close sample may adjust its range.
        const bool hand=std::abs(u-lastU_)<.20f && std::abs(v-lastV_)<.24f;
        if(anchored_ && desk_ && resuming && hand) lastSample_=now;
        const bool movingPick=anchored_ && desk_ && compensate && hand && now-lastSample_<=165;
        if(!sameMouse && !movingPick) anchored_=false;
        const bool tracked=movingPick && smallMotion && compatible &&
            std::abs(u-observation->mouseX)<.08f && std::abs(v-observation->mouseY)<.10f;
        if(movingPick) {
            a_=desk_.x(u);b_=desk_.y(v);
            if(tracked && !outside_ && (!observation->serial || observation->serial!=lastRead_)) {
                lastRead_=observation->serial;
                const float prior=inv_;
                desk_.refine(origin_,*observation,inverseDepth,inv_);
                if(patch && observation->serial && moved(avatar,observation->feet)<=.6f) {
                    auto seat=origin_;
                    for(int i=0;i<3;++i) seat.position[i]+=avatar[i]-observation->feet[i];
                    CameraDelta delta{};
                    if(relativeCamera(seat,observation->relative,delta))
                        inv_=patch->resolve(delta,observation->lens,a_,b_,prior,inv_);
                }
                CameraDelta present{};
                const float interval=float(std::clamp<uint64_t>(now-time_,4,25));
                inv_=relativeCamera(origin_,current,present) ?
                    DeskRay::refineRange(present,lens,a_,b_,prior,inv_,.0012f*interval) : prior;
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
        const bool observing=movingStart || paired || movingPick ||
                             (anchored_ && measured_ && now>=lastSample_ && now-lastSample_<=125);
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
                    const float* seat=movingStart ? observation->arm : arm;
                    desk_.begin(seat,origin_,*observation,a_,b_,inv_);
                    if(seat && !desk_ && compensate && observation->serial && known()) {
                        // Looking up under the avatar can put the sampled
                        // surface behind the observer for many frames. Wait
                        // for a second distinct observation, then anchor
                        // orientation alone. A subsequent valid hit can
                        // refine range without ever mirroring through z=0.
                        if(behind_ && observation->serial>behind_ && observation->serial-behind_<trailSize) {
                            inv_=0;
                            desk_.begin(seat,origin_,*observation,a_,b_,inv_);
                        }
                        if(!desk_) {
                            behind_=observation->serial;
                            anchored_=measured_=false;
                        }
                    }
                    if(desk_) behind_=0;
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
                const bool seat=anchored_ && measured_ && observing && desk_;
                // The world and source camera kept moving during the tap.
                // A one-frame allowance here would force the resumed ray
                // to lag, then snap back. Only a validated desk gesture
                // may use the elapsed capture time, within its lifetime.
                const auto budget=resuming && movingPick ? 160u:20u;
                const float travel=.0040f*float(std::clamp<uint64_t>(now-time_,8,budget));
                const auto window=DeskRay::Window::around(field_,u,v,travel);
                float ray[3]{},q=inv_;
                for(int k=0;k<3;++k) ray[k]=a_*r[k]+b_*r[3+k]+r[6+k];
                const bool guided=seat && headset && headset->guide(current,ray,q,lens,u,v);
                if(guided && ray[2]>.15f) {
                    // Express the constrained ray in current camera axes
                    // and solve for a real client coordinate as usual.
                    const float scale=1/ray[2];
                    for(auto& k:ray) k*=scale;
                    const CameraDelta local{{1,0,0,0,1,0,0,0,1},{t[0],t[1],t[2]}};
                    q=DeskRay::reachable(local,lens,ray[0],ray[1],window,q*scale);
                } else if(seat) {
                    if(guided) {
                        // GW2 cannot aim behind its own camera. Use a
                        // bounded return until the source has caught up.
                        ray[0]=(2*u-1)*lens.tanX;ray[1]=(1-2*v)*lens.tanY;ray[2]=1;
                        q=0;
                    } else q=DeskRay::reachable(d,lens,a_,b_,window,inv_);
                }
                auto view=[&](int k){return ray[k]+t[k]*q;};
                const float z=view(2);
                // Orbit mode has no independent seat. Only that mode
                // eases back into client coordinates during a large turn.
                const float hold=seat ? 1.f:smooth((r[8]-.10f)/.25f)*smooth((z-.15f)/.14f);
                const float safeZ=std::max(z,seat ? std::max(.08f,.30f*q):.15f);
                const float x=.5f+.5f*view(0)/(safeZ*lens.tanX);
                const float y=.5f-.5f*view(1)/(safeZ*lens.tanY);
                outside_=guided || q!=inv_ || hold<.9999f || !(x>=0 && y>=0 && x<1 && y<1);
                const float tx=hold*PointerField::shift(u,seat?std::clamp(x,window.left,window.right):x,PointerField::maxShift);
                const float ty=hold*PointerField::shift(v,seat?std::clamp(y,window.top,window.bottom):y,PointerField::maxShift);
                field_.x=seat ? tx : std::clamp(tx,field_.x-.095f,field_.x+.095f);
                field_.y=seat ? ty : std::clamp(ty,field_.y-.105f,field_.y+.105f);
                // A constrained field may not reach the intended point.
                // Keep convergence continuous at the actual client ray.
                // In particular, never let an incidental ground/sky
                // boundary at a saturated edge drive the inverse solver.
                if(seat) {
                    const float px=PointerField::apply(u,field_.x);
                    const float py=PointerField::apply(v,field_.y);
                    outside_=outside_ || std::abs(px-x)>.00001f || std::abs(py-y)>.00001f;
                    contact_={px,py,q>0 ? safeZ/q : -1.f};
                } else if(anchored_ && measured_ && observing && z>.15f && hold>.9999f)
                    contact_={x,y,inv_>0 ? z/inv_ : -1.f};
            }
        } else if(continuous && step.rotation[8]<.99996f) anchored_=false;
        previous_=current;lens_=lens;time_=now;hadAvatar_=bool(avatar);
        lastU_=u;lastV_=v;
        return field_;
    }
};
} // namespace vr
