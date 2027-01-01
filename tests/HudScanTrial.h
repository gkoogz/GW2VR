#pragma once
#ifndef GW2VR_TEST_HUD_SCAN
#error "Only used by HUD comparison and test builds"
#endif
#include "../src/HudLabels.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <type_traits>

namespace vr::hud {
bool separateSnapshot(HudFrame&,const uint32_t*,unsigned,const HudFrame*,
                      const std::vector<WorldCaption>&,const uint32_t*,bool restore);
bool accelerated(HudFrame&,const uint32_t*,unsigned,const HudFrame* =nullptr,
                 const std::vector<WorldCaption>& ={},const uint32_t* =nullptr);

// Compare observable values. WorldCaption has padding around the enum,
// boolean flags and the 64-bit fields, so do not hash the object bytes.
inline bool equivalent(const WorldCaption& a,const WorldCaption& b) noexcept {
    const auto& x=a.sight;
    const auto& y=b.sight;
    return a.left==b.left && a.top==b.top && a.right==b.right && a.bottom==b.bottom &&
        a.metres==b.metres && a.tone==b.tone && a.measured==b.measured &&
        a.contact.x==b.contact.x && a.contact.y==b.contact.y &&
        a.contact.dx==b.contact.dx && a.contact.dy==b.contact.dy && a.region==b.region &&
        a.rasterX==b.rasterX && a.rasterY==b.rasterY &&
        a.isolated==b.isolated && a.kind==b.kind && a.glyphs==b.glyphs && a.order==b.order &&
        a.band==b.band && a.unseen==b.unseen && a.edges==b.edges && a.ink.x==b.ink.x &&
        a.ink.y==b.ink.y && a.ink.opacity==b.ink.opacity &&
        !std::memcmp(&x.last,&y.last,sizeof(x.last)) && !std::memcmp(&x.mean,&y.mean,sizeof(x.mean)) &&
        !std::memcmp(&x.total,&y.total,sizeof(x.total)) && !std::memcmp(&x.vertical,&y.vertical,sizeof(x.vertical)) &&
        !std::memcmp(&x.step,&y.step,sizeof(x.step)) && x.weight==y.weight && x.goal==y.goal &&
        x.layer==y.layer && x.trail[0]==y.trail[0] && x.trail[1]==y.trail[1] &&
        x.unrest==y.unrest && x.below==y.below && !std::memcmp(x.anchor,y.anchor,sizeof(x.anchor)) &&
        !std::memcmp(x.drift,y.drift,sizeof(x.drift)) && x.time==y.time;
}
inline bool equivalent(const HudFrame& a,const HudFrame& b) noexcept {
    if(a.coverage!=b.coverage || a.nativeLabels!=b.nativeLabels || a.labels.size()!=b.labels.size() ||
       a.compassTiles!=b.compassTiles || a.darkTiles!=b.darkTiles || a.modal!=b.modal ||
       a.sparse!=b.sparse || a.lowerWindow!=b.lowerWindow || a.registered!=b.registered ||
       a.textLag!=b.textLag || a.lagTop!=b.lagTop || a.lagBase!=b.lagBase ||
       std::memcmp(&a.skills,&b.skills,sizeof(a.skills)) ||
       std::memcmp(&a.window,&b.window,sizeof(a.window)) || std::memcmp(&a.tally,&b.tally,sizeof(a.tally)) ||
       std::memcmp(&a.camera,&b.camera,sizeof(a.camera)) || std::memcmp(&a.drawn,&b.drawn,sizeof(a.drawn)) ||
       !(a.artwork==b.artwork) || !(a.windows==b.windows))return false;
    for(size_t i=0;i<a.labels.size();++i)if(!equivalent(a.labels[i],b.labels[i]))return false;
    return true;
}
struct ScanTrial {
    using Count=std::atomic<unsigned long long>;
    std::atomic<unsigned> mode{};
    Count control{},controlNs{},trial{},trialNs{},checked{},wrong{},captions{},cells{};
    void arm(bool enabled,bool split=false,bool verify=false) noexcept {
        mode.store(verify?3u:split?2u:enabled?1u:0u,std::memory_order_relaxed);
    }
    void header(FILE* f) const noexcept {
        std::fputs(" hsControlN hsControlNs hsPilotN hsPilotNs hsChecked hsWrong hsLabels hsCells",f);
    }
    void record(FILE* f) const noexcept {
        for(const auto* p:{&control,&controlNs,&trial,&trialNs,&checked,&wrong,&captions,&cells})
            std::fprintf(f," %llu",p->load(std::memory_order_relaxed));
    }
    bool separate(HudFrame& f,const uint32_t* data,unsigned pitch,const HudFrame* previous,
                  const std::vector<WorldCaption>& quads,const uint32_t* names) {
        const unsigned active=mode.load(std::memory_order_relaxed);
        if(!active)return HudLabels::separate(f,data,pitch,previous,quads,names);
        if(active==3) {
            auto copy=f;
            const bool base=HudLabels::separate(f,data,pitch,previous,quads,names);
            const bool test=accelerated(copy,data,pitch,previous,quads,names);
            if(base!=test || !equivalent(f,copy)) {++wrong;arm(false);}
            captions.fetch_add(f.labels.size(),std::memory_order_relaxed);
            cells.fetch_add(f.coverage.size(),std::memory_order_relaxed);
            ++checked;
            return base;
        }
        static thread_local unsigned choice=0x315c094fu;
        if(active==2){choice^=choice<<13;choice^=choice>>17;choice^=choice<<5;}
        const bool run=active==1 || (choice&1);
        using Clock=std::chrono::steady_clock;
        const auto start=Clock::now();
        const auto separate=run?accelerated:HudLabels::separate;
        const auto result=separate(f,data,pitch,previous,quads,names);
        const auto dt=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
        (run?trialNs:controlNs).fetch_add(dt,std::memory_order_relaxed);
        (run?trial:control).fetch_add(1,std::memory_order_relaxed);
        return result;
    }
};
} // namespace vr::hud
namespace vr {inline hud::ScanTrial hudScan;}
