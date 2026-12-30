#pragma once
#include "DrawBatch.h"
#include "LiveSwitch.h"
#include <dxgi1_4.h>

namespace vr {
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
// The first lane is an implementation detail. Public inheritance let a new
// draw callback compile even when the ring forgot to forward it. Every per-
// scene operation must explicitly name the owner, including effects that
// paint the target without writing their own depth.
class CaptureRing final : private DrawBatch {
    using Moment=good_render::Moment;
    std::unique_ptr<DrawBatch> second_;
    NormalPrelude prelight_;
    DrawBatch* front_=this;       // the newest scene, recording or sent
    unsigned age_{},checked_{};   // game frames since it was started
    unsigned retrying_{}; // do not replace a camera retry before its outcome
    bool tight_{};
    bool adjacent_{};
#ifdef GW2VR_MOTION_AUDIT
    bool singleLead_{};
#endif
    void forgetBudget() noexcept {tight_=false;checked_=0;adjacent_=false;}
    unsigned spacing() const noexcept {return adjacent_ || !switches::captureSpacing.on()?1u:2u;}
    static constexpr uint64_t headroom=1024ull<<20;
    DrawBatch* older() noexcept {
        return !second_ ? nullptr : front_==second_.get() ? this : second_.get();
    }
    const DrawBatch* older() const noexcept {return const_cast<CaptureRing*>(this)->older();}
    bool settled() const noexcept {const auto* lane=older();return !lane || lane->idle();}
    // Back to the lane that owns nothing extra. Both must have finished.
    void single() noexcept {
        front_=this;age_=retrying_=0;
        closeLane(*this,second_);
    }
    bool wanted(ID3D11Device* device) noexcept {
        if(!lab::sceneSlots.load() || !device) {tight_=false;checked_=0;return false;}
        // The game can fill the card at any time. Look again now and then.
        if(!(checked_++%256)) tight_=!videoMemoryAllows(device,headroom);
        return !tight_;
    }
public:
    // Startup and device-wide state. These are the only public operations
    // that can use the first lane directly. The catalogues, probe, shadow
    // schedule and pose collector are shared by both lanes.
    using DrawBatch::arm;
    using DrawBatch::program;
    using DrawBatch::pixel;
    using DrawBatch::layout;
    using DrawBatch::portraitVertex;
    using DrawBatch::portraitPixel;
    using DrawBatch::directoryUsage;
    using DrawBatch::setAutoLearn;
    using DrawBatch::prioritizeAutoLearn;
    using DrawBatch::learnInBackground;
    using DrawBatch::autoLearnedShapes;
    using DrawBatch::autoLearning;
    using DrawBatch::learnedShapes;
#ifdef GW2VR_LAB
    using DrawBatch::animation;
    using DrawBatch::pauseShadows;
#endif
#ifdef GW2VR_SIM
    using DrawBatch::controlOnProducer;
#endif
    ~CaptureRing() {single();}
    unsigned slots() const noexcept {return second_?2:1;}
    // Producer only. This permission never overrides a scene still in use.
    void allowAdjacent(bool allow) noexcept {adjacent_=allow;}
#ifdef GW2VR_MOTION_AUDIT
    // Keep both sets of resources. Hold only new work that would queue
    // behind a scene the consumer has not imported yet.
    void singleLead(bool hold) noexcept {singleLead_=hold;}
#endif
    // Once per game frame, at PostRender.
    void frame() noexcept {
        prelight_.endFrame();
        if(age_<1000) ++age_;
        scenePipeline.sample(inFlight());
    }
    unsigned inFlight() const noexcept {
        const auto* lane=older();
        return front_->inFlight()+(lane?lane->inFlight():0);
    }
    // The first scenes compile shaders and prove the calibration. Leave
    // them alone, as well as a view that is not yet on the headset.
    enum class Admission { Allow, Closed, Spacing, Unsealed, Retired, Busy, Retry };
    Admission admission() const noexcept {
#ifdef GW2VR_MOTION_AUDIT
        if(singleLead_)return Admission::Closed;
#endif
        if(!lab::sceneSlots.load() || tight_ || consumedBatch.load()<4)return Admission::Closed;
        if(age_<spacing())return Admission::Spacing;
        if(!front_->sealedLive())return Admission::Unsealed;
        if(front_->idle() || front_->emptyResult())return Admission::Retired;
        if(!settled())return Admission::Busy;
        // If the former lens stopped fitting, an already queued partner
        // can still deliver the new view. Give it a chance to finish. If
        // it fails too, keep the retry at the front until Control sees
        // its result. Otherwise each empty lane can silently be reused
        // while the other is being processed, starving recalibration.
        const auto* prior=older();
        if(front_->sequence()==retrying_ ||
           (prior && prior->sequence()+1==front_->sequence() && prior->emptyResult()))return Admission::Retry;
        return Admission::Allow;
    }
    bool canOverlap() const noexcept {return admission()==Admission::Allow;}
#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_SIGNAL)
    // A normal start runs just before frame(). A depth-marker start runs
    // just after it. Count the same recording frame in both cases.
    void startedAtMarker() noexcept {age_=1;}
    // Single-threaded devices capture ordered surfaces without the
    // off-screen preparatory draw. The other lane must already exist.
    // Use only the normal adjacent-frame permit and never arm a new
    // shadow, calibration or repair frame partway through the world.
    bool markerOverlap() const noexcept {
        return adjacent_ && second_ && front_->effects().single && !front_->needsShadowFrame() && canOverlap();
    }
    // The current frame already passed frame(). Only reuse the older lane.
    // A concurrent acknowledgement must never redirect us into refresh(),
    // which can block reaping the newer worker in the middle of a draw.
    bool tryMarkerOverlap(ID3D11Device* dev,unsigned expected) {
        if(!expected || expected+1==0 || front_->sequence()!=expected ||
           !markerOverlap() || !wanted(dev))return false;
        auto* lane=older();
        if(!lane || !lane->reusableNow() || !markerOverlap() ||
           canRecapture(expected) || !lane->capture(dev,expected+1))return false;
        front_=lane;
        startedAtMarker();
        return true;
    }
#endif
    // An older scene that has not reached the headset yet.
    bool backlog() const noexcept {return !settled();}
    bool refresh(ID3D11Device* dev,bool recalibrate=false,bool learn=false) {
        const auto next=front_->sequence()+1;
        // The headset may have it before its worker has quite ended. The lane
        // joins that last moment. A refusal here would end True VR.
        if(canRecapture(front_->sequence())) {
            if(!settled() || !next) return false;
            if(!wanted(dev) && second_) {
                const bool moved=front_!=this;
                // With separate head and world workers the latest import
                // can stay one ahead of the displayed pair indefinitely.
                // If that import still belongs to the second lane, retain
                // its exports for one more cycle and use the primary lane.
                // Its next acknowledgement supersedes the older import,
                // including an imported scene rejected for display.
                if(moved && consumedBatch.load()<front_->sequence()) {
                    front_->join();
                    if(!capture(dev,next,recalibrate,learn)) return false;
                    front_=this;age_=0;
                    return true;
                }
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
    bool retryEmpty(ID3D11Device* dev) {
        if(!settled() || !front_->retryEmpty(dev)) return false;
        retrying_=front_->sequence();
        return true;
    }
    bool resumeRefresh(ID3D11Device* dev) {return front_->resumeRefresh(dev);}
    bool interruptRefresh() {return front_->interruptRefresh();}
    void cancelCapture() {
        prelight_.clear();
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
        prelight_.clear();
        if(second_) {
            if(!second_->stopped()) return false;
            second_->join();
        }
        if(!DrawBatch::resetCapture()) return false;
        single();
        // The next session may use another GPU or have much more room.
        // Always query its budget before the first overlapping scene.
        forgetBudget();
        return true;
    }
    std::string finish() {
        prelight_.clear();
        if(second_) second_->cancelCapture();
        single();
        forgetBudget();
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
    bool needsEffectFrame() const noexcept {return front_->needsEffectFrame();}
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
    // Both boundaries of the run and the surrounding colour pass must use
    // the same camera, target and sequence. A sealed lane cannot see them.
    void observeMarks(ID3D11DeviceContext* c,UINT w,UINT h,UINT n,bool direct) {
        front_->observeMarks(c,w,h,n,direct);
    }
    void observeOpaque(ID3D11RenderTargetView* rt) {front_->observeOpaque(rt);}
    void observeBlend(ID3D11DeviceContext* c,UINT w,UINT h) {front_->observeBlend(c,w,h);}
    void onBlend(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,ID3D11DepthStencilView* z,UINT w,UINT h) {
        front_->onBlend(c,rt,z,w,h);
    }
    void prelight(ID3D11DeviceContext* c,NormalMatch::Shape shape,UINT w,UINT h) {
        DrawBatch::prelight(prelight_,c,shape,w,h);
    }
    void acceptNormals() noexcept {front_->acceptNormals(prelight_);}
    void directional(ID3D11DeviceContext* c,UINT w,UINT h) {front_->directional(c,w,h);}
    void lamp(ID3D11DeviceContext* c) {front_->lamp(c);}
    template<class... Args> void captureSurface(Args&&... args) {front_->captureSurface(std::forward<Args>(args)...);}
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
    template<class... Args> void sampleShadow(Args&&... args) {front_->sampleShadow(std::forward<Args>(args)...);}
#endif
    void sample(ID3D11DeviceContext* c,ID3D11VertexShader* vs,UINT n,UINT first,INT base,UINT copies=0,UINT start=0,
                OverlayBlend overlay=OverlayBlend::None,bool surfaceOnly=false,SurfaceBlend factors={},DrawShape shape={}
#ifdef GW2VR_TEST_DRAW_BINDINGS
                ,DrawBindings::Invocation* checked=nullptr
#endif
                ) {
        front_->sample(c,vs,n,first,base,copies,start,overlay,surfaceOnly,factors,shape
#ifdef GW2VR_TEST_DRAW_BINDINGS
                       ,nullptr,false,checked
#endif
                       );
    }
};
} // namespace vr
