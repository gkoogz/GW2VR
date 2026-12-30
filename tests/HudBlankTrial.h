#pragma once
#ifndef GW2VR_TEST_HUD_BLANK
#error "For the guarded timing host only"
#endif
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>

namespace vr::audit {
// A take owns numbers only. One game-thread writer publishes immutable
// prefixes. A late completion cannot write into a subsequent take.
struct HudProofRun {
    static constexpr unsigned limit=128;
    enum Field : unsigned {
        InkBad,CellBad,ProofBad,Scaled,Mask,Windows,Names,Resume,Compass,Letters,
        History,Active,InkSeen,CellsSeen,ProofSeen,InkNonzero,Witness,Skipped,
        Contradictions,WindowCells,NameCells,VeilCells,Fields
    };
    using Totals=std::array<uint64_t,Fields>;
    std::array<Totals,limit> prefix{};
    std::atomic<bool> collect{false},claimed{false};
    std::atomic<unsigned> issued{0},done{0},failed{0},width{0},height{0};
    enum Failure : unsigned {Setup=1,Full=2,Read=4,Empty=8,Incomplete=16,Invalid=32};
    void reject(unsigned code) noexcept { failed.fetch_or(code); }
    void complete(const Totals& sample) noexcept {
        const unsigned i=done.load();
        if(i>=limit || i>=issued.load()) {reject(Read);return;}
        auto& out=prefix[i];
        for(unsigned j=0;j<Fields;++j)out[j]=sample[j]+(i?prefix[i-1][j]:0);
        done.store(i+1,std::memory_order_release);
    }
    void record(FILE* f,double seconds,bool valid) noexcept {
        const bool window=seconds>=10. && seconds<24.;
        if(window && !valid)reject(Invalid);
        collect.store(window && valid && !failed.load());
        const auto n=done.load(std::memory_order_acquire);
        const auto count=issued.load();
        if(seconds>=24. && !count)reject(Empty);
        if(seconds>=28. && (count!=limit || n!=limit))reject(Incomplete);
        const Totals zero{};
        const auto& row=n?prefix[n-1]:zero;
        std::fprintf(f," 1 %u %u %u",count,n,failed.load());
        for(unsigned i=0;i<Fields;++i) {
            if(i==Scaled)std::fprintf(f," %u %u",width.load(),height.load());
            std::fprintf(f," %llu",static_cast<unsigned long long>(row[i]));
        }
    }
};

struct HudBlankTrial {
    std::atomic<bool> enabled{},proofing{};
    std::atomic<unsigned> applied{},fallback{};
    std::shared_ptr<HudProofRun> proof;
    std::shared_ptr<HudProofRun> current() const noexcept {
        if(!proofing.load())return {};
        return std::atomic_load(&proof);
    }
    void stop() noexcept {
        enabled=false;
        if(proofing.exchange(false)) {
            auto old=std::atomic_exchange(&proof,std::shared_ptr<HudProofRun>{});
            if(old)old->collect=false;
        }
    }
    bool arm(bool use,bool verify=false) noexcept {
        stop();
        applied=0;fallback=0;
        if(use && verify)return false;
        if(verify) {
            try {std::atomic_store(&proof,std::make_shared<HudProofRun>());}
            catch(...) {return false;}
            proofing=true;
        }
        enabled=use;
        return true;
    }
    void header(FILE* f) const noexcept {
        std::fputs(" hbEnable hbUsed hbFallback"
                   " hpEnable hpIssued hpDone hpFailed hpInkBad hpCellBad hpProofBad hpWidth hpHeight"
                   " hpScaled hpMask hpWindows hpNames hpResume hpCompass hpLetters hpHistory"
                   " hpActive hpInkSeen hpCellsSeen hpProofSeen hpInkNonzero hpWitness hpSkipped"
                   " hpContradictions hpWindowCells hpNameCells hpVeilCells",f);
    }
    void record(FILE* f,double seconds=-1.,bool valid=false) const noexcept {
        std::fprintf(f," %u %u %u",unsigned(enabled.load()),applied.load(),fallback.load());
        if(auto run=current())run->record(f,seconds,valid);
        else std::fputs(" 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",f);
    }
};
inline HudBlankTrial hudBlank;
} // namespace vr::audit
