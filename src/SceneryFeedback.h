#pragma once
#include <cstdint>

namespace vr {
// Describe the last complete measurement, not what a switch requested.
// This runs on the game thread with the counters already collected there.
struct SceneryFeedback {
    enum class Light { Fresh, Checking, Reused };
    struct Report {
        bool ready{},delayed{};
        Light light{};
    };
    void select(unsigned pace,unsigned lighting) noexcept {
        if(pace!=pace_ || lighting!=lighting_) {
            *this={};
            pace_=pace;lighting_=lighting;
        }
    }
    void sample(uint64_t now,unsigned observed,unsigned deferred,unsigned attempts,int coverage) noexcept {
        // A window spanning a switch, pause or device change can contain
        // work from both policies. Wait until a whole window has passed.
        const bool whole=last_ && now>last_ && now-last_<=maxAge;
        last_=now;
        report_={whole && (!pace_ || observed>0),pace_ && deferred>0,
                 !lighting_ || !attempts ? Light::Fresh : coverage>0 ? Light::Reused :
                 coverage<0 ? Light::Checking : Light::Fresh};
    }
    Report recent(uint64_t now) const noexcept {
        return last_ && now>=last_ && now-last_<=maxAge ? report_:Report{};
    }
private:
    static constexpr uint64_t maxAge=8000;
    uint64_t last_{};
    unsigned pace_{},lighting_{};
    Report report_{};
};
}
