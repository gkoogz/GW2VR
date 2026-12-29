#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "For the guarded motion recorder only"
#endif
#include <atomic>
#include <cstdio>

namespace vr::audit::motion {
// One decision per game PostRender, plus at most one depth-marker retry.
// Read cumulative counters only. The writer must never wait for the XR log.
struct IntakeAudit {
    using Count=std::atomic<unsigned long long>;
    std::atomic<bool> credit{}, retry{};
    Count posts{}, due{}, early{}, dual{}, limited{}, busy{}, other{}, released{},
          marker{}, candidate{}, late{}, extra{}, refused{};
    void arm(bool countEach,bool secondChance) noexcept {
        credit=countEach || secondChance;
        retry=secondChance;
    }
    static void header(FILE* f) noexcept {
        std::fputs(" inPosts inDue inPrimary inDual inSpaced inBusy inOther inRetired"
                   " inMarker inPossible inLate inExtra inRefused",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
                     posts.load(),due.load(),early.load(),dual.load(),limited.load(),busy.load(),
                     other.load(),released.load(),marker.load(),candidate.load(),late.load(),
                     extra.load(),refused.load());
    }
};
inline IntakeAudit intake;
} // namespace vr::audit::motion
