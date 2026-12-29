#pragma once
#ifndef GW2VR_TEST_HUD_BLANK
#error "For the guarded timing host only"
#endif
#include <atomic>
#include <cstdio>

namespace vr::audit {
struct HudBlankTrial {
    std::atomic<bool> enabled{};
    std::atomic<unsigned> applied{},fallback{};
    void arm(bool use) noexcept {
        enabled=false;
        applied=0;fallback=0;
        enabled=use;
    }
    void header(FILE* f) const noexcept {std::fputs(" hbEnable hbUsed hbFallback",f);}
    void record(FILE* f) const noexcept {
        std::fprintf(f," %u %u %u",unsigned(enabled.load()),applied.load(),fallback.load());
    }
};
inline HudBlankTrial hudBlank;
} // namespace vr::audit
