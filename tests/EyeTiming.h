#pragma once

// Opt-in only on the private simulator device. Never flush or wait for
// timestamps. Missing measurements are preferable to disturbing a frame.
#ifdef GW2VR_EYE_AUDIT
#include <d3d11.h>
#include <wrl/client.h>
#include <chrono>
#include <cstdio>
#include <share.h>
namespace vr::lab {
struct EyeTiming {
    static constexpr unsigned stagesRecorded=19;
    // Preserve the public timing.tsv columns. The more detailed GPU
    // marks are only collected on the simulated display.
#ifdef GW2VR_FRAME_AUDIT
    static constexpr unsigned count=stagesRecorded+22;
#else
    static constexpr unsigned count=stagesRecorded;
#endif
    using Query=Microsoft::WRL::ComPtr<ID3D11Query>;
    struct Batch {
        Query frequency,stamp[count];
        double cpu[count]{};
        ULONGLONG tick{};
        bool queued{},seen[count]{};
        unsigned scene{},changes{};
    } slots[8];
    Batch* recording{};
    static inline thread_local EyeTiming* active{};
    ID3D11DeviceContext* context{};
    unsigned frame{},cursor{};
    FILE* file{};
    FILE* details{};
    FILE* handoff{};
    FILE* passes{};
    static inline thread_local EyeTiming* timeline{};
    double stages[18]{};
    double renderEnd_{},flushed_{};
    unsigned current{};
    ~EyeTiming(){
        if(file) std::fclose(file);
        if(details) std::fclose(details);
        if(handoff) std::fclose(handoff);
        if(passes) std::fclose(passes);
        if(timeline==this) timeline=nullptr;
    }
    static double now() {
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void startFrame() {
        for(auto& value:stages) value=0;
        timeline=this;
        stages[0]=now();
        renderEnd_=flushed_=0;
    }
    void beforeFlush() noexcept {renderEnd_=now();}
    void afterFlush() noexcept {flushed_=now();}
    void submitFrame() {
        timeline=nullptr;
        if(!details) details=_fsopen(GW2VR_AUDIT_DIR "worker.tsv","a",_SH_DENYWR);
        if(!details) return;
        stages[17]=now();
        std::fprintf(details,"%llu %u",GetTickCount64(),++current);
        for(auto value:stages) std::fprintf(details," %.4f",value?value-stages[0]:-1.);
        std::fprintf(details,"\n");
        if(!(current%128)) std::fflush(details);
        if(!renderEnd_ || !flushed_ || !stages[15]) return;
        if(!handoff) handoff=_fsopen(GW2VR_AUDIT_DIR "handoff.tsv","a",_SH_DENYWR);
        if(handoff) {
            // Join on worker frame. All times below are durations in ms.
            std::fprintf(handoff,"%llu %u %.5f %.5f %.5f %.5f %.5f\n",GetTickCount64(),current,
                         renderEnd_-stages[15],flushed_-renderEnd_,stages[16]-flushed_,
                         stages[17]-stages[16],stages[17]-stages[0]);
            if(!(current%128)) std::fflush(handoff);
        }
    }
    void mark(unsigned i) noexcept {
        if(!recording || i>=count || recording->seen[i]) return;
        recording->cpu[i]=now();
        recording->seen[i]=true;
        context->End(recording->stamp[i].Get());
    }
    void read(Batch& b) {
        if(!b.queued) return;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
        const auto flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
        const auto hr=context->GetData(b.frequency.Get(),&clock,sizeof clock,flags);
        if(hr==S_FALSE) return;
        b.queued=false;
        if(hr!=S_OK || clock.Disjoint || !clock.Frequency) return;
        UINT64 gpu[count]{};
        for(unsigned i=0;i<count;++i)
            if(b.seen[i] && context->GetData(b.stamp[i].Get(),&gpu[i],sizeof(UINT64),flags)!=S_OK) return;
        if(!file) file=_fsopen(GW2VR_AUDIT_DIR "timing.tsv","a",_SH_DENYWR);
        if(!file) return;
        std::fprintf(file,"%llu %u %u",b.tick,b.scene,b.changes);
        for(unsigned i=1;i<stagesRecorded;++i) {
            if(!b.seen[i]) {std::fprintf(file," -1 -1");continue;}
            const double ms=double(gpu[i]-gpu[0])*1000./double(clock.Frequency);
            std::fprintf(file," %.4f %.4f",b.cpu[i]-b.cpu[0],ms);
        }
        std::fprintf(file,"\n");
        if(!(cursor%32)) std::fflush(file);
#ifdef GW2VR_FRAME_AUDIT
        if(!passes) passes=_fsopen(GW2VR_AUDIT_DIR "passes.tsv","a",_SH_DENYWR);
        if(passes) {
            std::fprintf(passes,"%llu %u %u",b.tick,b.scene,b.changes);
            for(unsigned i=0;i<count;++i)
                std::fprintf(passes," %.5f",b.seen[i]?double(gpu[i]-gpu[0])*1000./double(clock.Frequency):-1.);
            std::fprintf(passes,"\n");
            if(!(cursor%32)) std::fflush(passes);
        }
#endif
    }
    void begin(ID3D11DeviceContext* ctx) {
        if(++frame%5) return;
        context=ctx;
        auto& b=slots[cursor++%8];
        read(b);
        if(b.queued) return;
        if(!b.frequency) {
            Microsoft::WRL::ComPtr<ID3D11Device> dev;
            ctx->GetDevice(&dev);
            D3D11_QUERY_DESC desc={D3D11_QUERY_TIMESTAMP_DISJOINT};
            if(FAILED(dev->CreateQuery(&desc,&b.frequency))) return;
            desc.Query=D3D11_QUERY_TIMESTAMP;
            for(auto& stamp:b.stamp)
                if(FAILED(dev->CreateQuery(&desc,&stamp))) {b={};return;}
        }
        for(auto& x:b.seen) x=false;
        b.scene=b.changes=0;
        b.tick=GetTickCount64();
        context->Begin(b.frequency.Get());
        recording=&b;
        active=this;
        mark(0);
    }
    void end() noexcept {
        if(!recording) return;
        mark(stagesRecorded-1);
        context->End(recording->frequency.Get());
        recording->queued=true;
        recording=nullptr;
        active=nullptr;
    }
    struct Scope {
        EyeTiming& timer;
        Scope(EyeTiming& t,ID3D11DeviceContext* c):timer(t){timer.begin(c);}
        ~Scope(){timer.end();}
    };
};
inline void stage(unsigned i) {if(auto t=EyeTiming::timeline) t->stages[i]=EyeTiming::now();}
inline void eyeMark(unsigned i) {if(EyeTiming::active) EyeTiming::active->mark(i);}
inline void passMark(unsigned phase,unsigned eye=0) {
#ifdef GW2VR_FRAME_AUDIT
    if(eye<2) eyeMark(EyeTiming::stagesRecorded+phase+8*eye);
#endif
}
inline void smoothMark() {}
inline void lightMark(unsigned) {}
inline void eyeState(unsigned scene,unsigned change) {
    if(auto t=EyeTiming::active) {
        t->recording->scene=scene;
        t->recording->changes|=change;
    }
}
}
#else
#include "StereoGpuTime.h"
namespace vr::lab {
inline void stage(unsigned) {}
// Each marker closes the stage before it. In the add-on they feed a rare,
// non-blocking GPU breakdown, so a log can say where a slow pair went.
inline void eyeMark(unsigned i) {
    constexpr uint8_t part[]{1,8,9,11,13,17,21};
    if(i>=3 && i<17) StereoGpuTime::mark(part[(i-3)%7]);
}
inline void eyeState(unsigned,unsigned) {}
inline void passMark(unsigned phase,unsigned=0) {
    constexpr uint8_t part[]{2,3,4,5,6,7,10,12,14,15,16,18,19,20};
    if(phase<sizeof part) StereoGpuTime::mark(part[phase]);
}
// A step inside a stage. The timing host only, and only for a marked take.
inline void lightMark(unsigned child) {
#ifdef GW2VR_TEST_COPY_TIME
    StereoGpuTime::child(child);
#else
    (void)child;
#endif
}
// Closes the smoothing of the edges of a finished eye, so that its time
// is not counted with the interface that is drawn next.
inline void smoothMark() {
    static_assert(GpuParts::limit>23 && GpuParts::names[23][0]=='s' && GpuParts::names[23][7]=='e',
                  "Stage 23 is the smoothing of edges");
    StereoGpuTime::mark(23);
}
}
#endif
