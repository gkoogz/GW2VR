#pragma once

#include "DrawCensus.h"
#ifdef GW2VR_TEST_WRITES
#include "TextureWrites.h"
#endif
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
#ifdef GW2VR_MOTION_AUDIT
#include "MotionCoverage.h"
#include "CollectionCost.h"
#endif
#include "HudQuads.h"
#ifdef GW2VR_TEST_PANEL_MAPS
#include "PanelMap.h"
#endif
#ifdef GW2VR_TEST_HERO_STUDY
#include "HeroStudy.h"
#endif
#ifdef GW2VR_TEST_WINDOW_SHAPES
#include "WindowShapes.h"
#endif
#include "PanelCapture.h"
#ifdef GW2VR_TEST_ADDON_WINDOWS
#include "AddonWindows.h"
#endif
#ifdef GW2VR_FRAME_AUDIT
#include "PanelAudit.h"
#endif
#endif
#include <atomic>
#include <cassert>
#include <mutex>
#include <stdexcept>
#ifdef GW2VR_SIM
#include "PassCensus.h"
#include "QueryObserver.h"
#endif

// Test target only. Like TexRip, use Nexus's hook service for the public
// D3D11 methods of this graphics device. Never replace or patch the game
// executable, edit a shader or change the original draw arguments.
namespace drawsurvey {
using Microsoft::WRL::ComPtr;
// The hooks have no user-data argument. They borrow the one active
// add-on's resources, installed before hooking and removed after unhook
// and worker retirement. Ownership must stay with the host session.
//
// Sometimes the game destroys its window after the final Present and
// exits without calling Unload. Process detach can then run after all
// driver threads have stopped. In particular, neither a DrawBatch join
// nor a D3D Release is safe from a DLL static destructor at that point.
// Windows reclaims the session with the rest of the stopped process.
struct Graphics {
#ifdef GW2VR_TEST_WINDOW_SHAPES
    vr::audit::WindowCopies windowCopies;
#endif
    vr::CaptureRing batch;
    std::mutex shadersLock;
    std::array<ComPtr<ID3D11VertexShader>,1024> accepted;
    size_t used{};
    vr::DrawCensus probe;
#ifdef GW2VR_RIG
    vr::LightDump lightDump;
    vr::OutlineCensus outlineCensus;
    vr::SparePicture spare;
    vr::GameCap gameCap;
#elif defined(GW2VR_LAB)
    vr::GamePicture gamePicture;
#endif
    Graphics() {
        if(active_) throw std::logic_error("A graphics session is already active");
        active_=this;
    }
    Graphics(const Graphics&)=delete;
    Graphics& operator=(const Graphics&)=delete;
    ~Graphics() {active_=nullptr;}
    static Graphics* active() noexcept {return active_;}
private:
    static inline Graphics* active_{};
};
inline Graphics& graphics() noexcept {
    assert(Graphics::active());
    return *Graphics::active();
}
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
#ifdef GW2VR_RIG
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
#if defined(GW2VR_LAB) && (!defined(GW2VR_EYE_AUDIT) || defined(GW2VR_BOUNDED_STUDY))
inline constexpr bool surveyDescriptors=false;
#else
inline constexpr bool surveyDescriptors=true;
#endif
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
        try {graphics().outlineCensus.moment(m);} catch(...) {}
#endif
        graphics().batch.advance(m,live);
    }
}
inline unsigned opaqueBoundaries{};
// Good Render can announce After opaque either before or after the game's
// second geometry pass. Identify that pass by the full-resolution linear
// depth draw separating it from the normal/mask pass. No target is retained.
enum class Phase { Off, Pending, WaitingForDepth, Color };
inline Phase phase=Phase::Off;
// Context queries can synchronously report the end of opaque rendering.
// Do not start a world after its one-shot camera event has already gone by.
template<class Query>
inline bool markerStillOpen(ID3D11DeviceContext* c,Query&& query) noexcept {
    auto* owner=retryOwner;
    const auto attempt=retry;
    return attempt && phase==Phase::Off && !afterOpaque && query() &&
           phase==Phase::Off && !afterOpaque && retry==attempt && retryOwner==owner &&
           arming.load()==c && GetCurrentThreadId()==renderThread;
}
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
#ifdef GW2VR_MOTION_AUDIT
    ID3D11DeviceContext* probe{};
    vr::audit::CollectionCost::Timer time;
    ~Command() {
        if(probe) {Drawing scope;vr::audit::motion::coverageSeries.current().submitted(probe);}
    }
#endif
    Command(ID3D11DeviceContext* c,UINT n,bool indexed,bool instanced) noexcept {
#ifdef GW2VR_TEST_COPY_TIME
        vr::audit::copyBindings.count=0;
#endif
        auto* log=vr::ledger::observer;
#ifdef GW2VR_MOTION_AUDIT
        using Cost=vr::audit::CollectionCost;
        if(Cost::sampling() && n && !inDraw && c==arming.load() && GetCurrentThreadId()==renderThread)
            time.command(phase==Phase::Color ? Cost::Color : phase==Phase::WaitingForDepth ? Cost::Wait : Cost::Idle);
        if(!log && n && !inDraw && phase==Phase::Color &&
           c==arming.load() && GetCurrentThreadId()==renderThread) {
            Drawing scope;
            if(vr::audit::motion::coverageSeries.current().start(c,n,width,height,indexed,instanced))probe=c;
        }
#endif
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
    }
    void finish() noexcept {
#ifdef GW2VR_MOTION_AUDIT
        time.finish();
#endif
        if(sink) sink->record(id,sampled);
    }
#else
    Command(ID3D11DeviceContext*,UINT,bool,bool) noexcept {}
    void finish() noexcept {}
#endif
};
// DrawCensus already checks the full viewport, RT0, DSV and vertex stages.
inline bool eligibleSceneDraw(ID3D11DeviceContext* c,vr::OverlayBlend& overlay
#ifdef GW2VR_TEST_DRAW_BINDINGS
                              ,vr::DrawBindings::Invocation* checked=nullptr
#endif
                              ) noexcept {
    overlay=vr::OverlayBlend::None;
    auto& gate=graphics().batch.overlays();
    ComPtr<ID3D11DepthStencilState> depth;
    c->OMGetDepthStencilState(&depth,nullptr);
    D3D11_DEPTH_STENCIL_DESC state{};
    state.DepthEnable=TRUE;
    state.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
    if(depth) {
        depth->GetDesc(&state);
        if(!state.DepthEnable || (!gate.enabled && state.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ALL)) return false;
    } // The default state enables depth testing and writes.
#ifdef GW2VR_TEST_DRAW_BINDINGS
    ComPtr<ID3D11RenderTargetView> heldTarget;
    ComPtr<ID3D11DepthStencilView> heldDepth;
    const bool borrow=checked && checked->current(c);
    if(borrow) ++checked->targets;
    else c->OMGetRenderTargets(1,&heldTarget,gate.enabled ? heldDepth.GetAddressOf() : nullptr);
    const auto& rt=borrow ? checked->target : heldTarget;
    // Gate disabled used to request only RT0. Do not reveal a DSV then.
    const auto& z=borrow && gate.enabled ? checked->depth : heldDepth;
#else
    ComPtr<ID3D11RenderTargetView> rt;
    ComPtr<ID3D11DepthStencilView> z;
    c->OMGetRenderTargets(1,&rt,gate.enabled ? z.GetAddressOf() : nullptr);
#endif
    if(!rt) return false;
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    rt->GetDesc(&view);
    if(view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) return false;
    ComPtr<ID3D11PixelShader> ps;
    c->PSGetShader(&ps,nullptr,nullptr);
    if(!ps) return false;
    if(state.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ALL) {
#ifdef GW2VR_TEST_DRAW_BINDINGS
        if(borrow) {
            checked->pixel=std::move(ps);
            checked->format=view.Format;
        }
#endif
        gate.observe(rt.Get(),z.Get());
#ifdef GW2VR_LAB
        if(z) graphics().batch.observeOpaque(rt.Get());
#endif
        return true;
    }
#ifdef GW2VR_LAB
    if(state.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ZERO) {
        graphics().batch.onBlend(c,rt.Get(),z.Get(),width,height);
        if(graphics().batch.orderedSurfaces()) return false;
    }
#endif
    overlay=gate.inspect(c,rt.Get(),z.Get(),state,width,height);
    return overlay!=vr::OverlayBlend::None;
}
// Waiting for the next depth marker is not yet recording any draws.
// A sealed older lane still owns its two chances to check its fence.
// DrawBatch::afterBridge/nextDraw accept only sealed packets and never
// start a new one. Keep the opaque and active colour pass off limits.
inline bool pickupWindow() {
    return !afterOpaque && (phase==Phase::Off ||
        (phase==Phase::WaitingForDepth && graphics().batch.slots()>1));
}
inline void afterBridge() {
    auto* ctx=arming.load();
    if(!ctx || GetCurrentThreadId()!=renderThread || inDraw) return;
    Drawing scope;
    if(graphics().batch.ready()) graphics().batch.pickup(ctx);
    if(!pickupWindow()) return;
    graphics().batch.afterBridge(ctx);
}
inline void surfaceEnd() noexcept {
    if(arming.load() && GetCurrentThreadId()==renderThread) {
        graphics().batch.effects().active=false;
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
    std::lock_guard guard(graphics().shadersLock);
    for (size_t i=0; i<graphics().used; ++i)
        if (graphics().accepted[i].Get()==vs) return true;
    return false;
}
inline HRESULT STDMETHODCALLTYPE create(ID3D11Device* device,const void* src,SIZE_T len,
                                        ID3D11ClassLinkage* linkage,ID3D11VertexShader** vs) {
    auto hr = originalCreate(device,src,len,linkage,vs);
    if (device==watching.load() && SUCCEEDED(hr) && vs && *vs && !linkage) try {
        // Register first. No diagnostic limit or journal failure can
        // exclude later maps from the renderer.
        const auto ordinal=++inspected;
        graphics().batch.program(*vs,src,len);
#ifdef GW2VR_LAB
        if(vr::ledger::observer) vr::ledger::observer->program(*vs,src,len);
#endif
#ifdef GW2VR_RIG
        graphics().lightDump.program(*vs,src,len);
#endif
        if constexpr(surveyDescriptors) {
            if(ordinal<=4096 && reflect(src,len)) {
                std::lock_guard guard(graphics().shadersLock);
                if(watching.load()==device && graphics().used<graphics().accepted.size()) graphics().accepted[graphics().used++]=*vs;
            }
        }
    } catch(...) { ++captureErrors; }
    return hr;
}
inline HRESULT STDMETHODCALLTYPE pixel(ID3D11Device* device,const void* src,SIZE_T bytes,
                                       ID3D11ClassLinkage* link,ID3D11PixelShader** ps) {
    const auto hr=originalPixel(device,src,bytes,link,ps);
    if(device==watching.load() && SUCCEEDED(hr) && ps && *ps && !link) try {
        graphics().batch.pixel(*ps,src,bytes);
#ifdef GW2VR_LAB
        if(vr::ledger::observer) vr::ledger::observer->program(*ps,src,bytes);
#endif
#ifdef GW2VR_RIG
        graphics().lightDump.program(*ps,src,bytes);
#endif
    } catch(...) { ++captureErrors; }
    return hr;
}
inline HRESULT STDMETHODCALLTYPE layout(ID3D11Device* device,const D3D11_INPUT_ELEMENT_DESC* elems,UINT count,
                                        const void* code,SIZE_T bytes,ID3D11InputLayout** input) {
    auto hr=originalLayout(device,elems,count,code,bytes,input);
    if(device==watching.load() && SUCCEEDED(hr) && input && *input) try {
        graphics().batch.layout(*input,elems,count);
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
        if(!afterOpaque && graphics().batch.ready()) {Drawing scope;graphics().batch.pickup(c);}
#ifdef GW2VR_RIG
        {Drawing scope;try {graphics().outlineCensus.draw(c,n,first,base,copies,direct);} catch(...) {}}
#endif
        if(direct && phase!=Phase::Color) return false;
        Drawing scope;
#ifdef GW2VR_RIG
        try {graphics().lightDump.draw(c,n,first,base,copies);} catch(...) {++captureErrors;}
#endif
        if(pickupWindow()) graphics().batch.nextDraw(c);
#ifdef GW2VR_LAB
        // Retry can arm a new slot at the depth marker. Its normals belong
        // to THIS frame, irrespective of when the preceding slot retires.
        if((copies || vr::switches::ordinaryNormals.on()) &&
           (phase==Phase::WaitingForDepth || (retry && phase==Phase::Off && !afterOpaque)))
            graphics().batch.prelight(c,{n,first,base,copies,start},width,height);
#endif
        if(!copies && n==4 && markerStillOpen(c,[&]{return linearDepth(c);})) {
            const auto attempt=retry;
            retry=nullptr;
            try {
                if(attempt(retryOwner)) {
#ifdef GW2VR_LAB
                    graphics().batch.acceptNormals();
                    graphics().batch.animation().poll(c);
#endif
                    graphics().probe.poll(c);
                    phase=Phase::Color;
                    ++markers; ++intervals; ++lateStarts;
                }
            } catch(...) {++captureErrors;}
            if(phase==Phase::Color) return false;
        }
#ifdef GW2VR_LAB
        if(phase==Phase::Off && !copies && !direct && graphics().batch.animation().available()) {
            if(graphics().batch.animation().active()) graphics().batch.animation().observe(c,n,first,base);
            else if(n==4 && linearDepth(c)) graphics().batch.animation().start(c);
        }
#endif
        if(phase==Phase::WaitingForDepth) {
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
            if(n>=6) {
                try {graphics().batch.sampleShadow(c,n,first,base,copies,start);} catch(...) {++captureErrors;}
            }
#endif
            if(!copies && n==4 && linearDepth(c)) {
#ifdef GW2VR_LAB
                graphics().batch.acceptNormals();
                // Off passes collect during AnimationCapture::start. On a
                // full capture, collect the preceding pose at that same
                // boundary so it need not wait through an entire new scene.
                graphics().batch.animation().poll(c);
#endif
                phase=Phase::Color;
                ++markers;
            }
            return false;
        }
        if(phase!=Phase::Color) return false;
#ifdef GW2VR_LAB
        try {graphics().batch.observeMarks(c,width,height,n,direct);} catch(...) {++captureErrors;}
        if(!copies && !afterOpaque) {
            try {
                graphics().batch.lamp(c);
                if(n==3) graphics().batch.directional(c,width,height);
            } catch(...) { ++captureErrors; }
        }
#endif
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        // One square depth-only pass can come after the linear depth
        // marker. ShadowBridge still rejects RT0 and non-square views.
        if(!direct && n>=6) {
            try {graphics().batch.sampleShadow(c,n,first,base,copies,start,true);} catch(...) {++captureErrors;}
        }
#endif
        bool strip=false;
        constexpr bool descriptors=surveyDescriptors;
        graphics().probe.inspect(c,n,first,base,[&](ID3D11VertexShader* vs
#ifdef GW2VR_TEST_DRAW_BINDINGS
                ,vr::DrawBindings::Invocation* checked
#endif
                ){
            vr::OverlayBlend overlay{};
#ifdef GW2VR_TEST_DRAW_BINDINGS
            if(!eligibleSceneDraw(c,overlay,checked)) { ++rejectedState; return false; }
            if(checked) checked->admitted=true;
#else
            if(!eligibleSceneDraw(c,overlay)) { ++rejectedState; return false; }
#endif
            ++eligible;
            if(copies) ++eligibleInstanced;
            if(afterOpaque) ++late;
            const auto before=graphics().batch.overlays().staged;
            try { graphics().batch.sample(c,vs,n,first,base,copies,start,overlay,false,{},{direct,strip}
#ifdef GW2VR_TEST_DRAW_BINDINGS
                    ,checked
#endif
                    ); }
            catch(...) { ++captureErrors; }
            staged=graphics().batch.overlays().staged!=before;
            // A verified depth writer cannot also enter the read-only
            // surface pass. Audit runs keep observing the boundary.
            if constexpr(!descriptors) {
                if(overlay==vr::OverlayBlend::None && graphics().batch.effects().single) staged=true;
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
            if(graphics().batch.betweenActive()) {
                Drawing scope;
                try {graphics().batch.captureBetween(c,width,height,n,first,base,copies,start,direct);}
                catch(...) {++captureErrors;}
            }
            return false;
        }
        Drawing scope;
        graphics().batch.observeBlend(c,width,height);
        const auto primary=vr::ledger::drawRoute;
        try {graphics().batch.captureSurface(c,width,height,n,first,base,copies,start,direct);}
        catch(...) {++captureErrors;}
        if(primary>=vr::ledger::Shader && vr::ledger::drawRoute<=vr::ledger::State)
            vr::ledger::mark(primary);
        if(graphics().batch.canCopyEffect()) return graphics().batch.effects().copy(c,count,submit);
    }
#else
    (void)c;(void)count;(void)submit;(void)n;(void)first;(void)base;(void)copies;(void)start;(void)direct;
#endif
    return false;
}
// How many indices of a draw go on to the card. All of them, except for the
// spared parts of a spare picture in the test rig (SparePicture.h).
inline UINT passed([[maybe_unused]] ID3D11DeviceContext* c,UINT n,[[maybe_unused]] UINT copies=0) noexcept {
#ifdef GW2VR_RIG
    if(n && !inDraw && c==arming.load() && GetCurrentThreadId()==renderThread) {
        Drawing scope;
        if(phase!=Phase::Off) graphics().spare.full(); // a captured picture is never spare
        if(graphics().spare.skips(c,n,copies,!copies && n==4 && linearDepth(c))) return 0;
    }
#elif defined(GW2VR_LAB)
    if(n && !inDraw && c==arming.load() && GetCurrentThreadId()==renderThread) graphics().gamePicture.draw(c);
#endif
    return n;
}
inline void STDMETHODCALLTYPE plain(ID3D11DeviceContext* c,UINT n,UINT start) {
#ifdef GW2VR_TEST_HERO_STUDY
    if(!inDraw)vr::hero::study.draw(c,0,n);
#endif
#ifdef GW2VR_FRAME_AUDIT
    if(!inDraw)vr::audit::PanelAudit::draw(c,0,n,start,0);
#endif
#ifdef GW2VR_TEST_WINDOW_SHAPES
    if(!inDraw)vr::audit::windowShapes.draw(c,0,n);
#endif
#ifdef GW2VR_LAB
    if(!inDraw)vr::HudQuads::boundary(c,n);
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
#ifdef GW2VR_TEST_HERO_STUDY
    if(!inDraw && copies)vr::hero::study.draw(c,1,n);
#endif
#ifdef GW2VR_FRAME_AUDIT
    if(!inDraw)vr::audit::PanelAudit::draw(c,1,n,start,int(base));
#endif
#ifdef GW2VR_TEST_WINDOW_SHAPES
    if(!inDraw)vr::audit::windowShapes.draw(c,1,copies?n:0);
#endif
#ifdef GW2VR_LAB
    if(!inDraw)vr::HudQuads::boundary(c,copies?n:0);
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
#ifdef GW2VR_TEST_HERO_STUDY
    if(!inDraw && copies)vr::hero::study.draw(c,2,n);
#endif
#ifdef GW2VR_FRAME_AUDIT
    if(!inDraw)vr::audit::PanelAudit::draw(c,2,n,first,base);
#endif
#ifdef GW2VR_TEST_WINDOW_SHAPES
    if(!inDraw)vr::audit::windowShapes.draw(c,2,copies?n:0);
#endif
#ifdef GW2VR_LAB
    if(!inDraw)vr::HudQuads::boundary(c,copies?n:0);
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
#ifdef GW2VR_LAB
inline bool portraitPrograms(ID3D11VertexShader* vs,ID3D11PixelShader* ps,vr::PortraitStereo::Programs& pair) {
    auto& batch=graphics().batch;
    auto v=batch.portraitVertex(vs);
    auto p=batch.portraitPixel(ps);
    if(!v || !p)return false;
    pair.vs={v,&v->code};
    pair.ps={p,p->code.empty()?&p->diffuseSource:&p->code};
    return !pair.vs->empty() && !pair.ps->empty();
}
#endif
inline void STDMETHODCALLTYPE draw(ID3D11DeviceContext* c,UINT n,UINT first,INT base) {
#ifdef GW2VR_TEST_HERO_STUDY
    if(!inDraw)vr::hero::study.draw(c,3,n);
#endif
#ifdef GW2VR_FRAME_AUDIT
    if(!inDraw)vr::audit::PanelAudit::draw(c,3,n,first,base);
#endif
#ifdef GW2VR_TEST_WINDOW_SHAPES
    if(!inDraw)vr::audit::windowShapes.draw(c,3,n,int(first),base);
#endif
#ifdef GW2VR_LAB
    if(!inDraw){
#ifdef GW2VR_TEST_ADDON_WINDOWS
        vr::AddonWindows::observe(c,n,first,base);
#endif
        vr::PanelCapture::observe(c,n,{originalDraw,portraitPrograms,first,base});
#ifdef GW2VR_TEST_PANEL_MAPS
        if(n==6)vr::paneltest::draw(c);
#endif
        if(n==6)vr::HudQuads::observe(c,first,base);
        else vr::HudQuads::boundary(c,n);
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
        try {graphics().outlineCensus.dispatch(c,x,y,z);} catch(...) {}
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
#ifdef GW2VR_TEST_WRITES
    if(GetFileAttributesA(GW2VR_AUDIT_DIR "writes")!=INVALID_FILE_ATTRIBUTES)
        vr::texture::listen(api,ctx.Get());
#endif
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
    if(!graphics().probe.init(dev,w,h)) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(&ctx);
    renderThread=GetCurrentThreadId();
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
    queryobserver::start(ctx.Get());
#endif
    if(!ctx || !graphics().batch.arm(dev,requireCalibration)) return false;
    width=w;
    height=h;
    phase=Phase::Pending;
    arming.store(ctx.Get());
#ifdef GW2VR_MOTION_AUDIT
    vr::audit::CollectionCost::resetWindow();
#endif
#ifdef GW2VR_TEST_WRITES
    vr::texture::start(ctx.Get());
#endif
    return true;
}
#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_SIGNAL)
inline bool tryMarkerOverlap(void* owner,unsigned expected,const std::atomic<unsigned>& changes) {
    auto ctx=arming.load();
    if(!ctx || GetCurrentThreadId()!=renderThread)return false;
    ComPtr<ID3D11Device> device;
    ctx->GetDevice(&device);
    if(arming.load()!=ctx || GetCurrentThreadId()!=renderThread || retry || retryOwner!=owner ||
       phase!=Phase::Off || afterOpaque || changes.load() ||
       !graphics().batch.tryMarkerOverlap(device.Get(),expected))return false;
    graphics().probe.restart();
    phase=Phase::Pending;
    return true;
}
#endif
inline bool refresh(bool recalibrate=false,bool learn=false,bool resume=false) {
    auto ctx=arming.load();
    if(!ctx || GetCurrentThreadId()!=renderThread) return false;
    ComPtr<ID3D11Device> device;
    ctx->GetDevice(&device);
    if(!(resume ? graphics().batch.resumeRefresh(device.Get()) : graphics().batch.refresh(device.Get(),recalibrate,learn))) return false;
    graphics().probe.restart();
    phase=Phase::Pending;
    return true;
}
inline bool retryEmpty(ID3D11Device* device) {
    if(!arming.load() || GetCurrentThreadId()!=renderThread || !graphics().batch.retryEmpty(device)) return false;
    graphics().probe.restart();
    phase=Phase::Pending;
    return true;
}
inline void poll() {
    retry=nullptr;
    afterOpaque=false;
    auto ctx=arming.load();
    if(ctx && GetCurrentThreadId()==renderThread) {
#ifdef GW2VR_TEST_WRITES
        vr::texture::frame();
#endif
#ifdef GW2VR_RIG
        try {graphics().outlineCensus.frame(ctx,graphics().lightDump);} catch(...) {}
#endif
#ifdef GW2VR_MOTION_AUDIT
        vr::audit::motion::coverageSeries.post(ctx);
#endif
        graphics().batch.post(ctx);
        graphics().batch.frame();
#ifdef GW2VR_LAB
        graphics().batch.animation().poll(ctx);
        // Prepare outside the scene so no private OM target bind can
        // terminate Good Render's world pass. Late starts reuse this state.
        graphics().batch.prepareEffects(ctx,width,height);
#endif
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
        ++queryobserver::posts;
#endif
        graphics().probe.poll(ctx);
        // Only inspect the requested interval. If Surface end is absent, the
        // next PostRender still disarms the marker and all state inspection.
        phase=phase==Phase::Pending?Phase::WaitingForDepth:Phase::Off;
        if(phase==Phase::WaitingForDepth) ++intervals;
#ifdef GW2VR_MOTION_AUDIT
        vr::audit::collectionCost.nextPost();
#endif
    }
}
inline void stop(bool unloading=true) {
#ifdef GW2VR_TEST_WINDOW_SHAPES
    if(GetCurrentThreadId()==renderThread) {
        vr::audit::WindowShapes::cancelSpan();
        if(unloading)vr::audit::windowShapes.retire(graphics().windowCopies);
    }
#endif
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
    queryobserver::stop();
#endif
    retry=nullptr;
#ifdef GW2VR_TEST_WRITES
    vr::texture::stop();
#endif
    arming.store(nullptr);
    // Keep learning newly created shaders while the headset is in depth
    // mode. A geometry restart needs the registry from the same game device.
    if(unloading) watching.store(nullptr);
    phase=Phase::Off;
    afterOpaque=false;
    if(GetCurrentThreadId()==renderThread) graphics().batch.cancelCapture();
}
inline std::string report() {
    std::lock_guard guard(graphics().shadersLock);
    std::ostringstream out;
#if defined(GW2VR_RIG) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_WALK))
    out<<queryobserver::report()<<'\n';
#endif
    out << "DrawIndexed hook " << (installed?"active":"unavailable")
        << " | instanced " << (instancedAddress?"active":"unavailable") << " | VS creation " << (createAddress?"active":"unavailable")
        << " | created " << inspected.load() << " | position first " << graphics().used
        << " | opaque boundaries " << opaqueBoundaries;
    for (int i=0;i<33;++i) if(registers[i]) out << " | other position r" << i << " " << registers[i].load();
    out << "\nScene color intervals " << intervals << " | linear depth markers " << markers
        << " | eligible " << eligible << " | late starts "<<lateStarts<<" | instanced " << eligibleInstanced
        << " | eligible after opaque " << late << " | rejected color/depth state " << rejectedState;
    out << '\n' << graphics().probe.report() << "\nStaging exceptions " << captureErrors.load()
        << " | layout hook " << (layoutAddress?"active":"unavailable") << '\n' << graphics().batch.finish();
    return out.str();
}
inline void release() {
    std::lock_guard guard(graphics().shadersLock);
#if defined(GW2VR_LAB) && !defined(GW2VR_RIG)
    graphics().gamePicture.reset();
#endif
    for(size_t i=0; i<graphics().used; ++i) graphics().accepted[i].Reset();
    graphics().used=0;
    graphics().probe=vr::DrawCensus{};
    phase=Phase::Off;
    intervals=markers=eligible=eligibleInstanced=late=rejectedState=0;
}
inline void unload(AddonAPI_t* api) {
    stop();
    graphics().batch.join();
#ifdef GW2VR_TEST_WRITES
    vr::texture::close(api);
#endif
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
    graphics().batch.releaseExports();
    release();
}
} // namespace drawsurvey
