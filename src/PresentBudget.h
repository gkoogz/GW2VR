#pragma once
#include <d3d11.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

namespace vr {
// Only change the current game device's flip queue while driving the VR
// camera. Separate devices (including the XR renderer) do not share it.
// A waitable chain manages its own budget. Never borrow its wait handle.
class PresentBudget {
    Microsoft::WRL::ComPtr<IDXGIDevice1> queue_;
    ID3D11Device* seen_{};
    IDXGISwapChain* chain_{};
    UINT previous_{},applied_{};
public:
    PresentBudget()=default;
    PresentBudget(const PresentBudget&)=delete;
    PresentBudget& operator=(const PresentBudget&)=delete;
    ~PresentBudget(){clear();}
    void clear() noexcept {
        UINT value{};
        // Leave newer decisions by the game or another add-on alone.
        if(applied_ && queue_ && SUCCEEDED(queue_->GetMaximumFrameLatency(&value)) && value==applied_)
            queue_->SetMaximumFrameLatency(previous_);
        queue_.Reset();
        previous_=applied_=0;
        seen_=nullptr;
        chain_=nullptr;
    }
    void update(ID3D11Device* device,IDXGISwapChain* swap,bool active) noexcept {
        if(!active || !swap || !device) {if(seen_) clear();return;}
        if(device==seen_ && swap==chain_) return;
        DXGI_SWAP_CHAIN_DESC desc{};
        if(FAILED(swap->GetDesc(&desc))) {clear();return;}
        acquire(device,desc.Flags);
        chain_=swap;
    }
    void acquire(ID3D11Device* device,UINT flags) noexcept {
        clear();
        seen_=device;
        if(!device || (flags&DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) ||
           FAILED(device->QueryInterface(IID_PPV_ARGS(&queue_))) ||
           FAILED(queue_->GetMaximumFrameLatency(&previous_)) || previous_==1 || previous_>16) return;
        if(SUCCEEDED(queue_->SetMaximumFrameLatency(1))) applied_=1;
    }
    UINT limit() const noexcept {return applied_;}
    UINT initial() const noexcept {return previous_;}
};
} // namespace vr
