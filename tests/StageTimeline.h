#pragma once
#ifndef GW2VR_TEST_COPY_TIME
#error "For the guarded timing host only"
#endif
#include <array>
#include <atomic>
#include <cstdio>
#include <mutex>

namespace vr::audit {
// Current worker command path, sampled for both arms. Counts refer to
// submitted calls. Predication and occlusion may prevent pixel execution.
struct StageEye {
    enum Flag : unsigned {
        Lit=1, Carry=2, Opaque=4, Planes=8, Lamps=16, Halves=32,
        NewHalf=64, ReadHalf=128, Split=256, Surface=512, Reading=1024,
        Saving=2048, Memory=4096, Carried=8192, Pose=16384, Fx=32768,
        Refraction=65536, Late=131072, Predicate=262144, Shared=524288,
        NameCopy=1048576, MirrorView=2097152, BackgroundView=4194304,
        DepthView=8388608, Scatter=16777216, Recover=33554432
    };
    unsigned w{},h{},flags{},halfW{},halfH{},refMask{},refDraws{},lateMask{},lateDraws{};
    void note(Flag flag,bool value=true) noexcept {if(value)flags|=unsigned(flag);}
};
class StageTimeline {
    struct Row {unsigned id{};double at{};};
    struct Pair {
        unsigned number{},complete{},count{};
        std::array<StageEye,2> eyes{};
    };
    static constexpr unsigned rows=32768,pairs=1024;
    std::array<Row,rows> data_{};
    std::array<Pair,pairs> pairs_{};
    std::mutex lock_;
    unsigned count_{},pairCount_{},dropped_{};
    FILE* file_{};
    std::atomic<unsigned> run_{};
    std::atomic<bool> children_{};
public:
    static constexpr unsigned budget=1u<<20;
    enum Child : unsigned { Start=100, Half=101, Leading=102, Rest=103, Material=104 };
    unsigned active() const noexcept {return run_.load(std::memory_order_acquire);}
    bool children() const noexcept {return children_.load(std::memory_order_relaxed);}
    bool begin(const char* name,unsigned run,bool children) noexcept {
        close();
        const std::lock_guard guard(lock_);
        if(!run || !name || fopen_s(&file_,name,"wx") || !file_)return false;
        count_=pairCount_=dropped_=0;
        children_=children;
        run_.store(run,std::memory_order_release);
        return true;
    }
    template<class Fill> void add(unsigned run,unsigned pair,bool complete,
                                  const std::array<StageEye,2>& eyes,unsigned n,Fill fill) noexcept {
        if(!run || active()!=run)return;
        const std::lock_guard guard(lock_);
        if(active()!=run)return;
        if(!pair || pairCount_==pairs || !n || n>73 || n>rows-count_) {++dropped_;return;}
        pairs_[pairCount_++]={pair,unsigned(complete),n,eyes};
        for(unsigned i=0;i<n;++i) {auto& r=data_[count_++];fill(r.id,r.at);}
    }
    void close() noexcept {
        const unsigned run=run_.exchange(0);
        const bool children=children_.exchange(false);
        const std::lock_guard guard(lock_);
        if(!file_)return;
        // Budget every line including CRLF and leave room for the trailer.
        unsigned remaining=budget-128;
        bool ok=true;
        auto line=[&](const char* format,auto... args) {
            if(!ok)return;
            char buf[192];
            const int n=std::snprintf(buf,sizeof buf,format,args...);
            if(n<=0 || unsigned(n)>=sizeof buf || unsigned(n)+1>remaining ||
               std::fputs(buf,file_)==EOF) {ok=false;++dropped_;return;}
            remaining-=unsigned(n)+1;
        };
        line("# stage-v2 %u %u\n",run,unsigned(children));
        unsigned j=0;
        for(unsigned i=0;i<pairCount_ && ok;++i) {
            const auto& p=pairs_[i];
            line("P %u %u %u\n",p.number,p.complete,p.count);
            for(unsigned k=0;k<2;++k) {
                const auto& e=p.eyes[k];
                line("E %u %u %u %u %u %u %u %u %u %u\n",k,e.w,e.h,e.flags,e.halfW,e.halfH,
                     e.refMask,e.refDraws,e.lateMask,e.lateDraws);
            }
            for(unsigned m=0;m<p.count;++m) {
                const auto& r=data_[j++];
                line("M %u %.6f\n",r.id,r.at);
            }
        }
        std::fprintf(file_,"# dropped %u\n",dropped_);
        std::fclose(file_);file_=nullptr;
    }
};
inline StageTimeline stageTimeline;
} // namespace vr::audit
