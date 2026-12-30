#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error Only the simulated stereo renderer may request a camera rehearsal
#endif
#include "CameraTrack.h"
#include <mutex>
#include <atomic>

namespace vr::audit::motion {
// Why a pair could not borrow a newer mouse sample. Flags can coexist.
enum PanGate : unsigned {
    NoWorld=1, NoSeat=2, NoAlignment=4, Delayed=8, Wall=16, Mode=32,
    NoView=64, DifferentFeet=128, DifferentYaw=256, NoClock=512,
    ChangedSeat=1024, NoHeading=2048, Expired=4096, NoObserver=8192, Held=16384,
    ClearedTurn=32768
};
inline std::atomic<bool> contactTurn{};
// Exercise the presentation path with actual game cadence, uploads and
// stereo geometry. These angles are confined to private copies of the view
// returned by Bridge. No clicks, input packets or game state are changed.
class DeskTrial {
    std::mutex lock_;
    CameraTrack curve_;
    double first_{},post_{};
    float origin_{};
    bool original_{},ready_{};
    std::atomic<bool> run_{};
    static float angle(double seconds) noexcept {
        if(seconds<9 || seconds>=27)return 0;
        const double u=std::clamp(std::min(seconds-9,27-seconds),0.,1.);
        const double w=std::sin(u*1.570796326795);
        const double yaw=seconds<19 ? 22.*std::sin(3.14159265359*(seconds-9)) :
                                      19.*std::sin(6.28318530718*(seconds-19));
        return .00383972435f*float(std::round(yaw*w*w/.22));
    }
public:
    // Only the display thread records the three headings.
    float wanted{},drawn{},shown{};
    unsigned gate{};
    void start(bool requested,bool original) {
        std::lock_guard guard(lock_);
        ready_=false;original_=original;
        first_=post_=0;curve_={};
        wanted=drawn=shown=0;gate=0;
        run_=requested;
    }
    void startClock() {
        if(!run_)return;
        std::lock_guard guard(lock_);
        if(!first_)first_=CameraTrack::now();
    }
    TrackedView sample(TrackedView v) {
        if(!run_ || !v.valid || !v.hasFeet || !std::isfinite(v.desk))return v;
        std::lock_guard guard(lock_);
        if(!first_)return v;
        const double now=v.turn.sample;
        const double frame=now-v.turn.age;
        if(frame>post_+.1) {
            const double t=(frame-first_)*.001;
            if(!ready_){origin_=v.desk;ready_=true;}
            const float position[]{0,2,-14},avatar[]{0,0,0},forward[]{0,0,1};
            curve_.record(1,frame,position,std::remainder(origin_+angle(t),6.28318530718f),
                          0,0,avatar,v.sourceTick,forward,t>=9 && t<27);
            post_=frame;
        }
        const auto view=curve_.at(1,now);
        if(view.valid) {
            v.desk=view.desk;
            v.turn=original_?PanWindow{}:view.turn;
        }
        return v;
    }
    void record(float target,float nativeYaw,float displayedYaw,unsigned flags) noexcept {
        if(!run_)return;
        gate=flags;
        wanted=std::isfinite(target)?target:0.f;
        drawn=std::isfinite(nativeYaw)?nativeYaw:0.f;
        shown=std::isfinite(displayedYaw)?displayedYaw:0.f;
    }
};
inline DeskTrial deskTrial;
} // namespace vr::audit::motion
