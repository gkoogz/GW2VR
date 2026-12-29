#pragma once
#ifdef GW2VR_TEST_DRAW_BINDINGS
#include <d3d11_1.h>
#include <wrl/client.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <type_traits>

namespace vr {
// An invocation starts after DrawCensus has checked the current VS, RT
// and depth view. Only the synchronous callback may borrow these owners.
// A depth writer may move its checked PS here until that callback returns.
// Never store a binding in the capture ring, a packet or a thread cache.
struct DrawBindings {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Invocation {
        ID3D11DeviceContext* const context;
        const Ptr<ID3D11RenderTargetView>& target;
        const Ptr<ID3D11DepthStencilView>& depth;
        const bool pilot;
        Ptr<ID3D11PixelShader> pixel;
        DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
        bool admitted{},material{};
        unsigned targets{},pixels{};
        Invocation(ID3D11DeviceContext* c,const Ptr<ID3D11RenderTargetView>& rt,
                   const Ptr<ID3D11DepthStencilView>& z,bool use) noexcept
            :context(c),target(rt),depth(z),pilot(use) {}
        Invocation(const Invocation&)=delete;
        Invocation& operator=(const Invocation&)=delete;
        bool current(ID3D11DeviceContext* c) const noexcept {
            return pilot && c && context==c && target && depth;
        }
        bool opaque(ID3D11DeviceContext* c) const noexcept {
            return current(c) && pixel &&
                (format==DXGI_FORMAT_B8G8R8A8_UNORM || format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
        }
    };

    // Borrow just the PS. All other inputs use exactly the selected
    // provider, including a retry after a failed polished material.
    template<class Inputs> struct PixelInputs {
        Inputs& provider;
        const Ptr<ID3D11PixelShader>& checked;
        const auto& shader() const noexcept {return checked;}
        decltype(auto) context(UINT mask) {return provider.context(mask);}
        decltype(auto) device() {return provider.device();}
        decltype(auto) buffer(ID3D11DeviceContext1* c,UINT i,UINT mask,UINT& first,UINT& count) {
            return provider.buffer(c,i,mask,first,count);
        }
        decltype(auto) sampler(UINT i,UINT mask) {return provider.sampler(i,mask);}
        decltype(auto) view(UINT i,UINT mask) {return provider.view(i,mask);}
    };

    using Count=std::atomic<unsigned long long>;
    struct Arm { Count draws{},admit{},material{},ns{}; };
    std::atomic<bool> enabled{},split{};
    Arm control,pilot;
    Count targets{},pixels{}; // omitted OM queries, material draws using the checked PS
    static bool choose() noexcept {
        // A separate local stream keeps this independent of BoundRuns.
        static thread_local unsigned state=0xaf751cb3u;
        state^=state<<13;state^=state>>17;state^=state<<5;
        return (state&1)!=0;
    }
    template<class Check>
    bool observe(ID3D11DeviceContext* c,ID3D11VertexShader* vs,const Ptr<ID3D11RenderTargetView>& rt,
                 const Ptr<ID3D11DepthStencilView>& z,Check& check) noexcept {
        if constexpr(!std::is_invocable_v<Check&,ID3D11VertexShader*,Invocation*>) {
            return check(vs); // ordinary descriptor probes do not enter the experiment
        } else {
            constexpr auto relaxed=std::memory_order_relaxed;
            const bool paired=split.load(relaxed);
            if(!paired && !enabled.load(relaxed)) return check(vs,nullptr);
            const bool use=!paired || choose();
            using Clock=std::chrono::steady_clock;
            auto& arm=use?pilot:control;
            Invocation invocation(c,rt,z,use);
            const auto begin=Clock::now();
            const bool ok=check(vs,&invocation);
            invocation.pixel.Reset(); // charge the delayed release to the pilot
            const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-begin).count();
            arm.ns.fetch_add(ns,relaxed);
            arm.admit.fetch_add(unsigned(invocation.admitted),relaxed);
            arm.material.fetch_add(unsigned(invocation.material),relaxed);
            arm.draws.fetch_add(1,relaxed);
            if(invocation.targets) targets.fetch_add(invocation.targets,relaxed);
            if(invocation.pixels) pixels.fetch_add(invocation.pixels,relaxed);
            return ok;
        }
    }
    static void header(FILE* f) {
        std::fputs(" dbControlDraws dbControlAdmit dbControlMaterial dbControlUs"
                   " dbPilotDraws dbPilotAdmit dbPilotMaterial dbPilotUs dbTargets dbPixels",f);
    }
    void record(FILE* f) const {
        auto write=[&](const Arm& a) {
            std::fprintf(f," %llu %llu %llu %llu",a.draws.load(),a.admit.load(),a.material.load(),(a.ns.load()+500)/1000);
        };
        write(control);write(pilot);
        std::fprintf(f," %llu %llu",targets.load(),pixels.load());
    }
};
inline DrawBindings drawBindings;
} // namespace vr
#endif
