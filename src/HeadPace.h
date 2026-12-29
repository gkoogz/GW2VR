#pragma once
#include <algorithm>

namespace vr {
// Tells whether the thread is worth it and how much room the headset needs.
class HeadPace {
    double windowStart_{},easeStart_{},last_{};
    // Try a faster rate after one quiet window. If the extra work promptly
    // costs the display again, require 2, 4, then 5 quiet windows. At worst
    // this is the former fixed ten seconds of recovery per step.
    unsigned need_{1},probation_{},healthy_{};
    void window(float late) noexcept {
#ifdef GW2VR_MOTION_AUDIT
        if(referenceRecovery) {
            if(late>.03f) {ease_=std::min(ease_+1,2u);calm_=0;}
            else if(late<.005f && ease_ && ++calm_>=5) {--ease_;calm_=0;}
            return;
        }
#endif
        if(late>.03f) {
            if(probation_)need_=std::min(5u,need_*2);
            ease_=std::min(ease_+1,2u);
            probation_=calm_=healthy_=0;
            return;
        }
        if(probation_)--probation_;
        if(late>=.005f) {
            calm_=healthy_=0;
            return;
        }
        if(ease_) {
            if(++calm_>=need_) {
                --ease_;
                probation_=2;
                calm_=0;
            }
        } else if(need_>1 && ++healthy_>=5) {
            need_=1;
            healthy_=0;
        }
    }
    unsigned shown_{},pairs_{},missed_{},frames_{},calm_{},ease_{};
public:
#ifdef GW2VR_MOTION_AUDIT
    bool referenceRecovery{};
#endif
    static constexpr double judgeMs=10000,easeMs=2000;
    // One displayed refresh. Times in milliseconds. False when the headset
    // hardly shows more pictures than the world delivers. While another
    // program loads the graphics card that proves nothing about the thread,
    // but the headset still gets its room.
    bool shown(double now,double displayAt,float periodMs,bool newPair,bool ownLoad=true) noexcept {
        if(!started_ || now<last_ || now-last_>500) {
            started_=true;
            totalMissed_+=missed_;
            need_=1;healthy_=probation_=0;
            windowStart_=easeStart_=now;shown_=pairs_=missed_=frames_=calm_=0;
        } else if(periodMs>0) {
            const double step=displayAt-lastDisplay_;
            if(step>1.5*periodMs)missed_+=unsigned(std::min(20.,step/periodMs-.5));
        }
        last_=now;lastDisplay_=displayAt;
        ++shown_;++frames_;pairs_+=newPair;
        if(now-easeStart_>=easeMs) {
            const float late=float(missed_)/float(missed_+frames_);
            totalMissed_+=missed_;
            window(late);
            easeStart_=now;missed_=frames_=0;
        }
        if(!ownLoad) {windowStart_=now;shown_=pairs_=0;}
        if(now-windowStart_<judgeMs)return true;
        const bool good=pairs_<20 || shown_>=1.2*pairs_;
        windowStart_=now;shown_=pairs_=0;
        return good;
    }
    unsigned ease() const noexcept {return ease_;}
    unsigned missed() const noexcept {return totalMissed_+missed_;}
private:
    double lastDisplay_{};
    unsigned totalMissed_{};
    bool started_{};
};
} // namespace vr
