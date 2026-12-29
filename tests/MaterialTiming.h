#pragma once
#ifdef GW2VR_TEST_MATERIAL_TIMING
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>

namespace vr {
struct Material;

// CPU only. Randomly choose one bare and one instrumented call per 32
// eligible calls in expectation. The groups are disjoint. Both include
// all polished retries. A discovered refractive reader drops its sample.
// Full includes all of the detailed clocks, except the empty calibration.
// Fresh is *inside* Stage. ViewTail includes the result check and Release.
class MaterialTiming {
    using Total=unsigned long long;
    using Counter=std::atomic<Total>;
    static inline std::atomic<unsigned> epoch_{};
    static inline Counter offered_{},skipped_{},bareGood_{},fullGood_{};
    static Total now() noexcept {
        return Total(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    static unsigned choose() noexcept {
        static thread_local unsigned x=0x673ef459u;
        x^=x<<13;x^=x>>17;x^=x<<5;
        return x;
    }
public:
    enum Kind {Bare,Full,Empty,Program,Alloc,Constants,Sampler,Desc,View,ViewTail,Stage,Fresh,Count};
private:
    static inline Counter count_[Count]{},ns_[Count]{};
    struct Times {
        Total n[Count]{},ns[Count]{};
        void add(Kind k,Total elapsed) noexcept {++n[k];ns[k]+=elapsed;}
    };
    struct Batch {
        Times times;
        Total offered{},skipped{},bareGood{},fullGood{};
    };
public:
    // Each capture lane owns its unshared scratch. Publish only completed
    // calls, in groups of eight or at the end of a capture.
    struct Lane {
        unsigned epoch{};
        Batch batch;
        Times scratch;
        Times* active{};
        bool refractive{};
        void flush() noexcept {
            if(!batch.offered)return;
            if(epoch==epoch_.load(std::memory_order_relaxed)) {
                auto add=[](Counter& c,Total v) {if(v)c.fetch_add(v,std::memory_order_relaxed);};
                add(offered_,batch.offered);add(skipped_,batch.skipped);
                add(bareGood_,batch.bareGood);add(fullGood_,batch.fullGood);
                for(unsigned i=0;i<Count;++i) {
                    add(count_[i],batch.times.n[i]);add(ns_[i],batch.times.ns[i]);
                }
            }
            batch={};
        }
    };
    class Span {
        Times* times_;
        Kind kind_;
        Total start_{};
    public:
        Span(Lane& lane,Kind k,bool use=true) noexcept:times_(use?lane.active:nullptr),kind_(k) {
            if(times_)start_=now();
        }
        Span(const Span&)=delete;
        Span& operator=(const Span&)=delete;
        ~Span() {finish();}
        void finish() noexcept {
            if(times_) {
                times_->add(kind_,now()-start_);
                times_=nullptr;
            }
        }
        void next(Kind k) noexcept {
            if(!times_)return;
            times_->add(kind_,now()-start_);
            kind_=k;start_=now();
        }
    };
    class Draw {
        Lane* selected_{};
        const std::shared_ptr<Material>& result_;
        Total start_{};
    public:
        template<class Ordinary>
        Draw(Lane& lane,bool eligible,const std::shared_ptr<Material>& result,Ordinary ordinary) noexcept
            :result_(result) {
            if(!eligible)return;
            const auto epoch=epoch_.load(std::memory_order_relaxed);
            if(!(epoch&1u) || !ordinary())return;
            if(lane.epoch!=epoch) {lane.batch={};lane.epoch=epoch;}
            ++lane.batch.offered;
            const auto choice=choose()&31u;
            if(choice>1)return;
            selected_=&lane;
            lane.refractive=false;
            if(choice) {lane.scratch={};lane.active=&lane.scratch;}
            start_=now();
        }
        Draw(const Draw&)=delete;
        Draw& operator=(const Draw&)=delete;
        ~Draw() {
            if(!selected_)return;
            const auto elapsed=now()-start_;
            auto& lane=*selected_;
            auto& b=lane.batch;
            if(lane.refractive)++b.skipped;
            else if(!lane.active) {
                b.times.add(Bare,elapsed);
                b.bareGood+=bool(result_);
            } else {
                b.times.add(Full,elapsed);
                b.fullGood+=bool(result_);
                // Exactly four empty start/stop brackets per detailed sample,
                // outside the measured draw and using the same clock path.
                for(unsigned i=0;i<4;++i) {Span empty(lane,Empty);}
                for(unsigned i=Empty;i<Count;++i) {
                    b.times.n[i]+=lane.scratch.n[i];
                    b.times.ns[i]+=lane.scratch.ns[i];
                }
            }
            lane.active=nullptr;
            if(b.times.n[Bare]+b.times.n[Full]+b.skipped>=8)lane.flush();
        }
    };
    static void arm(bool enabled) noexcept {
        // One marker writer. Discard any partial batch at a take boundary.
        const auto old=epoch_.load(std::memory_order_relaxed);
        epoch_.store(((old+2u)&~1u)|unsigned(enabled),std::memory_order_relaxed);
    }
    static void header(FILE* f) {
        const char* labels[]{"Bare","Full","Empty","Program","Alloc","Constants","Sampler","Desc",
                             "View","ViewTail","Stage","Fresh"};
        static_assert(sizeof(labels)/sizeof(*labels)==Count);
        std::fputs(" mtOffered mtSkipped mtBareGood mtFullGood",f);
        for(auto label:labels)std::fprintf(f," mt%sN mt%sNs",label,label);
    }
    static void record(FILE* f) {
        constexpr auto order=std::memory_order_relaxed;
        std::fprintf(f," %llu %llu %llu %llu",offered_.load(order),skipped_.load(order),
                     bareGood_.load(order),fullGood_.load(order));
        for(unsigned i=0;i<Count;++i)
            std::fprintf(f," %llu %llu",count_[i].load(order),ns_[i].load(order));
    }
};
inline MaterialTiming materialTiming;
} // namespace vr
#endif
