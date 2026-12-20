#pragma once
#include "Heading.h"
#include "WheelZoom.h"
#include "StereoFraming.h"
#include <algorithm>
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

// forward and up form the neutral, level tracking frame in Mumble metres.
// The XR orientation, eye separation and lean are relative to this frame.
struct WalkObserver {
    bool valid{};
    float avatar[3]{},pos[3]{},forward[3]{},up[3]{0,1,0};
    float advance{},margin{};
    CameraDelta local{};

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

    bool apply(const good_render::Camera& source,Eye& eye) const noexcept {
        if(!valid) return false;
        good_render::Camera heading{};
        for (int k=0;k<3;++k) {
            heading.front[k]=forward[k];
            heading.up[k]=up[k];
        }
        Eye adjusted=eye;
        Heading lock;
        if(!lock.align(heading,adjusted) || !lock.align(source,adjusted)) return false;
        adjusted.position[0]+=local.translation[0];
        adjusted.position[1]+=local.translation[1];
        adjusted.position[2]-=local.translation[2];
        eye=adjusted;
        return true;
    }
};

// Size the desk-relative seat once from a trusted world camera. The
// desktop orbit changes both radius and height as it hits steps, even
// though the requested VR path is still clear. Continue using the real
// orbit to transform the geometry each frame. Only an intentional
// wheel gesture can scale the fitted region. A real obstacle between the
// player and the VR seat is handled separately by BoomProbe.
class SeatFit {
    static constexpr float shoulders=1.65f;
    float radius_{},rise_{},pivotRise_{};
    StereoFraming optics_{};
    bool calibrated_{};
public:
    static constexpr float reserve=.20f;
    void reset() noexcept {*this={};}
    StereoFraming::Aim aim(const WalkObserver& eye,float zoom,float fov,float aspect=0,float reach=0) const noexcept {
        if(!calibrated_ || !eye.valid || !(zoom>0.f)) return {};
        const float back=std::hypot(eye.pos[0]-eye.avatar[0],eye.pos[2]-eye.avatar[2]);
        return optics_.aim(back,eye.pos[1]-eye.avatar[1]-shoulders-pivotRise_*zoom,fov,aspect,reach);
    }
    StereoFraming::Aim aim(const WalkObserver& eye,float zoom,const good_render::Camera& source) const noexcept {
        if(!eye.valid || !calibrated_) return {};
        const auto orbit=OrbitSample::read(source.position,source.front,eye.avatar);
        return aim(eye,zoom,source.fov,source.aspect,orbit.valid?orbit.reach:0.f);
    }
    bool apply(const good_render::Camera& source,WalkObserver& eye,float zoom,
               StereoFraming optics={}) noexcept {
        if(!eye.valid || !(source.fov>.01f && source.fov<3.14f && source.aspect>.1f) ||
           !(zoom>=.04f && zoom<=2.f)) return false;
        if(!calibrated_) {
            const auto orbit=OrbitSample::read(source.position,source.front,eye.avatar);
            const float pivot=orbit.valid && orbit.rise>=.25f && orbit.rise<=8.f ? orbit.rise : shoulders;
            WalkObserver center=eye;
            const float point[]={eye.avatar[0],eye.avatar[1]+pivot,eye.avatar[2]};
            if(!center.place(source,point,80.f)) return false;
            const float room=std::max(0.f,center.margin-reserve);
            // A high orbit also lowers its pivot as it shortens. Reserve
            // the vertical offset for this loss of coverage, retaining at
            // least 40% of the calibrated radius on very short cameras.
            const float span=std::clamp(pivot-shoulders,-.6f*room,.6f*room);
            // Keep a nonzero reference even if the initial camera is
            // pressed against the avatar, so the wheel still scales it.
            radius_=std::max(.85f,room-std::abs(span))/zoom;
            // Shift the centre by exactly the reserved distance. By
            // the triangle inequality the whole new sphere fits inside
            // the original one, except at the first-person minimum.
            // Keep the preferred elevation relative to the shoulders.
            optics_=optics;
            pivotRise_=(pivot-shoulders)/zoom;
            rise_=pivotRise_-span/zoom;
            calibrated_=true;
        }
        const float limit=radius_*zoom;
        const float start[]={eye.avatar[0],eye.avatar[1]+shoulders+rise_*zoom,eye.avatar[2]};
        const float x=eye.pos[0]-start[0],y=eye.pos[1]-start[1],z=eye.pos[2]-start[2];
        const float length=std::hypot(x,y,z);
        if(!(length>limit && std::isfinite(length))) return false;
        const float back=std::hypot(x,z);
        float scale=std::max(limit/length,std::min(1.f,.85f/std::max(.01f,back)));
        if(scale>=1) return false;
        float height=y*scale;
        // A wide headset sees more ground. When the requested boom is
        // too long, spend some of its unused height to keep the seat
        // nearer the native pivot. Solve the intersection of the stable
        // sphere and the lower edge common to both eyes, at unit zoom.
        // The optical constraint never follows head pitch or a collision.
        const float k=optics_.lowerSlope;
        const float base=shoulders+rise_;
        const float disc=(1+k*k)*radius_*radius_-base*base;
        if(k>0 && disc>0 && y>0 && limit>.85f && back>0.f) {
            const float edge=(k*base+std::sqrt(disc))/(1+k*k);
            const float lift=std::min({y,(pivotRise_-rise_)*zoom,(edge*k-base)*zoom,
                                      height+(length-limit),std::sqrt(limit*limit-.85f*.85f)});
            if(lift>height) {
                height=lift;
                scale=std::sqrt(std::max(0.f,limit*limit-lift*lift))/back;
            }
        }
        const float point[]={start[0]+x*scale,start[1]+height,start[2]+z*scale};
        return eye.place(source,point,80.f);
    }
};

// The custom seat follows desk yaw. An optional measured zoom scales
// the boom, leaving head turns and game pitch independent.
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
                         unsigned cameraOrigin=0,const float* current=nullptr,
                         float zoom=1.f) noexcept {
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
        if(cameraOrigin==0 && std::isfinite(zoom) && zoom!=1.f) {
            // Move on a line toward the character's upper body. Leave room
            // to pull back even at the slider maximum, and keep the camera
            // behind the player when the desktop reaches first person.
            const float pivot=std::min(height,1.65f);
            const float scale=std::clamp(zoom,1.f/behind,std::min(2.f,24.f/behind));
            behind*=scale;
            height=std::min(15.f,pivot+(height-pivot)*scale);
        } else if(cameraOrigin==1) {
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
        const float limit=cameraOrigin==0 && zoom>1.f ?
            std::max(62.f,42.01f+std::hypot(behind,height)) : 62.f;
        if(!out.place(c,position,limit)) return {};
        out.valid=true;
        x_=x;z_=z;locked_=true;seat_=next;
        return out;
    }
};
} // namespace vr
