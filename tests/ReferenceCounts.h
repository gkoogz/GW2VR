#pragma once
#ifndef GW2VR_TEST_SCENE_JOB
#error "Only the guarded motion host can prepare a reference early"
#endif
#include <array>
#include <atomic>
#include <cstdio>

namespace vr::audit {
struct ReferenceCounts {
    using Value=unsigned long long;
    enum Field : unsigned {
        Ready, Eligible, Started, Issued, EarlyUs, Accepted, IssuedLeadUs,
        Reused, Invalid, Failed, Tested, Colors, Depths, Normals,
        BadColors, BadDepths, BadNormals, BadLabels, Errors, Count
    };
    std::array<std::atomic<Value>,Count> totals{};
    std::atomic<unsigned> mode{};
    void arm(unsigned choice) noexcept {
        for(auto& v:totals)v.store(0,std::memory_order_relaxed);
        mode=choice;
    }
    void add(Field k,Value n=1) noexcept {totals[k].fetch_add(n,std::memory_order_relaxed);}
    static void header(FILE* f) noexcept {
        std::fputs(" refMode refReady refEligible refStarted refIssued refEarlyUs refAccepted refLeadUs"
                   " refReused refInvalid refFailed refTested refColors refDepths refNormals"
                   " refBadColors refBadDepths refBadNormals refBadLabels refErrors",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %u",mode.load());
        for(auto& v:totals)std::fprintf(f," %llu",v.load(std::memory_order_relaxed));
    }
};
inline ReferenceCounts earlyReference;
} // namespace vr::audit
