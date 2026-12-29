#pragma once
// Compare the actual bytes that reach the D3D11.1 constant-buffer upload.
// Same-offset reuse is an optimistic upper bound even when pages shrink or
// grow. Include fresh pages, padding and the per-group packet overhead.
// Keep two CPU predecessors only during an explicitly requested motion take.
// No contents, row hashes, draw IDs, resource handles or paths go to disk.
#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace vr::audit {
struct RowChanges {
    size_t rows{},dirty{},spans{},wholeGroups{};
    bool identical{};
    size_t packet() const {return dirty*16+((rows+31)/32)*8;}
};
inline RowChanges changedRows(const std::vector<uint8_t>& last,const std::vector<uint8_t>& next) noexcept {
    RowChanges m{};
    m.rows=next.size()/16;
    const auto shared=std::min(last.size(),next.size())/16;
    bool previous=false;
    for(size_t i=0;i<m.rows;i+=32) {
        const size_t end=std::min(i+32,m.rows);
        if(end<=shared && !std::memcmp(last.data()+16*i,next.data()+16*i,(end-i)*16)) {
            ++m.wholeGroups;
            previous=false;
            continue;
        }
        for(size_t j=i;j<end;++j) {
            const bool change=j>=shared || std::memcmp(last.data()+16*j,next.data()+16*j,16)!=0;
            m.dirty+=change;
            m.spans+=change && !previous;
            previous=change;
        }
    }
    m.identical=!m.dirty && last.size()==next.size();
    return m;
}

class PageTraffic {
    using Counter=std::atomic<unsigned long long>;
    struct Channel {
        Counter pages{},equal{},bytes{},dirty{},spans{},groups{},tenth{},quarter{},packet{},us{},skipped{};
        std::vector<uint8_t> last;
    };
    Channel log_[2];
    std::mutex lock_;
    std::atomic<bool> active_{};
public:
    static constexpr size_t cap=8*1024*1024;
    void arm(bool use) {
        std::lock_guard<std::mutex> guard(lock_);
        active_.store(false,std::memory_order_relaxed);
        for(auto& c:log_) {
            std::vector<uint8_t>().swap(c.last);
            c.pages=c.equal=c.bytes=c.dirty=c.spans=c.groups=c.tenth=c.quarter=c.packet=c.us=c.skipped=0;
        }
        active_.store(use,std::memory_order_release);
    }
    void observe(bool surfaces,const std::vector<uint8_t>& data) noexcept {
        if(!active_.load(std::memory_order_acquire))return;
        auto& c=log_[unsigned(surfaces)];
        const auto mark=std::chrono::steady_clock::now();
        std::unique_lock<std::mutex> guard(lock_,std::try_to_lock);
        if(!guard) {++c.skipped;return;}
        if(!active_.load(std::memory_order_relaxed))return;
        if(data.empty() || data.size()>cap || (data.size()&15)) {
            c.last.clear();
            ++c.skipped;
            return;
        }
        const auto m=changedRows(c.last,data);
        try {
            if(data.size()>c.last.capacity()) {
                std::vector<uint8_t> copy=data;
                copy.swap(c.last);
            } else c.last.assign(data.begin(),data.end());
        } catch(...) {c.last.clear();++c.skipped;return;}
        ++c.pages;
        c.equal+=m.identical;
        c.bytes+=data.size();
        c.dirty+=m.dirty*16;
        c.spans+=m.spans;
        c.groups+=m.wholeGroups;
        c.tenth+=m.dirty*10<=m.rows;
        c.quarter+=m.dirty*4<=m.rows;
        c.packet+=m.identical?0:std::min(data.size(),m.packet());
        c.us+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-mark).count();
    }
    void header(FILE* f) const {
        for(const auto* tag:{"cb","surfaceCB"})
            for(const auto* item:{"Pages","Equal","Bytes","Dirty","Spans","Unchanged","Ten","Quarter","Packet","Us","Skipped"})
                std::fprintf(f," %s%s",tag,item);
    }
    void record(FILE* f) const {
        for(const auto& c:log_)
            for(const Counter* v:{&c.pages,&c.equal,&c.bytes,&c.dirty,&c.spans,&c.groups,&c.tenth,
                                  &c.quarter,&c.packet,&c.us,&c.skipped})
                std::fprintf(f," %llu",v->load(std::memory_order_relaxed));
    }
};
inline PageTraffic pageTraffic;
} // namespace vr::audit
