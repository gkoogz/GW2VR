#pragma once
#ifndef GW2VR_TEST_COPY_TIME
#error "Motion host and the isolated copy test only"
#endif
#include <array>
#include <atomic>
#include <cstdio>
#include <mutex>

namespace vr::audit {
// GamePicture and the copies run on the same immediate context thread.
// The shadow-pass stamp can come after some copies, so clear the counters
// only at the end of a picture. No resource pointers or game data leave it.
struct CopyFrame {
    unsigned copies{},bytes{},vertices{},poses{},fallback{},duplicates{},pages{};
    unsigned known{},immutable{},immutableBytes{},aliases{},aliasBytes{};
    bool twice{};
};
inline thread_local CopyFrame copyFrame;
// For a census only. No address is ever dereferenced or compared across
// game submissions, and no source is kept alive by the census.
struct Bindings {
    std::array<const void*,8> seen{};
    unsigned count{};
    void note(const void* buffer,unsigned bytes,bool immutable) noexcept {
        ++copyFrame.known;
        if(immutable) {++copyFrame.immutable;copyFrame.immutableBytes+=bytes;}
        for(unsigned i=0;i<count;++i)if(buffer==seen[i]) {
            ++copyFrame.aliases;copyFrame.aliasBytes+=bytes;return;
        }
        if(count<seen.size())seen[count++]=buffer;
    }
};
inline thread_local Bindings copyBindings;

// Join the game's pictures and VR pairs on the same GPU timeline, after
// both queues have retired. Keep all I/O out of the draw and query paths.
class CopyTimeline {
    struct Row {
        unsigned stream{},serial{};
        double issued{},start{},end{},seen{};
        CopyFrame frame;
    };
    std::array<Row,8192> data_{};
    std::mutex lock_;
    unsigned count_{},dropped_{};
    FILE* file_{};
    std::atomic<unsigned> active_{};
    std::atomic<bool> twice_{};
public:
    static constexpr unsigned budget=2u<<20;
    unsigned active() const noexcept {return active_.load(std::memory_order_acquire);}
    bool twice() const noexcept {return active() && twice_.load(std::memory_order_relaxed);}
    bool begin(const char* name,unsigned run,bool duplicate) noexcept {
        const std::lock_guard guard(lock_);
        if(!run || file_ || !name || fopen_s(&file_,name,"wx") || !file_)return false;
        count_=dropped_=0;
        twice_=duplicate;
        active_.store(run,std::memory_order_release);
        return true;
    }
    void push(unsigned run,unsigned eyes,unsigned serial,double issued,double start,double end,
              double seen,const CopyFrame& frame) noexcept {
        if(!run || active()!=run)return;
        const std::lock_guard guard(lock_);
        if(active()!=run)return;
        if(count_==data_.size()) {++dropped_;return;}
        data_[count_++]={unsigned(eyes),serial,issued,start,end,seen,eyes?CopyFrame{}:frame};
    }
    void close() noexcept {
        active_=0;
        const std::lock_guard guard(lock_);
        if(!file_)return;
        std::fputs("eye id issued start end seen copies bytes vertices poses fallback duplicates pages twice "
                   "known immutable immutableBytes aliases aliasBytes\n",file_);
        for(unsigned i=0;i<count_;++i) {
            const auto& r=data_[i];
            const auto& f=r.frame;
            std::fprintf(file_,"%u %u %.6f %.6f %.6f %.6f %u %u %u %u %u %u %u %u %u %u %u %u %u\n",
                r.stream,r.serial,r.issued,r.start,r.end,r.seen,f.copies,f.bytes,f.vertices,
                f.poses,f.fallback,f.duplicates,f.pages,unsigned(f.twice),
                f.known,f.immutable,f.immutableBytes,f.aliases,f.aliasBytes);
        }
        std::fprintf(file_,"# dropped %u\n",dropped_);
        std::fclose(file_);file_=nullptr;
    }
};
inline CopyTimeline copyTimeline;
} // namespace vr::audit
