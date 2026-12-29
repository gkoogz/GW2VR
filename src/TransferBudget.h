#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace vr {
// Spare space for *empty* private texture storage on the receiving device.
// Each of the two transfer lanes may retain an extra 128 MiB of payload.
// No reservation, change in mip selection, or extension of scene lifetime.
struct TransferBudget {
    static constexpr unsigned ordinary=160, expanded=288;
    static inline std::atomic<bool> extra{false};
    static constexpr bool allow(bool active,int64_t budget,int64_t used,
                                int64_t limit,int64_t committed,int64_t available) noexcept {
        if(used<0 || budget<used || committed<0 || limit<committed || available<0)return false;
        // Leave room for growth of both active scenery packets as well as
        // driver overhead. Hysteresis exceeds the extra two pools together.
        return std::min({budget-used,limit-committed,available}) >= (active?4096:5120);
    }
};
} // namespace vr
