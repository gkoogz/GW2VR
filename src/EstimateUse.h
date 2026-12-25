#pragma once
#include <atomic>
#include <cstdint>

namespace vr {
// How the half-size light estimates (half-estimates) are used in play, for the log.
// Counted for the left eye, so each number is a number of pairs. A scene has its
// estimates made in its first pair. They are made again within that scene when the
// head has turned or moved too far since.
struct EstimateUse {
    static constexpr unsigned turns=6; // under 1, 2, 3, 5, 8 degrees, more
    std::atomic<uint32_t> fresh{},again{},read{},turned[turns]{};
    void count(bool scene,bool made,float degrees) noexcept {
        constexpr auto o=std::memory_order_relaxed;
        if(scene) {fresh.fetch_add(1,o);return;}
        (made?again:read).fetch_add(1,o);
        constexpr float ends[turns-1]{1,2,3,5,8};
        unsigned i=0;
        while(i<turns-1 && degrees>=ends[i]) ++i;
        turned[i].fetch_add(1,o);
    }
};
inline EstimateUse estimateUse;
} // namespace vr
