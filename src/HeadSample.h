#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace vr {

// Predicted VIEW orientation relative to the current recentered heading,
// before game-camera alignment. OpenXR axes, radians, positive left/up.
// stamp is GetTickCount64 at acquisition. Check age at the consumer.
// epoch is stable through a continuous stretch of tracking. A new epoch
// means discard any pending motion or previous pose. A sequence identifies
// a fresh publication even if the millisecond timer did not advance.
// displayTimeNs is the OpenXR prediction clock. Use its deltas within
// one epoch for angular velocity, never as a Windows uptime timestamp.
struct HeadPoseSample {
    bool valid{};
    uint64_t stamp{}, epoch{}, sequence{};
    float yaw{}, pitch{};
    float orientation[4]{0.f, 0.f, 0.f, 1.f};  // x, y, z, w
    int64_t displayTimeNs{};
    // Bounded velocity of *predicted* VIEW samples, in radians per second.
    // Keep observing while a mouse owns the camera. Never synthesize poses.
    float yawRate{},pitchRate{};
    bool rateValid{};
};

class HeadSampleFeed {
    mutable std::mutex lock_;
    std::atomic<bool> enabled_{false};
    HeadPoseSample current_{};
    uint64_t ticket_{1}, sequence_{};

    void clear(bool changed) {
        const auto epoch=current_.epoch + (changed || current_.valid ? 1 : 0);
        current_={};
        current_.epoch=epoch;
        ++ticket_;
    }

public:
    bool enabled() const { return enabled_.load(std::memory_order_acquire); }
    void enable(bool on) {
        std::lock_guard guard(lock_);
        if (enabled()==on) return;
        clear(true);
        enabled_.store(on,std::memory_order_release);
    }
    void invalidate() {
        if (!enabled()) return;
        std::lock_guard guard(lock_);
        clear(false);
    }
    HeadPoseSample read() const {
        std::lock_guard guard(lock_);
        return current_;
    }

    // The XR worker takes a ticket before checking the session flags.
    // Stop, recenter or a UI toggle cancels even an in-flight locate.
    // No OpenXR or rendering calls are made under this mutex.
    uint64_t ticket() const {
        if (!enabled()) return 0;
        std::lock_guard guard(lock_);
        return enabled() ? ticket_ : 0;
    }
    void publish(uint64_t token, uint64_t stamp, float center,
                 float x, float y, float z, float w, int64_t displayTimeNs=0) {
        HeadPoseSample next;
        const float norm=x*x+y*y+z*z+w*w;
        if (std::isfinite(center) && std::isfinite(norm) && std::abs(norm-1.f)<.002f) {
            const float scale=1.f/std::sqrt(norm);
            const float s=std::sin(center*.5f)*scale, c=std::cos(center*.5f)*scale;
            auto& q=next.orientation;
            // Inverse anchor yaw times the LOCAL head quaternion. Retain
            // roll and pitch, matching Anchor::relative for the two eyes.
            q[0]=c*x-s*z;
            q[1]=c*y-s*w;
            q[2]=c*z+s*x;
            q[3]=c*w+s*y;
            const float left=2.f*(q[0]*q[2]+q[3]*q[1]);
            const float up=2.f*(q[3]*q[0]-q[1]*q[2]);
            const float forward=1.f-2.f*(q[0]*q[0]+q[1]*q[1]);
            const float horizontal=std::hypot(left,forward);
            // Straight up/down has no meaningful heading for steering.
            if (horizontal>1.e-4f) {
                next.yaw=std::atan2(left,forward);
                next.pitch=std::atan2(up,horizontal);
                next.stamp=stamp;
                next.displayTimeNs=displayTimeNs;
                next.valid=true;
            }
        }
        std::lock_guard guard(lock_);
        if (!token || token!=ticket_ || !enabled()) return;
        if (!next.valid) { clear(false); return; }
        if(current_.valid && current_.displayTimeNs>0 && next.displayTimeNs>current_.displayTimeNs &&
           stamp>=current_.stamp && stamp-current_.stamp<60) {
            const auto dt=float(double(next.displayTimeNs-current_.displayTimeNs)*1.e-9);
            if(dt>=.003f && dt<=.045f && std::abs(next.pitch)<1.35f && std::abs(current_.pitch)<1.35f) {
                const auto yaw=std::remainder(next.yaw-current_.yaw,6.28318530718f)/dt;
                const auto pitch=(next.pitch-current_.pitch)/dt;
                if(std::abs(yaw)<=10.f && std::abs(pitch)<=8.f) {
                    // A stop or reversal retires the previous lead quickly.
                    auto filter=[&](float v,float old) {
                        if(!current_.rateValid) return v;
                        const float lag=old*v<=0 || std::abs(v)<.5f*std::abs(old) ? .008f : .022f;
                        return (old*lag+v*dt)/(lag+dt);
                    };
                    next.yawRate=filter(yaw,current_.yawRate);
                    next.pitchRate=filter(pitch,current_.pitchRate);
                    next.rateValid=true;
                }
            }
        }
        next.epoch=current_.epoch;
        next.sequence=++sequence_;
        current_=next;
    }
};

// One feed shared by translation units in this addon or test executable.
// No exported symbols, device handles or OpenXR pointers cross modules.
inline HeadSampleFeed headSample;
} // namespace vr
