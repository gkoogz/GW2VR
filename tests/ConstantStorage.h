#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstddef>
#include <utility>
#include <memory>
#include <mutex>
#include <vector>

// Return only the capacity of large vertex constant buffers. Snapshots
// and all vector consumers retain their ordinary ownership and type.
namespace vr::capture {
class ConstantStorage {
    using Bytes=std::vector<uint8_t>;
    static constexpr size_t quantum=1024,first=16,last=64;
    static constexpr size_t count=last-first+1;
    // Slot headers are allocated with the bank. Retiring a frame does
    // not grow containers or free any replaced block under the lock.
    static constexpr unsigned empty=~0u,slots=1024;
    struct Slot {Bytes bytes;unsigned next=empty;};
    std::array<Slot,slots> slots_;
    std::array<unsigned,count> head_;
    std::mutex lock_;
    unsigned free_{};
    size_t held_{};
    static constexpr size_t bucket(size_t n) noexcept {return (n+quantum-1)/quantum-first;}
    void retire(Bytes& bytes) noexcept {
        const auto cap=bytes.capacity();
        if(free_==empty || !eligible(cap) || cap%quantum || cap>limit-held_)return;
        const auto index=free_;
        auto& s=slots_[index];
        free_=s.next;
        auto& h=head_[bucket(cap)];
        bytes.clear();
        s.bytes.swap(bytes);
        s.next=h;h=index;held_+=cap;
    }
public:
    static constexpr size_t limit=16u*1024*1024;
    static constexpr bool eligible(size_t n) noexcept {return n>=first*quantum && n<=last*quantum;}
    ConstantStorage() {
        head_.fill(empty);
        for(unsigned i=0;i+1<slots;++i)slots_[i].next=i+1;
    }
    // A failed try-lock is a normal miss. Keep the original allocation
    // path for small buffers and readback failures. Reserve after unlock.
    bool prepare(Bytes& bytes,size_t n) {
        if(!eligible(n) || bytes.capacity() || !bytes.empty())return false;
        const auto b=bucket(n);
        {
            std::unique_lock guard(lock_,std::try_to_lock);
            if(guard && head_[b]!=empty) {
                auto& h=head_[b];
                const auto i=h;auto& s=slots_[i];
                h=s.next;
                bytes.swap(s.bytes);
                s.next=free_;free_=i;
                held_-=bytes.capacity();
                return true;
            }
        }
        bytes.reserve((b+first)*quantum);
        return false;
    }
    // The single releasing owner can retire everything in a batch at
    // once, on any thread. Bytes already moved to another owner are absent.
    template<class Rows> void put(Rows& draws,Rows& surfaces) noexcept {
        std::unique_lock guard(lock_,std::try_to_lock);
        if(!guard)return;
        for(auto& r:draws)retire(r.cb);
        for(auto& r:surfaces)retire(r.cb);
    }
    size_t retained() {
        std::lock_guard guard(lock_);
        return held_;
    }
};

// Lifetime follows shared_ptr's original deleter, even when a consumer
// sees a shared_ptr to the base batch. No global state or add-on shutdown hook.
template<class Batch> struct ReturningBatch final:Batch {
    std::shared_ptr<ConstantStorage> bank;
    explicit ReturningBatch(std::shared_ptr<ConstantStorage> storage):bank(std::move(storage)) {}
    ReturningBatch(const ReturningBatch&)=delete;
    ReturningBatch& operator=(const ReturningBatch&)=delete;
    ~ReturningBatch(){if(bank)bank->put(this->draws,this->surfaces);}
};
} // namespace vr::capture
