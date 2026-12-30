#pragma once
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_TEST_WORLD_SPLIT)
#error "World queue measurements are for the guarded simulator only"
#endif
#include <atomic>
#include <d3d11_4.h>
#include <wrl/client.h>
#include <chrono>

namespace vr::audit {
// Limit recorded work on the worker's device. Never put an event in the
// display or game queue. These tickets do not publish or own an eye image.
struct BatchTotals {
    std::atomic<unsigned> depth{},pushed{},waits{},errors{},micros{};
    void arm(unsigned n) noexcept {depth=n;pushed=waits=errors=micros=0;}
};
inline BatchTotals batchTotals;

class WorkerSlots {
    using Clock=std::chrono::steady_clock;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext4> context_;
    Microsoft::WRL::ComPtr<ID3D11Fence> fence_;
    HANDLE wake_{};
    uint64_t sent_{};
    bool failed_{},running_{};
    unsigned eyes_{},depth_{};
    void fail() noexcept {
        running_=false;failed_=true;++batchTotals.errors;
    }
    bool open(ID3D11DeviceContext* c) noexcept {
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        Microsoft::WRL::ComPtr<ID3D11Device5> d;
        c->GetDevice(&device);
        if(!device || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE ||
            FAILED(device.As(&d)) || FAILED(c->QueryInterface(IID_PPV_ARGS(&context_))) ||
            FAILED(d->CreateFence(0,D3D11_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence_))))return false;
        wake_=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        return wake_!=nullptr;
    }
public:
    WorkerSlots()=default;
    WorkerSlots(const WorkerSlots&)=delete;
    WorkerSlots& operator=(const WorkerSlots&)=delete;
    ~WorkerSlots(){
        fence_.Reset();context_.Reset();
        if(wake_)CloseHandle(wake_);
    }
    bool begin(ID3D11DeviceContext* c,bool live) noexcept {
        eyes_=0;depth_=batchTotals.depth.load(std::memory_order_relaxed);
        running_=false;
        if(!depth_ || !live || failed_ || !c)return false;
        if(!wake_ && !open(c)) {fail();return false;}
        running_=true;
        return true;
    }
    bool active() const noexcept {return running_;}
    // Complete reference, solid geometry, light, and the whole first
    // eye. The last packet retains the normal pair completion mechanism.
    bool send(unsigned part) noexcept {
        if(part!=7 && part!=9 && part!=13 && part!=21)return false;
        if(part==21 && ++eyes_>=2)return false;
        // Commit this group first so work can overlap while the CPU waits.
        if(sent_==UINT64_MAX-1 || context_->Signal(fence_.Get(),sent_+1)!=S_OK) {
            fail();context_->Flush();return true;
        }
        ++sent_;++batchTotals.pushed;
        context_->Flush();
        return true;
    }
    void room() noexcept {
        if(!running_ || sent_<depth_)return;
        const auto target=sent_-(depth_-1);
        const auto done=fence_->GetCompletedValue();
        if(done==UINT64_MAX) {fail();return;}
        if(done>=target)return;
        ++batchTotals.waits;
        const auto start=Clock::now();
        if(fence_->SetEventOnCompletion(target,wake_)!=S_OK ||
           WaitForSingleObject(wake_,32)!=WAIT_OBJECT_0) {fail();return;}
        const auto value=fence_->GetCompletedValue();
        if(value<target || value==UINT64_MAX) {fail();return;}
        batchTotals.micros+=unsigned(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count());
    }
};
} // namespace vr::audit
