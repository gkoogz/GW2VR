#pragma once
#include "Pacing.h"
#include "FakeXR.h"
#include "CapturedBatch.h"
#include <array>
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// Simulator only. Bracket a stereo pair on the private device. Never poll
// a query to completion or force the driver to flush.
class TurnMeter {
    using Query=Microsoft::WRL::ComPtr<ID3D11Query>;
    struct Slot {Query clock,start,end; int series{-1};};
    std::array<Slot,16> ring_{};
    std::array<TurnTiming,4> series_{};
    Slot* active_{};
    int current_=-1;
    bool disabled_{};
    double start_{},cpu_{};
    unsigned draws_{},uploads_{},bindings_{},extra_{};
    void collect(ID3D11DeviceContext* ctx) {
        for(auto& q:ring_) if(q.series>=0) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
            UINT64 a{},b{};
            constexpr UINT flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
            if(ctx->GetData(q.clock.Get(),&clock,sizeof(clock),flags)!=S_OK ||
               ctx->GetData(q.start.Get(),&a,sizeof(a),flags)!=S_OK ||
               ctx->GetData(q.end.Get(),&b,sizeof(b),flags)!=S_OK) continue;
            if(!clock.Disjoint && clock.Frequency && b>a)
                series_[q.series].gpu.add(1000.*double(b-a)/clock.Frequency);
            q.series=-1;
        }
    }
public:
    void begin(ID3D11DeviceContext* ctx,int pose,std::string& result) {
#ifdef GW2VR_SIM_WALK
        const int next=pose>=21 && pose<=25?0:pose>=31 && pose<=35?1:pose>=36 && pose<=40?2:-1;
#else
        const int next=pose>=21 && pose<=25?0:pose>=42 && pose<=46?1:pose>=47 && pose<=51?2:pose>=86 && pose<=90?3:-1;
#endif
        if(next<0 && current_<0) return;
        collect(ctx);
        if(current_>=0 && current_!=next) {
#ifdef GW2VR_SIM_WALK
            constexpr const char* names[]={"standing","walking first","walking second"};
#else
            constexpr const char* names[]={"moving","full bindings","reused bindings","live front with frozen sides"};
#endif
            result+=series_[current_].report(names[current_]);
        }
        current_=next;
        if(next<0) return;
        active_=nullptr; cpu_=0;
        draws_=uploads_=bindings_=extra_=0;
        if(!disabled_) for(auto& q:ring_) if(q.series<0) {
            if(!q.end) {
                Microsoft::WRL::ComPtr<ID3D11Device> d;ctx->GetDevice(&d);
                D3D11_QUERY_DESC ts{D3D11_QUERY_TIMESTAMP,0},clock{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
                if(FAILED(d->CreateQuery(&clock,&q.clock)) || FAILED(d->CreateQuery(&ts,&q.start)) ||
                   FAILED(d->CreateQuery(&ts,&q.end))) {disabled_=true;break;}
            }
            active_=&q;
            ctx->Begin(q.clock.Get());ctx->End(q.start.Get());
            break;
        }
        start_=monotonicMs();
    }
    template<class T> void endEye(ID3D11DeviceContext* ctx,unsigned eye,const T& stats,
                                    unsigned scene,double began) {
        if(current_<0) return;
        cpu_+=stats.cpuMs;draws_+=stats.draws;uploads_+=stats.transformUploads;
        bindings_+=stats.bindingCalls;extra_+=stats.supplemental;
        if(!eye) return;
        const double now=monotonicMs();
        if(active_) {
            ctx->End(active_->end.Get());ctx->End(active_->clock.Get());
            active_->series=current_;active_=nullptr;
        }
        series_[current_].observe(now,fake::currentYaw()*57.295779513, cpu_,now-start_,scene,
                                  now-began,draws_,uploads_,bindings_,extra_);
    }
};
}
