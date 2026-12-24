#pragma once
// Simulator only. Count selected PostRender intervals on the same thread/context
// as PipelineStats. No resource contents, argument buffers or shader bytes
// are read. State getters return references released before forwarding.
#include <d3d11.h>
#include <wrl/client.h>
#include "../src/host/Abi.h"
#include "good_render.h"
#include "AuxiliaryPasses.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <sstream>
#include <string>

namespace passcensus {
namespace detail {
using Context=ID3D11DeviceContext;
using Microsoft::WRL::ComPtr;
enum Family : unsigned { indexedDraw, plain, indexedInstances, instances, automatic,
    indexedIndirect, indirect, familyCount };
inline constexpr const char* familyNames[]={"DrawIndexed","Draw","DrawIndexedInstanced",
    "DrawInstanced","DrawAuto","DrawIndexedInstancedIndirect","DrawInstancedIndirect"};
inline constexpr const char* boundaries[]={"PostRender","After opaque","After decals",
    "Surface end","World finished","Before windows","UI finished","PostRender"};
constexpr unsigned slices=good_render::MOMENT_UI_FINISHED+2;
static_assert(slices==7 && std::size(familyNames)==familyCount);
enum Gate : unsigned { depthOnly, noColorDepth, viewport, topology, stages, sizes,
    buffers, noPixel, unknownCount, candidate, gateCount };
inline constexpr const char* gateNames[]={"depth only","missing RT0 or depth","viewport",
    "topology","VS missing or GS/HS/DS","count or base","missing VB0, layout or VS b0",
    "no PS","auto or indirect","candidate"};
enum Bits : unsigned { vs=1,ps=2,gs=4,hs=8,ds=16,full=32,vb=64,vb1=128,layout=256,cb=512,
    depth=1024,color=2048,offset=4096 };

struct Count {
    uint64_t elements{};
    UINT calls{};
    void add(uint64_t n) noexcept {
        ++calls;
        elements+=std::min(n,UINT64_MAX-elements);
    }
};
struct Slice {
    Count total, byFamily[familyCount]{};
    unsigned end=slices;
};
struct Shape {
    unsigned slice{};
    Family family{};
    D3D11_PRIMITIVE_TOPOLOGY primitive{};
    UINT viewportCount{},w{},h{},targets{},flags{};
    DXGI_FORMAT rt{},z{};
    UINT rtID{},zID{},rtView{},zView{};
    D3D11_COMPARISON_FUNC depthFunc=D3D11_COMPARISON_LESS;
    D3D11_DEPTH_WRITE_MASK depthWrite=D3D11_DEPTH_WRITE_MASK_ALL;
    bool depthEnabled=true;
    bool operator==(const Shape& o) const noexcept {
        return slice==o.slice && family==o.family && primitive==o.primitive &&
            viewportCount==o.viewportCount && w==o.w && h==o.h && targets==o.targets &&
            flags==o.flags && rt==o.rt && z==o.z && rtID==o.rtID && zID==o.zID &&
            rtView==o.rtView && zView==o.zView && depthEnabled==o.depthEnabled &&
            depthFunc==o.depthFunc && depthWrite==o.depthWrite;
    }
};
struct Row {
    Shape key;
    Count count;
    UINT maxInstances{},first{},last{};
};
// Single-frame identities only. Store integer keys, never retain game objects.
struct Ordinals {
    std::array<uintptr_t,256> keys{};
    UINT used{};
    UINT get(const void* p) noexcept {
        if(!p) return 0;
        auto key=reinterpret_cast<uintptr_t>(p);
        for(UINT i=0;i<used;++i) if(keys[i]==key) return i+1;
        if(used==keys.size()) return UINT_MAX;
        keys[used]=key;
        return ++used;
    }
};
struct Binding {
    UINT target{},slot{},format{},calls{};
};
struct Sample {
    DWORD thread{};
    UINT width{},height{},seen{},dropped{},ungrouped{},used{},slice{};
    Slice intervals[slices]{};
    Count gates[gateCount]{}, viable[familyCount]{};
    std::array<Row,256> rows{};
    Ordinals resources,views;
    std::array<Binding,1024> bindings{};
    std::array<UINT,257> instancedCalls{};
    UINT bindingDrops{};
    const char* status="idle";
};
inline Sample sample;
inline Sample initial;
inline bool keepInitial{};
inline AuxiliaryPasses auxiliary;
inline std::atomic<Context*> active{};

inline UINT resourceID(ID3D11View* view) noexcept {
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    return sample.resources.get(resource.Get());
}
inline void inspectBindings(Context* c,UINT target) noexcept {
    if(target>=sample.instancedCalls.size()) { ++sample.bindingDrops; return; }
    ++sample.instancedCalls[target];
    ID3D11ShaderResourceView* srv[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT]{};
    c->PSGetShaderResources(0,UINT(std::size(srv)),srv);
    for(UINT slot=0;slot<std::size(srv);++slot) if(srv[slot]) {
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        srv[slot]->GetDesc(&desc);
        srv[slot]->Release();
        auto& table=sample.bindings;
        const UINT fmt=UINT(desc.Format);
        UINT i=(target*313u+slot*137u+fmt)%UINT(table.size());
        UINT probes=0;
        while(probes<table.size()) {
            auto& b=table[i];
            if(!b.calls) b={target,slot,fmt,0};
            if(b.target==target && b.slot==slot && b.format==fmt) { ++b.calls; break; }
            i=(i+1)%UINT(table.size());
            ++probes;
        }
        if(probes==table.size()) ++sample.bindingDrops;
    }
}

// Match the broad restrictions of DrawCensus and DrawBatch, independent of
// draw family. A candidate still needs shader, layout and binding validation.
inline Gate classify(const Shape& s,UINT n,UINT copies,INT base) noexcept {
    const auto f=s.flags;
    if((f&depth) && !(f&color)) return depthOnly;
    if(!(f&depth) || !(f&color)) return noColorDepth;
    if(!(f&full)) return viewport;
    if(s.primitive!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return topology;
    if(!(f&vs) || (f&(gs|hs|ds))) return stages;
    if(s.family>=automatic) return unknownCount;
    if(!copies || n<6 || n>192000 || n%3 || base<0) return sizes;
    if((f&(vb|layout|cb))!=(vb|layout|cb)) return buffers;
    if(!(f&ps)) return noPixel;
    return candidate;
}
inline UINT extent(float v) noexcept { return v>0 && v<=65536.f ? UINT(v) : 0; }
inline Shape describe(Context* c,Family family) noexcept {
    Shape s{};
    s.family=family;
    s.slice=sample.slice;
    c->IAGetPrimitiveTopology(&s.primitive);
    D3D11_VIEWPORT views[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    s.viewportCount=UINT(std::size(views));
    c->RSGetViewports(&s.viewportCount,views);
    s.w=extent(views[0].Width);s.h=extent(views[0].Height);
    if(views[0].TopLeftX!=0 || views[0].TopLeftY!=0) s.flags|=offset;
    if(s.viewportCount==1 && !(s.flags&offset) && views[0].Width==float(sample.width) &&
       views[0].Height==float(sample.height)) s.flags|=full;
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ComPtr<ID3D11DepthStencilView> z;
    c->OMGetRenderTargets(UINT(std::size(targets)),targets,&z);
    if(targets[0]) {
        D3D11_RENDER_TARGET_VIEW_DESC d{};
        targets[0]->GetDesc(&d);
        s.rt=d.Format; s.flags|=color;
        s.rtView=sample.views.get(targets[0]);
        s.rtID=resourceID(targets[0]);
    }
    for(auto* target:targets) if(target) { ++s.targets; target->Release(); }
    if(z) {
        D3D11_DEPTH_STENCIL_VIEW_DESC d{};
        z->GetDesc(&d);
        s.z=d.Format; s.flags|=depth;
        s.zView=sample.views.get(z.Get());
        s.zID=resourceID(z.Get());
    }
    ComPtr<ID3D11DepthStencilState> depthState;
    c->OMGetDepthStencilState(&depthState,nullptr);
    if(depthState) {
        D3D11_DEPTH_STENCIL_DESC state{};
        depthState->GetDesc(&state);
        s.depthEnabled=state.DepthEnable!=FALSE;
        s.depthWrite=state.DepthWriteMask;
        s.depthFunc=state.DepthFunc;
    }
    ComPtr<ID3D11VertexShader> v;
    ComPtr<ID3D11PixelShader> p;
    ComPtr<ID3D11GeometryShader> g;
    ComPtr<ID3D11HullShader> h;
    ComPtr<ID3D11DomainShader> d;
    c->VSGetShader(&v,nullptr,nullptr);
    c->PSGetShader(&p,nullptr,nullptr);
    c->GSGetShader(&g,nullptr,nullptr);
    c->HSGetShader(&h,nullptr,nullptr);
    c->DSGetShader(&d,nullptr,nullptr);
    if(v) s.flags|=vs;
    if(p) s.flags|=ps;
    if(g) s.flags|=gs;
    if(h) s.flags|=hs;
    if(d) s.flags|=ds;
    ComPtr<ID3D11InputLayout> input;
    ComPtr<ID3D11Buffer> b;
    c->IAGetInputLayout(&input);
    c->VSGetConstantBuffers(0,1,&b);
    if(input) s.flags|=layout;
    if(b) s.flags|=cb;
    ID3D11Buffer* streams[2]{};
    UINT strides[2]{}, offsets[2]{};
    c->IAGetVertexBuffers(0,2,streams,strides,offsets);
    if(streams[0]) {s.flags|=vb;streams[0]->Release();}
    if(streams[1]) {s.flags|=vb1;streams[1]->Release();}
    return s;
}
inline void count(Context* c,Family family,UINT n=0,UINT copies=0,INT base=0,UINT first=0) noexcept {
    if(!c || c!=active.load() || GetCurrentThreadId()!=sample.thread) return;
    if(sample.seen>=20000) { ++sample.dropped; auxiliary.markPartial(); return; }
    ++sample.seen;
    const uint64_t elements=uint64_t(n)*copies;
    auto& part=sample.intervals[sample.slice];
    part.total.add(elements);
    part.byFamily[family].add(elements);
    const auto s=describe(c,family);
    if(family==indexedDraw || family==indexedInstances)
        auxiliary.observe(c,n,first,base,family==indexedInstances,UINT(s.primitive),
            s.rtID,s.zID,s.w,s.h,!!(s.flags&full),!!(s.flags&ps),!!(s.flags&cb),
            s.depthEnabled && s.depthWrite==D3D11_DEPTH_WRITE_MASK_ALL,s.slice<=good_render::MOMENT_WORLD_FINISHED);
    if(family==indexedInstances || family==instances || family==indexedIndirect || family==indirect)
        inspectBindings(c,s.rtID);
    if(!sample.slice) {
        const auto reason=classify(s,n,copies,base);
        sample.gates[reason].add(elements);
        if(reason==candidate) sample.viable[family].add(elements);
    }
    unsigned i=0;
    while(i<sample.used && !(sample.rows[i].key==s)) ++i;
    if(i==sample.rows.size()) { ++sample.ungrouped; return; }
    if(i==sample.used) { ++sample.used; sample.rows[i].key=s; sample.rows[i].first=sample.seen; }
    auto& row=sample.rows[i];
    row.last=sample.seen;
    row.count.add(elements);
    row.maxInstances=std::max(row.maxInstances,copies);
}

// Additional draw families only. DrawIndexed is already observed by DrawSurvey.
inline void (STDMETHODCALLTYPE *origDraw)(Context*,UINT,UINT);
inline void (STDMETHODCALLTYPE *origInstances)(Context*,UINT,UINT,UINT,UINT);
inline void (STDMETHODCALLTYPE *origAuto)(Context*);
inline void (STDMETHODCALLTYPE *origIndexedIndirect)(Context*,ID3D11Buffer*,UINT);
inline void (STDMETHODCALLTYPE *origIndirect)(Context*,ID3D11Buffer*,UINT);
inline void STDMETHODCALLTYPE draw(Context* c,UINT n,UINT first) {
    count(c,plain,n,1);origDraw(c,n,first);
}

inline void STDMETHODCALLTYPE instanced(Context* c,UINT n,UINT copies,UINT first,UINT start) {
    count(c,instances,n,copies);origInstances(c,n,copies,first,start);
}
inline void STDMETHODCALLTYPE drawAuto(Context* c) {
    count(c,automatic);origAuto(c);
}
inline void STDMETHODCALLTYPE drawIndexedIndirect(Context* c,ID3D11Buffer* args,UINT at) {
    count(c,indexedIndirect);origIndexedIndirect(c,args,at);
}
inline void STDMETHODCALLTYPE drawIndirect(Context* c,ID3D11Buffer* args,UINT at) {
    count(c,indirect);origIndirect(c,args,at);
}
struct Hook { void* target{}; EMHStatus status=MH_UNKNOWN; };
inline Hook hooks[familyCount];
template<class F> void attach(AddonAPI_t* api,Family k,void* target,F replacement,F& original) {
    auto& hook=hooks[k];
    if(!target || hook.target) return;
    hook.status=api->MinHook_Create(target,reinterpret_cast<void*>(replacement),reinterpret_cast<void**>(&original));
    if(hook.status!=MH_OK) return;
    hook.status=api->MinHook_Enable(target);
    if(hook.status==MH_OK) hook.target=target;
    else api->MinHook_Remove(target);
}
} // namespace detail

inline void load(AddonAPI_t* api) {
    using namespace detail;
    if(!api || !api->SwapChain || !api->MinHook_Create || !api->MinHook_Enable ||
       !api->MinHook_Disable || !api->MinHook_Remove) return;
    ComPtr<ID3D11Device> dev;
    auto* swap=static_cast<IDXGISwapChain*>(api->SwapChain);
    if(FAILED(swap->GetDevice(IID_PPV_ARGS(&dev))) || !dev) return;
    ComPtr<Context> ctx;
    dev->GetImmediateContext(&ctx);
    if(!ctx) return;
    // ID3D11DeviceContext slots in the Windows SDK's d3d11.h.
    auto** methods=*reinterpret_cast<void***>(ctx.Get());
    attach(api,plain,methods[13],&draw,origDraw);

    attach(api,instances,methods[21],&instanced,origInstances);
    attach(api,automatic,methods[38],&drawAuto,origAuto);
    attach(api,indexedIndirect,methods[39],&drawIndexedIndirect,origIndexedIndirect);
    attach(api,indirect,methods[40],&drawIndirect,origIndirect);
}
inline void indexedInstanced(ID3D11DeviceContext* c,UINT n,UINT copies,INT base,UINT first) noexcept {
    detail::count(c,detail::indexedInstances,n,copies,base,first);
}
inline void indexed(ID3D11DeviceContext* c,UINT n,UINT first,INT base) noexcept {
    detail::count(c,detail::indexedDraw,n,1,base,first);
}
inline void start(IDXGISwapChain* swap,bool extra=false) noexcept {
    using namespace detail;
    active.store(nullptr);
    if(!extra) { auxiliary.reset(); keepInitial=false; }
    else if(!keepInitial) { initial=sample; keepInitial=true; }
    if(!auxiliary.begin()) return;
    sample=Sample{};
    sample.status="device unavailable";
    DXGI_SWAP_CHAIN_DESC desc{};
    ComPtr<ID3D11Device> dev;
    if(!swap || FAILED(swap->GetDesc(&desc)) || FAILED(swap->GetDevice(IID_PPV_ARGS(&dev))) || !dev) return;
    ComPtr<Context> ctx;
    dev->GetImmediateContext(&ctx);
    if(!ctx) return;
    sample.width=desc.BufferDesc.Width;
    sample.height=desc.BufferDesc.Height;
    sample.thread=GetCurrentThreadId();
    sample.status="single post interval";
    active.store(ctx.Get());
}
inline void resample(IDXGISwapChain* swap) noexcept { start(swap,true); }
inline void observe(const good_render::Moment& m) noexcept {
    using namespace detail;
    auto* ctx=active.load();
    if(!ctx || GetCurrentThreadId()!=sample.thread) return;
    if(ctx!=m.context || m.moment>=slices-1 || m.moment<sample.slice) {
        active.store(nullptr);
        auxiliary.markPartial();
        sample.status="partial, context or moment order changed";
        return;
    }
    if(m.moment==good_render::MOMENT_WORLD_FINISHED)
        auxiliary.world(m.camera?m.camera->position:nullptr,m.camera?m.camera->front:nullptr);
    sample.intervals[sample.slice].end=m.moment+1;
    sample.slice=m.moment+1;
}
inline void stop() noexcept { detail::active.store(nullptr); }
inline void unload(AddonAPI_t* api) {
    stop();
    for(auto& h:detail::hooks) if(h.target) {
        api->MinHook_Disable(h.target);
        api->MinHook_Remove(h.target);
        h.target=nullptr;
    }
}
inline std::string report() {
    using namespace detail;
    std::ostringstream out;
    const auto& f=keepInitial?initial:sample;
    out<<"Pass census | "<<f.status<<" | inspected "<<f.seen<<" | over budget "<<f.dropped
       <<" | outside shape table "<<f.ungrouped<<" | viewport reference "<<f.width<<'x'<<f.height
       <<"\nHook status (0 active) | DrawIndexed and DrawIndexedInstanced via DrawSurvey";
    for(unsigned k=1;k<familyCount;++k) if(k!=indexedInstances) out<<" | "<<familyNames[k]<<' '<<int(hooks[k].status);
    out<<"\nCounts are calls / direct elements including instances. Auto and indirect sizes unknown.";
    auto print=[&](const char* name,const Count& c) {if(c.calls) out<<" | "<<name<<' '<<c.calls<<'/'<<c.elements;};
    for(unsigned i=0;i<=f.slice;++i) {
        const auto& part=f.intervals[i];
        if(!part.total.calls && part.end==slices && i<f.slice) continue;
        out<<"\nCensus "<<boundaries[i]<<" -> "<<boundaries[part.end];
        print("all",part.total);
        for(unsigned k=0;k<familyCount;++k) print(familyNames[k],part.byFamily[k]);
    }
    out<<"\nFirst interval, first failed descriptor check across families";
    for(unsigned k=0;k<gateCount;++k) print(gateNames[k],f.gates[k]);
    out<<"\nFirst interval candidates before shader and buffer validation";
    for(unsigned k=0;k<familyCount;++k) print(familyNames[k],f.viable[k]);
    auto rows=f.rows;
    std::sort(rows.begin(),rows.begin()+f.used,[](const Row& a,const Row& b) {
        if(a.count.elements!=b.count.elements) return a.count.elements>b.count.elements;
        return a.count.calls>b.count.calls;
    });
    out<<"\nLargest draw groups | DXGI format IDs | primitive 4 triangle list, 5 triangle strip"
       <<" | streams show bindings only | resource/view IDs in first-use order"
       <<" | depth func 1 never, 2 less, 3 equal, 4 LE, 5 greater, 6 NE, 7 GE, 8 always";
    for(unsigned i=0;i<f.used;++i) {
        const auto& r=rows[i];
        const auto& k=r.key;
        if(i>=24 && k.family!=indexedInstances && k.family!=instances) continue;
        out<<"\nFrom "<<boundaries[k.slice];
        print(familyNames[k.family],r.count);
        out<<" | max instances "<<r.maxInstances<<" | VP "<<k.w<<'x'<<k.h;
        if(k.flags&offset) out<<" offset";
        if(k.viewportCount!=1) out<<" x"<<k.viewportCount;
        out<<" | primitive "<<int(k.primitive)<<" | RTs "<<k.targets<<" RT0 "<<int(k.rt)
           <<" Z "<<int(k.z)<<" | RT#"<<k.rtID<<"/"<<k.rtView<<" Z#"<<k.zID<<"/"<<k.zView
           <<" depth "<<k.depthEnabled<<" func "<<int(k.depthFunc)<<" write "<<int(k.depthWrite)
           <<" draws "<<r.first<<'-'<<r.last<<" | "<<(k.flags&vs?'V':'-')<<(k.flags&ps?'P':'-')
           <<(k.flags&gs?'G':'-')<<(k.flags&hs?'H':'-')<<(k.flags&ds?'D':'-')
           <<" | streams "<<(k.flags&vb?'0':'-')<<(k.flags&vb1?'1':'-')
           <<" layout "<<bool(k.flags&layout)<<" b0 "<<bool(k.flags&cb);
    }
    out<<"\nInstanced PS SRVs by RT resource | slot=DXGI format x bound calls, all intervals | dropped "<<f.bindingDrops;
    auto bindings=f.bindings;
    std::sort(bindings.begin(),bindings.end(),[](const Binding& a,const Binding& b) {
        if(a.target!=b.target) return a.target<b.target;
        if(a.slot!=b.slot) return a.slot<b.slot;
        return a.format<b.format;
    });
    for(UINT id=0;id<f.instancedCalls.size();++id) if(f.instancedCalls[id]) {
        out<<"\nRT#"<<id<<" instanced calls "<<f.instancedCalls[id];
        for(auto& b:bindings) if(b.calls && b.target==id)
            out<<" t"<<b.slot<<"="<<b.format<<"x"<<b.calls;
    }
    out<<'\n'<<auxiliary.report();
    return out.str();
}
} // namespace passcensus
