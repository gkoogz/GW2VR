#pragma once
#include <algorithm>
#include <cmath>

namespace vr {
// One scalar displacement, with time in milliseconds. The caller owns
// the destination and decides when a new observation replaces it. This
// curve cannot reverse or extrapolate past its endpoint. Integrating its
// velocity once, rather than accumulating per eye, makes a repeated read
// and a dropped XR frame give exactly the same answer at the same time.
class MotionSegment {
    float distance_{},initial_{},speed_{},rise_{},cruise_{},brake_{};
    MotionSegment(float distance,float initial,float speed,float rise,float cruise,float brake) noexcept
        :distance_(distance),initial_(initial),speed_(speed),rise_(rise),cruise_(cruise),brake_(brake) {}
public:
    MotionSegment()=default;
    struct Sample {float offset,speed;};
    float distance() const noexcept {return distance_;}
    float duration() const noexcept {return rise_+cruise_+brake_;}
    Sample at(float elapsed) const noexcept {
        const float t=std::max(0.f,elapsed);
        if(t>=duration())return {distance_,0};
        if(t<rise_) {
            const float speed=initial_+(speed_-initial_)*t/rise_;
            return {.5f*t*(initial_+speed),speed};
        }
        const float left=duration()-t;
        if(!brake_ || left>=brake_)return {distance_-speed_*(left-.5f*brake_),speed_};
        const float speed=speed_*left/std::max(brake_,1.e-6f);
        return {distance_-.5f*left*speed,speed};
    }
    // Angular motion specifies a response time. Solve for the cruise
    // speed that leaves the requested amount of braking at the end.
    static MotionSegment timed(float distance,float initial,float rise,float cruise,float brake) noexcept {
        if(!(rise>0 && cruise>=0 && brake>=0) || !distance)return {};
        if(distance*initial<0)initial=0;
        initial=std::copysign(std::min(std::abs(initial),2*std::abs(distance)/rise),distance);
        const float speed=(2*distance-initial*rise)/(rise+2*cruise+brake);
        return {distance,initial,distance*speed>=0?speed:0.f,rise,cruise,brake};
    }
    // Travel along a line specifies a measured speed. Solve for the
    // cruise duration. A small final step can be shorter than the ramps.
    static MotionSegment paced(float length,float initial,float speed,float rise,float brake) noexcept {
        if(!(length>0 && initial>=0 && speed>0 && rise>=0 && brake>=0))return {};
        const auto ramps=.5f*(initial+speed)*rise+.5f*speed*brake;
        if(length<ramps) {
            // Keep the same end speeds and compress both ramps together.
            // Replacing the curve with a long brake here used to turn a
            // sub-millimetre change in the endpoint into a visible jump.
            const float scale=length/ramps;
            return {length,initial,speed,rise*scale,0,brake*scale};
        }
        return {length,initial,speed,rise,(length-ramps)/speed,brake};
    }
};
} // namespace vr
