#pragma once
#include "Heading.h"
#include "CameraTrack.h"
#include "WheelZoom.h"
#include "StereoFraming.h"
#include "PlayerCamera.h"
#include "PlayMode.h"
#include "../src/LiveSwitch.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace vr {

// Good Render v4 gives us the MumbleLink record that produced this camera.
// Its first two uint32 fields precede fAvatarPosition. Copy that vector only.
// Neither a shared pointer nor identity data survives the render callback.
struct WalkAvatar {
    float position[3]{};
    bool valid{};
    // A slow frame can still prove walking without providing a usable
    // one-tick camera correction. Never use this flag as a displacement.
    bool moving{};
    float step[3]{};
    // A second, independent witness when the game publishes the camera
    // one tick ahead of its draw constants. Never used as a seat.
    struct View {
        float p[3]{},forward[3]{},up[3]{};
        bool valid{};
        // His own way from that report to this one, upward as well: a
        // step is a way along the ground only. Draws of that view, or of
        // a tick between the two, show him that much of it further back.
        float travel[3]{};
    } previous{};
    float room{}; // as far as he can have come since the last picture, by his speed so far
#ifdef GW2VR_RIG
    float way[3]{}; // since the last picture, also when it was taken for a leap
#endif

    static WalkAvatar read(const good_render::Moment& m) noexcept {
        WalkAvatar a;
        if (!m.mumble_link || !m.camera || m.map) return a;
        std::memcpy(a.position, reinterpret_cast<const unsigned char*>(m.mumble_link)
                    + 2 * sizeof(uint32_t), sizeof(a.position));
        const auto& p=m.camera->position;
        const float distance=std::hypot(a.position[0]-p[0],a.position[1]-p[1],a.position[2]-p[2]);
        a.valid=distance<=42.f;
        return a;
    }
};

// A camera report and a draw can come from adjacent game ticks. Measure
// just the displacement from the preceding world finish. Read it without
// advancing on the opaque callback so both paths see the same interval.
// This is evidence for evaluating a projection, never a seat prediction.
class WalkTravel {
    WalkAvatar previous_{};
    WalkAvatar::View view_{};
    double time_{};
    // The game tells his position about 25 times a second, not once for every
    // picture. So the way between two pictures is none, one report's or that of
    // two, 0.79 m at ten metres a second and more on a mount. Whether such a way
    // is his is asked of how fast he was just going and how long the last report
    // is ago, not of a fixed length. The time between two reports is learned.
    struct Told {float p[3]{};double ms{};};
    std::array<Told,16> told_{};
    unsigned count_{};
    double changed_{},interval_{40};
    float pace_{},latest_{};                      // metres in a ms: over the last quarter of a second, and of the last report
    static constexpr float leap=.06f;             // no run and no mount: 60 metres a second
    static float apart(const float* a,const float* b) noexcept {return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);}
    // How long he can have been on a new way: since the last report that showed
    // another place, but while he stood only since the last picture.
    double since(double ms) const noexcept {return std::min(ms-changed_,ms-time_+interval_);}
    bool explained(float distance,double ms) const noexcept {
        if(!count_) return false;
        const float since=float(this->since(ms)+interval_);
        return distance<=.04f+1.5f*std::max(pace_,latest_)*since && distance<=leap*since;
    }
    void learn(const float* p,double ms) noexcept {
        const auto last=[&](unsigned back)->const Told& {return told_[(count_-1-back)%told_.size()];};
        if(count_) {
            const float way=apart(p,last(0).p);
            const double since=ms-changed_,took=this->since(ms);
            if(way>.001f) {
                const float speed=way/float(std::max(took,interval_));
                if(speed>leap) {count_=0;pace_=latest_=0;}
                else {
                    latest_=speed;
                    if(since<200) interval_+=.1*(std::clamp(since,10.,120.)-interval_);
                }
                changed_=ms;
            } else if(since>3*interval_) latest_=0;
        } else changed_=ms;
        auto& now=told_[count_++%told_.size()];
        std::memcpy(now.p,p,sizeof now.p);now.ms=ms;
        unsigned back=0;
        while(back+1<std::min<unsigned>(count_,unsigned(told_.size())) && ms-last(back).ms<250) ++back;
        pace_=back ? apart(p,last(back).p)/float(std::max(80.,ms-last(back).ms)) : 0;
    }
public:
    void reset() noexcept { *this={}; }
    // several: a way that more than one report explains keeps the last one.
    WalkAvatar sample(WalkAvatar current,double ms,bool several=false) const noexcept {
        for(float& v:current.step) v=0;
        current.previous={};
        current.moving=false;
        current.room=count_ ? .04f+1.5f*std::max(pace_,latest_)*float(since(ms)+interval_) : 0.f;
        const double dt=ms-time_;
        if(!current.valid || !previous_.valid || !(dt>0 && dt<=500.)) return current;
        const auto* p=previous_.position;
        const auto* q=current.position;
        const float x=q[0]-p[0],y=q[1]-p[1],z=q[2]-p[2];
        const float horizontal=std::hypot(x,z);
        const auto distance=std::hypot(horizontal,y);
        const bool lateral=horizontal>=.004f && std::abs(y)<=horizontal+.025f;
#ifdef GW2VR_RIG
        current.way[0]=x;current.way[1]=y;current.way[2]=z;
#endif
        // No step for these: that one is for the narrower gate of a single tick.
        const auto keep=[&] {
            current.moving=lateral;
            current.previous=view_;
            current.previous.travel[0]=x;current.previous.travel[1]=y;current.previous.travel[2]=z;
        };
        // Hold a known world scale when the source is slow. Retain the
        // stricter 85 ms / 60 cm limit for matching the previous camera.
        if(dt>85.) {
            const bool plausible=distance<=std::min(8.,.04+.020*dt);
            if(!plausible && several && explained(distance,ms)) {keep();return current;}
            current.moving=lateral && plausible;
            // The draws still lie between the two reports, or show the last.
            // No step: that one is for the narrower gate of a single tick.
            if(plausible && switches::longWay.on()) {
                current.previous=view_;
                current.previous.travel[0]=x;current.previous.travel[1]=y;current.previous.travel[2]=z;
            }
            return current;
        }
        // Reject discontinuities, vertical-only travel and implausible
        // speeds. Tiny position noise is already covered by the static fit.
        if(distance<=std::min(.60,.04+.020*dt)) {
            current.previous=view_;
            current.previous.travel[0]=x;current.previous.travel[1]=y;current.previous.travel[2]=z;
            if(lateral) {
                current.moving=true;
                current.step[0]=x;current.step[1]=y;current.step[2]=z;
            }
        } else if(several && explained(distance,ms)) keep();
        return current;
    }
    WalkAvatar finish(WalkAvatar current,double ms,const good_render::Camera* camera=nullptr,bool several=false) noexcept {
        const auto out=sample(current,ms,several);
        if(current.valid && ms>time_ && ms-time_<=500.) learn(current.position,ms);
        else {count_=0;pace_=latest_=0;if(current.valid) learn(current.position,ms);}
        previous_=current;
        view_={};
        if(camera && current.valid) {
            std::memcpy(view_.p,camera->position,sizeof view_.p);
            std::memcpy(view_.forward,camera->front,sizeof view_.forward);
            std::memcpy(view_.up,camera->up,sizeof view_.up);
            view_.valid=true;
        }
        time_=ms;
        return out;
    }
};

// The full scene and its animation stream keep their original avatar
// coordinates. The observer can follow the newer position
// from a matching game frame. A missed packet cannot rewind the seat
// to an older scene or carry the previous map into a new one.
class WalkFollow {
    WalkAvatar newest_{};
    uint64_t tick_{},generation_{};
    static bool inRange(const WalkAvatar& a,const float* p,uint64_t span) noexcept {
        const auto* q=a.position;
        return std::hypot(q[0]-p[0],q[1]-p[1],q[2]-p[2])<=
            std::min(8.f,.5f+.04f*float(span));
    }
public:
    void reset() noexcept {*this={};}
    WalkAvatar sample(const WalkAvatar& scene,uint64_t captured,uint64_t generation,
                      const TrackedView& current) noexcept {
        if(!generation || !scene.valid || !captured) {reset();return scene;}
        if(generation!=generation_) {reset();generation_=generation;}
        if(current.valid && current.hasFeet && current.sourceTick>=captured &&
           current.sourceTick>=tick_ && inRange(scene,current.feet,current.sourceTick-captured)) {
            for(int i=0;i<3;++i) newest_.position[i]=current.feet[i];
            newest_.valid=true;
            tick_=current.sourceTick;
        }
        if(newest_.valid && captured<=tick_ && inRange(scene,newest_.position,tick_-captured))
            return newest_;
        newest_={};
        tick_=captured;
        return scene;
    }
};

// forward and up form the neutral, level tracking frame in Mumble metres.
// The XR orientation, eye separation and lean are relative to this frame.
struct WalkObserver {
    bool valid{};
    float avatar[3]{},pos[3]{},forward[3]{},up[3]{0,1,0};
    float advance{},margin{};
    CameraDelta local{};
    PlayerCamera tuning{};
    OrbitOffset orbitOffset{}; // correction used when this pair was placed

    // Lock the neutral stereo origin to the actual color/depth packet.
    // Source is the coordinate system of the older geometry, often a
    // different game frame. Native input owns the yaw in Fixed. In Orbit
    // the game has already turned with the head, so use the desk heading
    // to avoid applying that turn twice. Physical eye poses remain intact.
    DepthDrive depthCamera=DepthDrive::Separate;
    bool depthPosition(const good_render::Camera& source,const good_render::Camera& packet,
                       float& desk,DepthDrive driver,float mousePitch=0) noexcept {
        if(!valid || driver==DepthDrive::Separate)return false;
        CameraDelta check{};
        if(!relativeCamera(packet,source,check))return false;
        float angle=desk;
        const float x=packet.front[0],z=packet.front[2];
        if((driver==DepthDrive::Mouse || !std::isfinite(angle)) && std::hypot(x,z)>.05f)
            angle=-std::atan2(x,z);
        if(!std::isfinite(angle))return false;
        auto next=*this;
        next.tuning={};
        if(!std::isfinite(mousePitch) || std::abs(mousePitch)>90.f)return false;
        next.tuning.drag=mousePitch;
        next.orbitOffset={};
        next.forward[0]=-std::sin(angle);
        next.forward[1]=0;
        next.forward[2]=std::cos(angle);
        if(!next.place(source,packet.position))return false;
        next.depthCamera=driver;
        desk=angle;
        *this=next;
        return true;
    }
    bool follows(const good_render::Camera& camera,DepthDrive driver) const noexcept {
        // Exact copy of the packet's neutral origin, before physical lean.
        return valid && driver!=DepthDrive::Separate && depthCamera==driver &&
               pos[0]==camera.position[0] && pos[1]==camera.position[1] && pos[2]==camera.position[2];
    }

    bool adjust(const good_render::Camera& source,PlayerCamera desired) noexcept {
        if(!valid)return false;
        desired=desired.bounded();
        if(tuning.lift!=desired.lift) {
            const float target[]{pos[0],pos[1]+(desired.lift-tuning.lift),pos[2]};
            if(!place(source,target))return false;
        }
        tuning=desired;
        return true;
    }

    // Changing the boom length must update the position, relative camera
    // and visibility bound as one unit before either eye is transformed.
    bool place(const good_render::Camera& source,const float* world,float limit=62.f) noexcept {
        good_render::Camera ref{};
        for(int k=0;k<3;++k) {
            ref.position[k]=world[k];ref.front[k]=forward[k];ref.up[k]=up[k];
        }
        CameraDelta change{};
        if(!relativeCamera(ref,source,change)) return false;
        const auto& t=change.translation;
        if(!(std::hypot(t[0],t[1],t[2])<=limit)) return false;
        for(int k=0;k<3;++k) pos[k]=ref.position[k];
        local=change;
        advance=t[2];
        // Radius inside all four side planes, before occlusion and clipping.
        const float v=std::tan(.5f*source.fov),h=source.aspect*v;
        margin=std::max(0.f,std::min((t[2]*h-std::abs(t[0]))/std::hypot(1.f,h),
                                    (t[2]*v-std::abs(t[1]))/std::hypot(1.f,v)));
        return true;
    }

    // A desk turn changes the reference frame, including the camera arm
    // and shoulder offset. Rotate around the avatar in the finished scene.
    // Neither old pixels nor an avatar sampled from a different game tick
    // can supply the pivot. Commit the new heading and the seat together.
    bool pan(const good_render::Camera& source,float delta,float& yaw) noexcept {
        if(!valid || !std::isfinite(yaw) || !(std::abs(delta)>1.e-7f && std::abs(delta)<.08f))return false;
        auto next=*this;
        const float s=std::sin(delta),c=std::cos(delta);
        const float x=pos[0]-avatar[0],z=pos[2]-avatar[2];
        const float target[]{avatar[0]+x*c-z*s,pos[1],avatar[2]+z*c+x*s};
        next.forward[0]=forward[0]*c-forward[2]*s;
        next.forward[2]=forward[2]*c+forward[0]*s;
        if(!next.place(source,target))return false;
        yaw=std::remainder(yaw+delta,6.28318530718f);
        *this=next;
        return true;
    }
    bool presentPan(const good_render::Camera& source,const PanWindow& pair,
                    const TrackedView& latest,float& yaw,float room) noexcept {
        if(!latest.valid || !pair.meets(latest.turn) || !(room>0))return false;
        const float delta=std::remainder(latest.desk-yaw,6.28318530718f);
        if(!(std::abs(delta)<PanWindow::maxDifference))return false;
        // Spend at most four degrees and one metre of remaining coverage.
        // Long arms and near-full head turns leave less room. Ease into
        // the bound, with a 1:1 response for small corrections.
        const float radius=std::hypot(pos[0]-avatar[0],pos[2]-avatar[2]);
        if(!(pair.turnArc>0))return false;
        const float limit=std::min({.06981317f,pair.turnArc,std::min(1.f,room)/(std::max(.01f,radius)+.15f)});
        const float direct=limit*.7f,tail=limit-direct;
        const float extra=std::max(0.f,std::abs(delta)-direct);
        const float amount=extra>0?std::copysign(direct+tail*(extra/(extra+tail)),delta):delta;
        // A larger room budget can never enlarge a retired correction.
        const float bound=latest.shownLimit;
        return pan(source,bound>0?std::clamp(amount,-bound,bound):amount,yaw);
    }

    // Rebuild the orbit at the same time as the eyes. Use the binocular
    // forward direction so that opposite cants cancel. Moving the pivot
    // once leaves both eyes' pose, roll, separation and lean unchanged.
    bool orbit(const good_render::Camera& source,const OrbitSample& arm,
               const Eye& left,const Eye& right) noexcept {
        if(!valid || !arm.valid || !(arm.reach>.05f) ||
           !(std::hypot(arm.reach,arm.rise,arm.side)<=42.f)) return false;
        float sine=0,cosine=0,upward=0;
        for(const auto* q:{left.orientation,right.orientation}) {
            const float norm=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
            if(!(std::abs(norm-1.f)<.002f)) return false;
            sine+=2.f*(q[0]*q[2]+q[3]*q[1]);
            cosine+=1.f-2.f*(q[0]*q[0]+q[1]*q[1]);
            upward+=2.f*(q[3]*q[0]-q[1]*q[2]);
        }
        // Pitch the boom by the mouse contribution, never by the
        // optical trim. Keep the final optical eyes in physical space.
        const float manual=tuning.drag*.01745329252f;
        if(manual) {
            const float s=std::sin(manual),c=std::cos(manual);
            const float old=cosine;
            cosine=old*c-upward*s;upward=upward*c+old*s;
        }
        const float h=std::hypot(sine,cosine);
        if(!(h>.10f)) return false;
        orbitOffset.steer(sine,cosine);
        tuning.orbit(sine,cosine,h);
        const float x=(forward[0]*cosine-forward[2]*sine)/h;
        const float z=(forward[2]*cosine+forward[0]*sine)/h;
        // Use the same pitch envelope as the source controller. Do not
        // anticipate a move below the character's feet. A measured GW2
        // position below that plane is still possible on a ledge.
        constexpr float rad=.01745329252f;
        const float pitch=std::clamp(manual+(std::atan2(upward,h)+orbitOffset.pitch-manual)*(tuning.percent*.01f),-60*rad,55*rad);
        const float bottom=std::min(0.f,pos[1]-avatar[1]-tuning.lift);
        const float drop=std::min(arm.reach*std::sin(pitch),arm.rise-bottom);
        const float back=std::copysign(std::sqrt(std::max(0.f,arm.reach*arm.reach-drop*drop)),arm.reach);
        float target[]={avatar[0]-x*back+z*arm.side,avatar[1]+arm.rise-drop+tuning.lift,
                        avatar[2]-z*back-x*arm.side};
        // Heading becomes undefined straight up or down. Approach the
        // native camera continuously there, instead of switching origins
        // at a single pitch. Never fade or clamp the actual eye rotations.
        if(h<.50f) {
            const float t=(h-.10f)/.40f;
            const float trust=t*t*(3-2*t);
            for(int i=0;i<3;++i) target[i]=pos[i]+trust*(target[i]-pos[i]);
        }
        return place(source,target);
    }

    // Move a finished orbit pair to the latest binocular direction. A
    // 14 m boom moves 1.7 m in a seven degree turn even if the headset
    // hasn't moved a millimetre. Only that known pivot motion may exceed
    // the normal jump guard. Keep both eyes and the pointing rig together.
    bool lateOrbit(const good_render::Camera& source,const OrbitSample& arm,
                   const Eye (&drawn)[2],const Eye (&now)[2],OrbitOffset current={}) noexcept {
        if(!valid || !arm.valid) return false;
        auto before=*this;
        if(!before.orbit(source,arm,drawn[0],drawn[1]))return false;
        // Retain the pivot used to draw the pair until a new pivot is
        // proven for BOTH eyes. A room discontinuity cannot authorize
        // even one eye to travel around the boom. apply() still uses
        // current physical rotation, stereo spacing and translation.
        auto next=*this;
        *this=before;
        for(unsigned i=0;i<2;++i) {
            const auto& a=drawn[i].position;
            const auto& b=now[i].position;
            if(!(std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2])<.28f)) return false;
        }
        // The earlier pair needs its own original correction. Apply
        // the latest one only while solving the new common pivot.
        next.orbitOffset=current;
        if(!next.orbit(source,arm,now[0],now[1]))return false;
        const float length=std::hypot(next.pos[0]-pos[0],next.pos[1]-pos[1],next.pos[2]-pos[2]);
        if(!(length>2.f)) {*this=next;return true;}
        // Beyond the measured fast-turn envelope, smoothly approach 2.7 m.
        // Leave room for independent lean inside the 3 m warp bound. Never
        // clamp the actual head rotation, cant, or stereo separation.
        const float over=length-2.f;
        const float scale=(2.f+.7f*over/(over+.7f))/length;
        float target[3];
        for(int i=0;i<3;++i) target[i]=pos[i]+(next.pos[i]-pos[i])*scale;
        return place(source,target);
    }

    bool apply(const good_render::Camera& source,Eye& eye) const noexcept {
        if(!valid) return false;
        good_render::Camera heading{};
        for (int k=0;k<3;++k) {
            heading.front[k]=forward[k];
            heading.up[k]=up[k];
        }
        Eye adjusted=eye;
        tuning.tilt(adjusted.orientation,adjusted.position);
        Heading lock;
        if(!lock.align(heading,adjusted) || !lock.align(source,adjusted)) return false;
        adjusted.position[0]+=local.translation[0];
        adjusted.position[1]+=local.translation[1];
        adjusted.position[2]-=local.translation[2];
        eye=adjusted;
        return true;
    }
};

// The seat belongs to the desk, not the desktop camera. Only the initial
// orbit or an intentional wheel zoom supplies a new reach. Source yaw,
// pitch and collision still change the coordinate system used to render.
class SeatFit {
    static constexpr float shoulders=1.65f;
    OrbitSample source_{};
    float pivot_{};
    StereoFraming optics_{};
    double lastTime_{};
    float match_{};

    // Only a change in the menu can move between the two ranges. Do not
    // let a head turn, a wall hit or an old source frame drive this blend.
    float range(bool full,double time) noexcept {
        const float target=full?1.f:0.f;
        if(!(lastTime_>0 && time>=lastTime_ && time-lastTime_<=250.)) match_=target;
        else {
            const auto step=float((time-lastTime_)/400.);
            match_+=std::clamp(target-match_,-step,step);
        }
        lastTime_=time;
        return match_*match_*(3.f-2.f*match_);
    }
public:
    static constexpr float reserve=.20f;
    void reset() noexcept {*this={};}
    StereoFraming::Aim aim(const WalkObserver& eye,float fov,float aspect=0,float reach=0) const noexcept {
        if(!source_.valid || !eye.valid) return {};
        const float back=std::hypot(eye.pos[0]-eye.avatar[0],eye.pos[2]-eye.avatar[2]);
        return optics_.aim(back,eye.pos[1]-eye.avatar[1]-pivot_,fov,aspect,reach);
    }
    StereoFraming::Aim aim(const WalkObserver& eye,const good_render::Camera& camera) const noexcept {
        if(!eye.valid || !source_.valid) return {};
        const auto orbit=OrbitSample::read(camera.position,camera.front,eye.avatar);
        return aim(eye,camera.fov,camera.aspect,orbit.valid?orbit.reach:0.f);
    }
    bool apply(const good_render::Camera& camera,WalkObserver& eye,OrbitSample zoom={},
               StereoFraming optics={},bool fullZoom=false,double time=0) noexcept {
        if(!eye.valid || !(camera.fov>.01f && camera.fov<3.14f && camera.aspect>.1f)) return false;
        if(!zoom.valid) zoom=source_.valid?source_:OrbitSample::read(camera.position,camera.front,eye.avatar);
        if(!zoom.valid || !(zoom.reach>=-.25f &&
           std::hypot(zoom.reach,zoom.rise,zoom.side)<=42.f)) return false;
        if(!source_.valid || (!optics_.lowerSlope && optics.lowerSlope)) optics_=optics;
        source_=zoom;
        pivot_=zoom.rise>=.25f && zoom.rise<=12.f?zoom.rise:shoulders;

        // At the orbit pivot, reach*sin(half-angle) is the distance
        // to a side plane for every rotation. Reserve room for eye
        // separation, the game's lateral offset and small head motion.
        const float tangent=std::tan(.5f*camera.fov)*std::min(1.f,camera.aspect);
        const float room=std::max(0.f,zoom.reach*tangent/std::hypot(1.f,tangent)-
                                       std::abs(zoom.side)-reserve);
        // Fit both offsets at once by projecting onto the disk. Fixing
        // the horizontal distance first gives height an infinite slope
        // at tangency and can reverse vertical motion during a scroll.
        // Keep the near end unchanged. At full wheel zoom travel to
        // the edge of the safe disk, even with the high GW2 camera
        // pivot. Increasing the reach alone can push the eye through
        // the side plane when looking across the avatar.
        const float outer=std::max(0.f,room-2.5f);
        const float requested=std::min(18.f,.85f+.4f*room+.74f*outer);
        const float slope=optics_.lowerSlope>0?std::min(1.25f,optics_.lowerSlope):1.25f;
        const float ceiling=std::max(shoulders,slope*requested);
        const float desired=std::min(shoulders+.8f*requested-.04f*outer,ceiling);
        const float fit=std::min(1.f,room/std::hypot(requested,desired-pivot_));
        // At first person or against a wall the disk can be smaller
        // than a usable third-person view. Keep the avatar in sight.
        const float base=std::max(.85f,fit*requested);
        const float height=std::clamp(pivot_+fit*(desired-pivot_),shoulders,ceiling);
        float back=base;
        if(optics_.left>0 && optics_.right>0 && camera.aspect>1.f && base>2.5f) {
            // Wide game lenses leave extra space between the eye and
            // the side planes. Use it only for horizontal pullback. The
            // seat must not travel in response to headset yaw or pitch.
            const float h=tangent*camera.aspect;
            const float horizontal=zoom.reach*h/std::hypot(1.f,h)-std::abs(zoom.side)-reserve;
            const float radial=std::hypot(base,height-pivot_);
            // Keep the origin inside the horizontal planes at every yaw.
            // At steep pitch, protect the central axis from 2 m outward.
            // Also reserve the full vertical span of the headset at the
            // 5 m near-field sample used by ConeOverlap. The desktop
            // depth there is reach - back + 5 when looking straight ahead.
            const float vertical=room+2.f*tangent/std::hypot(1.f,tangent);
            const float halfSpan=.5f*(std::tan(optics_.top)-std::tan(optics_.bottom));
            const float nearLimit=zoom.reach+5.f*(1.f-halfSpan/tangent)-reserve;
            const float spare=std::min({horizontal-radial,vertical-radial,nearLimit-base});
            back+=std::clamp(spare,0.f,std::min(.25f*(base-2.5f),1.1f));
        }
        // The compact range above makes the observer fit even as GW2's
        // frustum pivots across it. It shortens long zooms considerably.
        // For full range, reconstruct GW2's orbit in the *desk* frame at
        // level gaze. This is the same measured arm as Orbit, but neither
        // the instantaneous camera pitch nor head yaw can move the seat.
        // Leave the standard 2.8 m close seat (including small camera
        // offsets) untouched. Ease into the native arm from 3 to 5 m,
        // with no hard-coded long limit for mounts or maps.
        const float t=std::clamp((zoom.reach-3.f)/2.f,0.f,1.f);
        const float blend=range(fullZoom,time)*t*t*(3.f-2.f*t);
        float up=height,side=0;
        if(blend>0) {
            const float pitch=optics_.deskPitch(camera.fov,camera.aspect);
            const float arm=zoom.reach*std::cos(pitch);
            const float high=std::max(shoulders,slope*arm);
            const float top=std::clamp(pivot_-zoom.reach*std::sin(pitch),shoulders,high);
            back+=blend*(arm-back);
            up+=blend*(top-up);
            side=blend*zoom.side;
        }
        const auto& p=eye.avatar;
        const float point[]={p[0]-back*eye.forward[0]+side*eye.forward[2],p[1]+up,
                             p[2]-back*eye.forward[2]-side*eye.forward[0]};
        return eye.place(camera,point,80.f);
    }
};

class WalkAnchor {
    float x_{},z_{};
    bool locked_{};
    struct Seat { float back{},rise{},side{}; bool valid{}; } seat_;
public:
    void reset() noexcept {locked_=false;seat_={};}
    // World yaw of the desk's forward direction, in radians positive left.
    // This rotates both the observer boom and the neutral tracking frame.
    // Head movement is applied once, separately for each eye, in apply().
    WalkObserver measure(const good_render::Camera& c,const WalkAvatar& a,
                         float behind=2.8f,float height=1.9f,
                         float headingYaw=std::numeric_limits<float>::quiet_NaN(),
                         unsigned cameraOrigin=0,const float* current=nullptr) noexcept {
        WalkObserver out;
        if(!a.valid || !(behind>=1 && behind<=16 && height>=1 && height<=10) ||
           !(c.fov>.01f && c.fov<3.14f && c.aspect>.1f && c.aspect<10.f)) return {};
        float x=x_,z=z_;
        if(std::isfinite(headingYaw)) {
            x=-std::sin(headingYaw);
            z=std::cos(headingYaw);
        } else if(!locked_) {
            const float n=std::hypot(c.front[0],c.front[2]);
            if(!(n>.05f)) return {};
            x=c.front[0]/n;
            z=c.front[2]/n;
        }
        if(cameraOrigin>2) return {};
        // Derive the seat in the game's yaw frame, then put it back in
        // the desk frame. A head turn must never rotate the seat twice.
        Seat next{};
        float side=0;
        if(cameraOrigin==1) {
            next=seat_;
            if(!next.valid || std::abs(c.front[1])<=.0524f) {
                const auto sample=OrbitSample::read(c.position,c.front,a.position);
                if(sample.valid && (!next.valid || std::hypot(sample.reach-next.back,sample.rise-next.rise,
                                                                sample.side-next.side)>.012f))
                    next={sample.reach,sample.rise,sample.side,true};
            }
            if(next.valid) { behind=next.back;height=next.rise;side=next.side; }
        }
        // Use the newest source orbit for the observer at XR cadence.
        // Preserve c as the coordinate system of the older geometry.
        const auto* exact=c.position;
        if(cameraOrigin==2 && current &&
           std::hypot(current[0]-a.position[0],current[1]-a.position[1],current[2]-a.position[2])<=42.f)
            exact=current;
        out.forward[0]=x;
        out.forward[2]=z;
        float position[3]{};
        for(int k=0;k<3;++k) {
            out.avatar[k]=a.position[k];
            const float right=k==0 ? z : (k==2 ? -x : 0.f);
            position[k]=cameraOrigin==2 ? exact[k] :
                a.position[k]-behind*out.forward[k]+height*out.up[k]+side*right;
        }
        if(!out.place(c,position)) return {};
        out.valid=true;
        x_=x;z_=z;locked_=true;seat_=next;
        return out;
    }
};
} // namespace vr
