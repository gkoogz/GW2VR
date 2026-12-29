#pragma once
#ifdef GW2VR_TEST_PIXEL_DELTA
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace vr {
// Counts are cumulative across takes. savedBytes is avoided CPU
// copying from mapped pages. Every binding still gets a fresh GPU readback.
struct PixelDelta {
    std::atomic<bool> enabled{};
    using Count=std::atomic<unsigned long long>;
    Count offered{},repeated{},savedBytes{},skipped{},packedHits{};
    void reset() noexcept {
        offered=0;repeated=0;savedBytes=0;skipped=0;packedHits=0;
    }
};
inline PixelDelta pixelDelta;

// Publish once per map poll, including a partial poll on a busy page.
struct PixelCounts {
    size_t offered{},repeated{},savedBytes{},skipped{};
    ~PixelCounts() {
        if(!offered) return;
        pixelDelta.offered.fetch_add(offered,std::memory_order_relaxed);
        pixelDelta.repeated.fetch_add(repeated,std::memory_order_relaxed);
        pixelDelta.savedBytes.fetch_add(savedBytes,std::memory_order_relaxed);
        pixelDelta.skipped.fetch_add(skipped,std::memory_order_relaxed);
    }
};
struct PixelBlock {
    const uint64_t key;
    const std::vector<uint8_t> bytes;
    PixelBlock(uint64_t k,const uint8_t* data,size_t size):key(k),bytes(data,data+size) {}
};
using PixelRef=std::shared_ptr<const PixelBlock>;

// One producer-owned table per capture lane. A packet keeps its own
// immutable references, never a pointer into staging or into this table.
class PixelTable {
    struct Entry {PixelRef block;unsigned last{};};
    static constexpr size_t buckets=2048;
    using Table=std::array<std::array<Entry,2>,buckets>;
    std::unique_ptr<Table> table_;
    size_t bytes_{};
    unsigned sequence_{};
public:
    static constexpr size_t limit=4u<<20;
    void clear() noexcept {
        table_.reset();bytes_=0;sequence_=0;
    }
    bool begin(unsigned sequence) noexcept {
        if(!sequence || !pixelDelta.enabled.load(std::memory_order_relaxed)) {
            if(table_) clear();
            return false;
        }
        if(sequence==sequence_) return bool(table_); // resume a partial poll
        if(sequence<sequence_ || sequence-sequence_>2) clear();
        // Adjacent captures alternate lanes. Keep at most this and the
        // previous use of this lane, even if the other lane was idle.
        if(table_) {
            for(auto& bucket:*table_) for(auto& e:bucket) if(e.block && e.last!=sequence_) {
                bytes_-=e.block->bytes.size();
                e.block.reset();
            }
        } else table_.reset(new(std::nothrow) Table{});
        sequence_=sequence;
        return bool(table_);
    }
    template<class Hash>
    PixelRef intern(const uint8_t* data,size_t size,Hash hash,PixelCounts& counts) noexcept {
        ++counts.offered;
        if(!table_ || !data || !size || size>65536 || (size&15)) {++counts.skipped;return {};}
        const auto key=hash(data,size);
        auto& bucket=(*table_)[(key^(key>>32)^(key>>16))&(buckets-1)];
        Entry* empty=nullptr;
        for(auto& e:bucket) {
            if(!e.block) {empty=&e;continue;}
            const auto& b=*e.block;
            if(b.key!=key || b.bytes.size()!=size || std::memcmp(b.bytes.data(),data,size)) continue;
            e.last=sequence_;
            ++counts.repeated;
            counts.savedBytes+=size;
            return e.block;
        }
        if(empty && size<=limit-bytes_) try {
            empty->block=std::make_shared<const PixelBlock>(key,data,size);
            empty->last=sequence_;
            bytes_+=size;
            return empty->block;
        } catch(const std::bad_alloc&) {} // fall back to the owned draw bytes
        ++counts.skipped;
        return {};
    }
};
} // namespace vr
#endif
