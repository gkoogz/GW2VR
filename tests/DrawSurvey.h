#pragma once

#include "DrawCensus.h"
#include "CaptureRing.h"
#include "../src/host/Abi.h"
#include "VertexSignature.h"
#include "LightDump.h"
#include "OutlineCensus.h"
#include "../src/GamePicture.h"
#ifdef GW2VR_RIG
#include "SparePicture.h"
#include "QueryObserver.h"
#endif
#ifdef GW2VR_LAB
#include "WorldObserver.h"
#include "HudQuads.h"
#endif
#include <atomic>
#include <mutex>
#ifdef GW2VR_SIM
#include "PassCensus.h"
#include "QueryObserver.h"
#endif

// Test target only. Like TexRip, use Nexus's hook service for the public
// D3D11 methods of this graphics device. Never replace or patch the game
// executable, edit a shader or change the original draw arguments.
namespace drawsurvey {
using Microsoft::WRL::ComPtr;
using Draw = void (STDMETHODCALLTYPE*)(ID3D11DeviceContext*,UINT,UINT,INT);
using CreateVS = HRESULT (STDMETHODCALLTYPE*)(ID3D11Device*,const void*,SIZE_T,ID3D11ClassLinkage*,ID3D11VertexShader**);
inline Draw originalDraw{};
using Instanced=void (STDMETHODCALLTYPE*)(ID3D11DeviceContext*,UINT,UINT,UINT,INT,UINT);
inline Instanced originalInstanced{};
inline void* instancedAddress{};
using Plain=void (STDMETHODCALLTYPE*)(ID3D11DeviceContext*,UINT,UINT);
using Many=void (STDMETHODCALLTYPE*)(ID3D11DeviceContext*,UINT,UINT,UINT,UINT);
inline Plain originalPlain{};inline Many originalMany{};
inline void* plainAddress{};inline void* manyAddress{};
inline CreateVS originalCreate{};
using CreatePS = HRESULT (STDMETHODCALLTYPE*)(ID3D11Device*,const void*,SIZE_T,ID3D11ClassLinkage*,ID3D11PixelShader**);
inline CreatePS originalPixel{};
inline void* pixelAddress{};
using CreateLayout = HRESULT (STDMETHODCALLTYPE*)(ID3D11Device*,const D3D11_INPUT_ELEMENT_DESC*,UINT,const void*,SIZE_T,ID3D11InputLayout**);
inline CreateLayout originalLayout{};
inline void* layoutAddress{};
inline vr::CaptureRing batch;
#ifdef GW2VR_RIG
inline vr::LightDump lightDump;
inline vr::OutlineCensus outlineCensus;
inline vr::SparePicture spare;
inline vr::GameCap gameCap;
using Dispatch=void (STDMETHODCALLTYPE*)(ID3D11DeviceContext*,UINT,UINT,UINT);
inline Dispatch originalDispatch{};
inline void* dispatchAddress{};
#endif
inline std::atomic<unsigned> captureErrors{};
inline void* drawAddress{};
inline void* createAddress{};
inline std::atomic<ID3D11Device*> watching{};
inline std::atomic<ID3D11DeviceContext*> arming{};
inline std::atomic<ULONG> inspected{};
inline std::mutex shadersLock;
inline std::array<ComPtr<ID3D11VertexShader>,1024> accepted;
inline size_t used{};
inline vr::DrawCensus probe;
inline std::atomic<DWORD> renderThread{};
// D3D context calls may themselves invoke other callbacks. Report a map
// change during a draw, but never run a second capture on that stack.
inline thread_local bool inDraw{};
struct Drawing {
    Drawing() {inDraw=true;}
    ~Drawing() {inDraw=false;}
};
inline bool installed{};
inline bool afterOpaque{};
// A single optional retry between PostRender and the next opaque pass.
// Both scheduling and invocation belong to the producer thread.
using Retry=bool(*)(void*);
inline Retry retry{};
inline void* retryOwner{};
inline unsigned lateStarts{};
inline void schedule(Retry callback,void* owner) {retryOwner=owner;retry=callback;}
// Good Render and PostRender run on the producer thread. The world can
// be smaller than the swapchain (scaling or a desktop layout change).
inline thread_local UINT sceneWidth{},sceneHeight{};
inline void advance(const good_render::Moment& m,bool live=false) {
    if(m.moment==good_render::MOMENT_WORLD_FINISHED && m.context && m.camera && m.linear_depth && !m.map &&
       m.width && m.height && m.width<=16384 && m.height<=16384) {
        sceneWidth=m.width;
        sceneHeight=m.height;
    }
    if(m.context && arming.load()==m.context && GetCurrentThreadId()==renderThread && !inDraw) {
        Drawing scope;
#ifdef GW2VR_RIG
        try {outlineCensus.moment(m);} catch(...) {}
#endif
        batch.advance(m,live);
    }
}
inline unsigned opaqueBoundaries{};
// Good Render can announce After opaque either before or after the game's
// second geometry pass. Identify that pass by the full-resolution linear
// depth draw separating it from the normal/mask pass. No target is retained.
enum class Phase { Off, Pending, WaitingForDepth, Color };
inline Phase phase=Phase::Off;
inline UINT width{},height{};
inline unsigned intervals{},markers{},eligible{},eligibleInstanced{},late{},rejectedState{};
inline bool linearDepth(ID3D11DeviceContext* c,UINT expectedWidth=width,UINT expectedHeight=height) noexcept {
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    c->IAGetPrimitiveTopology(&topology);
    if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP) return false;
    ComPtr<ID3D11RenderTargetView> rt;
    ComPtr<ID3D11DepthStencilView> z;
    c->OMGetRenderTargets(1,&rt,&z);
    if(!rt || z) return false;
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    rt->GetDesc(&view);
    if(view.Format!=DXGI_FORMAT_R32_FLOAT) return false;
    UINT count=1;
    D3D11_VIEWPORT vp{};
    c->RSGetViewports(&count,&vp);
    return count==1 && vp.TopLeftX==0 && vp.TopLeftY==0 &&
           vp.Width==float(expectedWidth) && vp.Height==float(expectedHeight);
}
// The real draw can trigger Good Render callbacks. Close the measurement
// before forwarding it, keeping the ticket scoped to this submission.
struct Command {
#ifdef GW2VR_LAB
    uint16_t id{};
    bool sampled{};
    vr::ledger::Observer* sink{};
#ifdef GW2VR_RIG
    UINT count{};
#endif
    Command(ID3D11DeviceContext* c,UINT n,bool indexed,bool instanced) noexcept {
        auto* log=vr::ledger::observer;
        if(!log || !n || inDraw) return;
        const bool native=c==arming.load() && GetCurrentThreadId()==renderThread;
        if((!native && !log->desktopThread()) || !log->watching(c)) return;
        Drawing scope;
        // The stereo capture dimensions remain zero when observing only the desktop.
        if(indexed && !instanced && n==4 && linearDepth(c,log->sceneWidth(),log->sceneHeight())) {
            log->marker();
            return;
        }
        sampled=native && phase==Phase::Color;
        id=log->classify(c,indexed,instanced,sampled);
        if(id) sink=log;
#ifdef GW2VR_RIG
        count=n;
#endif
    }
    void finish() noexcept {
        if(!sink) return;
#ifdef GW2VR_RIG
        if(sampled && sink->needsLine() && batch.orderedSurfaces()) {
            Drawing scope;
            sink->lineDraw(id,count,batch.overlays().color);
        }
#endif
        sink->record(id,sampled);
    }
#else
    Command(ID3D11DeviceContext*,UINT,bool,bool) noexcept {}
    void finish() noexcept {}
#endif
};
// DrawCensus already checks the full viewport, RT0, DSV and vertex stages.
inline bool eligibleSceneDraw(ID3D11DeviceContext* c,vr::OverlayBlend& overlay) noexcept {
    overlay=vr::OverlayBlend::None;
    auto& gate=batch.overlays();
    ComPtr<ID3D11DepthStencilState> depth;
    c->OMGetDepthStencilState(&depth,nullptr);
    D3D11_DEPTH_STENCIL_DESC state{};
    state.DepthEnable=TRUE;
    state.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
    if(depth) {
        depth->GetDesc(&state);
        if(!state.DepthEnable || (!gate.enabled && state.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ALL)) return false;
    } // The default state enables depth testing and writes.
    ComPtr<ID3D11RenderTargetView> rt;
    ComPtr<ID3D11DepthStencilView> z;
    c->OMGetRenderTargets(1,&rt,gate.enabled ? z.GetAddressOf() : nullptr);
    if(!rt) return false;
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    rt->GetDesc(&view);
    if(view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) return false;
    ComPtr<ID3D11PixelShader> ps;
    c->PSGetShader(&ps,nullptr,nullptr);
    if(!ps) return false;
    if(state.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ALL) {
        gate.observe(rt.Get(),z.Get());
#ifdef GW2VR_LAB
        if(z) {
#ifdef GW2VR_RIG
            const bool ordered=batch.orderedSurfaces();
#endif
            batch.observeOpaque(rt.Get());
#ifdef GW2VR_RIG
            if(ordered && !batch.orderedSurfaces() && vr::ledger::observer)
                vr::ledger::observer->retireLine();
#endif
        }
#endif
        return true;
    }
#ifdef GW2VR_LAB
    if(state.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ZERO) {
        batch.onBlend(c,rt.Get(),z.Get(),width,height);
        if(batch.orderedSurfaces()) return false;
    }
#endif
    overlay=gate.inspect(c,rt.Get(),z.Get(),state,width,height);
    return overlay!=vr::OverlayBlend::None;
}
inline void afterBridge() {
    auto* ctx=arming.load();
    if(!ctx || GetCurrentThreadId()!=renderThread || inDraw) return;
    Drawing scope;
    if(batch.ready()) batch.pickup(ctx);
    if(phase!=Phase::Off || afterOpaque) return;
    batch.afterBridge(ctx);
}
inline void surfaceEnd() noexcept {
    if(arming.load() && GetCurrentThreadId()==renderThread) {
        batch.effects().active=false;
        phase=Phase::Off;
    }
}
inline std::atomic<unsigned> registers[33]{};
inline bool reflect(const void* data,SIZE_T len) {
    if(vr::hasPositionFirst(data,len)) return true;
    ComPtr<ID3D11ShaderReflection> reflection;
    D3D11_SHADER_DESC desc{};
    if(SUCCEEDED(D3DReflect(data,len,IID_PPV_ARGS(&reflection))) && SUCCEEDED(reflection->GetDesc(&desc))) {
        for (UINT i=0;i<desc.OutputParameters;++i) {
            D3D11_SIGNATURE_PARAMETER_DESC p{};
            if(SUCCEEDED(reflection->GetOutputParameterDesc(i,&p)) && p.SystemValueType==D3D_NAME_POSITION){
                ++registers[std::min(32u,p.Register)]; break;
            }
        }
    }
    return false;
}
inline bool signature(ID3D11VertexShader* vs) {
    std::lock_guard guard(shadersLock);
    for (size_t i=0; i<used; ++i)
        if (accepted[i].Get()==vs) return true;
    return false;
}
inline HRESULT STDMETHODCALLTYPE create(ID3D11Device* device,const void* src,SIZE_T len,
                                        ID3D11ClassLinkage* linkage,ID3D11VertexShader** vs) {
    auto hr = originalCreate(device,src,len,linkage,vs);
    if (device==watching.load() && SUCCEEDED(hr) && vs && *vs && !linkage) try {
#ifdef GW2VR_LAB
        if(vr::ledger::observer) vr::ledger::observer->program(*vs,src,len);
#endif
#ifdef GW2VR_RIG
        lightDump.program(*vs,src,len);
#endif
        if(++inspected>4096) return hr;
        batch.program(*vs,src,len);
        if(reflect(src,len)) {
            std::lock_guard guard(shadersLock);
            if (watching.load()==device && used<accepted.size()) accepted[used++]=*vs;
        }
    } catch(...) { ++captureErrors; }
    return hr;
}
inline HRESULT STDMETHODCALLTYPE pixel(ID3D11Device* device,const void* src,SIZE_T bytes,
                                       ID3D11ClassLinkage* link,ID3D11PixelShader** ps) {
    const auto hr=originalPixel(device,src,bytes,link,ps);
    if(device==watching.load() && SUCCEEDED(hr) && ps && *ps && !link) try {
#ifdef GW2VR_LAB
        if(vr::ledger::observer) vr::ledger::observer->program(*ps,src,bytes);
#endif
#ifdef GW2VR_RIG
        lightDump.program(*ps,src,bytes);
#endif
        batch.pixel(*ps,src,bytes);
    } catch(...) { ++captureErrors; }
    return hr;
}
inline HRESULT STDMETHODCALLTYPE layout(ID3D11Device* device,const D3D11_INPUT_ELEMENT_DESC* elems,UINT count,
                                        const void* code,SIZE_T bytes,ID3D11InputLayout** input) {
    auto hr=originalLayout(device,elems,count,code,bytes,input);
    if(device==watching.load() && SUCCEEDED(hr) && input && *input) try {
        batch.layout(*input,elems,count);
    } catch(...) { ++captureErrors; }
    return hr;
}
inline bool inspect(ID3D11DeviceContext* c,UINT n,UINT first,INT base,UINT copies=0,UINT start=0,bool direct=false) {
    bool staged=false;
    if (c==arming.load() && GetCurrentThreadId()==renderThread && !inDraw) {
        // The first draw after the GPU finished takes the scene. Reading
        // finished staging memory leaves the game's pipeline state alone.
        // Never between effects or interface draws. The bridge or the next
        // PostRender takes a scene that finishes there.
        if(!afterOpaque && batch.ready()) {Drawing scope;batch.pickup(c);}
#ifdef GW2VR_RIG
        {Drawing scope;try {outlineCensus.draw(c,n,first,base,copies,direct);} catch(...) {}}
#endif
        if(direct && phase!=Phase::Color) return false;
        Drawing scope;
#ifdef GW2VR_RIG
        try {lightDump.draw(c,n,first,base,copies);} catch(...) {++captureErrors;}
#endif
        if(phase==Phase::Off && !afterOpaque) batch.nextDraw(c);
        if(retry && phase==Phase::Off && !afterOpaque && !copies && n==4 && linearDepth(c)) {
            const auto attempt=retry;
            retry=nullptr;
            try {
                if(attempt(retryOwner)) {
#ifdef GW2VR_LAB
                    batch.animation().poll(c);
#endif
                    probe.poll(c);
                    phase=Phase::Color;
                    ++markers; ++intervals; ++lateStarts;
                }
            } catch(...) {++captureErrors;}
            if(phase==Phase::Color) return false;
        }
#ifdef GW2VR_LAB
        if(phase==Phase::Off && !copies && !direct && batch.animation().available()) {
            if(batch.animation().active()) batch.animation().observe(c,n,first,base);
            else if(n==4 && linearDepth(c)) batch.animation().start(c);
        }
#endif
        if(phase==Phase::WaitingForDepth) {
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
            if(n>=6) {
                try {batch.sampleShadow(c,n,first,base,copies,start);} catch(...) {++captureErrors;}
            }
#endif
            if(!copies && n==4 && linearDepth(c)) {
#ifdef GW2VR_LAB
                // Off passes collect during AnimationCapture::start. On a
                // full capture, collect the preceding pose at that same
                // boundary so it need not wait through an entire new scene.
                batch.animation().poll(c);
#endif
                phase=Phase::Color;
                ++markers;
            }
            return false;
        }
        if(phase!=Phase::Color) return false;
#ifdef GW2VR_LAB
        try {batch.observeMarks(c,width,height,n,direct);} catch(...) {++captureErrors;}
        // A mark that writes depth (rig switch) is carried by the game's own
        // paint: the solid and the see-through route must not take it too.
        if(batch.writingMark()) return true;
        if(!copies && !afterOpaque) {
            try {
                batch.lamp(c);
                if(n==3) batch.directional(c,width,height);
            } catch(...) { ++captureErrors; }
        }
#endif
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        // One square depth-only pass can come after the linear depth
        // marker. ShadowBridge still rejects RT0 and non-square views.
        if(!direct && n>=6) {
            try {batch.sampleShadow(c,n,first,base,copies,start,true);} catch(...) {++captureErrors;}
        }
#endif
        bool strip=false;
#if defined(GW2VR_LAB) && (!defined(GW2VR_EYE_AUDIT) || defined(GW2VR_BOUNDED_STUDY))
        constexpr bool descriptors=false; // The short study uses the shipping capture path.
#else
        constexpr bool descriptors=true;
#endif
        probe.inspect(c,n,first,base,[&](ID3D11VertexShader* vs){
            vr::OverlayBlend overlay{};
            if(!eligibleSceneDraw(c,overlay)) { ++rejectedState; return false; }
            ++eligible;
            if(copies) ++eligibleInstanced;
            if(afterOpaque) ++late;
            const auto before=batch.overlays().staged;
            try { batch.sample(c,vs,n,first,base,copies,start,overlay,false,{},{direct,strip}); }
            catch(...) { ++captureErrors; }
            staged=batch.overlays().staged!=before;
            // A verified depth writer cannot also enter the read-only
            // surface pass. Audit runs keep observing the boundary.
            if constexpr(!descriptors) {
                if(overlay==vr::OverlayBlend::None && batch.effects().single && !batch.leftBlendedWriter(c)) staged=true;
            }
            return descriptors && signature(vs);
        },&strip,descriptors);
    }
    return staged;
}
template<class Submit>
inline bool surfaceCopy(ID3D11DeviceContext* c,uint64_t count,Submit submit,
                        UINT n=0,UINT first=0,INT base=0,UINT copies=0,UINT start=0,bool direct=false) {
#ifdef GW2VR_LAB
    if(c==arming.load() && GetCurrentThreadId()==renderThread && !inDraw) {
        if(phase!=Phase::Color) {
            if(batch.betweenActive()) {
                Drawing scope;
                try {batch.captureBetween(c,width,height,n,first,base,copies,start,direct);}
                catch(...) {++captureErrors;}
            }
            return false;
        }
        Drawing scope;
        batch.observeBlend(c,width,height);
        const auto primary=vr::ledger::drawRoute;
        try {batch.captureSurface(c,width,height,n,first,base,copies,start,direct);}
        catch(...) {++captureErrors;}
        if(primary>=vr::ledger::Shader && vr::ledger::drawRoute<=vr::ledger::State)
            vr::ledger::mark(primary);
        if(batch.canCopyEffect()) return batch.effects().copy(c,count,submit);
    }
#else
    (void)c;(void)count;(void)submit;(void)n;(void)first;(void)base;(void)copies;(void)start;(void)direct;
#endif
    return false;
}
#if defined(GW2VR_LAB) && !defined(GW2VR_RIG)
inline vr::GamePicture gamePicture; // the rig has its own clock with all parts
#endif
// How many indices of a draw go on to the card. All of them, except for the
// spared parts of a spare picture in the test rig (SparePicture.h).
inline UINT passed([[maybe_unused]] ID3D11DeviceContext* c,UINT n,[[maybe_unused]] UINT copies=0) noexcept {
#ifdef GW2VR_RIG
    if(n && !inDraw && c==arming.load() && GetCurrentThreadId()==renderThread) {
        Drawing scope;
        if(phase!=Phase::Off) spare.full(); // a captured picture is never spare
        if(spare.skips(c,n,copies,!copies && n==4 && linearDepth(c))) return 0;
    }
#elif defined(GW2VR_LAB)
    if(n && !inDraw && c==arming.load() && GetCurrentThreadId()==renderThread) gamePicture.draw(c);
#endif
    return n;
}
inline void STDMETHODCALLTYPE plain(ID3D11DeviceContext* c,UINT n,UINT start) {
#ifdef GW2VR_LAB
    if(!inDraw)vr::HudQuads::boundary(c);
#endif
    Command measure(c,n,false,false);
    if(n && !inspect(c,n,start,0,0,0,true))
        surfaceCopy(c,n,[&](auto* dst){
            if(dst==c) originalPlain(c,n,start);
            else dst->Draw(n,start);
        },n,start,0,0,0,true);
    measure.finish();
    originalPlain(c,passed(c,n),start);
}
inline void STDMETHODCALLTYPE many(ID3D11DeviceContext* c,UINT n,UINT copies,UINT start,UINT base) {
#ifdef GW2VR_LAB
    if(!inDraw)vr::HudQuads::boundary(c);
#endif
    Command measure(c,copies?n:0,false,true);
    if(n && copies && !inspect(c,n,start,0,copies,base,true))
        surfaceCopy(c,uint64_t(n)*copies,[&](auto* dst){
            if(dst==c) originalMany(c,n,copies,start,base);
            else dst->DrawInstanced(n,copies,start,base);
        },n,start,0,copies,base,true);
    measure.finish();
    originalMany(c,passed(c,n,copies),copies,start,base);
}
inline void STDMETHODCALLTYPE instanced(ID3D11DeviceContext* c,UINT n,UINT copies,UINT first,INT base,UINT start) {
#ifdef GW2VR_LAB
    if(!inDraw)vr::HudQuads::boundary(c);
#endif
#ifdef GW2VR_SIM
    passcensus::indexedInstanced(c,n,copies,base,first);
#endif
    Command measure(c,copies?n:0,true,true);
    if(copies && !inspect(c,n,first,base,copies,start))
        surfaceCopy(c,uint64_t(n)*copies,[&](auto* dst){
            if(dst==c) originalInstanced(c,n,copies,first,base,start);
            else dst->DrawIndexedInstanced(n,copies,first,base,start);
        },n,first,base,copies,start);
    measure.finish();
    originalInstanced(c,passed(c,n,copies),copies,first,base,start);
}
inline void STDMETHODCALLTYPE draw(ID3D11DeviceContext* c,UINT n,UINT first,INT base) {
#ifdef GW2VR_LAB
    if(!inDraw){
        if(n==6)vr::HudQuads::observe(c,first,base);
        else vr::HudQuads::boundary(c);
    }
#endif
#ifdef GW2VR_SIM
    passcensus::indexed(c,n,first,base);
#endif
    // Always give the native stereo path first refusal. A copy on a
    // secondary target must never consume an indexed world draw.
    Command measure(c,n,true,false);
    if(!inspect(c,n,first,base))
        surfaceCopy(c,n,[&](auto* dst){
            if(dst==c) originalDraw(c,n,first,base);
            else dst->DrawIndexed(n,first,base);
        },n,first,base);
    measure.finish();
    originalDraw(c,passed(c,n),first,base);
}
#ifdef GW2VR_RIG
inline void STDMETHODCALLTYPE dispatch(ID3D11DeviceContext* c,UINT x,UINT y,UINT z) {
    if(c==arming.load() && GetCurrentThreadId()==renderThread && !inDraw) {
        Drawing scope;
        try {outlineCensus.dispatch(c,x,y,z);} catch(...) {}
    }
    originalDispatch(c,x,y,z);
}
#endif
inline bool attach(AddonAPI_t* api,void* method,void* replacement,void** original) {
    if(api->MinHook_Create(method,replacement,original)!=MH_OK) return false;
    if(api->MinHook_Enable(method)==MH_OK) return true;
    api->MinHook_Remove(method);
    return false;
}
inline void load(AddonAPI_t* api) {
    if (!api->SwapChain || !api->MinHook_Create || !api->MinHook_Enable ||
        !api->MinHook_Disable || !api->MinHook_Remove) return;
    ComPtr<ID3D11Device> device;
    auto swap=static_cast<IDXGISwapChain*>(api->SwapChain);
    if(FAILED(swap->GetDevice(IID_PPV_ARGS(&device)))) return;
    ComPtr<ID3D11DeviceContext> ctx;
    device->GetImmediateContext(&ctx);
    if(!ctx) return;
    // COM ID3D11DeviceContext::DrawIndexed and ID3D11Device::CreateVertexShader.
    auto m = (*reinterpret_cast<void***>(ctx.Get()))[12];
    if(!attach(api,m,reinterpret_cast<void*>(&draw),reinterpret_cast<void**>(&originalDraw))) return;
    installed=true;
    drawAddress=m;
#ifdef GW2VR_LAB
    auto slots=*reinterpret_cast<void***>(ctx.Get());
    if(attach(api,slots[13],reinterpret_cast<void*>(&plain),reinterpret_cast<void**>(&originalPlain))) plainAddress=slots[13];
    if(attach(api,slots[21],reinterpret_cast<void*>(&many),reinterpret_cast<void**>(&originalMany))) manyAddress=slots[21];
#endif
#ifdef GW2VR_RIG
    // ID3D11DeviceContext::Dispatch
    if(auto* method=(*reinterpret_cast<void***>(ctx.Get()))[41];
       attach(api,method,reinterpret_cast<void*>(&dispatch),reinterpret_cast<void**>(&originalDispatch))) dispatchAddress=method;
#endif
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
    // ID3D11DeviceContext::End and SetPredication. Optional. A failed
    // attachment is reported as unavailable, never inferred as no queries.
    auto methods=*reinterpret_cast<void***>(ctx.Get());
    if(attach(api,methods[28],reinterpret_cast<void*>(&queryobserver::end),
            reinterpret_cast<void**>(&queryobserver::endOriginal))) queryobserver::endTarget=methods[28];
    if(attach(api,methods[30],reinterpret_cast<void*>(&queryobserver::set),
            reinterpret_cast<void**>(&queryobserver::setOriginal))) queryobserver::setTarget=methods[30];
#endif
    auto inst=(*reinterpret_cast<void***>(ctx.Get()))[20];
    if(attach(api,inst,reinterpret_cast<void*>(&instanced),reinterpret_cast<void**>(&originalInstanced))) instancedAddress=inst;
    m=(*reinterpret_cast<void***>(device.Get()))[12];
    if(attach(api,m,reinterpret_cast<void*>(&create),reinterpret_cast<void**>(&originalCreate))) {
        createAddress=m;
        watching.store(device.Get());
        auto input=(*reinterpret_cast<void***>(device.Get()))[11];
        if(attach(api,input,reinterpret_cast<void*>(&layout),reinterpret_cast<void**>(&originalLayout))) layoutAddress=input;
        auto ps=(*reinterpret_cast<void***>(device.Get()))[15];
        if(attach(api,ps,reinterpret_cast<void*>(&pixel),reinterpret_cast<void**>(&originalPixel))) pixelAddress=ps;
    }
}
inline bool start(ID3D11Device* dev, IDXGISwapChain* swap,bool requireCalibration=false) {
    if(!installed || !dev || !swap) return false;
    DXGI_SWAP_CHAIN_DESC d{};
    if(FAILED(swap->GetDesc(&d))) return false;
    const UINT w=sceneWidth?sceneWidth:d.BufferDesc.Width;
    const UINT h=sceneHeight?sceneHeight:d.BufferDesc.Height;
    if(!probe.init(dev,w,h)) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(&ctx);
    renderThread=GetCurrentThreadId();
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
    queryobserver::start(ctx.Get());
#endif
    if(!ctx || !batch.arm(dev,requireCalibration)) return false;
    width=w;
    height=h;
    phase=Phase::Pending;
    arming.store(ctx.Get());
    return true;
}
inline bool refresh(bool recalibrate=false,bool learn=false,bool resume=false) {
    auto ctx=arming.load();
    if(!ctx || GetCurrentThreadId()!=renderThread) return false;
    ComPtr<ID3D11Device> device;
    ctx->GetDevice(&device);
    if(!(resume ? batch.resumeRefresh(device.Get()) : batch.refresh(device.Get(),recalibrate,learn))) return false;
    probe.restart();
    phase=Phase::Pending;
    return true;
}
inline bool retryEmpty(ID3D11Device* device) {
    if(!arming.load() || GetCurrentThreadId()!=renderThread || !batch.retryEmpty(device)) return false;
    probe.restart();
    phase=Phase::Pending;
    return true;
}
inline void poll() {
    retry=nullptr;
    afterOpaque=false;
    auto ctx=arming.load();
    if(ctx && GetCurrentThreadId()==renderThread) {
#ifdef GW2VR_RIG
        try {outlineCensus.frame(ctx,lightDump);} catch(...) {}
#endif
        batch.post(ctx);
        batch.frame();
#ifdef GW2VR_LAB
        batch.animation().poll(ctx);
        // Prepare outside the scene so no private OM target bind can
        // terminate Good Render's world pass. Late starts reuse this state.
        batch.prepareEffects(ctx,width,height);
#endif
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
        ++queryobserver::posts;
#endif
        probe.poll(ctx);
        // Only inspect the requested interval. If Surface end is absent, the
        // next PostRender still disarms the marker and all state inspection.
        phase=phase==Phase::Pending?Phase::WaitingForDepth:Phase::Off;
        if(phase==Phase::WaitingForDepth) ++intervals;
    }
}
inline void stop(bool unloading=true) {
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
    queryobserver::stop();
#endif
    retry=nullptr;
    arming.store(nullptr);
    // Keep learning newly created shaders while the headset is in depth
    // mode. A geometry restart needs the registry from the same game device.
    if(unloading) watching.store(nullptr);
    phase=Phase::Off;
    afterOpaque=false;
    if(GetCurrentThreadId()==renderThread) batch.cancelCapture();
}
inline std::string report() {
    std::lock_guard guard(shadersLock);
    std::ostringstream out;
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
    out<<queryobserver::report()<<'\n';
#endif
    out << "DrawIndexed hook " << (installed?"active":"unavailable")
        << " | instanced " << (instancedAddress?"active":"unavailable") << " | VS creation " << (createAddress?"active":"unavailable")
        << " | created " << inspected.load() << " | position first " << used
        << " | opaque boundaries " << opaqueBoundaries;
    for (int i=0;i<33;++i) if(registers[i]) out << " | other position r" << i << " " << registers[i].load();
    out << "\nScene color intervals " << intervals << " | linear depth markers " << markers
        << " | eligible " << eligible << " | late starts "<<lateStarts<<" | instanced " << eligibleInstanced
        << " | eligible after opaque " << late << " | rejected color/depth state " << rejectedState;
    out << '\n' << probe.report() << "\nStaging exceptions " << captureErrors.load()
        << " | layout hook " << (layoutAddress?"active":"unavailable") << '\n' << batch.finish();
    return out.str();
}
inline void release() {
    std::lock_guard guard(shadersLock);
#if defined(GW2VR_LAB) && !defined(GW2VR_RIG)
    gamePicture.reset();
#endif
    for(size_t i=0; i<used; ++i) accepted[i].Reset();
    used=0;
    probe=vr::DrawCensus{};
    phase=Phase::Off;
    intervals=markers=eligible=eligibleInstanced=late=rejectedState=0;
}
inline void unload(AddonAPI_t* api) {
    stop();
    batch.join();
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
    for(auto* target:{queryobserver::endTarget,queryobserver::setTarget}) if(target) {
        api->MinHook_Disable(target);
        api->MinHook_Remove(target);
    }
    queryobserver::endTarget=queryobserver::setTarget=nullptr;
#endif
    for (auto m:{drawAddress,instancedAddress,plainAddress,manyAddress,createAddress,layoutAddress,pixelAddress}) if(m) {
        api->MinHook_Disable(m);
        api->MinHook_Remove(m);
    }
#ifdef GW2VR_RIG
    if(dispatchAddress) {api->MinHook_Disable(dispatchAddress);api->MinHook_Remove(dispatchAddress);dispatchAddress=nullptr;}
#endif
    batch.releaseExports();
    release();
}
} // namespace drawsurvey
