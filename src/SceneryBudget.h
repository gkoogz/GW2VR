#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace vr::scenery {
// A ceiling for the current packet plus eligible rolling history. It
// neither reserves the whole allowance nor changes the residency rules
// for actors, effects, stale views or the manually captured panorama.
struct SceneryBudget {
    static constexpr unsigned base=512,medium=768,high=1024;
    static constexpr size_t unit=1024u*1024u;
    static constexpr unsigned valid(unsigned value) noexcept {
        return value==medium || value==high ? value : base;
    }
    static constexpr size_t bytes(unsigned value) noexcept {
        return unit*valid(value);
    }
    static constexpr bool fits(size_t occupied,size_t added,unsigned limit) noexcept {
        const auto cap=bytes(limit);
        return occupied<=cap && added<=cap-occupied;
    }

    // The OS reports a changing budget for this process. Do not rely on
    // the adapter model or installed VRAM. The active and incoming packets
    // can overlap. Allow for two copies of the extra space, plus 2 GiB
    // free for the game, the runtime and other work. Require another 512
    // MiB before increasing again to avoid alternating near a boundary.
    static constexpr unsigned supply(unsigned previous,int64_t budget,int64_t used,
                                     int64_t commitLimit,int64_t committed,int64_t available) noexcept {
        if(used<0 || budget<used || committed<0 || commitLimit<committed || available<0) return base;
        const int64_t freeMiB=std::min({budget-used,commitLimit-committed,available});
        for(unsigned tier:{high,medium}) {
            const int64_t required=2048+2*(tier-base)+(valid(previous)<tier?512:0);
            if(freeMiB>=required) return tier;
        }
        return base;
    }
    static constexpr unsigned effective(unsigned requested,unsigned available) noexcept {
        return std::min(valid(requested),valid(available));
    }
};

// Count candidates once, even when multiple limits bind. A memory-only
// refusal is one where both a slot and enough draw records were free.
struct HistoryPressure {
    unsigned scenes{},low{},high{},peak{},extended{},memory{},slots{},records{};
    void begin(unsigned cap) noexcept {
        *this={};
        scenes=1;
        low=high=SceneryBudget::valid(cap);
    }
    bool admit(size_t occupied,size_t incoming,bool full,bool crowded) noexcept {
        if(full) ++slots;
        else if(crowded) ++records;
        else if(!SceneryBudget::fits(occupied,incoming,high)) ++memory;
        else return true;
        return false;
    }
    void finish(size_t charged,size_t primary) noexcept {
        peak=unsigned(charged/SceneryBudget::unit);
        extended=charged>primary && charged>SceneryBudget::bytes(SceneryBudget::base);
    }
    void add(const HistoryPressure& sample) noexcept {
        if(!sample.scenes) return;
        low=scenes?std::min(low,sample.low):sample.low;
        high=std::max(high,sample.high);
        peak=std::max(peak,sample.peak);
        scenes+=sample.scenes;
        extended+=sample.extended;
        memory+=sample.memory;
        slots+=sample.slots;
        records+=sample.records;
    }
};
}
