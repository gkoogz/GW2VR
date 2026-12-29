#pragma once
#ifdef GW2VR_TEST_BOUND_RUNS
#include <d3d11_1.h>
#include <wrl/client.h>
#include <atomic>
#include <chrono>

namespace vr {
struct BoundRuns {
    using Count=std::atomic<unsigned long long>;
    std::atomic<bool> enabled{};
    std::atomic<bool> split{};
    Count draws{},requests{},calls{},slots{};
    struct Arm {Count draws{},ns{},good{},surface{};};
    Arm pilot,control;
    // Randomize within a frame so both paths see the same camera
    // motion and the same mix of crowds. Never use the game's RNG.
    static bool choose() noexcept {
        static thread_local unsigned state=0x6b253fb1u;
        state^=state<<13;
        state^=state>>17;
        state^=state<<5;
        return (state&1)!=0;
    }
    template<class F>
    void sample(bool grouped,bool surface,F&& fn) {
        using Clock=std::chrono::steady_clock;
        Arm& a=grouped?pilot:control;
        auto begin=Clock::now();
        const bool good=fn();
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-begin).count();
        a.ns.fetch_add(ns,std::memory_order_relaxed);
        a.good.fetch_add(unsigned(good),std::memory_order_relaxed);
        a.surface.fetch_add(unsigned(surface),std::memory_order_relaxed);
        a.draws.fetch_add(1,std::memory_order_relaxed);
    }
    void reset() noexcept {draws=0;requests=0;calls=0;slots=0;}
};
inline BoundRuns boundRuns;

// One MaterialCapture::sample, including its possible fallback. Only
// binding queries are shared. The caller still validates and stages each
// input in the original order. No resource contents are cached here.
class BoundInputs {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    template<class T,UINT N> struct Slots {
        Ptr<T> values[N];
        UINT loaded{}; // distinguish a queried null from an unqueried slot
    };
    ID3D11DeviceContext* c_;
    Ptr<ID3D11PixelShader> shader_;
    Ptr<ID3D11DeviceContext1> context_;
    Ptr<ID3D11Device> device_;
    bool shaderRead_{},contextRead_{},deviceRead_{};
    Slots<ID3D11Buffer,4> buffers_;
    Slots<ID3D11SamplerState,16> samplers_;
    Slots<ID3D11ShaderResourceView,16> views_;
    UINT first_[4]{},count_[4]{};
    unsigned requests_{},calls_{},slots_{};

    template<class T,UINT N,class Get>
    const Ptr<T>& read(Slots<T,N>& set,UINT i,UINT mask,Get get) noexcept {
        ++requests_;
        if(!(set.loaded&(1u<<i))) {
            // Read just the occupied run containing this slot. A request
            // for t14 can precede t13, so extend in both directions.
            const UINT fresh=mask&~set.loaded;
            UINT begin=i,end=i+1;
            while(begin && (fresh&(1u<<(begin-1)))) --begin;
            while(end<N && (fresh&(1u<<end))) ++end;
            T* raw[N]{};
            get(begin,end-begin,raw);
            // Every returned slot owns one reference, even for aliases.
            // Attach into empty owners before any subsequent early return.
            for(UINT j=begin;j<end;++j) set.values[j].Attach(raw[j-begin]);
            set.loaded|=(1u<<end)-(1u<<begin);
            ++calls_;
            slots_+=end-begin;
        }
        return set.values[i];
    }
public:
    explicit BoundInputs(ID3D11DeviceContext* c) noexcept : c_(c) {}
    BoundInputs(const BoundInputs&)=delete;
    BoundInputs& operator=(const BoundInputs&)=delete;
    ~BoundInputs() {
        // Count only requests actually reached, including retries. Calls
        // count D3D queries and slots include any prefetched but unused ones.
        boundRuns.draws.fetch_add(1,std::memory_order_relaxed);
        boundRuns.requests.fetch_add(requests_,std::memory_order_relaxed);
        boundRuns.calls.fetch_add(calls_,std::memory_order_relaxed);
        boundRuns.slots.fetch_add(slots_,std::memory_order_relaxed);
    }
    const Ptr<ID3D11PixelShader>& shader() noexcept {
        ++requests_;
        if(!shaderRead_) {c_->PSGetShader(&shader_,nullptr,nullptr);shaderRead_=true;++calls_;}
        return shader_;
    }
    const Ptr<ID3D11DeviceContext1>& context(UINT mask) noexcept {
        if(mask) {
            ++requests_;
            if(!contextRead_) {c_->QueryInterface(IID_PPV_ARGS(&context_));contextRead_=true;++calls_;}
        }
        return context_;
    }
    const Ptr<ID3D11Device>& device() noexcept {
        ++requests_;
        if(!deviceRead_) {c_->GetDevice(&device_);deviceRead_=true;++calls_;}
        return device_;
    }
    const Ptr<ID3D11Buffer>& buffer(ID3D11DeviceContext1* newer,UINT i,UINT mask,
                                   UINT& first,UINT& count) noexcept {
        const auto& cb=read(buffers_,i,mask,[&](UINT start,UINT n,ID3D11Buffer** out) {
            if(newer) newer->PSGetConstantBuffers1(start,n,out,first_+start,count_+start);
            else c_->PSGetConstantBuffers(start,n,out);
        });
        first=first_[i];count=count_[i];
        return cb;
    }
    const Ptr<ID3D11SamplerState>& sampler(UINT i,UINT mask) noexcept {
        return read(samplers_,i,mask,[&](UINT start,UINT n,ID3D11SamplerState** out) {
            c_->PSGetSamplers(start,n,out);
        });
    }
    const Ptr<ID3D11ShaderResourceView>& view(UINT i,UINT mask) noexcept {
        return read(views_,i,mask,[&](UINT start,UINT n,ID3D11ShaderResourceView** out) {
            c_->PSGetShaderResources(start,n,out);
        });
    }
};
} // namespace vr
#endif
