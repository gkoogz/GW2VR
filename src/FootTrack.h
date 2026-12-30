#pragma once
#include "MotionSegment.h"
#include <algorithm>
#include <cmath>

namespace vr {
// Present and the character are on different clocks. Even a steady
// strafe can repeat the same coordinates for several frames and deliver
// the next two steps together. Reconstruct translation between confirmed
// positions. Neither the headset nor mouse angles enter this timeline.
class FootTrack {
    float from_[3]{},goal_[3]{};
    double last_{},period_{},jitter_{};
    float pace_{};
    MotionSegment segment_{};
    bool valid_{};

    static float gap(const float* a,const float* b) noexcept {
        return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    }
    float at(double ms,float* p) const noexcept {
        const auto shown=segment_.at(float(ms-last_));
        const float length=segment_.distance();
        const float u=length>0 ? std::clamp(1-shown.offset/length,0.f,1.f) : 0.f;
        for(int i=0;i<3;++i)p[i]=goal_[i]+(from_[i]-goal_[i])*u;
        return shown.speed;
    }
    void advance(double ms,const float* feet,double dt,float step) noexcept {
        float shown[3];
        const auto speed=at(ms,shown);
        float dot=0;
        for(int i=0;i<3;++i)dot+=(feet[i]-goal_[i])*(goal_[i]-from_[i]);
        const float prior=segment_.distance();
        // A strafe change turns the path, not the movement clock. A late
        // report followed by an early one must not squeeze two steps into
        // the last short interval just because the headings differ.
        const bool continuing=period_>0 && dt<=110;
        // Retain speed only in proportion to the forward component of the
        // previous leg. Perpendicular and reverse inputs start at their
        // own rate. The scalar pacing statistics contain no direction.
        const auto norm=prior*step;
        const float carry=norm>0 ? std::clamp(dot/norm,0.f,1.f) : 0.f;
        std::copy_n(shown,3,from_);
        const float length=gap(shown,feet);
        float rate;
        if(continuing) {
            jitter_+=.2*(std::abs(dt-period_)-jitter_);
            period_=std::clamp(period_+.12*(dt-period_),7.,48.);
        } else {
            period_=std::clamp(dt,8.,40.);
            jitter_=dt>65 ? 10. : 0.;
        }
        // Periodic input retains its exact one-interval reconstruction.
        // Only irregular delivery needs a reserve, at most 17 ms. Blend
        // the speed of a single packet towards the recent distance per
        // unit time. Weighting by elapsed time limits short-frame spikes.
        const float budget=float(std::min(40.,period_)+std::min(17.,1.65*jitter_));
        const float blend=continuing ? float(std::min(1.,jitter_/4.)) : 0;
        const float instant=length/budget;
        constexpr float maxCruiseMs=70.f;
        if(!continuing) {
            // Two steps can arrive together after standing still. Start
            // immediately, with no requirement to see a second packet.
            pace_=dt>65 ? std::min(instant,std::max(.0055f,length/maxCruiseMs)) : instant;
            rate=pace_;
        } else {
            pace_+=(step-float(dt)*pace_)/(float(dt)+210);
            rate=std::max(length/maxCruiseMs,instant+blend*.80f*(pace_-instant));
        }
        // A sample crossing the last fraction of the braking ramp should
        // start like a sample just after it. Weight a fading velocity by
        // the fraction of cruise speed still present. A stopped foot starts
        // at the new rate without an extra dead interval.
        const float initial=rate+carry*blend*std::min(1.f,speed/rate)*(speed-rate);
        const float rise=std::min(20.f,blend*.5f*budget);
        segment_=MotionSegment::paced(length,initial,rate,rise,blend*.30f*budget);
    }
public:
    bool valid() const noexcept {return valid_;}
    const float* target() const noexcept {return goal_;}
    void position(double ms,float* p) const noexcept {at(ms,p);}
    void record(double ms,const float* p,const float* feet,bool connected) noexcept {
        if(!feet || !(gap(feet,p)<=42.f)) {*this={};return;}
        const double dt=ms-last_;
        const auto step=gap(goal_,feet);
        // Early and final callbacks can see the same sample, even at
        // an identical timestamp. Only distinct endpoints set cadence.
        if(connected && valid_ && dt>=0 && !step)return;
        if(!connected || !valid_ || dt<=0 || step>std::min(2.,.28+.04*dt)) *this={};
        else advance(ms,feet,dt,step);
        last_=ms;
        std::copy_n(feet,3,goal_);
        valid_=true;
    }
};
} // namespace vr
