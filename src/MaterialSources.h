#pragma once

#include <array>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace vr {
// Registration precedes the first draw, sometimes by a map load. Store
// only weak references to programs the existing registry already owns.
// The game thread does no reflection, compilation or device work here.
class MaterialSources {
    friend class MaterialPrimer;
    using Code=std::vector<uint8_t>;
public:
    static constexpr size_t limit=4096;
    bool offer(const std::shared_ptr<const Code>& code) noexcept {
        if(!code || code->empty() || code->size()>256*1024) return false;
        try {
            {
                std::lock_guard lock(mutex_);
                if(used_==entries_.size()) return false;
                entries_[used_++]=code;
            }
            changed_.notify_all();
            return true;
        } catch(...) {return false;}
    }
private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::array<std::weak_ptr<const Code>,limit> entries_{};
    size_t used_{};
};
} // namespace vr
