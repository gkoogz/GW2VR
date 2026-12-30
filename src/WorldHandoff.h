#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>

namespace vr {
// The display owns the cadence history. The world worker reads only
// the generation that may batch optional Flush calls. Never change
// command order, publication fences or the headset's own submissions.
class WorldHandoff {
    std::atomic<uint64_t> permit_{};
    uint64_t epoch_{};
    double sent_{}, prediction_{};
    float period_{};
    unsigned good_{};
    unsigned cooldown_{};

    void publish(uint64_t generation) noexcept {
        if(permit_.load(std::memory_order_relaxed)!=generation)
            permit_.store(generation,std::memory_order_relaxed);
    }
public:
    static constexpr unsigned warmup=32;
    static constexpr bool known(unsigned part) noexcept {
        return (part>=1 && part<=21) || part==23;
    }
    static constexpr bool boundary(unsigned part) noexcept {
        // Neutral replay, opaque surfaces, lighting, end of eye.
        return !known(part) || part==2 || part==9 || part==13 || part==21;
    }
    // The thread polls just before xrWaitFrame. Its last submission is
    // normally still running. A second outstanding use of a display image
    // means that even the refresh before it has not finished. Make room
    // immediately without waiting for a slow EndFrame to confirm trouble.
    void outstanding(uint64_t frames,bool missing) noexcept {
        if(!missing && frames<2)return;
        publish(0);
        cooldown_=4;
    }

    // One writer, after xrEndFrame. The host and XR clocks are different.
    // Compare deltas only within a clock. A stall in either returns the
    // device to the ordinary schedule until sustained recovery.
    void observe(uint64_t generation,double now,double predicted,float ms,bool live) noexcept {
        const bool valid=live && generation && now>0 && predicted>0 &&
            std::isfinite(now) && std::isfinite(predicted) && ms>=10 && ms<=17;
        const bool paced=valid && epoch_==generation && std::abs(ms-period_)<.05f*ms &&
            now>sent_ && now-sent_<=1.30*ms &&
            predicted>prediction_ && predicted-prediction_<=1.20*ms;
        if(!paced)good_=0;
        else if(good_<warmup)++good_;
        epoch_=valid?generation:0;
        sent_=now;prediction_=predicted;period_=ms;
        publish(!cooldown_ && good_==warmup?epoch_:0);
        if(cooldown_ && paced)--cooldown_;
    }
    bool allowed(uint64_t generation) const noexcept {
        return generation && permit_.load(std::memory_order_relaxed)==generation;
    }

    // Keep very large targets on fine boundaries until their longest
    // command groups have also been measured. Never resize a target.
    static bool fits(unsigned w,unsigned h) noexcept {
        return w && h && w<=2048 && h<=2048;
    }
    class Pair {
        const WorldHandoff* display_{};
        const std::atomic<unsigned>* ease_{};
        uint64_t active_{};
    public:
        void begin(const WorldHandoff& display,const std::atomic<unsigned>& ease,
                   uint64_t generation,bool ready) noexcept {
            display_=&display;ease_=&ease;
            active_=ready?generation:0;
            active();
        }
        bool active() noexcept {
            if(active_ && (ease_->load(std::memory_order_relaxed) || !display_->allowed(active_)))
                active_=0;
            return active_!=0;
        }
        bool handoff(unsigned part) noexcept {return !active() || boundary(part);}
    };
};
} // namespace vr
