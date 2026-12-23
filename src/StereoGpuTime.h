#pragma once
#include <d3d11.h>
#include <wrl/client.h>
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
// One query set on the private headset device. Time only commands for
// the two eye draws, including any GPU scheduling gap between them.
// Skip a sample if the previous result isn't ready. Never wait or flush.
class StereoGpuTime {
    Microsoft::WRL::ComPtr<ID3D11Query> clock_,start_,end_;
    uint64_t generation_{},tag_{},measuredTag_{};
    StereoSampleInterval interval_;
    bool unavailable_{},pending_{},active_{};
    float measured_{};
    bool init(ID3D11DeviceContext* ctx) noexcept {
        Microsoft::WRL::ComPtr<ID3D11Device> dev;
        ctx->GetDevice(&dev);
        D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
        if(FAILED(dev->CreateQuery(&d,&clock_))) return false;
        d.Query=D3D11_QUERY_TIMESTAMP;
        return SUCCEEDED(dev->CreateQuery(&d,&start_)) && SUCCEEDED(dev->CreateQuery(&d,&end_));
    }
    void collect(ID3D11DeviceContext* ctx,uint64_t generation) noexcept {
        constexpr UINT flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
        const HRESULT hr=ctx->GetData(clock_.Get(),&freq,sizeof freq,flags);
        if(hr==S_FALSE) return;
        pending_=false;
        if(hr!=S_OK) {unavailable_=true;return;}
        UINT64 first{},last{};
        if(generation!=generation_ || freq.Disjoint || !freq.Frequency ||
           ctx->GetData(start_.Get(),&first,sizeof first,flags)!=S_OK ||
           ctx->GetData(end_.Get(),&last,sizeof last,flags)!=S_OK || last<=first) return;
        measuredTag_=tag_;
        measured_=float(1000.*double(last-first)/double(freq.Frequency));
    }
public:
    void start(ID3D11DeviceContext* ctx,uint64_t generation,uint64_t tag=0,uint64_t adaptiveMs=0) noexcept {
        if(!ctx || !generation || active_ || unavailable_) return;
        if(pending_) collect(ctx,generation);
        if(!interval_.begin(adaptiveMs,pending_ || unavailable_))return;
        if(!clock_ && !init(ctx)) {unavailable_=true;return;}
        generation_=generation;tag_=tag;
        active_=true;
        ctx->Begin(clock_.Get());
        ctx->End(start_.Get());
    }
    void finish(ID3D11DeviceContext* ctx) noexcept {
        if(!active_) return;
        ctx->End(end_.Get());
        ctx->End(clock_.Get());
        pending_=true;
        active_=false;
    }
    uint64_t tag() const noexcept {return measuredTag_;}
    float take() noexcept {return std::exchange(measured_,0.f);}
};
} // namespace vr
