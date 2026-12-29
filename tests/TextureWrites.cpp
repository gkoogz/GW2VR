// Experimental observers on the public D3D11 immediate context. Use
// the SDK's named method signatures, including the extended interfaces.
// No draw arguments change. The motion host always measures against
// every byte in the ordinary GPU transfer before trusting a prediction.
#define CINTERFACE
#define D3D11_NO_HELPERS
#include <initguid.h>
#include <d3d11_4.h>
#include "TextureWrites.h"
#include "../src/host/Abi.h"
#include <algorithm>
#include <array>
#include <unordered_map>
#include <new>
#include <type_traits>
#include <utility>

namespace vr::texture {
namespace {
// The table is render-thread owned. Reject a run immediately if a second
// thread issues writes on that same context. Other devices and deferred
// contexts are independent. A command list execution invalidates all.
std::atomic<void*> active{};
std::atomic<DWORD> owner{};
std::atomic<bool> poisoned{};
ID3D11DeviceContext* installed{};
struct Entry { uint64_t id,revision,touched; size_t bytes; };
struct Table {
    std::unordered_map<IUnknown*,Entry> source;
    uint64_t epoch{},next{},floor{},tick{};
    size_t retained{};
    static constexpr size_t cap=size_t(384)<<20;
    static constexpr size_t limit=4096;
    // A pin prevents address reuse for the precise COM identity of a
    // texture. Release when cold, on restart or when leaving the world.
    void prune(bool all) noexcept {
        for(auto it=source.begin();it!=source.end();) {
            if(!all && tick-it->second.touched<=6) {++it;continue;}
            auto* pin=it->first;
            retained-=it->second.bytes;
            it=source.erase(it);
            pin->lpVtbl->Release(pin);
            if(!all)++counts.expired;
        }
    }
    ~Table(){prune(true);}
};
// No COM releases from static destructors after the driver has stopped.
Table* table{};
uint64_t nextEpoch{};
bool accepting(void* ctx) noexcept {
    if(active.load(std::memory_order_acquire)!=ctx || !ctx || poisoned.load(std::memory_order_relaxed))return false;
    if(GetCurrentThreadId()!=owner.load(std::memory_order_relaxed)) {
        poisoned.store(true,std::memory_order_release);++counts.foreign;
        return false;
    }
    return true;
}
void note(void* ctx,ID3D11Resource* dst) noexcept {
    if(!dst || !accepting(ctx))return;
    D3D11_RESOURCE_DIMENSION dimension{};
    dst->lpVtbl->GetType(dst,&dimension);
    if(dimension!=D3D11_RESOURCE_DIMENSION_TEXTURE2D)return;
    IUnknown* key{};
    if(FAILED(dst->lpVtbl->QueryInterface(dst,IID_IUnknown,reinterpret_cast<void**>(&key))) || !key) {
        poisoned=true;return;
    }
    const auto it=table->source.find(key);
    if(it!=table->source.end()) {
        it->second.revision=++table->next;
        ++counts.invalidated;
    }
    key->lpVtbl->Release(key);
}
void note(void* ctx,ID3D11View* view) noexcept {
    if(!view || !accepting(ctx))return;
    ID3D11Resource* resource{};
    view->lpVtbl->GetResource(view,&resource);
    if(resource) {
        note(ctx,resource);
        resource->lpVtbl->Release(resource);
    } else poisoned=true;
}
void note(void* ctx,ID3D11CommandList*) noexcept {
    if(accepting(ctx)) {
        table->floor=++table->next;
        ++counts.lists;
    }
}
// Each intercepted method has a destination (or a command list) as
// its first argument. Map/Unmap cover writes through a default mapping.
// Invalidating a read-only, predicated or unsuccessful write is safe.
template<auto Member,class Signature> struct Observe;
template<auto Member,class R,class C,class First,class... Rest>
struct Observe<Member,R (STDMETHODCALLTYPE*)(C*,First,Rest...)> {
    using Fn=R (STDMETHODCALLTYPE*)(C*,First,Rest...);
    static inline Fn original{};
    static R STDMETHODCALLTYPE call(C* ctx,First dst,Rest... args) noexcept {
        note(ctx,dst);
        return original(ctx,dst,args...);
    }
};
std::array<void*,16> hooks{};
size_t used{};
template<auto Member,class V>
bool observe(AddonAPI_t* api,const V* methods) noexcept {
    using F=Observe<Member,std::decay_t<decltype(std::declval<V>().*Member)>>;
    auto* target=reinterpret_cast<void*>(methods->*Member);
    if(!target || used==hooks.size() ||
        api->MinHook_Create(target,reinterpret_cast<void*>(&F::call),reinterpret_cast<void**>(&F::original))!=MH_OK)return false;
    if(api->MinHook_Enable(target)!=MH_OK){api->MinHook_Remove(target);return false;}
    hooks[used++]=target;
    return true;
}
template<class I> bool sameInterface(ID3D11DeviceContext* ctx,REFIID iid) {
    I* probe{};
    const auto hr=ctx->lpVtbl->QueryInterface(ctx,iid,reinterpret_cast<void**>(&probe));
    if(hr==E_NOINTERFACE)return true;
    if(FAILED(hr) || !probe)return false;
    const bool ok=static_cast<void*>(ctx)==probe;
    probe->lpVtbl->Release(probe);
    return ok;
}
}
void stop() noexcept {
    active.store(nullptr,std::memory_order_release);
    if(table && owner.load()==GetCurrentThreadId()) {
        delete table;
        table=nullptr;
    }
}
void close(AddonAPI_t* api) noexcept {
    stop();
    installed=nullptr;
    while(used){
        auto target=hooks[--used];
        api->MinHook_Disable(target);
        api->MinHook_Remove(target);
    }
}
bool listen(AddonAPI_t* api,ID3D11DeviceContext* ctx) noexcept {
    if(installed || !ctx || ctx->lpVtbl->GetType(ctx)!=D3D11_DEVICE_CONTEXT_IMMEDIATE ||
       !api || !api->MinHook_Create || !api->MinHook_Enable || !api->MinHook_Disable || !api->MinHook_Remove ||
       !sameInterface<ID3D11DeviceContext2>(ctx,IID_ID3D11DeviceContext2) ||
       !sameInterface<ID3D11DeviceContext3>(ctx,IID_ID3D11DeviceContext3) ||
       !sameInterface<ID3D11DeviceContext4>(ctx,IID_ID3D11DeviceContext4))return false;
    ID3D11DeviceContext1* one{};
    if(FAILED(ctx->lpVtbl->QueryInterface(ctx,IID_ID3D11DeviceContext1,reinterpret_cast<void**>(&one))) ||
       !one)return false;
    using Base=ID3D11DeviceContextVtbl;
    using More=ID3D11DeviceContext1Vtbl;
    const auto* base=ctx->lpVtbl;
    const auto* extra=one->lpVtbl;
    const bool ok=static_cast<void*>(one)==ctx &&
        observe<&Base::CopyResource>(api,base) && observe<&Base::CopySubresourceRegion>(api,base) &&
        observe<&Base::UpdateSubresource>(api,base) && observe<&Base::Map>(api,base) &&
        observe<&Base::Unmap>(api,base) && observe<&Base::ResolveSubresource>(api,base) &&
        observe<&Base::ExecuteCommandList>(api,base) &&
        observe<&More::CopySubresourceRegion1>(api,extra) && observe<&More::UpdateSubresource1>(api,extra) &&
        observe<&More::DiscardResource>(api,extra) && observe<&More::DiscardView>(api,extra) &&
        observe<&More::DiscardView1>(api,extra);
    one->lpVtbl->Release(one);
    if(!ok){close(api);return false;}
    installed=ctx;
    return true;
}
bool start(ID3D11DeviceContext* ctx) noexcept {
    stop();
    if(!ctx || installed!=ctx || table || !counts.requested)return false;
    try {table=new Table;} catch(...){return false;}
    table->epoch=++nextEpoch;
    owner=GetCurrentThreadId();poisoned=false;
    active.store(ctx,std::memory_order_release);
    ++counts.armed;
    return true;
}
void frame() noexcept {
    if(!active.load() || owner!=GetCurrentThreadId())return;
    if((++table->tick&1u)==0)table->prune(false);
}
SourceRevision version(ID3D11DeviceContext* ctx,ID3D11Texture2D* src,
                       const D3D11_TEXTURE2D_DESC& d,UINT stride) noexcept {
    if(!accepting(ctx) || !src)return {};
    ++counts.probes;
    // No writable binding, CPU access, shared resources, generated mips,
    // tiled memory, planes, arrays or render targets. Only ordinary BC
    // materials already accepted by BlockPublisher reach this call.
    if(d.Usage!=D3D11_USAGE_DEFAULT || d.BindFlags!=D3D11_BIND_SHADER_RESOURCE ||
       d.ArraySize!=1 || d.SampleDesc.Count!=1 || d.CPUAccessFlags || d.MiscFlags ||
       !d.Width || !d.Height || !d.MipLevels || d.MipLevels>15 || (stride!=8 && stride!=16))return {};
    switch(d.Format) {
    case DXGI_FORMAT_BC1_TYPELESS:case DXGI_FORMAT_BC1_UNORM:case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC4_TYPELESS:case DXGI_FORMAT_BC4_UNORM:case DXGI_FORMAT_BC4_SNORM:
        if(stride!=8)return {};
        break;
    case DXGI_FORMAT_BC2_TYPELESS:case DXGI_FORMAT_BC2_UNORM:case DXGI_FORMAT_BC2_UNORM_SRGB:
    case DXGI_FORMAT_BC3_TYPELESS:case DXGI_FORMAT_BC3_UNORM:case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC5_TYPELESS:case DXGI_FORMAT_BC5_UNORM:case DXGI_FORMAT_BC5_SNORM:
        if(stride!=16)return {};
        break;
    default:return {};
    }
    IUnknown* key{};
    if(FAILED(src->lpVtbl->QueryInterface(src,IID_IUnknown,reinterpret_cast<void**>(&key))) || !key)return {};
    auto it=table->source.find(key);
    if(it==table->source.end()) {
        size_t bytes=0;
        for(UINT i=0;i<d.MipLevels;++i)bytes+=size_t(stride)*std::max(1u,((d.Width>>i)+3)/4)*
                                                           std::max(1u,((d.Height>>i)+3)/4);
        if(table->source.size()>=Table::limit || bytes>Table::cap-table->retained) {
            key->lpVtbl->Release(key);++counts.budget;return {};
        }
        try {
            it=table->source.emplace(key,Entry{++table->next,1,table->tick,bytes}).first;
        } catch(...) {key->lpVtbl->Release(key);return {};}
        table->retained+=bytes;
        if(counts.peak.load()<table->retained)counts.peak.store(table->retained);
    } else {
        key->lpVtbl->Release(key);
        it->second.touched=table->tick;
    }
    ++counts.tracked;
    return {table->epoch,it->second.id,std::max(table->floor,it->second.revision)};
}
} // namespace vr::texture
