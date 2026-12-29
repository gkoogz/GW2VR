#pragma once
#ifdef GW2VR_TEST_MAT_CACHE
#include <atomic>
#include <chrono>
#include <cstdio>
#include <initializer_list>
#include <memory>

namespace vr {
struct Material;

// Render-thread trials, cumulative counters read by the timing worker.
// A verification draw always uses the ordinary result, including on error.
struct MatCache {
    using Count=std::atomic<unsigned long long>;
    struct Arm {Count draws{},good{},ns{};};
    Arm control,pilot;
    Count probes{},light13{},light14{},atlas{},checked{},wrong{};
    std::atomic<unsigned> mode{};
    void arm(bool enabled,bool split=false,bool verify=false) noexcept {
        mode.store(enabled || split || verify ? 1u+2u*split+4u*verify : 0u,std::memory_order_relaxed);
    }
    void header(FILE* f) const {
        std::fputs(" mcControlN mcControlGood mcControlNs mcPilotN mcPilotGood mcPilotNs"
                   " mcProbes mcLight13 mcLight14 mcAtlas mcChecked mcWrong",f);
    }
    void record(FILE* f) const {
        for(const Count* x:{&control.draws,&control.good,&control.ns,&pilot.draws,&pilot.good,&pilot.ns,
                            &probes,&light13,&light14,&atlas,&checked,&wrong})
            std::fprintf(f," %llu",x->load(std::memory_order_relaxed));
    }
};
inline MatCache matCache;

class MatRun {
    using Clock=std::chrono::steady_clock;
    MatRun*& current_;
    MatRun* previous_;
    const std::shared_ptr<Material>& result_;
    MatCache::Arm* arm_{};
    Clock::time_point start_;
    static bool choose() noexcept {
        static thread_local unsigned x=0xc426713bu;
        x^=x<<13;x^=x>>17;x^=x<<5;
        return (x&1)!=0;
    }
public:
    bool verify{};
    unsigned probes{},hits[3]{},checked{},wrong{};
    // Include the polished attempt and its possible fallback in one arm.
    MatRun(MatRun*& current,bool eligible,const std::shared_ptr<Material>& result) noexcept
        : current_(current),previous_(current),result_(result) {
        current_=nullptr;
        const auto mode=eligible?matCache.mode.load(std::memory_order_relaxed):0u;
        if(!mode)return;
        const bool trial=!(mode&2u) || choose();
        verify=(mode&4u)!=0;
        if(trial)current_=this;
        arm_=trial?&matCache.pilot:&matCache.control;
        start_=Clock::now();
    }
    MatRun(const MatRun&)=delete;
    MatRun& operator=(const MatRun&)=delete;
    ~MatRun() {
        current_=previous_;
        if(!arm_)return;
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start_).count();
        auto add=[](MatCache::Count& c,unsigned long long n) {
            if(n)c.fetch_add(n,std::memory_order_relaxed);
        };
        add(arm_->draws,1);add(arm_->good,bool(result_));add(arm_->ns,ns);
        add(matCache.probes,probes);
        add(matCache.light13,hits[0]);add(matCache.light14,hits[1]);add(matCache.atlas,hits[2]);
        add(matCache.checked,checked);add(matCache.wrong,wrong);
        if(wrong)matCache.arm(false);
    }
};
} // namespace vr
#endif
