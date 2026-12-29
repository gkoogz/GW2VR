#pragma once
#ifndef GW2VR_TEST_PAIR_TIMELINE
#error "Only for the guarded world-pair experiment"
#endif
#include <d3d11_4.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace vr::audit {
// Owned only by the world worker. Keep timing and fence metadata here,
// never references to payloads that may already have been displayed.
template<class T> class PairFifo {
public:
    static constexpr unsigned capacity=2;
    unsigned size() const noexcept {return size_;}
    bool empty() const noexcept {return !size_;}
    bool full() const noexcept {return size_==capacity;}
    T& front() noexcept {return *slots_[head_];}
    const T& front() const noexcept {return *slots_[head_];}
    T& back() noexcept {return *slots_[(head_+size_-1)%capacity];}
    const T& back() const noexcept {return *slots_[(head_+size_-1)%capacity];}
    template<class... Args> bool emplace(Args&&... args) {
        if(full())return false;
        slots_[(head_+size_)%capacity].emplace(std::forward<Args>(args)...);
        ++size_;
        return true;
    }
    bool push(const T& value) {return emplace(value);}
    bool push(T&& value) {return emplace(std::move(value));}
    bool pop() noexcept {
        if(empty())return false;
        slots_[head_].reset();
        head_=(head_+1)%capacity;
        --size_;
        return true;
    }
private:
    std::array<std::optional<T>,capacity> slots_{};
    unsigned head_{},size_{};
};

namespace pair_detail {
// No shared fence handle, cross-device Wait, or calls on the immediate
// context from the headset. Only the worker initializes and signals.
struct DeviceFence {
    Microsoft::WRL::ComPtr<ID3D11Device5> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext4> context;
    Microsoft::WRL::ComPtr<ID3D11Fence> fence;
    HRESULT init(ID3D11Device* d,ID3D11DeviceContext* ctx) noexcept {
        if(!d || !ctx)return E_POINTER;
        if((d->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED) ||
           ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return E_INVALIDARG;
        Microsoft::WRL::ComPtr<ID3D11Device> owner;
        ctx->GetDevice(&owner);
        if(owner.Get()!=d)return E_INVALIDARG;
        HRESULT hr=d->QueryInterface(IID_PPV_ARGS(&device));
        if(FAILED(hr))return hr;
        hr=ctx->QueryInterface(IID_PPV_ARGS(&context));
        if(FAILED(hr))return hr;
        return device->CreateFence(0,D3D11_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence));
    }
    HRESULT signal(uint64_t ticket) noexcept {return context->Signal(fence.Get(),ticket);}
    uint64_t completed() const noexcept {return fence->GetCompletedValue();}
    HRESULT removal() const noexcept {return device->GetDeviceRemovedReason();}
};

template<class Backend> class Timeline {
    struct State {
        Backend backend;
        std::atomic<uint64_t> issued{};
        std::atomic<HRESULT> error{S_OK};
        std::atomic<bool> lost{};
        void fail(HRESULT hr,bool fatal) noexcept {
            if(fatal) {
                lost.store(true);
                error.store(hr);
            } else {
                HRESULT ok=S_OK;
                error.compare_exchange_strong(ok,hr);
            }
        }
    };
    std::shared_ptr<State> active_;
    std::atomic_flag claimed_=ATOMIC_FLAG_INIT;
    std::atomic<HRESULT> setup_{S_FALSE};
public:
    // A timeline never restarts its counter. The owning WorldThread
    // outlives display calls and joins its worker before destruction.
    // A poll retains the complete backend even if close races that poll.
    template<class... Args> bool init(Args&&... args) noexcept {
        if(claimed_.test_and_set())return false;
        try {
            auto s=std::make_shared<State>();
            const auto hr=s->backend.init(std::forward<Args>(args)...);
            if(hr!=S_OK) {setup_=FAILED(hr)?hr:E_FAIL;return false;}
            std::atomic_store(&active_,std::move(s));
            return true;
        } catch(...) {setup_=E_OUTOFMEMORY;return false;}
    }
    void close() noexcept {std::atomic_store(&active_,std::shared_ptr<State>{});}
    HRESULT status() const noexcept {
        auto s=std::atomic_load(&active_);
        return s?s->error.load():setup_.load();
    }
    bool enabled() const noexcept {return status()==S_OK;}
    // A successful mark is an independent ticket. Only a mark after
    // the final stores of BOTH eyes belongs in PairExchange::sent.
    uint64_t signal() noexcept {
        auto s=std::atomic_load(&active_);
        if(!s || s->error.load()!=S_OK || s->lost.load())return 0;
        const uint64_t next=s->issued.load()+1;
        if(next==UINT64_MAX) {s->fail(E_FAIL,false);return 0;}
        const auto hr=s->backend.signal(next);
        if(hr!=S_OK) {
            const auto reason=s->backend.removal();
            if(FAILED(reason))s->fail(reason,true);
            else s->fail(FAILED(hr)?hr:E_FAIL,false);
            return 0;
        }
        s->issued.store(next);
        return next;
    }
    // Older successful signals may still drain after a failed Signal.
    // A loss sentinel or an uncommitted signal never proves completion.
    uint64_t completed() const noexcept {
        auto s=std::atomic_load(&active_);
        if(!s || s->lost.load())return 0;
        const auto value=s->backend.completed();
        if(value==UINT64_MAX) {
            const auto reason=s->backend.removal();
            s->fail(FAILED(reason)?reason:DXGI_ERROR_DEVICE_REMOVED,true);
            return 0;
        }
        return value<=s->issued.load() && !s->lost.load()?value:0;
    }
    template<class Pairs> uint64_t publish(Pairs& pairs) const noexcept {
        const auto value=completed();
        if(value)pairs.readyThrough(value);
        return value;
    }
};
} // namespace pair_detail
using PairTimeline=pair_detail::Timeline<pair_detail::DeviceFence>;
} // namespace vr::audit
