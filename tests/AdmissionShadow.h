#pragma once
// Diagnostic observer. Only a motion-host caller may use these values.
// No pacing input, worker permission, slot mutation or deferred action.
#include <atomic>
#include <cstdint>

namespace vr::audit {
struct AdmissionSample {
    uint64_t atUs{};
    unsigned run{},adopted{},captured{},imported{},consumed{},flags{};
    enum : unsigned {
        Observed=1, Ordinary=2, Due=4, Waiting=8, Overlap=16, Skipped=32,
        Requested=64, Raced=128, OccupiedLane=256, ShadowWork=512, EffectWork=1024
    };
};

class AdmissionShadow {
    // One observing world writer. A retired run can never publish over a new one.
    std::atomic<uint64_t> adopted_{};
    static constexpr uint64_t tag(unsigned run) noexcept {return uint64_t(run)<<32;}
public:
    void arm(unsigned run) noexcept {adopted_.store(tag(run),std::memory_order_release);}
    bool close(unsigned run) noexcept {
        const auto old=adopted_.exchange(0,std::memory_order_acq_rel);
        return run && (old>>32)==run;
    }
    uint64_t read() const noexcept {return adopted_.load(std::memory_order_acquire);}
    void adopt(unsigned run,unsigned scene) noexcept {
        auto old=read();
        if(run && scene && (old>>32)==run)
            adopted_.compare_exchange_strong(old,tag(run)|scene,std::memory_order_release,
                                              std::memory_order_relaxed);
    }
    AdmissionSample sample(unsigned run,uint64_t before,double atMs,unsigned captured,
                           unsigned imported,unsigned consumed,unsigned flags) const noexcept {
        if(!run || (before>>32)!=run || !(atMs>0. && atMs<1e14))return {};
        if(before!=read())flags|=AdmissionSample::Raced;
        return {uint64_t(atMs*1000.+.5),run,unsigned(before),captured,imported,consumed,
                flags|AdmissionSample::Observed};
    }
};
} // namespace vr::audit
