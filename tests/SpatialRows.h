#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <ostream>

namespace vr::ledger {
// Small SPSC channel. Only the private graphics thread writes rows, only
// the local journal thread consumes them. No textures leave the GPU.
enum class View : unsigned {
    Surface, Desktop, NativeLeft, NativeRight, FinalLeft, FinalRight, Composite,
    FieldLeft, FieldRight, PriorLeft, PriorRight, HiddenLeft, HiddenRight
};
struct SpatialRow {
    uint64_t stamp{};
    unsigned packet{},age{},yaw{},pitch{},distance{},stage{};
    std::array<uint32_t,16> bins{};
};
class SpatialRows {
    static constexpr unsigned capacity=256;
    std::array<SpatialRow,capacity> store_{};
    std::atomic<unsigned> head_{},tail_{},lost_{};
public:
    void drop() noexcept {lost_.fetch_add(1,std::memory_order_relaxed);}
    void publish(const SpatialRow& item) noexcept {
        const auto at=head_.load(std::memory_order_relaxed);
        if(at-tail_.load(std::memory_order_acquire)>=capacity) return drop();
        store_[at%capacity]=item;
        head_.store(at+1,std::memory_order_release);
    }
    unsigned write(std::ostream& out) {
        auto i=tail_.load(std::memory_order_relaxed);
        const auto end=head_.load(std::memory_order_acquire);
        const auto n=end-i;
        while(i!=end) {
            const auto& r=store_[i++%capacity];
            out<<"S\t"<<r.stamp<<'\t'<<r.packet<<'\t'<<r.age<<'\t'<<r.yaw<<'\t'<<r.pitch
               <<'\t'<<r.distance<<'\t'<<r.stage;
            for(auto count:r.bins) out<<'\t'<<count;
            out<<'\n';
        }
        tail_.store(i,std::memory_order_release);
        const auto lost=lost_.exchange(0);
        if(lost) out<<"X\t"<<lost<<'\n';
        return n+unsigned(lost!=0);
    }
};
} // namespace vr::ledger
