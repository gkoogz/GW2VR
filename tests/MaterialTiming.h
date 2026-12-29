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
// Cube through Read are disjoint parts of Fresh. Acquire, Copy and Release
// are nested inside Light, Normal and Atlas only. A slow count is one
// individual interval over 100 us, even if multiple calls share a batch.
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
    enum Kind {Bare,Full,Empty,Program,Alloc,Constants,Sampler,Desc,View,ViewTail,Stage,Fresh,
               Cube,Shadow,Light,Normal,Atlas,Block,Read,Acquire,Copy,Release,Count};
private:
    static inline Counter count_[Count]{},ns_[Count]{};
    static inline Counter slow_[Count-Fresh]{},slowNs_[Count-Fresh]{};
    struct Times {
        Total n[Count]{},ns[Count]{};
        Total slow[Count-Fresh]{},slowNs[Count-Fresh]{};
        void add(Kind k,Total elapsed) noexcept {
            ++n[k];ns[k]+=elapsed;
            if(k>=Fresh && elapsed>100000) {++slow[k-Fresh];slowNs[k-Fresh]+=elapsed;}
        }
    };
    static inline thread_local Times* publishing_{};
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
                for(unsigned i=0;i<Count-Fresh;++i) {
                    add(slow_[i],batch.times.slow[i]);add(slowNs_[i],batch.times.slowNs[i]);
                }
            }
            batch={};
        }
    };
    class Span {
        Times* times_;
        Kind kind_;
        Total start_{};
        Span(Times* times,Kind k) noexcept:times_(times),kind_(k) {
            if(times_)start_=now();
        }
    public:
        Span(Lane& lane,Kind k,bool use=true) noexcept:Span(use?lane.active:nullptr,k) {}
        static Span transport() noexcept {return Span(publishing_,Acquire);}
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
    // LightPublisher also serves unrelated passes. Only the synchronous
    // calls within these three scopes charge their private copies here.
    class Publication {
        Span clock_;
        Times* previous_;
    public:
        Publication(Lane& lane,Kind k) noexcept:clock_(lane,k),previous_(publishing_) {
            publishing_=lane.active;
        }
        ~Publication() {publishing_=previous_;}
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
                for(unsigned i=0;i<Count-Fresh;++i) {
                    b.times.slow[i]+=lane.scratch.slow[i];
                    b.times.slowNs[i]+=lane.scratch.slowNs[i];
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
    // Generate the header and record from the same interval list.
    template<class Emit> static void intervals(Emit emit) {
        const char* labels[]{"Bare","Full","Empty","Program","Alloc","Constants","Sampler","Desc",
                             "View","ViewTail","Stage","Fresh","Cube","Shadow","Light","Normal",
                             "Atlas","Block","Read","Acquire","Copy","Release"};
        static_assert(sizeof(labels)/sizeof(*labels)==Count);
        for(unsigned i=0;i<Count;++i)emit(labels[i],"",count_[i],ns_[i]);
        for(unsigned i=Fresh;i<Count;++i)emit(labels[i],"Slow",slow_[i-Fresh],slowNs_[i-Fresh]);
    }
    static void header(FILE* f) {
        std::fputs(" mtOffered mtSkipped mtBareGood mtFullGood",f);
        intervals([f](const char* name,const char* suffix,const Counter&,const Counter&) {
            std::fprintf(f," mt%s%sN mt%s%sNs",name,suffix,name,suffix);
        });
    }
    static void record(FILE* f) {
        constexpr auto order=std::memory_order_relaxed;
        std::fprintf(f," %llu %llu %llu %llu",offered_.load(order),skipped_.load(order),
                     bareGood_.load(order),fullGood_.load(order));
        intervals([f](const char*,const char*,const Counter& n,const Counter& ns) {
            std::fprintf(f," %llu %llu",n.load(std::memory_order_relaxed),ns.load(std::memory_order_relaxed));
        });
    }
};
inline MaterialTiming materialTiming;
} // namespace vr
#endif
