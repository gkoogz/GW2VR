#pragma once
#include <algorithm>
#include <cmath>

namespace vr {
// The target is for the NEXT source view only.
// The headset renders with its true latest pose, without this prediction.
// This type has no access to input, game memory or character movement.
class CameraAim {
    static constexpr double pi=3.14159265358979323846;
    double lastTime_{}, lastYaw_{}, lastPitch_{}, lastSpeed_{}, lastTilt_{};
    unsigned samples_{};
    static double wrap(double angle) noexcept { return std::remainder(angle,2*pi); }
    static double stable(double a,double b) noexcept {
        if(a*b<=0 || std::abs(a-b)>pi/2) return 0;
        return std::clamp(.5*(a+b),-pi,pi);
    }
public:
    struct Result {
        bool valid{};
        double yaw{},pitch{},yawError{},pitchError{};
    };
    void reset() noexcept { *this={}; }
    // All angles are radians, yaw positive to the left. Game yaw is
    // measured from the level recenter heading. Pitch is absolute.
    // q is a recentered XR head quaternion (xyzw), never a canted eye.
    Result target(const float (&q)[4], double time, double gameYaw, double gamePitch,
                  double sourceAge, bool tracking) noexcept {
        const double x=q[0],y=q[1],z=q[2],w=q[3];
        const double n=x*x+y*y+z*z+w*w;
        if(!tracking || !(std::abs(n-1)<.005) || !std::isfinite(time) ||
           !std::isfinite(gameYaw) || !(std::abs(gamePitch)<=pi/2) ||
           !(sourceAge>=0 && sourceAge<=.25)) {reset(); return {};}
        // Rotate the OpenXR forward vector (0,0,-1). Avoid noisy yaw
        // estimates at the pole. Keep roll local to the XR renderer.
        const double left=2*(x*z+w*y)/n,forward=1-2*(x*x+y*y)/n,up=2*(w*x-y*z)/n;
        if(std::hypot(left,forward)<.05){reset(); return {};}
        const double yaw=std::atan2(left,forward),pitch=std::asin(std::clamp(up,-1.,1.));
        const double dt=time-lastTime_;
        if(samples_ && (dt<=0 || dt>.05)) reset();
        const double speed=samples_?wrap(yaw-lastYaw_)/dt:0;
        const double tilt=samples_?(pitch-lastPitch_)/dt:0;
        const double horizon=std::min(.080,sourceAge);
        const double aim=wrap(yaw+(samples_>=2?stable(speed,lastSpeed_)*horizon:0));
        const double elevation=std::clamp(pitch+(samples_>=2?stable(tilt,lastTilt_)*horizon:0),-pi/2,pi/2);
        lastTime_=time; lastYaw_=yaw; lastPitch_=pitch; lastSpeed_=speed; lastTilt_=tilt;
        samples_=std::min(samples_+1,3u);
        return {true,aim,elevation,wrap(aim-gameYaw),elevation-gamePitch};
    }
};
}
