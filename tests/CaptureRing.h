#pragma once
#include "DrawBatch.h"
#include "LiveSwitch.h"
#include <dxgi1_4.h>

namespace vr {
#ifdef GW2VR_RIG
// Use the normal startup, drain and memory checks. Leave settings alone.
namespace switches { inline LiveSwitch tryTwoLanes{"try-two-lanes",false}; }
#endif
#ifdef GW2VR_TEST_SIGNAL
namespace test { inline bool fullCard{}; }
#endif
// Is there room for a second set of capture buffers on this graphics card?
// A software adapter reports no budget. That never blocks anything.
inline bool videoMemoryAllows(ID3D11Device* device,uint64_t reserve) noexcept {
    Microsoft::WRL::ComPtr<IDXGIDevice> dx;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> newer;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
#ifdef GW2VR_TEST_SIGNAL
    if(test::fullCard) return false;
#endif
    if(!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&dx))) || FAILED(dx->GetAdapter(&adapter)) ||
       FAILED(adapter.As(&newer)) || FAILED(newer->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&info)) ||
       !info.Budget) return true;
    return info.CurrentUsage<info.Budget && info.Budget-info.CurrentUsage>=reserve;
}

// Producer thread only. Normally this is the one DrawBatch it derives from
// and every call goes straight through. With lab::sceneSlots a second lane
// records the next scene while the last one waits for the GPU, its worker or
// the headset. Only one lane records at a time. Scenes are read, prepared and
// published strictly in order, so the shared history sees the same sequence
// as before. Calibration, learning, shadows, retries and map returns first
// let the ring run empty and then use the ordinary path in a single lane.
class CaptureRing : public DrawBatch {
    using Moment=good_render::Moment;
    std::unique_ptr<DrawBatch> second_;
    DrawBatch* front_=this;       // the newest scene, recording or sent
    unsigned age_{},checked_{};   // game frames since it was started
    bool tight_{};
    // Game frames per scene. Two lanes at two frames can never beat one
    // lane that is free again after a frame (the real game on 24 December:
    // every second game frame became a scene with the option off AND on).
    // The rig can try one frame through the switch, in the same minute.
    static unsigned spacing() noexcept {return switches::captureSpacing.on()?2u:1u;}
    static constexpr uint64_t headroom=1024ull<<20;
    DrawBatch* older() noexcept {
        return !second_ ? nullptr : front_==second_.get() ? this : second_.get();
    }
    const DrawBatch* older() const noexcept {return const_cast<CaptureRing*>(this)->older();}
    bool settled() const noexcept {const auto* lane=older();return !lane || lane->idle();}
    // Back to the lane that owns nothing extra. Both must have finished.
    void single() noexcept {
        front_=this;age_=0;
        closeLane(*this,second_);
    }
    static bool twoLanes() noexcept {
#ifdef GW2VR_RIG
        return lab::sceneSlots.load() || switches::tryTwoLanes.on();
#else
        return lab::sceneSlots.load();
#endif
    }
    bool wanted(ID3D11Device* device) noexcept {
        if(!twoLanes() || !device) {tight_=false;checked_=0;return false;}
        // The game can fill the card at any time. Look again now and then.
        if(!(checked_++%256)) tight_=!videoMemoryAllows(device,headroom);
        return !tight_;
    }
public:
    ~CaptureRing() {single();}
    unsigned slots() const noexcept {return second_?2:1;}
    // Once per game frame, at PostRender.
    void frame() noexcept {
        if(age_<1000) ++age_;
        scenePipeline.sample(inFlight());
    }
    unsigned inFlight() const noexcept {
        const auto* lane=older();
        return front_->inFlight()+(lane?lane->inFlight():0);
    }
    // The first scenes compile shaders and prove the calibration. Leave
    // them alone, as well as a view that is not yet on the headset.
    bool canOverlap() const noexcept {
        return twoLanes() && !tight_ && age_>=spacing() && consumedBatch.load()>=4 &&
               front_->sealedLive() && !front_->idle() && !front_->emptyResult() && settled();
    }
    // An older scene that has not reached the headset yet.
    bool backlog() const noexcept {return !settled();}
    bool refresh(ID3D11Device* dev,bool recalibrate=false,bool learn=false) {
        const auto next=front_->sequence()+1;
        // The headset may have it before its worker has quite ended. The lane
        // joins that last moment. A refusal here would end True VR.
        if(canRecapture(front_->sequence())) {
            if(!settled() || !next) return false;
            // Nothing is under way. Once the headset has shown the last scene
            // this is the moment to give the second lane's memory back.
            if(!wanted(dev) && second_ && consumedBatch.load()>=front_->sequence()) {
                const bool moved=front_!=this;
                single();
                if(moved) return capture(dev,next,recalibrate,learn);
            }
            age_=0;
            return front_->refresh(dev,recalibrate,learn);
        }
        if(recalibrate || learn || !next || !canOverlap() || !wanted(dev)) return false;
        if(!second_) second_=openLane(*this);
        auto* lane=older();
        if(!lane->capture(dev,next)) return false;
        front_=lane;age_=0;
        return true;
    }
    bool retryEmpty(ID3D11Device* dev) {return settled() && front_->retryEmpty(dev);}
    bool resumeRefresh(ID3D11Device* dev) {return front_->resumeRefresh(dev);}
    bool interruptRefresh() {return front_->interruptRefresh();}
    void cancelCapture() {
        if(second_) second_->cancelCapture();
        DrawBatch::cancelCapture();
    }
    void join() {
        if(second_) second_->join();
        DrawBatch::join();
    }
    void releaseExports() {
        single();
        DrawBatch::releaseExports();
    }
    bool resetCapture() {
        if(second_) {
            if(!second_->stopped()) return false;
            second_->join();
        }
        if(!DrawBatch::resetCapture()) return false;
        single();
        return true;
    }
    std::string finish() {
        if(second_) second_->cancelCapture();
        single();
        return DrawBatch::finish();
    }
    // Both lanes. The older one first, because the newer waits for it.
    bool ready() const noexcept {
        const auto* lane=older();
        return front_->ready() || (lane && lane->ready());
    }
    void pickup(ID3D11DeviceContext* ctx) {
        if(auto* lane=older()) lane->pickup(ctx);
        front_->pickup(ctx);
    }
    void post(ID3D11DeviceContext* ctx,bool live=false) {
        if(auto* lane=older()) lane->post(ctx);
        front_->post(ctx,live);
    }
    void advance(const Moment& m,bool live=false) {
        if(auto* lane=older()) lane->advance(m);
        front_->advance(m,live);
    }
    bool afterBridge(ID3D11DeviceContext* ctx) {
        auto* lane=older();
        const bool before=lane && lane->afterBridge(ctx);
        return front_->afterBridge(ctx) || before;
    }
    bool nextDraw(ID3D11DeviceContext* ctx) {
        auto* lane=older();
        const bool before=lane && lane->nextDraw(ctx);
        return front_->nextDraw(ctx) || before;
    }
    bool waitingForGpu() const noexcept {
        const auto* lane=older();
        return front_->waitingForGpu() || (lane && lane->waitingForGpu());
    }
    bool processingCapture(unsigned id) const noexcept {
        const auto* lane=older();
        return front_->processingCapture(id) || (lane && lane->processingCapture(id));
    }
    MaterialCapture::Substitutes substitutes() noexcept {
        auto total=DrawBatch::substitutes();
        if(second_) {
            const auto more=second_->substitutes();
            total.add(more);
        }
        return total;
    }
    // Judge an empty scene only once nothing older can still arrive.
    bool emptyResult() const noexcept {return settled() && front_->emptyResult();}
    // Everything else belongs to the newest scene.
    unsigned unknownDraws() const noexcept {return front_->unknownDraws();}
    bool readyForImport() const noexcept {return front_->readyForImport();}
    bool missingCalibration() const noexcept {return front_->missingCalibration();}
    bool needsNewView() const noexcept {return front_->needsNewView();}
    bool projectionChanged() const noexcept {return front_->projectionChanged();}
    bool calibrationInFlight() const noexcept {return front_->calibrationInFlight();}
    bool needsShadowFrame() const noexcept {return front_->needsShadowFrame();}
    const char* stage() const noexcept {return front_->stage();}
    std::string progress() const {return front_->progress();}
    EffectLayer& effects() {return front_->effects();}
    OverlayCapture& overlays() noexcept {return front_->overlays();}
    void allowEffects(bool on) {front_->allowEffects(on);}
    bool effectsAllowed() const noexcept {return front_->effectsAllowed();}
    bool orderedSurfaces() const noexcept {return front_->orderedSurfaces();}
    bool canCopyEffect() const noexcept {return front_->canCopyEffect();}
    bool betweenActive() const noexcept {return front_->betweenActive();}
    void betweenMoment(const Moment& m,bool running,const DrawCamera::Ticket& view={}) noexcept {
        front_->betweenMoment(m,running,view);
    }
    void captureBetween(ID3D11DeviceContext* c,UINT w,UINT h,UINT n,UINT first,INT base,UINT copies,UINT start,bool direct) {
        front_->captureBetween(c,w,h,n,first,base,copies,start,direct);
    }
    void opaque(const Moment& m) {front_->opaque(m);}
    void world(const Moment& m,const DrawCamera::Ticket& view={}) {front_->world(m,view);}
    void prepareEffects(ID3D11DeviceContext* c,UINT w,UINT h) {front_->prepareEffects(c,w,h);}
    void startEffects(const Moment& m) {front_->startEffects(m);}
    void surfaceColor(const Moment& m) {front_->surfaceColor(m);}
    void observeOpaque(ID3D11RenderTargetView* rt) {front_->observeOpaque(rt);}
    void observeBlend(ID3D11DeviceContext* c,UINT w,UINT h) {front_->observeBlend(c,w,h);}
    void onBlend(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,ID3D11DepthStencilView* z,UINT w,UINT h) {
        front_->onBlend(c,rt,z,w,h);
    }
    void directional(ID3D11DeviceContext* c,UINT w,UINT h) {front_->directional(c,w,h);}
    void lamp(ID3D11DeviceContext* c) {front_->lamp(c);}
    template<class... Args> void captureSurface(Args&&... args) {front_->captureSurface(std::forward<Args>(args)...);}
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
    template<class... Args> void sampleShadow(Args&&... args) {front_->sampleShadow(std::forward<Args>(args)...);}
#endif
    void sample(ID3D11DeviceContext* c,ID3D11VertexShader* vs,UINT n,UINT first,INT base,UINT copies=0,UINT start=0,
                OverlayBlend overlay=OverlayBlend::None,bool surfaceOnly=false,SurfaceBlend factors={},DrawShape shape={}) {
        front_->sample(c,vs,n,first,base,copies,start,overlay,surfaceOnly,factors,shape);
    }
};
} // namespace vr
