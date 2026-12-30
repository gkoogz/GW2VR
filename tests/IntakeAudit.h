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
    std::atomic<unsigned> offerMs{};
    Count offers{},woken{},micros{},over{};
    Count quiet{},quietLate{};
    std::atomic<unsigned> settleMs{250};
    std::atomic<double> quietMs{};
    void deferred(double at,bool markerPhase) noexcept {
        // A post and the next depth marker can both decline the same
        // frame. Keep decisions separate and on the receipt clock.
        (markerPhase?quietLate:quiet).fetch_add(1,std::memory_order_relaxed);
        quietMs.store(at,std::memory_order_relaxed);
    }
    Count posts{}, due{}, early{}, dual{}, limited{}, busy{}, other{}, released{},
          marker{}, candidate{}, late{}, extra{}, refused{};
    void arm(bool countEach,bool secondChance,unsigned hold=0) noexcept {
        credit=countEach;
        retry=secondChance;
        offerMs=hold;
    }
    static void header(FILE* f) noexcept {
        std::fputs(" inPosts inDue inPrimary inDual inSpaced inBusy inOther inRetired"
                   " inMarker inPossible inLate inExtra inRefused inOffers inWoken inOfferUs inOver"
                   " inQuiet inQuietLate inQuietMs inSettleMs",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
                     posts.load(),due.load(),early.load(),dual.load(),limited.load(),busy.load(),
                     other.load(),released.load(),marker.load(),candidate.load(),late.load(),
                     extra.load(),refused.load());
        std::fprintf(f," %llu %llu %llu %llu",offers.load(),woken.load(),micros.load(),over.load());
        std::fprintf(f," %llu %llu %.4f %u",quiet.load(),quietLate.load(),quietMs.load(),settleMs.load());
    }
};
inline IntakeAudit intake;
} // namespace vr::audit::motion
