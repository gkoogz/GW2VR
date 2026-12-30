#pragma once
#include "CardTime.h"
#include "SceneryPacing.h"
#include "WorldHandoff.h"
#ifdef GW2VR_TEST_COPY_TIME
#include "../tests/StageTimeline.h"
#endif
#ifdef GW2VR_TEST_WORLD_SPLIT
#include "WorldSplit.h"
#include <optional>
#endif
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace vr {
// A four-pair interval is inexpensive on a healthy display but can
// take seconds on a struggling one. Only one query set may be in flight.
class StereoSampleInterval {
    uint64_t last_{};
    unsigned count_{};
public:
    bool begin(uint64_t now,bool busy) noexcept {
        const bool regular=(++count_%4)==0;
        const bool overdue=now && (!last_ || now<last_ || now-last_>=180);
        if(busy || (!regular && !overdue))return false;
        last_=now;
        count_=0;
        return true;
    }
};
// Which part of a pair uses the GPU. The same timed pairs carry a stamp
// between their stages. Both eyes add up. Reported as the mean per pair.
struct GpuParts {
    static constexpr unsigned limit=26;
    static constexpr const char* names[limit]{"other","acquire","source view","light match","light tiles","planes 1","planes 2",
        "source end","mirror depth","solid","sky","recovery","light setup","light","background","mirror","glass",
        "effects","late setup","late","resolve","interface","last","smooth edges","windows","headset image"};
    static constexpr unsigned windows=24; // of the desktop, drawn on the headset thread
    // From the end of the world to the first command that needs the headset's
    // picture, if that is taken late (LateImage.h): the card waited for it.
    static constexpr unsigned headsetImage=25;
    std::array<float,limit> ms{};
    // The cheapest pair of the window for each stage that ran. Another
    // program can use the GPU between two stamps, so mean minus quiet
    // estimates that share. It is not an exact cost of the stage.
    std::array<float,limit> quiet{};
    unsigned pairs{};
    // In how many of these pairs each stage ran. Source view, light tiles and
    // planes run only in the first pair of a world, about every fourth.
    std::array<unsigned,limit> runs{};
    // The cheapest figures as one pair pays them on average. Adding up `quiet`
    // itself counted such a stage in full (12.5 ms for the owner instead of
    // about 10.3).
    float perPair() const noexcept {
        float sum=0;
        for(unsigned i=0;i<limit && pairs;++i) sum+=quiet[i]*float(runs[i])/float(pairs);
        return sum;
    }
    // Stages whose recorded cost follows the number of world pixels. The
    // final resolve always covers the full display size.
    static float pixels(const std::array<float,limit>& ms) noexcept {
        float sum=0;
        for(unsigned i:{4u,11u,13u,14u,15u,19u}) sum+=ms[i];
        return sum;
    }
};
// Glass and effects are drawn at the world size too, but how their cost
// follows it was never recorded, so pixels() leaves them out. A screen full
// of them would then keep the full size however slow it gets. While they are
// the largest part of the pair, count them as well. A few pairs have to
// agree, so that one interruption can't change the measure. The smaller size
// must not end it, so only the two shares that both follow the size decide.
class BlendedLoad {
    static constexpr unsigned enough=6;
    unsigned votes_{};
    bool on_{};
public:
    float pixels(const std::array<float,GpuParts::limit>& ms,float whole) noexcept {
        const float counted=GpuParts::pixels(ms),blended=ms[16]+ms[17];
        // Below a quarter of the pair a smaller world would save little.
        const bool most=blended>counted && (on_ || 4*blended>whole);
        votes_=most ? std::min(votes_+1,enough) : votes_-(votes_>0);
        if(!votes_ || votes_==enough) on_=votes_!=0;
        return on_ ? counted+blended : counted;
    }
};
// One query set on the private headset device. Time only commands for
// the two eye draws, including any GPU scheduling gap between them.
// Skip a sample if the previous result isn't ready. Never wait or flush.
class StereoGpuTime {
public:
    struct Counts {
        unsigned submitted{},waitingClock{},waitingStamp{},disjoint{},old{},invalid{},failed{},delivered{};
    };
private:
    Counts counts_{};
    CardStamps spans_{true}; // every pair, for the share of the card
    Microsoft::WRL::ComPtr<ID3D11Query> clock_,start_,end_;
    uint64_t generation_{},tag_{},measuredTag_{};
    StereoSampleInterval interval_;
    bool unavailable_{},pending_{},active_{};
    float measured_{},pixels_{};
    BlendedLoad blended_;
    static constexpr unsigned marks=64;
    std::array<Microsoft::WRL::ComPtr<ID3D11Query>,marks> mark_;
    std::array<uint8_t,marks> part_{};
    unsigned used_{};
#ifdef GW2VR_TEST_COPY_TIME
    static constexpr unsigned childMarks=8;
    std::array<Microsoft::WRL::ComPtr<ID3D11Query>,childMarks> child_;
    std::array<uint8_t,childMarks> childId_{};
    std::array<uint8_t,childMarks> childAfter_{};
    std::array<audit::StageEye,2> path_{};
    unsigned childUsed_{},pairRun_{},pairNumber_{};
    bool recordChildren_{},complete_{};
#endif
    ID3D11DeviceContext* recording_{};
    GpuParts parts_{};
    uint64_t lightTrial_{};
    scenery::LightTiming lightResult_{};
    std::array<bool,GpuParts::limit> seen_{};
    inline static thread_local StereoGpuTime* current_{};
    inline static thread_local ID3D11DeviceContext* split_{};
    uint64_t healthyGeneration_{};
    inline static thread_local WorldHandoff::Pair group_;
#ifdef GW2VR_TEST_WORLD_SPLIT
    inline static thread_local std::optional<audit::WorldSplit::Pair> splitSample_;
#endif
    bool init(ID3D11DeviceContext* ctx) noexcept {
        Microsoft::WRL::ComPtr<ID3D11Device> dev;
        ctx->GetDevice(&dev);
        D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
        if(FAILED(dev->CreateQuery(&d,&clock_))) return false;
        d.Query=D3D11_QUERY_TIMESTAMP;
        return SUCCEEDED(dev->CreateQuery(&d,&start_)) && SUCCEEDED(dev->CreateQuery(&d,&end_));
    }
    void collect(ID3D11DeviceContext* ctx,uint64_t generation) noexcept {
        // A late, lost or incomplete sample restores ordinary handoffs.
        healthyGeneration_=0;
        constexpr UINT flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
        const HRESULT hr=ctx->GetData(clock_.Get(),&freq,sizeof freq,flags);
        if(hr==S_FALSE) {++counts_.waitingClock;return;}
        if(hr!=S_OK) {pending_=false;unavailable_=true;++counts_.failed;return;}
        if(freq.Disjoint || !freq.Frequency) {pending_=false;++counts_.disjoint;return;}

        // On some drivers the frequency is known as soon as the
        // commands are submitted. Neither timestamp is guaranteed to
        // be ready. Keep this set (including its original revision)
        // until both arrive. A retry is always on a later frame.
        UINT64 first{},last{};
        const auto a=ctx->GetData(start_.Get(),&first,sizeof first,flags);
        const auto b=a==S_OK ? ctx->GetData(end_.Get(),&last,sizeof last,flags) : a;
        if(b==S_FALSE) {++counts_.waitingStamp;return;}
        pending_=false;
        if(b!=S_OK) {++counts_.failed;return;}
        if(generation!=generation_) {++counts_.old;return;}
        if(last<=first) {++counts_.invalid;return;}
        UINT64 before=first;
        bool whole=used_>0;
        std::array<float,GpuParts::limit> span{};
        std::array<bool,GpuParts::limit> ran{};
        unsigned litEyes=0;
#ifdef GW2VR_TEST_COPY_TIME
        std::array<UINT64,marks> when{};
#endif
        for(unsigned i=0;i<used_ && whole;++i) {
            UINT64 at{};
            whole=ctx->GetData(mark_[i].Get(),&at,sizeof at,flags)==S_OK && at>=before;
#ifdef GW2VR_TEST_COPY_TIME
            when[i]=at;
#endif
            if(whole) {
                span[part_[i]]+=float(1000.*double(at-before)/double(freq.Frequency));
                if(part_[i]==13) ++litEyes;
                ran[part_[i]]=true;
                before=at;
            }
        }
#ifdef GW2VR_TEST_COPY_TIME
        if(whole && pairRun_) {
            // A child that is not ready drops all children of this pair,
            // never the stages and never the ordinary sample.
            std::array<UINT64,childMarks> inner{};
            unsigned kept=complete_ ? childUsed_ : 0;
            for(unsigned i=0;i<childUsed_;++i)
                if(ctx->GetData(child_[i].Get(),&inner[i],sizeof inner[i],flags)!=S_OK)kept=0;
            // Keep issue order even on ties. A missing child is a failed
            // diagnostic sample, never a second verdict on the ordinary marks.
            unsigned p=0,c=0;
            bool start=true;
            audit::stageTimeline.add(pairRun_,pairNumber_,complete_ && kept==childUsed_,path_,1+used_+kept,
                [&](unsigned& id,double& at) {
                    UINT64 stamp{};
                    if(start) {id=audit::StageTimeline::Start;stamp=first;start=false;}
                    else if(c<kept && childAfter_[c]==p) {id=childId_[c];stamp=inner[c++];}
                    else {id=part_[p];stamp=when[p++];}
                    at=CardLedger::ms(stamp,freq.Frequency);
                });
        }
#endif
        if(whole) {
            healthyGeneration_=generation;
            if(lightTrial_ && litEyes==2) lightResult_={lightTrial_,span[13]};
            for(unsigned i=0;i<GpuParts::limit;++i) if(ran[i]) {
                parts_.ms[i]+=span[i];
                parts_.quiet[i]=seen_[i] ? std::min(parts_.quiet[i],span[i]) : span[i];
                seen_[i]=true;
                ++parts_.runs[i];
            }
            ++parts_.pairs;
        }
        measuredTag_=tag_;
        measured_=float(1000.*double(last-first)/double(freq.Frequency));
        pixels_=whole?blended_.pixels(span,measured_):0;
        ++counts_.delivered;
    }
public:
    const Counts& counts() const noexcept {return counts_;}
#ifdef GW2VR_TEST_COPY_TIME
    void worldSamples() noexcept {spans_.channel=2;}
    void workerKind(unsigned kind) noexcept {spans_.workerKind(kind);}
#endif
    void start(ID3D11DeviceContext* ctx,uint64_t generation,uint64_t tag=0,uint64_t adaptiveMs=0) noexcept {
        if(ctx && generation) spans_.begin(ctx);
        if(!ctx || !generation || active_ || unavailable_) return;
        if(pending_) collect(ctx,generation);
        if(!interval_.begin(adaptiveMs,pending_ || unavailable_))return;
        if(!clock_ && !init(ctx)) {unavailable_=true;++counts_.failed;return;}
        generation_=generation;tag_=tag;
        active_=true;
        ++counts_.submitted;
        ctx->Begin(clock_.Get());
        ctx->End(start_.Get());
#ifdef GW2VR_TEST_COPY_TIME
        spans_.workerSample();
        childUsed_=0;
        spans_.identity(pairRun_,pairNumber_);
        if(pairRun_ && audit::stageTimeline.active()!=pairRun_)pairRun_=0;
        recordChildren_=pairRun_ && audit::stageTimeline.children();
        if(pairRun_) {path_={};complete_=true;}
#endif
        used_=0;lightTrial_=0;recording_=ctx;current_=this;
    }
    static scenery::LightTiming takeLightTiming() noexcept {
        if(auto* t=current_) return std::exchange(t->lightResult_,{});
        return {};
    }
    static void timeLighting(uint64_t trial) noexcept {
        if(auto* t=current_) t->lightTrial_=trial;
    }
    // The priority device can take over after a handoff. Default to one
    // per stage until GPU timings and the display agree on using groups.
    static void split(ID3D11DeviceContext* ctx) noexcept {
        group_={};
#ifdef GW2VR_TEST_WORLD_SPLIT
        splitSample_.reset(); // also discard an interrupted pair on shutdown
#endif
        split_=ctx;
    }
    void beginHandoffs(uint64_t generation,bool live,const std::atomic<unsigned>& ease,
                       const WorldHandoff& display,bool fits) const noexcept {
        if(!split_)return;
        const bool ready=live && generation && generation==healthyGeneration_ && !unavailable_;
        group_.begin(display,ease,generation,ready && fits);
#ifdef GW2VR_TEST_WORLD_SPLIT
        splitSample_.emplace(audit::worldSplit.mode.load(std::memory_order_relaxed),
                             ready,ease,&audit::worldSplit.beat);
#endif
    }
#ifdef GW2VR_TEST_WORLD_SPLIT
    static void endSplitSample() noexcept {
        if(splitSample_)audit::worldSplit.add(*splitSample_);
        splitSample_.reset();
    }
#endif
    // The stage that just ended. Free unless this very pair is timed.
    static void mark(unsigned part) noexcept {
        if(auto* t=current_) t->stamp(part);
        if(auto* c=split_) {
#ifdef GW2VR_TEST_WORLD_SPLIT
            if(splitSample_) {
                if(splitSample_->level==audit::WorldSplit::Guarded && !group_.active())
                    splitSample_->backOff();
                if(splitSample_->handoff(part,[c]{c->Flush();}))CardStamps::handed();
                return;
            }
#endif
            if(!group_.handoff(part))return;
            c->Flush();CardStamps::handed();
        }
    }
#ifdef GW2VR_TEST_COPY_TIME
    // Inside a stage. No handoff and no flush, unlike mark(): a flush here
    // would change where the headset's draw can get in.
    static audit::StageEye* traceEye(unsigned i) noexcept {
        auto* t=current_;
        return i<2 && t && t->active_ && t->recording_ && t->pairRun_ ? &t->path_[i] : nullptr;
    }
    static void child(unsigned id) noexcept {
        auto* t=current_;
        if(!t || !t->active_ || !t->recording_ || !t->recordChildren_ || !t->complete_)return;
        if(t->childUsed_>=childMarks) {t->complete_=false;return;}
        auto& q=t->child_[t->childUsed_];
        if(!q) {
            Microsoft::WRL::ComPtr<ID3D11Device> dev;
            t->recording_->GetDevice(&dev);
            const D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP,0};
            if(FAILED(dev->CreateQuery(&d,&q))) {t->complete_=false;return;}
        }
        t->recording_->End(q.Get());
        t->childAfter_[t->childUsed_]=uint8_t(t->used_);
        t->childId_[t->childUsed_++]=uint8_t(id);
    }
#endif
    void stamp(unsigned part) noexcept {
        if(!active_ || !recording_ || used_>=marks || part>=GpuParts::limit) return;
        auto& q=mark_[used_];
        if(!q) {
            Microsoft::WRL::ComPtr<ID3D11Device> dev;
            recording_->GetDevice(&dev);
            const D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP,0};
            if(FAILED(dev->CreateQuery(&d,&q))) return;
        }
        recording_->End(q.Get());
        part_[used_++]=uint8_t(part);
    }
    unsigned partCount() const noexcept {return parts_.pairs;}
    GpuParts takeParts() noexcept {
        auto out=std::exchange(parts_,{});
        seen_={};
        if(out.pairs) for(auto& v:out.ms) v/=float(out.pairs);
        return out;
    }
    void finish(ID3D11DeviceContext* ctx) noexcept {
        if(current_==this) current_=nullptr;
        recording_=nullptr;
#ifdef GW2VR_TEST_COPY_TIME
        if(active_)spans_.workerMarks(used_);
#endif
        spans_.end();
        if(!active_) return;
        ctx->End(end_.Get());
        ctx->End(clock_.Get());
        pending_=true;
        active_=false;
    }
    uint64_t tag() const noexcept {return measuredTag_;}
    // Of the pair returned by take(). 0 when its stages were not all ready.
    float pixels() const noexcept {return pixels_;}
    float take() noexcept {return std::exchange(measured_,0.f);}
};
} // namespace vr
