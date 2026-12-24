#pragma once
#include <d3d11_4.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

namespace vr {
// Learns when the GPU has finished a capture without asking the driver again
// and again. The producer thread owns every D3D call. A small thread sleeps on
// plain Windows events and only writes down when each one fired. It is a hint:
// the caller still confirms its own query before reading anything.
class CompletionSignal {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr unsigned slots=4;
    struct Slot {
        HANDLE event{};
        std::atomic<uint64_t> value{},fired{};
        std::atomic<double> at{};
    };
    std::array<Slot,slots> slots_;
    HANDLE stop_{};
    std::thread waiter_;
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11Fence> fence_;
    Ptr<ID3D11DeviceContext4> ctx_;
    uint64_t next_{};
    const Slot* current_{};
    uint64_t wanted_{};
    bool failed_{};
    static double now() noexcept {
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void wait() noexcept {
        HANDLE all[slots+1]{stop_};
        for(unsigned i=0;i<slots;++i) all[i+1]=slots_[i].event;
        for(;;) {
            const auto hit=WaitForMultipleObjects(slots+1,all,FALSE,INFINITE)-WAIT_OBJECT_0;
            if(!hit || hit>slots) return;
            auto& s=slots_[hit-1];
            s.at.store(now(),std::memory_order_relaxed);
            s.fired.store(s.value.load(std::memory_order_acquire),std::memory_order_release);
        }
    }
    bool create(ID3D11Device* device,ID3D11DeviceContext* ctx) {
        Ptr<ID3D11Device5> newer;
        if(FAILED(device->QueryInterface(IID_PPV_ARGS(&newer))) ||
           FAILED(ctx->QueryInterface(IID_PPV_ARGS(&ctx_))) ||
           FAILED(newer->CreateFence(0,D3D11_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence_)))) return false;
        stop_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        bool ok=stop_!=nullptr;
        for(auto& s:slots_) {
            s.event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
            ok&=s.event!=nullptr;
            s.value=s.fired=0;
        }
        if(!ok) return false;
        waiter_=std::thread([this]{wait();});
        SetThreadPriority(waiter_.native_handle(),THREAD_PRIORITY_ABOVE_NORMAL);
        device_=device;
        next_=0;
        return true;
    }
public:
    CompletionSignal()=default;
    CompletionSignal(const CompletionSignal&)=delete;
    CompletionSignal& operator=(const CompletionSignal&)=delete;
    ~CompletionSignal() {close();}
#ifdef GW2VR_TEST_SIGNAL
    static inline bool refuse{};   // stands in for a driver without fences
#endif
    // Call right after the last command of a capture, before the flush.
    bool arm(ID3D11DeviceContext* ctx) noexcept {
        forget();
        if(!ctx || failed_) return false;
        try {
            Ptr<ID3D11Device> device;
            ctx->GetDevice(&device);
            if(device_.Get()!=device.Get()) {
                close();
#ifdef GW2VR_TEST_SIGNAL
                if(refuse) {failed_=true;return false;}
#endif
                if(!create(device.Get(),ctx)) {close();failed_=true;return false;}
            }
        } catch(...) {close();failed_=true;return false;}
        // An event may only be reused after it fired. Otherwise a cancelled
        // capture could announce the next one too early.
        for(auto& s:slots_) if(s.fired.load(std::memory_order_acquire)==s.value.load(std::memory_order_relaxed)) {
            const auto value=next_+1;
            s.value.store(value,std::memory_order_release);
            if(FAILED(fence_->SetEventOnCompletion(value,s.event)) || FAILED(ctx_->Signal(fence_.Get(),value))) {
                close();failed_=true;
                return false;
            }
            next_=value;current_=&s;wanted_=value;
            return true;
        }
        return false;
    }
    void forget() noexcept {current_=nullptr;wanted_=0;}
    bool armed() const noexcept {return current_!=nullptr;}
    bool ready() const noexcept {
        return current_ && current_->fired.load(std::memory_order_acquire)==wanted_;
    }
    double doneAt() const noexcept {return ready()?current_->at.load(std::memory_order_relaxed):0;}
    // A lost device or an unload. The thread only sleeps, so this returns at once.
    void close() noexcept {
        forget();
        if(waiter_.joinable()) {
            SetEvent(stop_);
            waiter_.join();
        }
        // Drop the fence before its events. It may still hold pending ones.
        ctx_.Reset();fence_.Reset();device_.Reset();
        for(auto& s:slots_) {
            if(s.event) CloseHandle(s.event);
            s.event=nullptr;s.value=s.fired=0;
        }
        if(stop_) CloseHandle(stop_);
        stop_=nullptr;
    }
    // A new device deserves a new try.
    void reset() noexcept {close();failed_=false;}
};
} // namespace vr
