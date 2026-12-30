#pragma once
#ifndef GW2VR_TEST_POST_COST
#error "For the guarded producer timing host only"
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>

namespace vr {
// One owner thread, one complete interval from PostRender to PostRender.
// Each nested scope charges only its own time. Command callbacks are already
// timed on a rotating subset of posts by CollectionCost. Keep just the part
// outside all these scopes, using those existing clocks. No device queries.
class PostCost {
public:
    enum Part {
        Post,Pulse,Capture,Control,Publish,Patch,World,Observe,Bridge,Hud,
        HudCollect,HudRead,HudQuads,HudLabels,HudSubmit,HudDispatch,
        Arm,Join,Retire,Seal,Signal,Poll,Launch,MapInputs,MapImages,Gather,Animate,Worker,
        Present,PoseInspect,PosePriority,PoseLocate,PosePack,PosePublish,
        SealNormals,SealEmpty,SealStreams,SealKey,SealComparison,SealBlocks,SealFence,
        PostFlush,PostYield,PostService,PostPickup,Count
    };
private:
    using Value=unsigned long long;
    using Counter=std::atomic<Value>;
    struct Window {
        Value begin{},charged{},mark{},commands{},nested{};
        unsigned depth{};
        bool outside{},sampled{},invalid{};
        std::array<Value,Count> elapsed{},calls{};
    };
    static Window& local() noexcept {static thread_local Window w;return w;}
    static Value now() noexcept {
        return Value(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    Counter posts_{},dropped_{},span_{},sampled_{},commands_{},nested_{},sampleSpan_{},sampleCharged_{};
    std::array<Counter,Count> elapsed_{},calls_{};
public:
    class Scope {
        Part part_;
        Value start_{},prior_{};
    public:
        explicit Scope(Part part) noexcept : part_(part) {
            auto& w=local();
            if(!w.begin)return;
            ++w.depth;prior_=w.charged;start_=now();
        }
        Scope(const Scope&)=delete;
        Scope& operator=(const Scope&)=delete;
        ~Scope(){finish();}
        void finish() noexcept {
            if(!start_)return;
            const auto dt=now()-start_;
            auto& w=local();
            start_=0;
            --w.depth;
            const auto inner=w.charged-prior_;
            if(inner>dt) {w.invalid=true;return;}
            w.charged+=dt-inner;
            w.elapsed[part_]+=dt-inner;
            ++w.calls[part_];
        }
    };
    static void beginCommand() noexcept {
        auto& w=local();
        w.mark=w.charged;
        w.outside=w.begin && !w.depth;
    }
    static void endCommand(Value ns) noexcept {
        auto& w=local();
        if(!w.begin)return;
        w.sampled=true;
        if(!w.outside) {w.nested+=ns;return;} // enclosing scope already accounts for it
        const auto inner=w.charged-w.mark;
        if(w.depth || inner>ns) {w.invalid=true;return;}
        w.commands+=ns-inner;
        w.nested+=inner;
    }
    void nextPost() noexcept {
        auto& w=local();
        const auto at=now();
        if(w.depth) {w.invalid=true;return;}
        if(w.begin) {
            const auto span=at-w.begin;
            if(w.invalid || !span || span>1000000000ull || w.charged+w.commands>span)++dropped_;
            else {
                span_.fetch_add(span,std::memory_order_relaxed);
                if(w.sampled) {
                    sampled_.fetch_add(1,std::memory_order_relaxed);
                    commands_.fetch_add(w.commands,std::memory_order_relaxed);
                    nested_.fetch_add(w.nested,std::memory_order_relaxed);
                    sampleSpan_.fetch_add(span,std::memory_order_relaxed);
                    sampleCharged_.fetch_add(w.charged,std::memory_order_relaxed);
                }
                for(unsigned i=0;i<Count;++i)if(w.calls[i]) {
                    calls_[i].fetch_add(w.calls[i],std::memory_order_relaxed);
                    elapsed_[i].fetch_add(w.elapsed[i],std::memory_order_relaxed);
                }
                posts_.fetch_add(1,std::memory_order_relaxed);
            }
        }
        w={};w.begin=at;
    }
    static void header(FILE* f) noexcept {
        constexpr const char* names[]={
            "Post","Pulse","Capture","Control","Publish","Patch","World","Observe","Bridge","Hud",
            "HudCollect","HudRead","HudQuads","HudLabels","HudSubmit","HudDispatch",
            "Arm","Join","Retire","Seal","Signal","Poll","Launch","MapInputs","MapImages","Gather","Animate","Worker",
            "Present","PoseInspect","PosePriority","PoseLocate","PosePack","PosePublish",
            "SealNormals","SealEmpty","SealStreams","SealKey","SealComparison","SealBlocks","SealFence",
            "PostFlush","PostYield","PostService","PostPickup"
        };
        static_assert(sizeof(names)/sizeof(*names)==Count);
        std::fputs(" pcPosts pcDropped pcSpanUs pcSampled pcCommandUs pcNestedUs pcSampleSpanUs pcSampleChargedUs",f);
        for(auto name:names)std::fprintf(f," pc%sN pc%sUs",name,name);
    }
    void record(FILE* f) const noexcept {
        const auto get=[](const Counter& n){return n.load(std::memory_order_relaxed);};
        const auto us=[&](const Counter& n){return (get(n)+500)/1000;};
        std::fprintf(f," %llu %llu %llu %llu %llu %llu %llu %llu",get(posts_),get(dropped_),us(span_),get(sampled_),
                     us(commands_),us(nested_),us(sampleSpan_),us(sampleCharged_));
        for(unsigned i=0;i<Count;++i)std::fprintf(f," %llu %llu",get(calls_[i]),us(elapsed_[i]));
    }
};
inline PostCost postCost;
} // namespace vr
