#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only in the storage-guarded motion experiment"
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#ifdef GW2VR_TEST_POST_COST
#include "PostCost.h"
#endif

namespace vr::audit {
// CPU time on the producer between the Command boundaries only. Idle,
// Wait and Color are disjoint (phase on entry), excluding Pickup of an
// older packet. Prelight and the four sample outcomes are inside them.
// Material and Match are inside sample. ResidentMat is part of Material.
// The original game draw and work in PostRender are outside all clocks.
class CollectionCost {
public:
    enum Kind {Idle,Wait,Color,Pickup,Prelight,Reject,Resident,Other,Surface,Material,ResidentMat,Match,Viewport,Count};
private:
    using Total=unsigned long long;
    using Counter=std::atomic<Total>;
    struct Window {
        unsigned post{},draws{};
        bool sample{},inside{},overflow{};
        std::array<unsigned,Count> calls{};
        std::array<Total,Count> ns{};
        void add(Kind kind,Total elapsed) noexcept {
            ++calls[kind];
            ns[kind]+=elapsed;
        }
    };
    static thread_local Window window_;
    Counter posts_{},samples_{},color_{},overflow_{};
    std::array<Counter,Count> counts_{},times_{};
public:
    // Never allocate, lock, touch a D3D object or publish per-draw counters.
    // Nested D3D callbacks and other contexts aren't part of the sample.
    static bool sampling() noexcept {return window_.sample && !window_.inside;}
    class Timer {
        Kind kind_=Count;
        Total begin_{},pickup_{};
        static Total now() noexcept {
            return Total(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
        }
    public:
        Timer()=default;
        explicit Timer(Kind kind) noexcept {start(kind);}
        Timer(const Timer&)=delete;
        Timer& operator=(const Timer&)=delete;
        ~Timer() {finish();}
        void command(Kind phase) noexcept {
            auto& w=window_;
            if(!sampling())return;
            if(++w.draws>32768u) {w.sample=false;w.overflow=true;return;}
            w.inside=true;
            pickup_=w.ns[Pickup];
            start(phase);
#ifdef GW2VR_TEST_POST_COST
            PostCost::beginCommand();
#endif
        }
        void start(Kind kind) noexcept {
            if(!window_.inside)return;
            kind_=kind;
            begin_=now();
        }
        void outcome(Kind kind) noexcept {if(kind_!=Count)kind_=kind;}
        void finish() noexcept {
            if(kind_==Count)return;
            auto& w=window_;
            auto elapsed=now()-begin_;
            if(kind_<=Color) {
#ifdef GW2VR_TEST_POST_COST
                PostCost::endCommand(elapsed);
#endif
                // Pickup can run from a draw of the next scene, whether
                // or not it is in the same phase as the sealed packet.
                elapsed-=w.ns[Pickup]-pickup_;
                w.inside=false;
            }
            w.add(kind_,elapsed);
            if(kind_==ResidentMat)w.add(Material,elapsed);
            // Complete prelight calls that returned at the viewport test.
            // Keep them in the enclosing total without a new pair of clocks.
            if(kind_==Viewport)w.add(Prelight,elapsed);
            kind_=Count;
        }
    };
    static void resetWindow() noexcept {window_={};}
    // Close only whole armed posts. Rotate the position within each
    // eight-post block so alternating captures and lanes are both timed.
    void nextPost() noexcept {
        auto& w=window_;
        if(w.inside) {w.overflow=true;return;}
        if(w.post)posts_.fetch_add(1,std::memory_order_relaxed);
        if(w.overflow)overflow_.fetch_add(1,std::memory_order_relaxed);
        else if(w.sample) {
            for(unsigned i=0;i<Count;++i) {
                counts_[i].fetch_add(w.calls[i],std::memory_order_relaxed);
                times_[i].fetch_add(w.ns[i],std::memory_order_relaxed);
            }
            if(w.calls[Color])color_.fetch_add(1,std::memory_order_relaxed);
            samples_.fetch_add(1,std::memory_order_relaxed);
        }
        const auto previous=w.post;
        w={};w.post=previous+1;
        w.sample=(previous&7u)==((3u+3u*(previous>>3))&7u);
    }
    static void header(FILE* f) {
        constexpr const char* names[]={"Idle","Wait","Color","Pickup","Prelight","Reject","Resident",
                                        "Other","Surface","Material","ResidentMat","Match","Viewport"};
        static_assert(sizeof(names)/sizeof(*names)==Count);
        std::fputs(" coPosts coSamples coColorPosts coOverflow",f);
        for(auto name:names)std::fprintf(f," co%sN co%sUs",name,name);
    }
    void record(FILE* f) const {
        std::fprintf(f," %llu %llu %llu %llu",posts_.load(),samples_.load(),color_.load(),overflow_.load());
        for(unsigned i=0;i<Count;++i)
            std::fprintf(f," %llu %llu",counts_[i].load(),(times_[i].load()+500)/1000);
    }
};
inline thread_local CollectionCost::Window CollectionCost::window_{};
inline CollectionCost collectionCost;
} // namespace vr::audit
