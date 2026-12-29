#pragma once
#include <cstdint>

namespace vr {
// A scene uploads one index stream even when GW2 places that mesh hundreds
// of times. Charge the extra invocations separately. WARP calibration
// produces a vertex per corner and retains its original, smaller envelope.
struct GeometryBudget {
    static constexpr uint32_t streamLimit=10'500'000,repeatLimit=21'000'000;
    bool separated{};
    uint32_t streams{},repeats{};
    constexpr uint32_t invoked() const noexcept {return streams+repeats;}
    constexpr bool fits(uint64_t once,uint64_t all) const noexcept {
        if(all<6 || once<3 || once>1'200'000 || all<once || streams>streamLimit || repeats>repeatLimit) return false;
        if(!separated) return all<=1'200'000 && invoked()<=streamLimit && all<=streamLimit-invoked();
        return all<=2'400'000 && once<=streamLimit-streams &&
               all-once<=repeatLimit-repeats;
    }
    constexpr void add(uint64_t once,uint64_t all) noexcept {
        streams+=uint32_t(once);
        repeats+=uint32_t(all-once);
    }
    constexpr bool overlayFits(uint64_t all) const noexcept {
        return all<=9'000'000 && (separated?streams:invoked())<=9'000'000-all;
    }
};
} // namespace vr
