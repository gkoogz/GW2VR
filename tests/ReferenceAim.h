#pragma once
#include "PointerAim.h"

// Frozen 0.9.49.33 field controller for ReplayPress and simulated probes.
// Keep this out of the playable DLL. Its first-surface calibration is the
// regression baseline, including the former displacement and edge limits.
namespace vr {
// Reference recordings used a small square crop and a continuity-first
// fit. Keep both out of the current nearest-surface solver.
struct ReferencePatch : PointerPatch {
    ReferencePatch(const PointerPatch& original,const PointerSample& p) : PointerPatch(original) {
        const auto region=PointerRect::around(box.width,box.height,int(p.u*box.width),int(p.v*box.height),true);
        if(region.left<box.left || region.top<box.top || region.left+region.cols>box.left+box.cols ||
           region.top+region.rows>box.top+box.rows || !pixels) {pixels=nullptr;return;}
        pixels+=(region.top-box.top)*stride+region.left-box.left;
        box=region;
    }
    float resolve(const CameraDelta& d,Lens lens,float a,float b,float prior,float fallback) const noexcept {
        if(!pixels || box.cols<3 || box.rows<3 || stride<box.cols ||
           !(farMetres>.08f) || !lens.valid()) return fallback;
        const auto* r=d.rotation;
        const auto* t=d.translation;
        auto dir=[&](int i){return a*r[i]+b*r[i+3]+r[i+6];};
        const float front=dir(2);
        if(!(front>.15f && r[8]>.35f)) return fallback;

        // Parameterize the epipolar line by inverse *source* depth q.
        // In the source image, (u,v) = (u0,v0) + q*(du,dv).
        const float x=dir(0)/front,y=dir(1)/front;
        const float u0=.5f+.5f*x/lens.tanX,v0=.5f-.5f*y/lens.tanY;
        const float du=.5f*(t[0]-x*t[2])/lens.tanX,dv=-.5f*(t[1]-y*t[2])/lens.tanY;
        const float scale=std::max(std::abs(du*box.width),std::abs(dv*box.height));
        if(!(scale>1 && std::isfinite(scale))) return fallback;
        // Stay in front of both cameras and inside the measured rectangle.
        float lo=0,hi=t[2]>0 ? std::min(12.5f,.85f/t[2]) : 12.5f;
        auto clip=[&](float base,float slope,int edge,int extent,int size) {
            const float first=float(edge)/size,end=float(edge+extent)/size;
            if(!slope) return base>=first && base<end;
            float p=(first-base)/slope,q=(end-base)/slope;
            lo=std::max(lo,std::min(p,q));
            hi=std::min(hi,std::max(p,q));
            return hi>=lo;
        };
        if(!clip(u0,du,box.left,box.cols,box.width) || !clip(v0,dv,box.top,box.rows,box.height)) return fallback;
        auto source=[&](float inv){return inv/std::max(.15f,front+t[2]*inv);};
        const float ref=source(prior);
        const float sx=1.f/box.width,sy=1.f/box.height;
        // Error is in source texels. Prefer supported surfaces near the
        // last result over isolated samples at a silhouette.
        const float budget=std::max(2.f,box.width/128.f);
        float best=budget,chosen=fallback;
        auto test=[&](float q) {
            if(!(q>=lo && q<=hi)) return;
            const float u=u0+du*q,v=v0+dv*q;
            const float sample=read(u,v);
            if(sample<0 || t[2]*sample>.85f) return;
            float cost=scale*(std::abs(q-sample)+.07f*std::abs(q-ref));
            if(!(cost<best)) return;
            auto error=[&](float x,float y){
                const float value=read(x,y);
                return value<0 ? budget : std::min(budget,scale*std::abs(q-value));
            };
            cost+=.2f*(error(u+sx,v)+error(u-sx,v)+error(u,v+sy)+error(u,v-sy));
            if(cost<best) {
                best=cost;
                chosen=q*front/(1-t[2]*q);
            }
        };
        test(ref);
        test(source(fallback));
        // At most 1.25 samples per texel across the longer projected axis.
        const float span=(hi-lo)*scale;
        if(!(span>=0 && span<=PointerRect::side+1)) return fallback;
        const int n=std::max(1,int(std::ceil(1.25f*span)));
        for(int i=0;i<=n && best>0;++i) test(lo+(hi-lo)*i/n);
        return chosen;
    }
};

struct ReferenceBounds : PointerFrustum {
    // Leave normal desk motion alone. As a held ray leaves the visible
    // area, ease it into the outer margin of the visor. The original desk
    // direction is never modified. Return through exactly the same arc.
    bool guide(const float* r,float* ray,float& inverse,Lens lens,float u,float v,
               float margin=.16f) const noexcept {
        auto dot=[&](int i){return ray[0]*r[i]+ray[1]*r[i+1]+ray[2]*r[i+2];};
        const float x=dot(0),y=dot(3),z=dot(6);
        const bool calibrated=left>0;
        const float horizontal=x<0?left:right,vertical=y<0?down:up;
        const float side=calibrated ? std::max(std::abs(x)/horizontal,std::abs(y)/vertical) : std::hypot(x,y);
        // Share the correction over the outer part of the image. A
        // narrow band pins the whole edge to every small head movement.
        const float inside=calibrated?1.f-margin:.90f,soft=calibrated?margin:.15f;
        if(side<=inside*z) return false;
        const float miss=side-inside*z;
        const float radius=inside+soft*miss/(miss+soft*side);
        // Behind the player azimuth is singular. Blend back onto the
        // physical mouse before crossing the antipode, with zero endpoint
        // velocity. Never wrap the pointer through the opposite edge.
        float f=std::clamp((.3f-z/std::max(.0001f,side))/1.6f,0.f,1.f);
        f=f*f*(3-2*f);
        const float gain=(1-f)*radius/std::max(.0001f,side);
        const float width=calibrated?std::min(lens.tanX,u<.5f?left:right):lens.tanX;
        const float height=calibrated?std::min(lens.tanY,v<.5f?up:down):lens.tanY;
        const float a=x*gain+f*(2*u-1)*width,b=y*gain+f*(1-2*v)*height;
        for(int k=0;k<3;++k) ray[k]=a*r[k]+b*r[k+3]+r[k+6];
        inverse*=gain;
        return true;
    }
};
inline bool referenceGuide(const PointerView& source,const good_render::Camera& camera,
                           float* ray,float& inverse,Lens lens,float u,float v) noexcept {
    CameraDelta basis;
    auto view=source.head;
    std::copy_n(camera.position,3,view.position);
    if(!relativeCamera(view,camera,basis)) return false;
    return ReferenceBounds{source.bounds}.guide(basis.rotation,ray,inverse,lens,u,v,.065f);
}

// Intersect the whole ray from the seat with the reachable portion
// of GW2's frustum. In inverse seat depth, every plane test is
// linear. When a turn leaves no exact intersection, choose the
// least squared miss across all planes instead of changing anchors.
struct PointerWindow {
    float left,right,top,bottom;
    static PointerWindow around(const PointerField& field,float u,float v,float step) noexcept {
        const float x=PointerField::apply(u,field.x),y=PointerField::apply(v,field.y);
        const float s=PointerField::maxShift;
        return {std::max(x-step,PointerField::apply(u,-s)),std::min(x+step,PointerField::apply(u,s)),
                std::max(y-step,PointerField::apply(v,-s)),std::min(y+step,PointerField::apply(v,s))};
    }

    float reachable(const float* t,Lens lens,const float* ray,float wanted) const noexcept {
        const float x0=(2*left-1)*lens.tanX,x1=(2*right-1)*lens.tanX;
        const float y0=(1-2*bottom)*lens.tanY,y1=(1-2*top)*lens.tanY;
        struct Plane {float c,g;};
        const Plane planes[]={
            {ray[0]-x0*ray[2],t[0]-x0*t[2]},{x1*ray[2]-ray[0],x1*t[2]-t[0]},
            {ray[1]-y0*ray[2],t[1]-y0*t[2]},{y1*ray[2]-ray[1],y1*t[2]-t[1]},
            {ray[2]-.08f,t[2]},{ray[2],t[2]-.30f}};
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
class ReferenceAim {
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
    PointerMap mapping() const noexcept {return {field_,{}};}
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
                        inv_=ReferencePatch(*patch,*observation).resolve(delta,observation->lens,a_,b_,prior,inv_);
                }
                CameraDelta present{};
                const float interval=float(std::clamp<uint64_t>(now-time_,4,25));
                inv_=relativeCamera(origin_,current,present) ?
                    PointerProjection::refineRange(present,lens,a_,b_,prior,inv_,.0012f*interval) : prior;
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
                const auto window=PointerWindow::around(field_,u,v,travel);
                float ray[3]{},q=inv_;
                for(int k=0;k<3;++k) ray[k]=a_*r[k]+b_*r[3+k]+r[6+k];
                const bool guided=seat && headset && referenceGuide(*headset,current,ray,q,lens,u,v);
                if(guided && ray[2]>.15f) {
                    // Express the constrained ray in current camera axes
                    // and solve for a real client coordinate as usual.
                    const float scale=1/ray[2];
                    for(auto& k:ray) k*=scale;
                    q=window.reachable(t,lens,ray,q*scale);
                } else if(seat) {
                    if(guided) {
                        // GW2 cannot aim behind its own camera. Use a
                        // bounded return until the source has caught up.
                        ray[0]=(2*u-1)*lens.tanX;ray[1]=(1-2*v)*lens.tanY;ray[2]=1;
                        q=0;
                    } else q=window.reachable(t,lens,ray,inv_);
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
