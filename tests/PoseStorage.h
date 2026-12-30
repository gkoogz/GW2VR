#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace vr::pose {
// A free packet owns no live pose. Only vector capacity survives. An
// outstanding frame (including a worker or either eye) is never a slot.
// Per animation capture, independent of the device and scene numbering.
class Storage {
    using Bytes=std::vector<uint8_t>;
    struct Entry {
        Bytes data,vertices;
        size_t capacity() const noexcept {return data.capacity()+vertices.capacity();}
        void exchange(Bytes& d,Bytes& v) noexcept {data.swap(d);vertices.swap(v);}
    };
    std::array<Entry,8> free_;
    size_t held_{};
    std::mutex mutex_;
public:
    static constexpr size_t limit=32u*1024*1024;
    // Never wait behind the thread retiring a packet. A miss simply
    // leaves empty vectors for the ordinary reserve below.
    bool take(size_t cb,size_t vb,Bytes& data,Bytes& vertices) {
        if(data.capacity() || vertices.capacity() || !(cb||vb))return false;
        std::unique_lock lock(mutex_,std::try_to_lock);
        if(!lock)return false;
        Entry* best=nullptr;
        for(auto& e:free_) {
            if(e.data.capacity()<cb || e.vertices.capacity()<vb)continue;
            if(!best || e.capacity()<best->capacity())best=&e;
        }
        if(!best)return false;
        held_-=best->capacity();
        best->exchange(data,vertices);
        return true;
    }
    void give(Bytes& data,Bytes& vertices) noexcept {
        const auto bytes=data.capacity()+vertices.capacity();
        if(!bytes || bytes>limit)return;
        std::unique_lock lock(mutex_,std::try_to_lock);
        if(!lock)return;
        // If all slots are too small, allow a larger reusable packet to
        // displace the smallest. Release displaced storage outside the lock.
        auto& least=*std::min_element(free_.begin(),free_.end(),[](const Entry& a,const Entry& b) {
            return a.capacity()<b.capacity();
        });
        const size_t kept=held_-least.capacity();
        if(least.capacity()>=bytes || kept>limit-bytes)return;
        held_=kept+bytes;
        data.clear();vertices.clear();
        least.exchange(data,vertices);
    }
    size_t retained() {
        std::lock_guard lock(mutex_);
        return held_;
    }
};
} // namespace vr::pose
