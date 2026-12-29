#pragma once
#include <d3d11_3.h>
#include <wrl/client.h>

namespace vr {
// Wake only the world worker. An event is a reason to recheck the
// ordinary D3D query, never evidence that a pair can be displayed.
// A late signal is harmless even if another pair has started.
class PairWake {
    Microsoft::WRL::ComPtr<ID3D11DeviceContext3> context_;
    HANDLE ready_{};
    bool armed_{};
public:
    explicit PairWake(ID3D11DeviceContext* ctx) noexcept {
        if(ctx && SUCCEEDED(ctx->QueryInterface(IID_PPV_ARGS(&context_))))
            ready_=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    }
    ~PairWake() {
        context_.Reset();
        if(ready_) CloseHandle(ready_);
    }
    PairWake(const PairWake&)=delete;
    PairWake& operator=(const PairWake&)=delete;
    bool flush(ID3D11DeviceContext* ctx,bool enable=true) noexcept {
        armed_=enable && ready_ && context_;
        if(armed_) context_->Flush1(D3D11_CONTEXT_TYPE_ALL,ready_);
        else ctx->Flush();
        return armed_;
    }
    bool armed() const noexcept {return armed_;}
    bool wait() noexcept {
        if(!armed_)return false;
        // Replace just one existing millisecond of idle polling. Never
        // wait indefinitely for the driver or block publication.
        const auto state=WaitForSingleObject(ready_,1);
        if(state==WAIT_FAILED)context_.Reset();
        if(state!=WAIT_TIMEOUT)armed_=false;
        return state==WAIT_OBJECT_0;
    }
};
} // namespace vr
