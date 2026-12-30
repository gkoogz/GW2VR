#pragma once
#ifdef GW2VR_TEST_PAIR_TIMELINE
#include "PairLead.h"
#endif
#include <d3d11_4.h>
#include <wrl/client.h>
#include <chrono>
#include <array>
#include <cstdio>
#include <limits>

namespace vr::audit {
// The test display has two swap images. A CPU submission is not a
// displayed pair. Make the next pose wait for the older of those images
// to finish on the GPU before beginning another frame. The real compositor
// already owns swapchain retirement. This class never runs in a release.
class DisplayQueue {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11DeviceContext4> context_;
    Ptr<ID3D11Fence> fence_;
    HANDLE ready_{};
    UINT64 serial_{};
    unsigned high_{},waits_{};
    double total_{},max_{};
public:
    DisplayQueue()=default;
    DisplayQueue(const DisplayQueue&)=delete;
    DisplayQueue& operator=(const DisplayQueue&)=delete;
    ~DisplayQueue() {reset();}
    void reset() noexcept {
        fence_.Reset();context_.Reset();
        if(ready_) CloseHandle(ready_);
        ready_=nullptr;serial_=high_=waits_=0;total_=max_=0;
    }
    bool init(ID3D11Device* device) noexcept {
        reset();
        Ptr<ID3D11Device5> newer;
        if(!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&newer))) ||
           FAILED(newer->CreateFence(0,D3D11_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence_)))) return false;
        Ptr<ID3D11DeviceContext> ctx;
        device->GetImmediateContext(&ctx);
        if(!ctx || FAILED(ctx.As(&context_))) return false;
        ready_=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        return ready_!=nullptr;
    }
    bool released() noexcept {
        if(!context_ || !ready_ || FAILED(context_->Signal(fence_.Get(),serial_+1))) return false;
        ++serial_;
        context_->Flush();
        return true;
    }
    bool available(bool drain=false) noexcept {
        if(!serial_) return true;
        const auto completed=fence_->GetCompletedValue();
        if(completed>serial_) return false; // includes device removal
        high_=std::max(high_,unsigned(serial_-completed));
        const auto target=drain?serial_:serial_-1;
        if(completed>=target) return true;
        const auto start=std::chrono::steady_clock::now();
        if(FAILED(fence_->SetEventOnCompletion(target,ready_)) ||
           WaitForSingleObject(ready_,1000)!=WAIT_OBJECT_0) return false;
        const auto after=fence_->GetCompletedValue();
        if(after<target || after>serial_) return false;
        const double delta=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        ++waits_;total_+=delta;max_=std::max(max_,delta);
#ifdef GW2VR_TEST_PAIR_TIMELINE
        if(!drain) {
            ++pairLead.displayWaits;
            pairLead.displayUs+=PairLead::us(delta);
        }
#endif
        return true;
    }
    UINT64 retired() const noexcept {return fence_?fence_->GetCompletedValue():0;}
    // The optional one-slot deadline test looks only at the signal already
    // emitted for the previous submission. Do not flush or read an image.
    bool pending() const noexcept {return serial_ && retired()<serial_;}
    unsigned peak() const noexcept {return high_;}
    void report(FILE* stream) const noexcept {
        if(stream) std::fprintf(stream,"submitted retired peak waits totalMs maxMs\n%llu %llu %u %u %.4f %.4f\n",
            serial_,retired(),high_,waits_,total_,max_);
    }
};
} // namespace vr::audit
