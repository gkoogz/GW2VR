#pragma once
#include <algorithm>
#include <cmath>
#include "HeadSample.h"

namespace vr {
// Snapshot this with the seat that produced the pair. Changing a slider
// must never reinterpret an already rendered pair, even for a late locate.
// Mumble uses metres and +Y up. The angles below are in XR desk space.
struct PlayerCamera {
    float lift{}, degrees{}, percent{100.f};
    // Game-thread drag captured with a single world post. Never persisted
    // as an adjustment or allowed to tilt a UI or physical XR submission.
    float drag{};
    float angle() const noexcept {
        return std::clamp(degrees+drag,-89.f,89.f);
    }

    PlayerCamera bounded() const noexcept {
        const auto safe=[](float x,float low,float high,float fallback) {
            return std::isfinite(x)?std::clamp(x,low,high):fallback;
        };
        return {safe(lift,-5.f,5.f,0.f),safe(degrees,-30.f,30.f,0.f),safe(percent,25.f,200.f,100.f),
                safe(drag,-90.f,90.f,0.f)};
    }

    // Tilt the entire *neutral* frame around desk right. Post-rotating
    // individual eyes in local space would change the axes during a roll
    // and separate the two views on headsets with canted optical axes.
    void tilt(float* q,float* p) const noexcept {
        if(!angle())return;
        const float half=angle()*.00872664626f,s=std::sin(half),c=std::cos(half);
        const float x=q[0],y=q[1],z=q[2],w=q[3];
        q[0]=c*x+s*w;q[1]=c*y-s*z;q[2]=c*z+s*y;q[3]=c*w-s*x;
        if(p) {
            const float sn=2*s*c,cs=1.f-2*s*s;
            const float up=p[1],back=p[2];
            p[1]=cs*up-sn*back;p[2]=sn*up+cs*back;
        }
    }

    // A private copy for the native view and pointer. The room, panels,
    // controller and the physical OpenXR submission stay in desk space.
    HeadPoseSample look(HeadPoseSample h) const noexcept {
        if(!angle() || !h.valid)return h;
        auto& q=h.orientation;
        tilt(q,nullptr);
        const float l=2*(q[0]*q[2]+q[3]*q[1]),u=2*(q[3]*q[0]-q[1]*q[2]);
        const float f=1.f-2*(q[0]*q[0]+q[1]*q[1]),len=std::hypot(l,f);
        if(!(len>1.e-4f) || !std::isfinite(u)) {h.valid=false;return h;}
        if(h.rateValid) {
            // Transform the tangent of the tracked forward vector too.
            const float cy=std::cos(h.yaw),sy=std::sin(h.yaw),cp=std::cos(h.pitch),sp=std::sin(h.pitch);
            const float dl=h.yawRate*cy*cp-h.pitchRate*sy*sp;
            const float du=h.pitchRate*cp,df=-h.yawRate*sy*cp-h.pitchRate*cy*sp;
            const float a=angle()*.01745329252f,c=std::cos(a),s=std::sin(a);
            h.yawRate=(f*dl-l*(c*df-s*du))/(len*len);
            h.pitchRate=(c*du+s*df)/len;
            if(!(std::abs(h.yawRate)<=10 && std::abs(h.pitchRate)<=8 && len>.2f)) {
                h.rateValid=false;h.yawRate=h.pitchRate=0;
            }
        }
        h.yaw=std::atan2(l,f);h.pitch=std::atan2(u,len);
        return h;
    }

    // In True Depth the real game owns the boom. Apply its gain to the
    // steering vector, never the physical view. The derivative is needed
    // by the predictor when the turn goes through the rear hemisphere.
    HeadPoseSample steering(HeadPoseSample h) const noexcept {
        if(!h.valid || percent==100.f)return h;
        const float gain=bounded().percent*.01f;
        const float a=.5f*h.yaw,x=gain*std::sin(a),y=std::cos(a);
        h.yaw=2*std::atan2(x,y);
        // The sensitivity is for head motion. Changing it must not
        // magnify a mouse turn while the headset is facing straight ahead.
        const float neutral=drag*.01745329252f;
        const float scaled=neutral+(h.pitch-neutral)*gain;
        h.pitch=std::clamp(scaled,-1.047197551f,.959931089f);
        if(h.rateValid) {
            h.yawRate*=gain/(x*x+y*y);
            h.pitchRate=h.pitch==scaled ? gain*h.pitchRate:0;
            if(!(std::abs(h.yawRate)<=10.f && std::abs(h.pitchRate)<=8.f)) {
                h.rateValid=false;h.yawRate=h.pitchRate=0;
            }
        }
        return h;
    }
    // In True VR sensitivity only changes the camera boom. A scaled half-angle
    // tangent preserves the requested gain at centre and meets at the
    // rear without a discontinuity at -pi / +pi.
    void orbit(float& sine,float& cosine,float length) const noexcept {
        if(percent==100.f)return;
        const float a=.5f*std::atan2(sine,cosine);
        const float x=std::sin(a)*(percent*.01f),y=std::cos(a);
        const float n=length/(x*x+y*y);
        sine=2*x*y*n;cosine=(y*y-x*x)*n;
    }
};
}
