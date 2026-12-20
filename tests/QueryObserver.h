#pragma once
// Simulator-only visibility diagnostics. Observe the game's D3D11 immediate
// context. Never request results, flush, replace a predicate or change a call.
#include <atomic>
#include <sstream>
#include <d3d11.h>
#include <wrl/client.h>

namespace queryobserver {
using Context=ID3D11DeviceContext;
using EndFn=void(STDMETHODCALLTYPE*)(Context*,ID3D11Asynchronous*);
using SetFn=void(STDMETHODCALLTYPE*)(Context*,ID3D11Predicate*,BOOL);
inline EndFn endOriginal{};
inline SetFn setOriginal{};
inline void* endTarget{};
inline void* setTarget{};
inline std::atomic<Context*> source{};
inline std::atomic<unsigned> queries{},occlusion{},predicates{},nonQueries{},bound{},unbound{},posts{};
inline void start(Context* ctx) noexcept {
    queries=occlusion=predicates=nonQueries=bound=unbound=posts=0;
    source.store(ctx);
}
inline void stop() noexcept {source.store(nullptr);}
inline void STDMETHODCALLTYPE end(Context* ctx,ID3D11Asynchronous* value) noexcept {
    if(value && ctx && ctx==source.load(std::memory_order_relaxed)) {
        Microsoft::WRL::ComPtr<ID3D11Query> query;
        if(SUCCEEDED(value->QueryInterface(IID_PPV_ARGS(&query))) && query) {
            D3D11_QUERY_DESC desc{};
            query->GetDesc(&desc);
            ++queries;
            if(desc.Query==D3D11_QUERY_OCCLUSION) ++occlusion;
            else if(desc.Query==D3D11_QUERY_OCCLUSION_PREDICATE) ++predicates;
        } else ++nonQueries;
    }
    endOriginal(ctx,value);
}
inline void STDMETHODCALLTYPE set(Context* ctx,ID3D11Predicate* p,BOOL test) noexcept {
    if(ctx && ctx==source.load(std::memory_order_relaxed)) {
        if(p) ++bound;
        else ++unbound;
    }
    setOriginal(ctx,p,test);
}
inline std::string report() {
    std::ostringstream o;
    o<<"D3D11 visibility | End hook "<<(endTarget!=nullptr)<<" | predication hook "<<(setTarget!=nullptr)
     <<" | posts "<<posts.load()<<" | queries "<<queries.load()<<" | occlusion "<<occlusion.load()
     <<" | occlusion predicates "<<predicates.load()<<" | other async "<<nonQueries.load()
     <<" | bound predicates "<<bound.load()<<" | clears "<<unbound.load();
    return o.str();
}
}
