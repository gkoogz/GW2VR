#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr::scenery {
// One result from the stereo clock already measuring the two eyes. Never
// block or submit a second render to make a comparison. A late result
// bears the serial of the *trial* it came from, not the current setting.
struct LightTiming {
    uint64_t trial{};
    float ms{};
};

// Compare the same part of a frame: only pairs AFTER the first one of
// each scene. A first pair also computes new estimates and would make
// an artificially expensive baseline. Trial boundaries are new scenes,
// never the middle of an animation or the gap between eyes.
class SceneryPacing {
public:
    struct Frame {
        uint64_t clock{},sequence{},capture{},generation{};
        unsigned map{},width{},height{};
    };
    enum class Phase { Measure, Reuse, Wait };
    struct Choice {bool reuse{};uint64_t trial{};};
private:
    struct Window {
        std::array<float,11> cost{};
        unsigned count{};
        void add(float ms) noexcept {
            if(count<cost.size() && ms>0 && std::isfinite(ms)) cost[count++]=ms;
        }
        float median() const noexcept {
            if(!count) return 0;
            auto sorted=cost;
            std::sort(sorted.begin(),sorted.begin()+count);
            return sorted[count/2];
        }
    } recent_;
    Frame last_{};
    uint64_t serial_{},since_{},windowStart_{},retry_{};
    Phase phase_=Phase::Measure;
    unsigned seen_{},repeats_{},slow_{},backoff_{};
    float reference_{};

    void set(Phase phase,uint64_t now) noexcept {
        if(++serial_==0) ++serial_;
        phase_=phase;
        since_=windowStart_=now;
        recent_={};
        seen_=repeats_=slow_=0;
        if(phase==Phase::Measure) reference_=0;
        if(phase==Phase::Wait) {
            // Avoid repeatedly probing a scene with no spare pairs or
            // with too little usable light, but notice a changed view.
            retry_=now+(1500ull<<std::min(backoff_,3u));
            backoff_=std::min(3u,backoff_+1);
        }
    }
public:
    Phase phase() const noexcept {return phase_;}
    void reset() noexcept {last_={};backoff_=0;phase_=Phase::Measure;}
    Choice begin(const Frame& f,LightTiming sample) noexcept {
        const auto& p=last_;
        const bool restart=!p.clock || p.generation!=f.generation || p.map!=f.map || p.width!=f.width ||
            p.height!=f.height || p.clock>f.clock || f.clock-p.clock>750 ||
            p.sequence>f.sequence || p.capture>f.capture;
        const bool repeat=!restart && p.sequence==f.sequence && p.capture==f.capture;
        if(restart) {
            backoff_=0;
            set(Phase::Measure,f.clock);
        } else if(sample.trial && sample.trial==serial_) recent_.add(sample.ms);
        last_=f;
        if(phase_==Phase::Wait) {
            if(!repeat && f.clock>=retry_) set(Phase::Measure,f.clock);
            return {};
        }
        ++seen_;
        if(repeat) ++repeats_;
        if(!repeat) {
            // Recording an anchor for every pair costs time and RAM
            // with no possibility of a hit. Re-evaluate periodically.
            if(seen_>=24 && repeats_*4<seen_) {
                set(Phase::Wait,f.clock);
                return {};
            }
            // The GPU timer can disappear after a successful trial. In
            // either phase stop spending time on unmeasurable work. Never
            // change the policy until both eyes of the old scene are done.
            const bool timedOut=f.clock-windowStart_>=1800;
            if(timedOut && recent_.count<5) {set(Phase::Wait,f.clock);return {};}
            const bool ready=recent_.count>=9 || timedOut;
            if(phase_==Phase::Measure && ready && repeats_>=5) {
                reference_=recent_.median();
                set(Phase::Reuse,f.clock);
            } else if(phase_==Phase::Reuse && f.clock-since_>=15000) {
                // Lighting costs vary even on one map. Refresh the
                // baseline after a long uninterrupted run.
                set(Phase::Measure,f.clock);
            } else if(phase_==Phase::Reuse && ready) {
                // Allow for the extra copy when a new scene arrives.
                // Demand more saving when there are fewer pairs to
                // share its cost. A single slow block never switches.
                const float fraction=float(repeats_)/std::max(1u,seen_);
                const float margin=std::clamp(.045f*(1-fraction)/std::max(.25f,fraction),.025f,.14f);
                if(reference_>0 && recent_.median()>=reference_*(1-margin)) ++slow_;
                else {slow_=0;backoff_=0;}
                if(slow_>=2) {
                    set(Phase::Wait,f.clock);
                    return {};
                }
                recent_={};windowStart_=f.clock;
            }
            if(seen_>=96) {seen_=0;repeats_=0;}
        }
        return {phase_==Phase::Reuse,repeat?serial_:0};
    }
};
} // namespace vr::scenery
