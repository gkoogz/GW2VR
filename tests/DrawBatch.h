#pragma once
#include "GeometryStart.h"
#include "GeometryBudget.h"
#ifdef GW2VR_TEST_POST_COST
#include "PostCost.h"
#endif
#ifdef GW2VR_TEST_INPUT_BATCH
#include "InputBatch.h"
#endif
#ifdef GW2VR_MOTION_AUDIT
#include "MotionCoverage.h"
#include "UpdateCost.h"
#include "CollectionCost.h"
#endif
#include "DeviceDirectory.h"
#include <cstring>
#include "Snapshot.h"
#include "CapturedBatch.h"
#ifdef GW2VR_TEST_CONSTANT_STORAGE
#include "ConstantStorageTrial.h"
#endif
#include "SceneryAudit.h"
#if defined(GW2VR_LAB)
#include "AnimationCapture.h"
#include "ParticleCapture.h"
#endif
#include "PlayerParts.h"
#include "CalibrationCache.h"
#include "MaterialCapture.h"
#include "NormalMatch.h"
#include "OverlayCapture.h"
#include "EffectLayer.h"
#include "SurfaceAudit.h"
#include "EffectCensus.h"
#include "VertexInput.h"
#include "PlacementInput.h"
#include "InputSurvey.h"
#include "StagePool.h"
#include "GeometryPages.h"
#ifdef GW2VR_MOTION_AUDIT
#include "RecipeAudit.h"
#endif
#include "CompletionSignal.h"
#include "WarpReplay.h"
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
#include "ShadowBridge.h"
#include "ShadowFit.h"
#endif
#include "good_render.h"
#include "MapPause.h"
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <unordered_map>
#include <algorithm>
#include <sstream>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <cstring>
#include <future>

namespace vr {
#ifdef GW2VR_TEST_DELAY
// Allow a second complete world capture to reach the pipeline before
// the first worker discovers that the camera changed.
namespace test { inline std::atomic<unsigned> beforeFitMs{}; }
#endif
#ifdef GW2VR_TEST_SIGNAL
// Stands in for a worker that loses the processor right after it published.
namespace test { inline std::atomic<unsigned> holdWorkerMs{}; inline std::atomic<bool> workerHeld{}; }
#endif
// Draw hooks only snapshot inputs, without replacing application draws or
// shaders. At the completed world boundary an optional compute dispatch
// converts a private shadow snapshot, then restores the compute bindings.
// Eye rendering and material replay use a separate device.
class DrawBatch {
#ifdef GW2VR_FRAME_AUDIT
    audit::InputSurvey inputs_;
    std::unordered_map<const void*,unsigned> effectIDs_;
    std::ostringstream motions_;
    unsigned motionCount_{};
    void surveyEffect(ID3D11DeviceContext* ctx,void* vs,void* ps,void* tex,unsigned blend,
                      UINT n,UINT first,INT base,UINT copies,UINT start,bool direct,bool strip,
                      unsigned group) {
        static const bool enabled=GetFileAttributesA(GW2VR_AUDIT_DIR "surface-motion")!=INVALID_FILE_ATTRIBUTES;
        if(!enabled || motionCount_>=40000 || sequence_>100) return;
        auto number=[&](const void* p) {
            return p?effectIDs_.try_emplace(p,unsigned(effectIDs_.size()+1)).first->second:0;
        };
        using Buffer=Microsoft::WRL::ComPtr<ID3D11Buffer>;
        Buffer vb,ib,vc,pc[4];
        UINT stride{},offset{},indexOffset{};
        DXGI_FORMAT fmt{};
        ctx->IAGetVertexBuffers(0,1,&vb,&stride,&offset);
        ctx->IAGetIndexBuffer(&ib,&fmt,&indexOffset);
        ctx->VSGetConstantBuffers(0,1,&vc);
        ID3D11Buffer* data[4]{};
        ctx->PSGetConstantBuffers(0,4,data);
        for(unsigned i=0;i<4;++i) pc[i].Attach(data[i]);
        if(!motionCount_++)
            motions_<<"scene gap vs ps tex blend count first base copies start direct strip stride off fmt ioff"
                       " vb use size ib iuse isize vc vuse vsize pc puse psize p1 u1 s1 p2 u2 s2 p3 u3 s3\n";
        motions_<<sequence_<<' '<<group<<' '<<number(vs)<<' '<<number(ps)<<' '<<number(tex)<<' '<<blend
                <<' '<<n<<' '<<first<<' '<<base<<' '<<copies<<' '<<start<<' '<<direct<<' '<<strip
                <<' '<<stride<<' '<<offset<<' '<<fmt<<' '<<indexOffset;
        for(auto* b:{vb.Get(),ib.Get(),vc.Get(),pc[0].Get(),pc[1].Get(),pc[2].Get(),pc[3].Get()}) {
            D3D11_BUFFER_DESC d{};
            if(b) b->GetDesc(&d);
            motions_<<' '<<number(b)<<' '<<d.Usage<<' '<<d.ByteWidth;
        }
        motions_<<'\n';
    }
#endif
    friend struct IntervalTest; // offline staging and clock-boundary fixture
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct ProgramEntry { std::shared_ptr<Program> program; };
    struct LayoutEntry {
        std::shared_ptr<const std::vector<Attribute>> elements;
        PlacementInput placement;
        bool same(const LayoutEntry& other) const noexcept {
            if(placement.kind!=other.placement.kind || placement.extent!=other.placement.extent ||
               elements->size()!=other.elements->size()) return false;
            for(size_t i=0;i<elements->size();++i) {
                const auto& a=(*elements)[i];const auto& b=(*other.elements)[i];
                if(a.semantic!=b.semantic || a.index!=b.index || a.format!=b.format || a.offset!=b.offset ||
                   a.slot!=b.slot || a.step!=b.step) return false;
            }
            return true;
        }
    };
    using VertexDirectory=DeviceDirectory<ID3D11VertexShader,ProgramEntry>;
    using LayoutDirectory=DeviceDirectory<ID3D11InputLayout,LayoutEntry,512>;
    struct Pending {
        Snapshot draw;
        MaterialCapture::Pending material;
        GeometryPages::Slice slice;
        Ptr<ID3D11Buffer> b;
        ConstantReadback::Range vertex;
        NormalMatch::Pending shading;
    };
    // Everything that outlives a single scene. Normally one DrawBatch owns
    // it alone. With overlapping captures two of them share it: the game
    // thread records one scene at a time and the workers run in scene order.
    struct Common;
    std::shared_ptr<Common> common_=std::make_shared<Common>();
    std::mutex& registry_=common_->registry;
    VertexDirectory& programs_=common_->programs;
    VertexDirectory& exactOnly_=common_->exactOnly;
    UINT& exactBytes_=common_->exactBytes;
    UINT& registered_=common_->registered;
    LayoutDirectory& layouts_=common_->layouts;
    size_t& layoutBytes_=common_->layoutBytes;
    std::vector<Pending> work_;
#ifdef GW2VR_TEST_INPUT_BATCH
    audit::InputRows<Snapshot,GeometryPages::Slice> inputRows_;
#endif
    MaterialCapture materials_{common_->materials};
    OverlayCapture overlays_;
    StagePool pool_;
    ConstantReadback vertexReadback_,pixelReadback_;
#ifdef GW2VR_TEST_CONSTANT_STORAGE
    std::shared_ptr<capture::ConstantStorage> constantBank_;
    audit::ConstantPoolTrial::Sample bankUse_{};
#endif
    NormalMatch normals_;
    GeometryPages pages_;
    GeometryPages::Indices indices_;
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
    ShadowBridge& shadows_=common_->shadows;
    bool shadowFrame_=true,expandedFrame_{};
    static bool wantsShadows() noexcept {
#ifdef GW2VR_LAB
        return lab::shadowScenery.load();
#else
        return true;
#endif
    }
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK) && !defined(GW2VR_SIM_SHADOW_ONCE))
    ShadowRenewal& renewal_=common_->renewal;
#endif
#endif
    UINT constantBytes_{};
#ifdef GW2VR_MOTION_AUDIT
    UINT skinInspected_{};
#endif
    scenery::InputEvidence inputEvidence_{};
    UINT instanceCalls_{},instancedVS_{},instancedLayouts_{},instancedCaptured_{},expanded_{};
    // Only the first camera establishes the refresh shader map. Appended
    // angles fit their own mesh independently and cannot evict that map.
    // No source pixels, camera pose or geometry are restored from it.
    CalibrationCache& primaryCalibration_=common_->primaryCalibration;
    scenery::CameraFit& cameraFit_=common_->cameraFit;
    scenery::Catalog& catalog_=common_->catalog;
    scenery::MotionHistory& motion_=common_->motion;
    PlayerParts& parts_=common_->parts; // what moves with the player
    scenery::InstanceHistory& placements_=common_->placements;
#ifdef GW2VR_LAB
    AnimationCapture& animation_=common_->animation;
    ParticleCapture& particles_=common_->particles;
    MeshResidency& residency_=common_->residency;
#endif
    size_t& primaryPrograms_=common_->primaryPrograms;
    bool returningPrimary_{};
    good_render::Camera pose_{};
    DrawCamera::Ticket fullView_;
    bool sameReport_{};
    WalkAvatar avatar_{};
    WalkTravel& travel_=common_->travel;
    bool recalibrate_=true;
    bool learning_{}, interrupted_{};
    unsigned unknownDraws_{};
    unsigned eligible_{};
    std::atomic<unsigned>& learnedShapes_=common_->learnedShapes;
    unsigned sequence_=1;
    ULONGLONG time_{};
    std::atomic<bool> completed_{};
    // The worker has published and will not touch shared state again.
    std::atomic<bool> finished_{true};
    // The other capture lane, if there is one. Scenes are read strictly in
    // order, so this lane waits while an older scene is still being read.
    DrawBatch* peer_{};
    unsigned lane_{};
    bool busy() const noexcept {return enabled_ && (!completed_.load() || !finished_.load());}
    bool reading() const noexcept {return delivered_ && !finished_.load();}
    bool held() const noexcept {return peer_ && peer_->sequence_<sequence_ && peer_->busy();}
    // One survey at a time owns the shared probe pages.
    bool probing_{};
    // Read from the producer only after completed_ publishes the result.
    bool published_{},needCalibration_{},missingCalibration_{};
    HRESULT fenceStatus_{S_OK};
    unsigned finishedDraws_{},finishedParts_{},changedProjection_{};
    bool emptyScene_{};
    std::string history_;
    Ptr<ID3D11Texture2D> depth_;
    FramePublisher shared_;
    FramePublisher surfaces_;
    Ptr<ID3D11Texture2D> opaqueColor_;
    bool haveOpaque_{};
    // The scene target is held only between the first and last mark of a run.
    GroundMarks marks_;
    // What the solid route held before it looked at the present draw.
    size_t heldBefore_{SIZE_MAX};
    // Rig tool, see EffectCensus.h. One flag is read per draw while it sleeps.
    EffectCensus census_;
    void closeCensus() {
        const auto* last=work_.empty()?nullptr:&work_.back();
        census_.close(work_.size(),last?&last->draw:nullptr,last?last->material.data.get():nullptr);
    }
    std::array<FramePublisher,GroundMarks::limit> markSurfaces_;
    Ptr<ID3D11Texture2D> markTarget_;
    bool beginMarks(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h) {
        if(!camera_) {++marks_.refused[GroundMarks::Camera];return false;}
        if(marks_.count>=GroundMarks::limit) {++marks_.refused[GroundMarks::Limit];return false;}
        Ptr<ID3D11Resource> res;
        Ptr<ID3D11Texture2D> tex;
        rt->GetResource(&res);
        ++marks_.refused[GroundMarks::Copy];
        if(!res || FAILED(res.As(&tex))) return false;
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        if(d.Width!=w || d.Height!=h) return false;
        // The colour before the run goes straight into the surface the eyes
        // read. One mark is drawn in every scene of the game, so every
        // captured scene pays for these copies.
        if(!markSurfaces_[marks_.count].begin(ctx,tex.Get())) return false;
        --marks_.refused[GroundMarks::Copy];
        ++marks_.copies;
        markTarget_=std::move(tex);
        return true;
    }
    void endMarks(ID3D11DeviceContext* ctx) {
        if(!markTarget_) return;
        const auto target=std::move(markTarget_);
        const auto i=marks_.count;
        if(!camera_) {markSurfaces_[i].abandon();return;} // released in the middle of a run
        FrameInfo f{};
        f.lens=camera_->lens;f.zFar=camera_->zFar;f.width=camera_->width;f.height=camera_->height;
        f.camera=pose_;f.sequence=sequence_;f.capturedMs=time_;
        if(markSurfaces_[i].finish(ctx,target.Get(),f,marks_.runs[i])) {++marks_.count;++marks_.copies;}
        else ++marks_.refused[GroundMarks::Copy];
    }
    void clearMarks() noexcept {
        for(auto& s:markSurfaces_) s.abandon();
        marks_={};markTarget_.Reset();
    }
    // Only a volume placed by a known vertex transform qualifies. A pass over
    // the whole screen has no such transform and stays out.
    bool groundMark(ID3D11DeviceContext* c,UINT w,UINT h,UINT n,bool direct) {
        Ptr<ID3D11DepthStencilState> state;
        c->OMGetDepthStencilState(&state,nullptr);
        if(!state) return false;
        D3D11_DEPTH_STENCIL_DESC z{};
        state->GetDesc(&z);
        if(z.DepthEnable && z.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO) return false;
        // A sheet tested against the depth takes the way of every see-through
        // effect and is counted there (CoverageBudget::refused, candidates).
        if(z.DepthEnable && (z.DepthFunc==D3D11_COMPARISON_LESS_EQUAL || z.DepthFunc==D3D11_COMPARISON_LESS)) return false;
        Ptr<ID3D11BlendState> bs;
        UINT mask{};
        c->OMGetBlendState(&bs,nullptr,&mask);
        if(!bs) return false;
        D3D11_BLEND_DESC blend{};
        bs->GetDesc(&blend);
        const auto& b=blend.RenderTarget[0];
        if(!b.BlendEnable || !(mask&1u) || !(b.RenderTargetWriteMask&7)) return false;
        const auto refuse=[&](GroundMarks::Refusal why) {++marks_.refused[why];return false;};
        Ptr<ID3D11RenderTargetView> rt;
        c->OMGetRenderTargets(1,&rt,nullptr);
        if(!rt || overlays_.color!=reinterpret_cast<uintptr_t>(rt.Get())) return refuse(GroundMarks::Target);
        D3D11_VIEWPORT vp{};
        UINT count=1;
        c->RSGetViewports(&count,&vp);
        if(direct || n<6 || count!=1 || vp.TopLeftX || vp.TopLeftY || vp.Width!=w || vp.Height!=h)
            return refuse(GroundMarks::View);
        Ptr<ID3D11VertexShader> vs;
        c->VSGetShader(&vs,nullptr,nullptr);
        {
            std::lock_guard guard(registry_);
            if(!programs_.find(vs.Get()) && !exactOnly_.find(vs.Get())) return refuse(GroundMarks::Vertex);
        }
        const auto depth=materials_.readsSceneDepth(c,w,h);
        if(depth!=MaterialCapture::DepthUse::Ready)
            return refuse(depth==MaterialCapture::DepthUse::NoProgram?GroundMarks::Program:GroundMarks::DepthInput);
        ++marks_.draws;
        return markTarget_ || beginMarks(c,rt.Get(),w,h);
    }
    EffectLayer::Background background_{};
    struct CoverageBudget {
        UINT candidates{},count{},elements{},stored{};
        // See-through draws of the scene turned away before they are counted
        // as candidates: an effect the eyes lack may have left here.
        std::array<UINT,SurfaceRefusal::Reasons> refused{};
        size_t bytes{};
#ifdef GW2VR_EYE_AUDIT
        UINT stencil{},blend{},raster{},invalidVs{},missingLayout{},instanceMismatch{},badStreams{},capacity{};
#endif
    } coverage_;
    struct Interval {
        // The primary worker may still be reading the previous packet.
        // Share only its locked shader dictionaries, never pages or tickets.
        StagePool pool;
        GeometryPages pages;
        MaterialCapture materials;
        std::vector<Pending> work;
        CoverageBudget usage{};
        struct Stamp {BetweenFrames::Key key;unsigned group{};bool accepted{};};
        std::array<Stamp,BetweenFrame::maxDraws> stamps{};
        std::array<BetweenFrame,BetweenFrame::maxIntervals> groups{};
        std::array<std::vector<GeometryPages::Slice>,BetweenFrame::maxIntervals> slices{};
        Interval(){materials.limitInterval(BetweenFrame::textureBytes);}
        bool earlier(const BetweenFrames::Key& k,unsigned group) const noexcept {
            for(size_t i=0;i<work.size();++i) if(stamps[i].group!=group && stamps[i].key==k) return true;
            return false;
        }
        bool validate(BetweenFrames& gate,const good_render::Moment& m,uint64_t now) noexcept {
            bool any=false;
            for(size_t i=0;i<work.size();++i) {
                auto& s=stamps[i];
                if(!s.group || s.group>groups.size()) continue;
                s.accepted=gate.accept(s.key,s.group,m,now,groups[s.group-1]);
                any|=s.accepted;
            }
            return any;
        }
        void unmap(ID3D11DeviceContext* c) noexcept {
            pages.unmap(c,pool);
            materials.unmapReadback(c);
        }
        // Only after the next complete packet's fence. No flush or spin.
        void map(ID3D11DeviceContext* c) {
            materials.mapReadback(c);
            pages.map(c);
            materials.retryBusy(c);
            for(size_t i=0;i<work.size();++i) {
                const auto& stamp=stamps[i];
                if(!stamp.accepted) continue;
                auto& p=work[i];
                if(!read(c,p.b.Get(),p.draw.cb)) continue;
                p.draw.material=materials.take(c,p.material,read);
                if(!p.draw.material) continue;
                slices[stamp.group-1].push_back(p.slice);
                groups[stamp.group-1].draws.push_back(std::move(p.draw));
            }
            work.clear();
        }
        void copy(CapturedBatch& frame) {
            materials.copyReadback();
            GeometryPages::Indices unpack;
            for(size_t i=0;i<groups.size();++i) {
                auto& g=groups[i];
                if(g.draws.empty()) continue;
                pages.resolve(g.draws,slices[i],unpack);
                unpack.finish(g.draws);
                if(g.draws.empty()) continue;
                for(const auto& d:g.draws) {
                    d.witness.add(ledger::Resolved);
                    d.witness.add(ledger::Material);
                }
                frame.between.push_back(std::move(g));
            }
        }
    };
    std::unique_ptr<BetweenFrames>& historyGate_=common_->historyGate;
    std::unique_ptr<Interval>& gap_=common_->gap;
    std::unique_ptr<Interval> sealedGap_,mappedGap_;
    bool completeBoundary_{};
    void discardBetween() noexcept {
        historyGate_.reset();gap_.reset();sealedGap_.reset();completeBoundary_=false;
        // mappedGap_ is owned by the CPU reader until drainReadback().
    }
    void closeBetween(const good_render::Moment& m) noexcept {
        if(!historyGate_) return;
        if(!completeBoundary_ || !matched_.color || !fx_.color || !layer_.single || !allowFx_ || m.map) {
            discardBetween();
            return;
        }
        const auto now=GetTickCount64();
        if(gap_ && gap_->validate(*historyGate_,m,now)) sealedGap_=std::move(gap_);
        gap_.reset();
        historyGate_->advance(m,now);
        completeBoundary_=false;
    }
#ifdef GW2VR_EYE_AUDIT
    SurfaceAudit audit_;
#endif
    MatchedFrame matched_,fx_;
    EffectLayer layer_;
    bool allowFx_{};
    unsigned fxStart_{};
    double startMs_{},stageMs_{};
#ifdef GW2VR_MOTION_AUDIT
    audit::RecipeAudit recipe_;
#endif
    double sealedAt_{};
    size_t stagedRows_{};
    double inputMs_{},imageMs_{};
    Ptr<ID3D11Query> fence_;
    CompletionSignal signal_;
    double retryAt_{};
    std::shared_ptr<Calibration> camera_;
    GeometryBudget geometry_{};
    UINT bytes_{}, known_{}, knownLayout_{}, rejected_{}, polls_{};
    bool sealed_{}, enabled_{}, delivered_{};
    enum class Pickup : unsigned char { None, AfterBridge, NextDraw };
    Pickup pickup_{};
    std::string result_;
    std::thread renderer_;
    // Mapped D3D objects stay with the submitting thread. Only their borrowed
    // read-only bytes are read by the worker, before it raises readersDone_.
    Ptr<ID3D11DeviceContext> mappedContext_;
    DWORD ownerThread_{};
    std::atomic<bool> readersDone_{true};
    std::mutex readLock_;
    std::condition_variable readersFinished_;
    UINT retired_{};
    double unmapMs_{},lastUnmapMs_{};
    void releaseViews() {
        {
            std::lock_guard guard(readLock_);
            readersDone_=true;
        }
        readersFinished_.notify_all();
    }

    template<class Context>
    static HRESULT readBuffer(Context* ctx,ID3D11Buffer* src,std::vector<uint8_t>& data) {
        D3D11_BUFFER_DESC d{};
        src->GetDesc(&d);
        data.reserve(d.ByteWidth);
        D3D11_MAPPED_SUBRESOURCE m{};
        const auto hr=ctx->Map(src,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
        if(hr!=S_OK) return hr;
        const auto start=static_cast<const uint8_t*>(m.pData);
        data.assign(start,start+d.ByteWidth);
        ctx->Unmap(src,0);
        return S_OK;
    }
    static bool read(ID3D11DeviceContext* ctx,ID3D11Buffer* src,std::vector<uint8_t>& data) {
        return readBuffer(ctx,src,data)==S_OK;
    }
    // A completed EVENT is insufficient on some drivers. A single busy
    // draw, page or calibration image should not change world visibility.
    // Resume on a later normal callback under the existing capture deadline.
    // All temporary constant and depth mappings are released here.
    template<class Context> bool stageInputs(Context* ctx) {
        ConstantReadback::PairedReader<Context> vertices(ctx,vertexReadback_),pixels(ctx,pixelReadback_);
#ifdef GW2VR_TEST_PIXEL_DELTA
        PixelCounts counts;
        const bool sharePixels=materials_.pixelTable.begin(sequence_);
#endif
#ifdef GW2VR_TEST_INPUT_BATCH
        // The increment also handles a completed row with no material.
        // Early returns for a busy VS or PS never reach it. Each lane keeps
        // its partial destination private until ALL pages are ready.
        const auto advance=[&] {
            inputRows_.advance(stagedRows_,work_[stagedRows_],[this](Pending& row) {
                row.draw.camera=camera_;
                pool_.recycle(row.b);
                row.draw.material=materials_.take(mappedContext_.Get(),row.material,read);
            });
        };
        for(;stagedRows_<work_.size();advance()) {
#else
        for(;stagedRows_<work_.size();++stagedRows_) {
#endif
            auto& p=work_[stagedRows_];
            if(p.draw.cb.empty()) {
#ifdef GW2VR_TEST_CONSTANT_STORAGE
                // Keep partial rows private through retries. Do not change
                // allocation policy for material, probe or animation data.
                HRESULT hr;
                if(p.vertex.page) {
                    const uint8_t* src=nullptr;
                    hr=vertices.get(p.vertex,src);
                    if(hr==S_OK) {
                        bankUse_.prepare(constantBank_.get(),p.draw.cb,p.vertex.bytes);
                        p.draw.cb.assign(src,src+p.vertex.bytes);
                    }
                } else hr=readBuffer(ctx,p.b.Get(),p.draw.cb);
#else
                const auto hr=p.vertex.page ? vertices.read(p.vertex,p.draw.cb) : readBuffer(ctx,p.b.Get(),p.draw.cb);
#endif
                if(hr==DXGI_ERROR_WAS_STILL_DRAWING) {++inputEvidence_.vertexWait;return false;}
                if(hr!=S_OK) continue;
            }
            auto& mat=p.material;
            if(!mat.data) continue;
            if(p.shading.programs) {
                using Wait=NormalMatch::Pending::Wait;
                Wait wait;
                p.draw.authored=p.shading.resolve(vertices,pixels,p.draw.vs->projection,p.draw.cb,&wait);
                if(wait==Wait::Vertex) {++inputEvidence_.vertexWait;return false;}
                if(wait==Wait::Pixel) {++inputEvidence_.pixelWait;return false;}
            }
            for(size_t i=0;i<mat.buffers.size();++i) {
                auto& data=mat.data->constants[i];
                if(!mat.data->constant(i).empty() || (!mat.buffers[i] && !mat.ranges[i].page)) continue;
#ifdef GW2VR_TEST_PIXEL_DELTA
                if(sharePixels && mat.ranges[i].page) {
                    const uint8_t* bytes=nullptr;
                    const auto hr=pixels.get(mat.ranges[i],bytes);
                    if(hr==DXGI_ERROR_WAS_STILL_DRAWING) {++inputEvidence_.pixelWait;return false;}
                    if(hr!=S_OK) {mat.data.reset();break;}
                    const auto n=mat.ranges[i].bytes;
                    auto& block=mat.data->sharedConstants[i];
                    block=materials_.pixelTable.intern(bytes,n,ConstantPage::keyFor,counts);
                    if(!block) data.assign(bytes,bytes+n);
                    continue;
                }
#endif
                const auto hr=mat.ranges[i].page ? pixels.read(mat.ranges[i],data) :
                    readBuffer(ctx,mat.buffers[i].Get(),data);
                if(hr==DXGI_ERROR_WAS_STILL_DRAWING) {++inputEvidence_.pixelWait;return false;}
                if(hr!=S_OK) {mat.data.reset();break;}
            }
        }
        if(depth_ && camera_ && camera_->depth.empty()) {
            auto& info=*camera_;
            info.depth.resize(size_t(info.width)*info.height);
            D3D11_MAPPED_SUBRESOURCE m{};
            const auto hr=ctx->Map(depth_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
            if(hr==S_OK) {
                for(UINT y=0;y<info.height;++y)
                    std::memcpy(info.depth.data()+size_t(y)*info.width,static_cast<const BYTE*>(m.pData)+size_t(y)*m.RowPitch,info.width*4);
                ctx->Unmap(depth_.Get(),0);
            } else {
                info.depth.clear();
                if(hr==DXGI_ERROR_WAS_STILL_DRAWING) {++inputEvidence_.depthWait;return false;}
                depth_.Reset();
            }
        }
        if(!pages_.mapReady(ctx)) {++inputEvidence_.pageWait;return false;}
        return true;
    }
    // Optional sparse depth fits. This path owns no texture bindings or
    // mutable game state. It never switches the main packet to CPU vertices.
    struct Probe {
        static constexpr UINT budget=6u*1024*1024;
        struct Item {
            Snapshot draw;
            GeometryPages::Slice slice;
            Ptr<ID3D11Buffer> cb;
        };
        struct Result {
            CalibrationCache cache;
            unsigned added{};
        };
        std::future<Result> task;
        GeometryPages pages;
        std::vector<Item> pending;
        std::vector<GeometryPages::Slice> slices;
        std::vector<Snapshot> draws;
        Ptr<ID3D11Texture2D> staging;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        UINT width{},height{};
        unsigned cursor{},skip{},known{},elements{},unfamiliar{},attempts{};
        std::atomic<unsigned> added{};
        std::atomic<bool> busy{};
        bool enabled{},urgent{},collect{},copied{},ignore{};
        lab::ProbeSchedule schedule;
        // Programs are owned by the device registry for this capture. Keep
        // only scheduling data here, no input bytes or old geometry.
        struct Visit {
            unsigned attempted{},tries{},observed{},offset{};
            bool select(unsigned round,bool priority,bool burst) {
                if(attempted==round) return false;
                // Give an untested program first use of the next small batch.
                if(burst && !priority && attempted && round-attempted<3) return false;
                if(observed!=round) {
                    observed=round;
                    // A shader may draw both a tiny hidden detail and a
                    // visible surface. Vary the representative on retry.
                    offset=priority?0:tries++%3;
                }
                if(offset) {--offset;return false;}
                return true;
            }
        };
        std::unordered_map<const Program*,Visit> visits;
        unsigned round{};
        bool anchored{},priority{},burst{};
        void notice(const Program* vs) {
            if(enabled && anchored && visits.size()<CalibrationCache::programCapacity &&
               visits.try_emplace(vs).second) schedule.arrival();
        }
        void enable(bool on) {
            enabled=on;
            if(!on) {ignore=true;urgent=false;schedule={};}
        }
        const DrawBatch* owner{};
        bool ready() const {
            return !task.valid() || task.wait_for(std::chrono::seconds(0))==std::future_status::ready;
        }
        // Only after joining the reader. A reset polls first. Only final
        // device teardown may wait for a private fit still using this DLL.
        void clear() {
            task={};
            staging.Reset();width=height=0;
            pages.reset();pending.clear();draws.clear();slices.clear();
            busy=false;added=0;schedule={};cursor=unfamiliar=0;
            visits.clear();round=0;anchored=priority=burst=false;
            collect=copied=ignore=urgent=false;owner=nullptr;
        }
        void begin(CalibrationCache& cache,bool full,unsigned missed) {
            if(full) {ignore=true;schedule={};visits.clear();}
            anchored=!full && cache.hasReference();
            if(task.valid() && ready()) {
                try {
                    auto result=task.get();
                    if(!ignore && result.added) {
                        cache=std::move(result.cache);
                        added+=result.added;
                    }
                } catch(...) {} // Optional evidence can never invalidate live geometry.
            }
            pending.clear();draws.clear();slices.clear();pages.reset();
            known=elements=attempts=0;
            missed+=unfamiliar;unfamiliar=0;
            const auto now=GetTickCount64();
            copied=false;
            collect=enabled && !full && !task.valid() && schedule.request(now,urgent,missed);
            busy=collect || task.valid();
            if(!collect) return;
            ++round;
            priority=urgent;
            burst=schedule.remaining!=0;
            skip=urgent || (anchored && burst) || missed<=12 ? 0 : cursor%missed;
            cursor=skip+(schedule.remaining?std::max(7u,missed/lab::ProbeSchedule::rounds):7u);
            ignore=urgent=false;
            schedule.started(now);
        }
        template<class Prepare>
        void stage(ID3D11DeviceContext* ctx,StagePool& pool,const Snapshot& d,bool familiar,Prepare prepare,
                   unsigned count,ID3D11Buffer* cb,UINT cbBytes,GeometryPages::Range ib,UINT indexSize,
                   GeometryPages::Range vb,GeometryPages::Range instances,DrawShape shape={}) {
            if(!collect || !enabled || d.overlay!=OverlayBlend::None || pending.size()>=16 ||
               count>96000 || elements+count>196608) return;
            Visit* visit=nullptr;
            if(familiar) {
                if(anchored || known>=4 || count>12000 || vb.bytes>512*1024) return;
            } else {
                if(skip) {--skip;return;}
                if(anchored) {
                    notice(d.vs.get());
                    const auto it=visits.find(d.vs.get());
                    if(it==visits.end() || !it->second.select(round,priority,burst)) return;
                    visit=&it->second;
                } else if(std::count_if(pending.begin(),pending.end(),[&](const auto& p){return p.draw.vs==d.vs;})>=5) return;
            }
            // Limit failed allocations too when a large vertex stream
            // exhausts the byte budget before reaching the draw count.
            if(++attempts>24 || !prepare()) return;
            Item p;
            Ptr<ID3D11Device> device;
            ctx->GetDevice(&device);
            if(!pool.buffer(device.Get(),cbBytes,p.cb) ||
               !pages.stage(ctx,pool,budget,ib,indexSize,vb,instances,p.slice,shape)) return;
            ctx->CopyResource(p.cb.Get(),cb);
            p.draw=d;
            pending.push_back(std::move(p));
            elements+=count;
            if(familiar) ++known;
            if(visit) visit->attempted=round;
        }
        // WORLD_FINISHED follows both possible AFTER_OPAQUE orderings.
        void depth(ID3D11DeviceContext* ctx,ID3D11Texture2D* src,const Calibration& c) {
            if(!collect || !enabled || copied || (!anchored && pending.size()<3) || pending.size()==known) return;
            D3D11_TEXTURE2D_DESC d{};
            src->GetDesc(&d);
            if(d.Width!=c.width || d.Height!=c.height || d.ArraySize!=1 || d.SampleDesc.Count!=1 ||
               d.MipLevels!=1 || d.Width*d.Height>9u*1024*1024 ||
               (d.Format!=DXGI_FORMAT_R32_FLOAT && d.Format!=DXGI_FORMAT_R32_TYPELESS)) return;
            if(!staging || width!=d.Width || height!=d.Height) {
                d.Format=DXGI_FORMAT_R32_FLOAT;d.Usage=D3D11_USAGE_STAGING;
                d.MiscFlags=d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                Ptr<ID3D11Device> dev;ctx->GetDevice(&dev);
                staging.Reset();
                if(FAILED(dev->CreateTexture2D(&d,nullptr,&staging))) return;
                width=d.Width;height=d.Height;
            }
            ctx->CopyResource(staging.Get(),src);
            copied=true;
        }
        void map(ID3D11DeviceContext* ctx,StagePool& pool,const Calibration& c) {
            if(!copied || !enabled) return;
            if(FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped))) {
                mapped={};return;
            }
            pages.map(ctx);
            auto camera=std::make_shared<Calibration>();
            camera->lens=c.lens;camera->zFar=c.zFar;
            camera->width=std::min(512u,width);camera->height=std::min(288u,height);
            for(auto& p:pending) {
                if(!DrawBatch::read(ctx,p.cb.Get(),p.draw.cb)) continue;
                pool.recycle(p.cb);
                p.draw.camera=camera;
                draws.push_back(std::move(p.draw));
                slices.push_back(p.slice);
            }
        }
        void unmap(ID3D11DeviceContext* ctx,StagePool& pool) {
            if(!mapped.pData) return;
            pages.unmap(ctx,pool);
            ctx->Unmap(staging.Get(),0);
            mapped={};
        }
        // Same CPU reader as the main capture. Borrow the mapped bytes
        // only until releaseViews. WARP gets private arrays and immutable VS.
        void resolve(const CalibrationCache& cache) {
            if(!collect) return;
            const size_t minimum=anchored?1:3;
            if(!mapped.pData || draws.size()<minimum) {busy=false;return;}
            GeometryPages::Indices unpack;
            pages.resolve(draws,slices,unpack);
            if(draws.size()<minimum) {busy=false;return;}
            unpack.finish(draws);
            // These are precisely the texel centers sampled by estimateScale
            // in WarpReplay. Keep only these samples from the staging map.
            auto& c=*draws.front().camera;
            c.depth.resize(size_t(c.width)*c.height);
            for(UINT y=0;y<c.height;++y) {
                const auto row=(2*y+1)*height/(2*c.height);
                const auto* src=reinterpret_cast<const float*>(static_cast<const BYTE*>(mapped.pData)+row*mapped.RowPitch);
                for(UINT x=0;x<c.width;++x) c.depth[y*c.width+x]=src[(2*x+1)*width/(2*c.width)];
            }
            task=std::async(std::launch::async,[input=std::move(draws),original=cache,w=width,h=height]() mutable {
                const auto n=original.survey(input,w,h);
                return Result{std::move(original),unsigned(n)};
            });
        }
    };
    Probe& probe_=common_->probe;
    struct Common {
        std::mutex registry;
        VertexDirectory programs,exactOnly;
        UINT exactBytes{},registered{};
        LayoutDirectory layouts;
        size_t layoutBytes{};
        std::shared_ptr<MaterialCapture::Directory> materials=std::make_shared<MaterialCapture::Directory>();
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        ShadowBridge shadows;
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK) && !defined(GW2VR_SIM_SHADOW_ONCE))
        ShadowRenewal renewal;
#endif
#endif
        CalibrationCache primaryCalibration;
        scenery::CameraFit cameraFit;
        scenery::Catalog catalog;
        scenery::MotionHistory motion;
        PlayerParts parts;
        scenery::InstanceHistory placements;
#ifdef GW2VR_LAB
        AnimationCapture animation;
        ParticleCapture particles;
        MeshResidency residency;
#endif
        size_t primaryPrograms{};
        WalkTravel travel;
        std::atomic<unsigned> learnedShapes{};
        std::unique_ptr<BetweenFrames> historyGate;
        std::unique_ptr<Interval> gap;
        Probe probe;
        Common() {}
    };
    template<class Context> void launch(ID3D11DeviceContext* ctx,Context* reader) {
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope launchCost(PostCost::Launch);
#endif
        pickup_=Pickup::None;
        if(mappedContext_ && (ownerThread_!=GetCurrentThreadId() || mappedContext_.Get()!=ctx)) return;
        try {
            const auto before=monotonicMs();
            // All mapped textures and geometry pages stay private to this
            // sealed batch. A later poll reads only incomplete resources.
            // Cancellation can drain immediately until a CPU reader starts.
#if defined(GW2VR_TEST_INPUT_BATCH) && !defined(GW2VR_EYE_AUDIT)
            const bool initial=!mappedContext_;
#endif
            if(!mappedContext_) {
                ownerThread_=GetCurrentThreadId();
                mappedContext_=ctx;
#ifdef GW2VR_TEST_POST_COST
                PostCost::Scope imageCost(PostCost::MapImages);
#endif
                materials_.mapReadback(ctx,reader);
            }
            const auto inputs=monotonicMs();
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope inputCost(PostCost::MapInputs);
#endif
#if defined(GW2VR_TEST_INPUT_BATCH) && !defined(GW2VR_EYE_AUDIT)
            // Calibration and the optional projection probe keep their
            // regular staging-pool order. Do not change a decision on retry.
            if(initial)inputRows_.begin(work_.size(),!stagedRows_ && !recalibrate_ &&
                !(probing_ && probe_.copied),materials_.readbackReady());
#endif
            const bool ready=stageInputs(reader);
#ifdef GW2VR_TEST_POST_COST
            inputCost.finish();
#endif
            const auto retry=monotonicMs();
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope retryCost(PostCost::MapImages);
#endif
            const bool images=materials_.retryBusy(reader);
#ifdef GW2VR_TEST_POST_COST
            retryCost.finish();
#endif
            inputMs_+=retry-inputs;
            imageMs_+=(inputs-before)+(monotonicMs()-retry);
            if(!images) ++inputEvidence_.textureWait;
            if(!ready || !images) {
#ifdef GW2VR_TEST_INPUT_BATCH
                inputRows_.retry();
#endif
                fenceStatus_=S_FALSE;return;
            }
            readersDone_=false;
            finished_=false;
            startCopy(ctx);
        }
        catch(...) {
            // Includes CPU allocation and std::thread creation failures.
            releaseViews();
            drainReadback();
            delivered_=true;
            completed_=finished_=true;
            result_="Could not start independent readback";
        }
    }
    void startCopy(ID3D11DeviceContext* ctx) {
#ifdef GW2VR_EYE_AUDIT
        audit_.finish(ctx,sequence_);
#ifdef GW2VR_FRAME_AUDIT
        inputs_.flush();
        if(motions_.tellp()>0) {
            FILE* out=nullptr;
            if(!fopen_s(&out,GW2VR_AUDIT_DIR "surface-motion.tsv","a") && out) {
                std::fputs(motions_.str().c_str(),out);
                std::fclose(out);
            }
            motions_.str("");motions_.clear();
        }
#endif
#if defined(GW2VR_FRAME_AUDIT) && defined(GW2VR_LAB)
        {
            const auto& r=residency_.report;
            FILE* stats=nullptr;
            if(!fopen_s(&stats,GW2VR_AUDIT_DIR "residency.tsv","a") && stats) {
                std::fprintf(stats,"%u %u %u %zu %zu %u %u\n",sequence_,r.draws,r.reused,r.requested,
                             r.saved,bytes_,pages_.stats.gpuPacked);
                std::fclose(stats);
            }
        }
#endif
        if(sequence_%18==1) {
            FILE* fp=nullptr;
            if(!fopen_s(&fp,GW2VR_AUDIT_DIR "budget.tsv","a") && fp) {
                materials_.auditBudget(fp,sequence_);
#ifdef GW2VR_FRAME_AUDIT
                if(sequence_%108==19) materials_.auditRanges(work_,sequence_);
#endif
                std::fclose(fp);
                if(!fopen_s(&fp,GW2VR_AUDIT_DIR "staging.tsv","a") && fp) {
                    std::lock_guard guard(registry_);
                    std::fprintf(fp,"%u %zu %zu %zu %u %u %u %u %u %u %u %u %u %u %zu\n",
                        sequence_,programs_.size(),exactOnly_.size(),layouts_.size(),known_,knownLayout_,
                        coverage_.candidates,coverage_.count,coverage_.invalidVs,coverage_.missingLayout,
                        coverage_.instanceMismatch,coverage_.badStreams,coverage_.capacity,bytes_,coverage_.bytes);
                    std::fclose(fp);
                }
                if(!fopen_s(&fp,GW2VR_AUDIT_DIR "states.tsv","a") && fp) {
                    std::fprintf(fp,"%u %u %u %u %u %u\n",sequence_,coverage_.stencil,coverage_.blend,coverage_.raster,
                        coverage_.stored,coverage_.elements);
                    std::fclose(fp);
                }
            }
        }
#endif
#ifdef GW2VR_TEST_CONSTANT_STORAGE
        audit::constantPool.observe(bankUse_);
        std::shared_ptr<CapturedBatch> frame;
        if(constantBank_)frame=std::make_shared<capture::ReturningBatch<CapturedBatch>>(constantBank_);
        else frame=std::make_shared<CapturedBatch>();
#else
        auto frame=std::make_shared<CapturedBatch>();
#endif
        const auto readStarted=monotonicMs();
        frame->began=startMs_;
        // A deferred poll counts toward fence latency. Only the CPU time
        // actually spent collecting the rows belongs in the read cost.
        frame->sealedAt=sealedAt_; frame->readAt=readStarted-inputMs_-imageMs_;
        if(signal_.armed()) {
            // The query can answer just before the waiting thread wakes up.
            const auto done=signal_.doneAt();
            frame->gpuDoneAt=done>0 ? std::clamp(done,sealedAt_,std::max(sealedAt_,frame->readAt)) : frame->readAt;
            signal_.forget();
        }
        frame->stagingMs=stageMs_;
        frame->matched=matched_;
        frame->fx=fx_;
        frame->marks=marks_;
        frame->fxStart=fxStart_;
        frame->fxSingle=layer_.single;
        frame->fxResult=layer_.result;
        frame->fxReadOnly=layer_.readOnly;frame->fxBlendable=layer_.blendable;frame->fxEligible=layer_.eligible;
        frame->fxSeen=layer_.seen;frame->fxDraws=layer_.draws;
        frame->fxAdd=layer_.added;frame->fxSolid=layer_.solid;
        frame->time=time_;
        frame->sequence=sequence_;
        frame->lane=lane_;
#ifdef GW2VR_LAB
        frame->animation=animation_.feed(sequence_);
#endif
        frame->eligible=eligible_;
        frame->unknown=unknownDraws_;
        frame->staged=unsigned(work_.size());
        frame->effectsTested=overlays_.tested;
        frame->effectsStaged=overlays_.staged;
        frame->effectsPath={overlays_.differentTarget,overlays_.stencil,overlays_.blend,overlays_.raster,
                            overlays_.state,overlays_.original};
        frame->surfaceCandidates=coverage_.candidates;
        frame->surfaceRefused=coverage_.refused;
        frame->surfaceStaged=coverage_.count;
        frame->mergeAngle=recalibrate_ && sequence_>1 && !learning_;
        frame->camera=pose_;
        frame->avatar=avatar_;
        frame->evidence.inputs=inputEvidence_;
        materials_.detailEvidence(frame->evidence);
        auto& batch=frame->draws;
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        if(shadowFrame_) {
            frame->expandedShadow=expandedFrame_;
            shadows_.map(ctx,frame->shadows);
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK) && !defined(GW2VR_SIM_SHADOW_ONCE))
            renewal_.captured(avatar_,GetTickCount64());
#endif
        }
#endif
        if(sealedGap_) {
            mappedGap_=std::move(sealedGap_);
            try {mappedGap_->map(ctx);}
            catch(...) {mappedGap_->unmap(ctx);mappedGap_.reset();}
        }
        if(probing_ && probe_.copied && camera_) try {probe_.map(ctx,pool_,*camera_);}
        catch(...) {probe_.draws.clear();}
        const auto textureMapMs=imageMs_+monotonicMs()-readStarted;
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope gatherCost(PostCost::Gather);
#endif
        std::vector<GeometryPages::Slice> slices;
        const auto geometryMapMs=inputMs_;
#ifdef GW2VR_TEST_INPUT_BATCH
        if(!inputRows_.finish(stagedRows_,work_.size(),batch,slices,rejected_))
#endif
        {
            batch.reserve(work_.size());
            slices.reserve(work_.size());
            for(auto& p:work_) {
                auto& data=p.draw;
                data.camera=camera_;
                if(data.cb.empty()) {++rejected_;continue;}
                pool_.recycle(p.b);
                slices.push_back(p.slice);
                data.material=materials_.take(ctx,p.material,read);
                batch.push_back(std::move(data));
            }
        }
        work_.clear(); depth_.Reset(); fence_.Reset(); camera_.reset();
#ifdef GW2VR_TEST_POST_COST
        gatherCost.finish();
#endif
        if(frame->animation) try {
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope animateCost(PostCost::Animate);
            PostCost::Scope inspectPoseCost(PostCost::PoseInspect);
#endif
            PlayerGeometry::Inputs inputs;
            for(size_t j=0;j<batch.size();++j) {
                const auto& d=batch[j];
                if(!d.animationSlot || !d.transientGeometry) continue;
                pages_.inspect(slices[j],[&](const uint8_t* ib,const uint8_t* vb,UINT bytes,UINT size,UINT available){
                    inputs.add({d.animationSlot,ib,vb,bytes,size,available});
                });
            }
#ifdef GW2VR_TEST_POST_COST
            inspectPoseCost.finish();
            PostCost::Scope priorityPoseCost(PostCost::PosePriority);
#endif
            frame->animation->prioritize(batch,frame->camera,frame->avatar,inputs);
#ifdef GW2VR_TEST_POST_COST
            priorityPoseCost.finish();
#endif
            frame->animation->refreshPrior(batch,frame->camera,frame->avatar,frame->time,&inputs,fullView_,frame->began);
        } catch(...) {} // A missed pose may never invalidate the complete scene.
        frame->readMs=monotonicMs()-frame->readAt;
        delivered_=true;
        // The simulator can move just this copy job onto the producer to
        // measure the same work under nearly identical live conditions.
        auto copy=[this,slices=std::move(slices)](CapturedBatch& input,double& textures,double& streams) {
                const auto beforeImages=monotonicMs();
                materials_.copyReadback();
                if(mappedGap_) try {mappedGap_->copy(input);}
                catch(...) {input.between.clear();}
                const auto beforeStreams=monotonicMs();
                textures=beforeStreams-beforeImages;
                rejected_+=pages_.resolve(input.draws,slices,indices_);
                if(probing_) try {probe_.resolve(primaryCalibration_);}
                catch(...) {probe_.busy=false;}
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
                if(shadowFrame_) shadows_.resolve(input.shadows);
#endif
                streams=monotonicMs()-beforeStreams;
        };
        double textureCopyMs{},geometryCopyMs{};
        bool synchronous=false;
#ifdef GW2VR_SIM
        synchronous=controlOnProducer;
        if(synchronous) {
            copy(*frame,textureCopyMs,geometryCopyMs);
            frame->readMs=monotonicMs()-frame->readAt;
        }
#endif
#ifdef GW2VR_TEST_POST_COST
        // Only the cost of starting the worker on the render owner.
        PostCost::Scope workerCost(PostCost::Worker);
#endif
        renderer_=std::thread([this,inOrder=peer_!=nullptr,geometryMapMs,textureMapMs,synchronous,textureCopyMs,geometryCopyMs,
                               copy=std::move(copy),frame=std::move(frame),view=std::move(fullView_),same=sameReport_]() mutable {
            struct Last {std::atomic<bool>& flag;~Last() {flag=true;}} last{finished_};
            try {
                if(!synchronous) copy(*frame,textureCopyMs,geometryCopyMs);
                const auto geometry=pages_.stats;
                releaseViews();
                if(frame->draws.empty()) {
                    result_="No eligible indexed input";
                    missingCalibration_=needCalibration_;
                    emptyScene_=true;
                    completed_=true;
                    return;
                }
                const auto beforeUnpack=monotonicMs();
                indices_.finish(frame->draws);
                for(const auto& s:frame->draws) {
                    if(s.triangles().empty()) continue;
                    if(s.vertexSample && s.vertexSample->complete())
                        ++frame->evidence.inputs.vertexReady;
                    s.witness.add(ledger::Resolved);
                    if(s.material && s.material->program) s.witness.add(ledger::Material);
                }
                // Indices refer to the joint staging order until finish().
                frame->splitSurfaceInputs();
                const auto unpackMs=monotonicMs()-beforeUnpack;
#ifdef GW2VR_MOTION_AUDIT
                const auto registerBegin=monotonicMs();
#endif
                const auto diffuse=materials_.finishDiffuse(frame->draws);
                if(recalibrate_) {
                    const auto purpose=needCalibration_ || learning_ ? ReplayPurpose::DepthFit : ReplayPurpose::Diagnostic;
                    ClipSource common;
                    result_=diffuse+"\n"+replaySnapshots(frame->draws,&frame->mesh,purpose,&common);
                    if(learning_) {
                        learnedShapes_=unsigned(primaryCalibration_.extend(frame->draws,frame->mesh));
                        // Publish only validated draws, including the original
                        // fits if the new calibration yields no additions.
                        primaryCalibration_.apply(frame->draws,frame->mesh);
                    } else if(!frame->mergeAngle)
                        primaryPrograms_=primaryCalibration_.learn(frame->draws,frame->mesh,common);
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
                    if(frame->sequence==1 && shadowFrame_ && wantsShadows()) {
                        try {
                            result_+="\n"+shadows_.report(frame->shadows,frame->draws);
                            result_+="\n"+calibrateShadows(*frame);
                            frame->supplementCamera=frame->camera;
                            frame->supplementTime=frame->time;
                        } catch(...) {
                            frame->supplement={};
                            result_+="\nShadow recovery skipped, retaining primary only";
                        }
                        frame->shadows.clear();
                    }
#endif
                    result_+="\nPrimary calibration | sequence "+std::to_string(frame->sequence)
                        +" | programs "+std::to_string(primaryPrograms_)
                        +(frame->mergeAngle?" | retained during append":" | learned");
                    result_+="\nInitial instance calls "+std::to_string(instanceCalls_)+" | VS "+std::to_string(instancedVS_)+
                        " | layouts "+std::to_string(instancedLayouts_)+" | staged "+std::to_string(instancedCaptured_)+
                        " | instance elements "+std::to_string(expanded_);
                } else {
#ifdef GW2VR_TEST_DELAY
                    if(const auto delay=test::beforeFitMs.load()) Sleep(delay);
#endif
                    primaryCalibration_.apply(frame->draws,frame->mesh,&probe_.unfamiliar,&changedProjection_);
                    result_="Refresh "+std::to_string(sequence_)+" | fresh input draws "+std::to_string(frame->draws.size())
                        +" | projection reused "+std::to_string(frame->mesh.parts.size())
                        +" | capture to ready ms "+std::to_string(GetTickCount64()-time_)+" | "+diffuse;
                    if(returningPrimary_)
                        result_+="\nPrimary refresh | sequence "+std::to_string(frame->sequence)
                            +" | programs "+std::to_string(primaryPrograms_)
                            +" | aligned draws "+std::to_string(frame->mesh.parts.size());
                }
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK) && !defined(GW2VR_SIM_SHADOW_ONCE))
#ifdef GW2VR_MOTION_AUDIT
                const auto historyBegin=monotonicMs();
#endif
                // Registration and scenery recognition use private, already
                // mapped data on the capture worker. They must neither delay
                // the game for a GPU read nor discard an otherwise good view.
                try {
                    if(frame->mergeAngle || frame->mesh.parts.empty()) {cameraFit_.reset();catalog_.reset();motion_.reset();placements_.reset();parts_.reset();}
                    else {
                        frame->fringe.motion.active=true;
                        frame->evidence.fit=cameraFit_.update(frame->camera,frame->avatar,frame->draws,
                                                           frame->mesh,frame->sequence,frame->time);
                        scenery::CameraFit::publish(view,frame->camera,frame->evidence.fit,same);
                        if(frame->evidence.fit.corrected) {
                            frame->matched.info.camera=frame->fx.info.camera=frame->camera;
                            if(frame->supplementTime==frame->time) frame->supplementCamera=frame->camera;
                            if(switches::worldFeet.on()) scenery::seatWithDraws(frame->avatar,frame->evidence.fit);
                        }
                        frame->fringe=catalog_.update(frame->camera,frame->avatar,frame->draws,
                            cameraFit_.landmarks(),frame->sequence,frame->time,frame->evidence,cameraFit_.actors());
                        frame->fringe.motion.active=true;
                        frame->fringe.motion=motion_.update(frame->camera,frame->avatar,frame->draws,frame->mesh,
                                                          frame->sequence,frame->time);
                        for(auto id:frame->fringe.motion.tags) frame->evidence.stationary+=id!=0;
                        frame->evidence.absent=unsigned(frame->fringe.motion.absent.size());
                        {
                            // A camera the draws don't confirm can be a tick away.
                            const auto& fit=frame->evidence.fit;
                            frame->evidence.parts=parts_.update(frame->camera,frame->avatar,frame->draws,frame->surfaces,
                                frame->mesh,frame->animation.get(),fit.inliers && !fit.travel.rejected);
                        }
                        if(frame->animation) frame->animation->select(frame->draws,frame->mesh,frame->fringe.motion);
#ifdef GW2VR_FRAME_AUDIT
                        static const bool skipGroups=GetFileAttributesA(GW2VR_AUDIT_DIR "disable-groups")!=INVALID_FILE_ATTRIBUTES;
                        if(!skipGroups)
#endif
                        frame->fringe.instances=placements_.update(frame->camera,frame->avatar,frame->draws,
                            frame->mesh,frame->sequence,frame->time,cameraFit_.actors());
#ifdef GW2VR_FRAME_AUDIT
                        frame->fringe.sample=frame->sequence;
                        scenery::auditScenery(*frame,cameraFit_);
#endif
                    }
                } catch(...) {cameraFit_.reset();catalog_.reset();motion_.reset();placements_.reset();parts_.reset();}
                for(auto& interval:frame->between){
                    if(!interval.align(frame->camera))interval.draws.clear();
                    interval.registration.reset();
                }
                if(frame->sequence>1 && !frame->mesh.parts.empty()) {
                    try {
                        renewal_.collect(*frame,wantsShadows());
                        if(!frame->supplementStatus.empty()) result_+="\n"+frame->supplementStatus;
                        if(shadowFrame_ && wantsShadows()) {
                            result_+="\nShadow recapture "+std::to_string(frame->sequence)+" | "+
                                shadows_.report(frame->shadows,frame->draws);
                            renewal_.submit(*frame);
                        }
                    } catch(...) {result_+="\nShadow renewal failed, retaining primary only";}
                    frame->shadows.clear();
                }
#endif
#ifdef GW2VR_MOTION_AUDIT
                auto& cost=vr::audit::updateCost;
                ++cost.captures;
                cost.ms(cost.stage,frame->stagingMs);
                cost.ms(cost.mapGeo,geometryMapMs);
                cost.ms(cost.mapImage,textureMapMs);
                cost.ms(cost.copyGeo,geometryCopyMs);
                cost.ms(cost.copyImage,textureCopyMs);
                cost.ms(cost.unpack,unpackMs);
                cost.ms(cost.calibrate,historyBegin-registerBegin);
                cost.ms(cost.history,monotonicMs()-historyBegin);
                cost.ms(cost.decoded,monotonicMs()-frame->readAt);
#endif
                std::ostringstream stats;
                if(overlays_.enabled) {
                    size_t materials=0,calibrated=0;
                    for(const auto& draw:frame->draws)
                        if(draw.overlay!=OverlayBlend::None && draw.material) ++materials;
                    for(const auto& part:frame->mesh.parts)
                        if(part.draw<frame->draws.size() && frame->draws[part.draw].overlay!=OverlayBlend::None &&
                           frame->draws[part.draw].material) ++calibrated;
                    stats<<"\nOverlay pass "<<sequence_<<" | tested "<<overlays_.tested<<" | state "<<overlays_.state
                         <<" | original PS "<<overlays_.original<<" | staged "<<overlays_.staged
                         <<" | materials "<<materials<<" | calibrated "<<calibrated<<" | elements "<<overlays_.elements
                         <<" | different target "<<overlays_.differentTarget<<" | comparison or stencil "<<overlays_.stencil
                         <<" | blend "<<overlays_.blend<<" | raster "<<overlays_.raster;
                }
                stats<<"\nGeometry read "<<sequence_<<" | maps "<<geometry.maps<<" | streams "<<geometry.streams
                     <<" | failures "<<geometry.failures<<" | payload bytes "<<geometry.payload
                     <<" | compact indices "<<geometry.compact<<" | geometry ms "<<geometryMapMs+geometryCopyMs
                     <<" | unpack ms "<<unpackMs<<" | geometry map ms "<<geometryMapMs
                     <<" | geometry copy ms "<<geometryCopyMs<<" | texture map ms "<<textureMapMs
                     <<" | texture copy ms "<<textureCopyMs
                     <<" | GPU vertex draws "<<geometry.gpuDraws<<" | GPU vertex bytes "<<geometry.gpuBytes
                     <<" | GPU vertex packed "<<geometry.gpuPacked;
                result_+=stats.str();
                if(synchronous) result_+=" | copy on producer";
                // An early consumer can acknowledge as soon as it has
                // imported shared surfaces. Commit the report first so even
                // that path sees a finished producer when it requests more.
                // An isolated snapshot can succeed even when there is no
                // reusable fit. Do not flash that snapshot as the first pair
                // of a walking session. The next pose cannot use it.
                missingCalibration_=needCalibration_ && !primaryPrograms_;
                const bool publish=!missingCalibration_ &&
                    (recalibrate_ && !learning_ && !needCalibration_ ?
                        !frame->mesh.vertices.empty() : !frame->mesh.parts.empty());
                published_=publish;
                emptyScene_=!publish;
                finishedDraws_=unsigned(frame->draws.size());
                finishedParts_=unsigned(frame->mesh.parts.size());
#ifdef GW2VR_MOTION_AUDIT
                if(publish) recipe_.observe(frame->sequence,frame->draws,frame->mesh);
#endif
                completed_=true;
                frame->publishedAt=monotonicMs();
#ifdef GW2VR_TEST_DELAY
                if(test::decodeDelayMs) Sleep(test::decodeDelayMs); // the worker, never the game
#endif
                if(publish) publishBatch(std::move(frame),inOrder);
#ifdef GW2VR_TEST_SIGNAL
                if(const auto ms=test::holdWorkerMs.load()) {
                    test::workerHeld=true;
                    Sleep(ms);
                    test::workerHeld=false;
                }
#endif
            }
            catch(...) {
                releaseViews();
                result_="Independent readback or WARP test failed";
                completed_=true;
            }
        });
    }
public:
    DrawBatch()=default;
protected:
    explicit DrawBatch(std::shared_ptr<Common> shared):common_(std::move(shared)) {}
    static std::unique_ptr<DrawBatch> openLane(DrawBatch& first) {
        std::unique_ptr<DrawBatch> next(new DrawBatch(first.common_));
        next->recalibrate_=false;
        next->lane_=1;
        next->peer_=&first;first.peer_=next.get();
        return next;
    }
    static void closeLane(DrawBatch& first,std::unique_ptr<DrawBatch>& lane) {
        if(!lane) return;
        first.peer_=nullptr;
        lane->join();
        if(lane->probe_.owner==lane.get()) {lane->probe_.collect=lane->probe_.copied=false;lane->probe_.owner=nullptr;}
        lane.reset();
    }
public:
    // Start scene `sequence` in this lane, whatever it captured before.
    bool capture(ID3D11Device* dev,unsigned sequence,bool recalibrate=false,bool learn=false) {
        if(busy() || !dev) return false;
        join();
        result_.clear();
        completed_=returningPrimary_=interrupted_=false;
        sequence_=sequence;
        return prepareRefresh(dev,recalibrate || learn,learn);
    }
    bool stopped() const noexcept {return !enabled_ && !(renderer_.joinable() && !completed_);}
    // Nothing of the last scene is needed by the worker or the headset.
    bool idle() const noexcept {
        return !enabled_ || (!busy() && (!published_ || wasTaken(sequence_)));
    }
    // At a render callback we may reap an exited worker, never wait for
    // it. The last publication precedes actual thread exit and unmapping.
    bool reusableNow() noexcept {
        return idle() && (!mappedContext_ || readersDone_.load()) &&
            (!renderer_.joinable() || WaitForSingleObject(renderer_.native_handle(),0)==WAIT_OBJECT_0);
    }
    bool sealedLive() const noexcept {return enabled_ && sealed_ && !recalibrate_ && !learning_ && !shadowFrame() && SUCCEEDED(fenceStatus_);}
    bool shadowFrame() const noexcept {
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        return shadowFrame_ || wantsShadows();
#else
        return false;
#endif
    }
    bool working() const noexcept {return busy();}
    unsigned sequence() const noexcept {return sequence_;}
#ifdef GW2VR_SIM
    bool controlOnProducer{};
#endif
    // Normal post() polls without waiting. Only cancellation/teardown can
    // wait here, and only for borrowed memory, never calibration or replay.
    void drainReadback() {
        if(!mappedContext_ || ownerThread_!=GetCurrentThreadId()) return;
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope retireCost(PostCost::Retire);
#endif
        if(!readersDone_) {
            std::unique_lock lock(readLock_);
            readersFinished_.wait(lock,[this]{ return readersDone_.load(); });
        }
        const auto start=monotonicMs();
        pages_.unmap(mappedContext_.Get(),pool_);
        if(probing_) probe_.unmap(mappedContext_.Get(),pool_);
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        shadows_.retire(mappedContext_.Get());
#endif
        materials_.unmapReadback(mappedContext_.Get());
        if(mappedGap_) {mappedGap_->unmap(mappedContext_.Get());mappedGap_.reset();}
#ifdef GW2VR_TEST_INPUT_BATCH
        inputRows_.cancel(); // an interrupted poll or a failed allocation
#endif
        mappedContext_.Reset();
        lastUnmapMs_=monotonicMs()-start;
        unmapMs_+=lastUnmapMs_;
        ++retired_;
    }
    void join(){
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope joinCost(PostCost::Join);
#endif
        drainReadback();
        if(renderer_.joinable()) renderer_.join();
    }
    // Producer thread only. The copy worker may still be reading mapped
    // memory, so retain all page storage until it has surrendered the views.
    void cancelCapture() {
#ifdef GW2VR_LAB
        particles_.cancel();animation_.cancel();residency_.clear();
#endif
        discardBetween();
        pickup_=Pickup::None;
        signal_.forget();
        enabled_=false;
        pages_.cancelGpu();
        materials_.cancelGpu();
        drainReadback();
    }
    // Only after capture and XR have released all shared surfaces.
    // The paired world/depth handles are borrowed rather than NT handles.
    void releaseExports() {
        travel_.reset();
#ifdef GW2VR_LAB
        particles_.cancel();animation_.cancel();residency_.clear();
#endif
        discardBetween();
        probe_.clear();
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK) && !defined(GW2VR_SIM_SHADOW_ONCE))
        renewal_.finish();
#endif
        signal_.reset();
        pages_.clearGpu();
        materials_.clearGpu();
        shared_={};layer_={};fx_={};surfaces_={};opaqueColor_.Reset();haveOpaque_=false;
        clearMarks();markSurfaces_={};
        matched_={};
    }
    // A stopped producer and a retired XR reader can start a new calibration
    // without unloading the game, re-hooking D3D, or losing the shader registry.
    bool resetCapture() {
        if(enabled_ || (renderer_.joinable() && !completed_)) return false;
        join();
        if(!probe_.ready()) return false;
        clearBatches();
        releaseExports();
        materials_.resetTrials();
#if defined(GW2VR_LAB)
        renewal_.invalidate();
        shadows_.clear();
#endif
        work_.clear();
        normals_.reset();
        vertexReadback_.clear();pixelReadback_.clear();
#ifdef GW2VR_TEST_CONSTANT_STORAGE
        constantBank_.reset();
#endif
        depth_.Reset();camera_.reset();fence_.Reset();
        pages_.reset();pool_.nextFrame();materials_.nextFrame();indices_={};
        primaryCalibration_={};primaryPrograms_=0;
        cameraFit_.reset();catalog_.reset();motion_.reset();placements_.reset();parts_.reset();
        sequence_=1;recalibrate_=true;
        returningPrimary_=learning_=interrupted_=sealed_=delivered_=false;
        unknownDraws_=constantBytes_=0;
        instanceCalls_=instancedVS_=instancedLayouts_=instancedCaptured_=expanded_=0;
        geometry_={};
        bytes_=known_=knownLayout_=rejected_=polls_=0;
        learnedShapes_=0;completed_=false;
        startMs_=stageMs_=0;time_=0;
        pose_={};fullView_.reset();avatar_={};travel_.reset();result_.clear();
        importedBatch=consumedBatch=0;
        return true;
    }
    void prelight(NormalPrelude& lead,ID3D11DeviceContext* c,NormalMatch::Shape shape,UINT w,UINT h) {
#ifdef GW2VR_MOTION_AUDIT
        audit::CollectionCost::Timer timing(audit::CollectionCost::Prelight);
#endif
        if(!switches::trueLight.on()) return;
        lead.matches.observe(c,shape,w,h,[&](ID3D11VertexShader* shader,ID3D11InputLayout* layout,
                                             UINT step,NormalDraw& draw) {
            if(!shader || !layout) return;
            std::lock_guard guard(registry_);
            const auto* entry=programs_.find(shader);
            const auto* input=layouts_.find(layout);
            if(!entry || !input) return;
            const auto& placement=input->placement;
            if(draw.ordinary) {
                if(placement.kind!=PlacementInput::Kind::None) return;
            } else if(placement.kind!=PlacementInput::Kind::Instance || placement.extent>step) return;
            draw.vertex=entry->program;
            draw.layout=input->elements;
        },[&](ID3D11PixelShader* ps){return materials_.normalProgram(ps);},lead.vertices,lead.pixels
#ifdef GW2VR_MOTION_AUDIT
        ,&timing
#endif
        );
    }
    void acceptNormals(NormalPrelude& lead) noexcept {
        if(enabled_ && !sealed_ && !recalibrate_ && switches::trueLight.on())
            lead.transfer(normals_,vertexReadback_,pixelReadback_);
    }
    void directional(ID3D11DeviceContext* c,UINT w,UINT h) {
        materials_.observeLight(c,w,h);
        normals_.select(materials_.normalInput());
    }
    void lamp(ID3D11DeviceContext* c) {materials_.observeLamp(c);}
    void pixel(ID3D11PixelShader* ps,const void* src,SIZE_T len) { materials_.program(ps,src,len); }
    ~DrawBatch(){ join(); }
    DirectoryUsage directoryUsage() const {
        DirectoryUsage status;
        {
            std::lock_guard guard(registry_);
            status.vertex=programs_.size()+exactOnly_.size();
            status.layout=layouts_.size();
            status.bytes=registered_+exactBytes_+layoutBytes_;
            status.aliases=programs_.aliases()+exactOnly_.aliases()+layouts_.aliases();
            status.refused=programs_.misses()+exactOnly_.misses()+layouts_.misses();
        }
        materials_.usage(status);
        return status;
    }
    static constexpr bool programFits(size_t count,size_t used,size_t incoming) noexcept {
        return ProgramStorage::fits(count,used,incoming);
    }
    // Share the existing immutable descriptor across a draw. Limit the
    // registry lock to lookup, before any D3D work or shader creation.
    std::shared_ptr<const PixelProgram> portraitPixel(ID3D11PixelShader* ps) {
        return materials_.normalProgram(ps);
    }
    std::shared_ptr<const Program> portraitVertex(ID3D11VertexShader* vs) {
        if(!vs)return {};
        std::lock_guard guard(registry_);
        const auto* item=programs_.find(vs);
        if(!item)item=exactOnly_.find(vs);
        return item?item->program:nullptr;
    }
    void program(ID3D11VertexShader* vs,const void* code,SIZE_T len) {
        if(!vs || !code || len<32 || len>256*1024) return;
        const auto key=VertexDirectory::key(code,len);
        const auto same=[&](const ProgramEntry& e){return VertexDirectory::same(e.program->code,code,len);};
        {
            std::lock_guard guard(registry_);
#ifdef GW2VR_FRAME_AUDIT
            inputs_.program(vs,code,len);
#endif
            if(programs_.reuse(vs,key,same) || exactOnly_.reuse(vs,key,same)) return;
        }
        // Disassembly can be expensive. Run it outside the registry lock,
        // once per unseen program, and check for a concurrent insert below.
        VertexRead vertex;
        ProjectionRows projection;
        JointAddress joints;
        const auto use=classifyVertex(code,len,&vertex,&projection,&joints);
        if(use==VertexUse::Unsupported) {
#ifdef GW2VR_EYE_AUDIT
            std::lock_guard guard(registry_);
            audit_.rejected(vs,code,len);
#endif
            return;
        }
        std::lock_guard guard(registry_);
        auto& registry=use==VertexUse::ExactOnly?exactOnly_:programs_;
        auto& used=use==VertexUse::ExactOnly?exactBytes_:registered_;
        if(registry.reuse(vs,key,same)) return;
        if(!programFits(registry.size(),used,len)) {registry.refused();return;}
        const auto bytes=static_cast<const uint8_t*>(code);
        auto item=std::make_shared<Program>();
        item->vertex=vertex;
        item->projection=projection;
        item->joints=joints;
        item->code.assign(bytes,bytes+len);
        registry.add(vs,key,{item});used+=UINT(len);
    }
    // Layouts are created for multiple quality levels in one session. Budget
    // the retained descriptors and names as well as the device object count.
    static constexpr bool layoutFits(size_t count,size_t used,size_t incoming) noexcept {
        constexpr size_t limit=8ull*1024*1024;
        return count<8192 && used<=limit && incoming<=limit-used;
    }
    void layout(ID3D11InputLayout* object,const D3D11_INPUT_ELEMENT_DESC* elements,UINT count) {
        if(!object || !elements || !count || count>32) return;
        std::lock_guard guard(registry_);
        size_t bytes=sizeof(LayoutEntry)+sizeof(std::vector<Attribute>)+sizeof(Attribute)*count;
#ifdef GW2VR_FRAME_AUDIT
        inputs_.layout(object,elements,count);
#endif
        if(layouts_.find(object)) return;
        LayoutEntry item;
        uint64_t key=count;
        auto fields=std::make_shared<std::vector<Attribute>>();
        fields->reserve(count);
        UINT next=0;
        bool vertex=false;
        for(UINT i=0;i<count;++i) {
            const auto& a=elements[i];
            if(!a.SemanticName || !item.placement.add(a,next)) return;
            vertex|=!a.InputSlot;
            bytes+=std::strlen(a.SemanticName)+1;
            key=(key*16777619u)^a.Format^(uint64_t(a.InputSlot)<<16)^a.AlignedByteOffset;
            fields->push_back({a.SemanticName,a.SemanticIndex,a.Format,a.AlignedByteOffset,a.InputSlot,a.InputSlot});
        }
        if(!vertex) return;
        item.elements=std::move(fields);
        if(layouts_.reuse(object,key,[&](const LayoutEntry& existing){return existing.same(item);})) return;
        if(!layoutFits(layouts_.size(),layoutBytes_,bytes)) {layouts_.refused();return;}
        layouts_.add(object,key,std::move(item));
        layoutBytes_+=bytes;
    }
    bool arm(ID3D11Device* dev,bool requireCalibration=false) {
        normals_.reset();
        vertexReadback_.reset();pixelReadback_.reset();
        eligible_=0;
        stagedRows_=0;inputMs_=imageMs_=0;
#ifdef GW2VR_TEST_CONSTANT_STORAGE
        bankUse_={};
        if(!audit::constantPool.enabled.load())constantBank_.reset();
        else if(!constantBank_)try {constantBank_=std::make_shared<capture::ConstantStorage>();}catch(...) {}
#endif
        inputEvidence_={};
        pickup_=Pickup::None;
        fenceStatus_=S_OK;
        needCalibration_=requireCalibration && sequence_==1;
        missingCalibration_=published_=false;
        finishedDraws_=finishedParts_=changedProjection_=0;
        emptyScene_=false;
        layer_.reset();fx_={};fxStart_=0;allowFx_=haveOpaque_=false;clearMarks();
        // A retry at the depth marker can start after PostRender. Choose
        // the capture path from this device even on that first interval.
        layer_.single=(dev->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED)!=0;
        background_={};
        coverage_={};
#ifdef GW2VR_EYE_AUDIT
        audit_.reset();
#endif
        overlays_={};
        overlays_.enabled=captureOverlays.load();
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        enabled_=SUCCEEDED(dev->CreateQuery(&q,&fence_));
        if(enabled_) scenePipeline.armed();
#ifdef GW2VR_LAB
        animation_.scene(dev,sequence_,enabled_ && !recalibrate_ && layer_.single,primaryCalibration_.reference(),peer_!=nullptr);
        particles_.scene(dev,sequence_,enabled_ && !recalibrate_ && layer_.single);
        // With two captures under way scenes no longer measure time evenly.
#ifdef GW2VR_MOTION_AUDIT
        audit::motion::Coverage::eligible=residency_.report.draws;
        audit::motion::Coverage::reused=residency_.report.reused;
        audit::motion::Coverage::saved=UINT(residency_.report.saved);
#endif
        residency_.start(sequence_,enabled_ && !recalibrate_ && layer_.single && streamTransferEnabled,
                         peer_ ? unsigned(GetTickCount64()/115) : 0);
        materials_.shareComparison(enabled_ && !recalibrate_ && sequence_>1 && layer_.single);
#endif
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        if(sequence_==1) shadowFrame_=wantsShadows();
        if(enabled_ && shadowFrame_) {
#ifdef GW2VR_LAB
            expandedFrame_=lab::wideCapture.load();
#else
            expandedFrame_=true;
#endif
            shadows_.begin(expandedFrame_);
        }
#endif
        return enabled_;
    }
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
    void sampleShadow(ID3D11DeviceContext* c,UINT n,UINT first,INT base,UINT copies=0,UINT start=0,bool late=false) {
        if(!enabled_ || sealed_ || !shadowFrame_ || !wantsShadows()) return;
        if(late && !expandedFrame_) return;
        if(copies && (uint64_t(n)*copies>1200000 || copies>65536)) return;
        shadows_.sample(c,n,first,base,[this](ID3D11VertexShader* vs,ID3D11InputLayout* il,Snapshot& s) {
            std::lock_guard guard(registry_);
            const auto p=programs_.find(vs);
            if(p && !p->program->vertex.active()) s.vs=p->program;
            const auto layout=layouts_.find(il);
            if(layout && (layout->placement.kind==PlacementInput::Kind::None ||
               layout->placement.kind==PlacementInput::Kind::Instance)) s.layout=*layout->elements;
        },copies,start);
    }
#endif
#if defined(GW2VR_LAB)
    void pauseShadows() noexcept {renewal_.pause();}
#endif
    bool needsShadowFrame() const noexcept {
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK) && !defined(GW2VR_SIM_SHADOW_ONCE))
        return wantsShadows() && renewal_.due(avatar_,GetTickCount64());
#else
        return false;
#endif
    }
    // Never wait on the game thread. The consumer releases the producer
    // once the matching GPU frame has been imported on the XR thread.
    // Only one further batch may be outstanding during private preparation.
    unsigned unknownDraws() const noexcept {return unknownDraws_;}
    bool readyForImport() const noexcept {return completed_.load() && published_;}
    bool emptyResult() const noexcept {return completed_.load() && !published_;}
    bool missingCalibration() const noexcept {return completed_.load() && missingCalibration_;}
    // A completed but unmatched view can be surveyed again. A driver,
    // map/readback or software replay exception must keep its error path.
    bool needsNewView() const noexcept {return completed_.load() && emptyScene_;}
    MaterialCapture::Substitutes substitutes() noexcept {return materials_.takeSubstitutes();}
    bool projectionChanged() const noexcept {return needsNewView() && changedProjection_!=0;}
    bool waitingForGpu() const noexcept {return sealed_ && !delivered_ && fenceStatus_==S_FALSE;}
    // Between GPU readback and publication the packet belongs to the
    // reader. Only its completion flag is shared with the producer.
    bool processingCapture(unsigned capture) const noexcept {
        return enabled_ && sequence_==capture && sealed_ && delivered_ && !completed_.load();
    }
    // Producer thread only. The worker can take ownership after sealing,
    // so never inspect the packet once the GPU fence has been submitted.
    bool calibrationInFlight() const noexcept {
        return sequence_==1 && enabled_ &&
            (sealed_ || (matched_.color && matched_.depth && !work_.empty()));
    }
    const char* stage() const noexcept {
        if(completed_.load()) return published_?"published":
            finishedDraws_?"no matched projections":"no readable draws";
        if(delivered_) return "processing geometry";
        if(sealed_) return "waiting for GPU fence";
        return eligible_?"no staged geometry":"no scene draws";
    }
    std::string progress() const {
        std::ostringstream out;
        out<<stage()<<", eligible "<<eligible_<<", unrecognized "<<unknownDraws_<<", GPU polls "<<polls_;
        if(completed_.load()) out<<", programs "<<primaryPrograms_<<", read "<<finishedDraws_
            <<", fitted "<<finishedParts_<<", projection changes "<<changedProjection_;
        return out.str();
    }
    bool retryEmpty(ID3D11Device* dev) {
        if(!dev || !enabled_ || sequence_<=1 || recalibrate_ || !emptyResult() ||
           canRecapture(sequence_) || std::atomic_load(&queuedBatch)) return false;
        join();
        result_.clear();completed_=false;
        return repeatRefresh(dev);
    }
    unsigned learnedShapes() const noexcept {return learnedShapes_.load();}
    void setAutoLearn(bool enabled) noexcept {probe_.enable(enabled);}
    void prioritizeAutoLearn() noexcept {if(probe_.enabled) probe_.urgent=true;}
    void learnInBackground() noexcept {if(probe_.enabled) probe_.schedule.change();}
    unsigned autoLearnedShapes() const noexcept {return probe_.added.load();}
    bool autoLearning() const noexcept {return probe_.busy.load();}
    // On a map transition an incomplete interval has no matching camera
    // and cannot be sealed. No worker or importer owns this sequence yet.
    bool interruptRefresh() {
        travel_.reset();
#ifdef GW2VR_LAB
        particles_.cancel();animation_.cancel();residency_.clear();
#endif
        discardBetween();
        pickup_=Pickup::None;
        if(sequence_<=1 || sealed_ || delivered_ || !enabled_ || completed_) return false;
        enabled_=false;
        interrupted_=true;
        pages_.cancelGpu();
        materials_.cancelGpu();
        work_.clear();
        depth_.Reset();camera_.reset();fence_.Reset();matched_={};
        return true;
    }
    bool resumeRefresh(ID3D11Device* dev) {
        if(!interrupted_ || !dev) return false;
        interrupted_=false;
        return repeatRefresh(dev);
    }
    bool refresh(ID3D11Device* dev,bool recalibrate=false,bool learn=false) {
        if(!completed_ || !canRecapture(sequence_) || sequence_==UINT_MAX) return false;
#ifdef GW2VR_SIM
        if(sequence_>=768) return false;
#endif
        join();
#ifdef GW2VR_SIM
        history_+=result_+" | game unmap ms "+std::to_string(lastUnmapMs_)+"\n";
#endif
        result_.clear();
        completed_=false;
        returningPrimary_=recalibrate_ && sequence_>1 && !recalibrate;
        ++sequence_;
        return prepareRefresh(dev,recalibrate || learn,learn);
    }
private:
    // Retrying the same sequence rebuilds its transient resources. Keep
    // the original effect policy, subject to the current user setting.
    bool repeatRefresh(ID3D11Device* dev) {
        const bool requested=allowFx_;
        if(!prepareRefresh(dev,false,false)) return false;
        allowEffects(requested);
        return true;
    }
    bool prepareRefresh(ID3D11Device* dev,bool recalibrate,bool learn) {
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope armCost(PostCost::Arm);
#endif
        learning_=learn;
        if(learn) learnedShapes_=0;
        // Never touch what the worker of the other scene is reading, nor a
        // survey it still carries. The next capture simply asks again.
        const bool alone=!peer_ || !peer_->busy();
        probing_=false;
        if(alone || (!peer_->reading() && (probe_.owner!=peer_ || !peer_->busy()))) {
            if(peer_ && probe_.owner==peer_ && peer_->mappedContext_) peer_->drainReadback();
            probe_.begin(primaryCalibration_,recalibrate,unknownDraws_);
            probing_=probe_.collect;
            probe_.owner=probing_?this:nullptr;
        }
        unknownDraws_=0;
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        shadowFrame_=false;
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK) && !defined(GW2VR_SIM_SHADOW_ONCE))
        if(alone && (!wantsShadows() || renewal_.paused())) renewal_.invalidate();
        shadowFrame_=alone && !recalibrate && renewal_.available() && needsShadowFrame();
#endif
#endif
        pose_={};fullView_.reset();
        avatar_={};
        recalibrate_=recalibrate;
        materials_.nextFrame();
        pool_.nextFrame();
        pages_.reset();
        pages_.enableGpu(!recalibrate_ && streamTransferEnabled);
        constantBytes_=0;
#ifdef GW2VR_MOTION_AUDIT
        skinInspected_=0;
#endif
        instanceCalls_=instancedVS_=instancedLayouts_=instancedCaptured_=expanded_=0;
        geometry_={};
#ifdef GW2VR_LAB
        geometry_.separated=!recalibrate_;
#endif
        bytes_=known_=knownLayout_=rejected_=polls_=0;
        normals_.reset();
        sealed_=enabled_=delivered_=false;
        time_=0;
        matched_={};
        startMs_=stageMs_=0;
        arm(dev);
        return enabled_;
    }
public:
    EffectLayer& effects() {return layer_;}
#ifdef GW2VR_LAB
    AnimationCapture& animation() noexcept {return animation_;}
#endif
    // Called on the verified producer only. AfterOpaque can be announced
    // inside a D3D query. Begin only records scalars and never re-enters it.
    void betweenMoment(const good_render::Moment& m,bool running,const DrawCamera::Ticket& view={}) noexcept {
#ifdef GW2VR_LAB
        if(!running || m.map) travel_.reset();
        else if(enabled_)animation_.boundary(m);
        if(m.moment==good_render::MOMENT_WORLD_FINISHED) {
            const auto player=running && !m.map ?
                travel_.finish(WalkAvatar::read(m),CameraTrack::now(),m.camera,switches::doubleReportPoses.on()) : WalkAvatar{};
            animation_.end(m,running && enabled_,player,view);
            particles_.finish(m,player,view);
        }
#endif
        if(!running || !m.context || m.map || !enabled_ || !allowFx_ || !layer_.single) {
            if(historyGate_) discardBetween();
            return;
        }
        if(m.moment==good_render::MOMENT_AFTER_OPAQUE) {
            if(!historyGate_) {
                historyGate_.reset(new(std::nothrow) BetweenFrames);
                if(!historyGate_) return;
            }
            if(sealed_ && m.linear_depth) {
                historyGate_->begin(m,GetTickCount64());
#ifdef GW2VR_LAB
                if(historyGate_->active()) particles_.begin(m.context);
#endif
                if(gap_) gap_->materials.restartSurface();
            } else historyGate_->end(0);
        } else if(historyGate_ && m.moment==good_render::MOMENT_SURFACE_END) {
            if(historyGate_->active()) {
                Ptr<ID3D11RenderTargetView> rt;
                m.context->OMGetRenderTargets(1,&rt,nullptr);
#ifdef GW2VR_LAB
                particles_.boundary(rt.Get());
#endif
                historyGate_->end(reinterpret_cast<uintptr_t>(rt.Get()));
            } else if(!sealed_) completeBoundary_=true;
        } else if(historyGate_ && m.moment==good_render::MOMENT_WORLD_FINISHED && sealed_) {
            historyGate_->end(0); // an interrupted interval is never complete
            historyGate_->finish(view);
        }
    }
    bool betweenActive() const noexcept {return historyGate_ && historyGate_->active() && sealed_;}
    // A previously unseen effect needs its other bounding scene to
    // distinguish a short pulse from a newly persistent emitter.
    bool needsEffectFrame() const noexcept {return gap_ && !gap_->work.empty();}
    void captureBetween(ID3D11DeviceContext* c,UINT w,UINT h,UINT n,UINT first,INT base,
                        UINT copies,UINT start,bool direct) {
        if(!betweenActive() || !n || n>BetweenFrame::maxElements) return;
        const auto before=gap_?gap_->work.size():0u;
        const auto prior=ledger::drawRoute;
        if(before<BetweenFrame::maxDraws)
            observeSurface(c,w,h,n,first,base,copies,start,direct,true);
#ifdef GW2VR_LAB
        else particles_.truncate();
#endif
        // Missed submissions retain Between as their original reason.
        ledger::drawRoute=gap_ && gap_->work.size()>before && gap_->work.back().material.data ?
            ledger::Pulse:prior;
    }
    void allowEffects(bool on) {allowFx_=on && overlays_.enabled;}
    bool effectsAllowed() const noexcept {return allowFx_;}
    // Once the incident colour has been frozen, send *every* compatible
    // read-only blend through the same ordered list. Mixing early overlays
    // with deferred surfaces changes additive/alpha order and lets a later
    // glow overwrite the dark core of a preceding composite.
    bool orderedSurfaces() const noexcept {
        return layer_.single && haveOpaque_ && allowFx_ && enabled_ && !sealed_;
    }
    void prepareEffects(ID3D11DeviceContext* ctx,UINT w,UINT h) {
        // Never switch the immediate context state during GW2's world pass.
        // A SINGLETHREADED device cannot record a separate command list.
        if(allowFx_) {
            if(layer_.single) {
                if(!fxStart_) fxStart_=4;
            }
            else layer_.prepare(ctx,w,h);
        }
    }
    // The two color boundaries are published together. Never replace the
    // game's targets or execute an extra draw on its immediate context.
    void surfaceTarget(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT width,UINT height,bool begin) {
        Ptr<ID3D11Resource> res;
        Ptr<ID3D11Texture2D> tex;
        rt->GetResource(&res);
        if(FAILED(res.As(&tex))) return;
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        if(d.Width!=width || d.Height!=height || d.ArraySize!=1 ||
           d.MipLevels!=1 || d.SampleDesc.Count!=1) return;
        if(begin) {
            D3D11_TEXTURE2D_DESC prev{};
            if(opaqueColor_) opaqueColor_->GetDesc(&prev);
            if(prev.Width!=d.Width || prev.Height!=d.Height || prev.Format!=d.Format) {
                Ptr<ID3D11Device> dev;
                tex->GetDevice(&dev);
                d.Usage=D3D11_USAGE_DEFAULT;
                d.BindFlags=d.MiscFlags=d.CPUAccessFlags=0;
                opaqueColor_.Reset();
                if(FAILED(layer_.result=dev->CreateTexture2D(&d,nullptr,&opaqueColor_))) return;
            }
            ctx->CopyResource(opaqueColor_.Get(),tex.Get());
            haveOpaque_=true;clearMarks();
            census_.begin(sequence_);
            background_.begin(reinterpret_cast<uintptr_t>(rt));
        } else {
            endMarks(ctx);
            if(census_.active()) {closeCensus();census_.write();}
            FrameInfo f{};
            f.lens=camera_->lens;f.zFar=camera_->zFar;f.width=width;f.height=height;
            f.camera=pose_;f.sequence=sequence_;f.capturedMs=time_;
            // If there was no verified blend, publish an empty difference
            // rather than subtract a clear colour from the entire scene.
            auto* before=haveOpaque_?opaqueColor_.Get():tex.Get();
            haveOpaque_=false;
            surfaces_.capture(ctx,before,tex.Get(),f,fx_,true);
        }
    }
    void surfaceColor(const good_render::Moment& m) {
        if(!allowFx_ || !layer_.single || !enabled_ || sealed_ || !camera_ || m.map || !m.context ||
           !m.camera || !m.width || !m.height || m.width!=camera_->width || m.height!=camera_->height ||
           m.moment!=good_render::MOMENT_SURFACE_END) return;
        Ptr<ID3D11RenderTargetView> rt;
        m.context->OMGetRenderTargets(1,&rt,nullptr);
        if(rt) surfaceTarget(m.context,rt.Get(),m.width,m.height,false);
    }
    // Called ahead of every draw of the colour pass. Marks painted before the
    // first blend already belong to the incident colour. Two consecutive marks
    // share one pair of copies.
    void observeMarks(ID3D11DeviceContext* c,UINT w,UINT h,UINT n,bool direct) {
        if(!orderedSurfaces()) return;
        heldBefore_=work_.size();
        const bool mark=groundMark(c,w,h,n,direct);
        if(!mark) endMarks(c);
        if(census_.active()) {closeCensus();census_.draw(c,n,direct,mark,overlays_.color,work_.size());}
    }
    // Asked only of a draw that writes depth after the solid picture was
    // frozen and that the solid route left alone: a handful per scene.
    bool blendedWriter(ID3D11DeviceContext* c) {
        if(!switches::blendedWriters.on()) return false;
        Ptr<ID3D11BlendState> bs;
        UINT mask{};
        c->OMGetBlendState(&bs,nullptr,&mask);
        if(!bs) return false;
        D3D11_BLEND_DESC desc{};
        bs->GetDesc(&desc);
        // Only a blend the eye pass can do again, and one that lets the
        // picture behind it show.
        SurfaceBlend factors;
        const auto way=OverlayCapture::mode(desc,mask,&factors);
        if(way==OverlayBlend::None || desc.RenderTarget[0].DestBlend==D3D11_BLEND_ZERO) return false;
        return true;
    }
    const GroundMarks& marks() const noexcept {return marks_;}
    EffectCensus& census() noexcept {closeCensus();return census_;}
    const std::array<UINT,SurfaceRefusal::Reasons>& surfaceRefusals() const noexcept {return coverage_.refused;}
    // Freeze the incident color before qualifying material replay. An
    // unsupported submission can still change the same target.
    void observeBlend(ID3D11DeviceContext* ctx,UINT w,UINT h) {
        // A view of the sky can have fewer opaque meshes than a single
        // character. The scene target was witnessed during a depth-writing
        // draw in this colour interval. Qualify the transition on the GPU
        // state, independently of how many meshes passed CPU calibration.
        if(!layer_.single || !allowFx_ || haveOpaque_ || sealed_ || !enabled_ ||
           !overlays_.color || !overlays_.depth) return;
        ++layer_.seen;
        Ptr<ID3D11BlendState> bs;
        UINT mask{};
        ctx->OMGetBlendState(&bs,nullptr,&mask);
        if(!bs) return;
        D3D11_BLEND_DESC b{};
        bs->GetDesc(&b);
        // A blend we cannot replay still changes the background. Capture
        // its incident colour before any decision about material support.
        const auto& color=b.RenderTarget[0];
        if(!color.BlendEnable || !(mask&1u) || !(color.RenderTargetWriteMask&7)) return;
        ++layer_.blendable;
        Ptr<ID3D11RenderTargetView> rt;
        Ptr<ID3D11DepthStencilView> z;
        ctx->OMGetRenderTargets(1,&rt,&z);
        if(!rt || !z || overlays_.color!=reinterpret_cast<uintptr_t>(rt.Get())) return;
        Ptr<ID3D11DepthStencilState> state;
        ctx->OMGetDepthStencilState(&state,nullptr);
        if(!state) return; // Default D3D11 state writes depth.
        D3D11_DEPTH_STENCIL_DESC depth{};
        state->GetDesc(&depth);
        if(!depth.DepthEnable || depth.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO ||
           (depth.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL && depth.DepthFunc!=D3D11_COMPARISON_LESS)) return;
        D3D11_VIEWPORT vp{};
        UINT count=1;
        ctx->RSGetViewports(&count,&vp);
        if(count!=1 || vp.TopLeftX || vp.TopLeftY || vp.Width!=w || vp.Height!=h ||
           vp.MinDepth!=0 || vp.MaxDepth!=1) return;
        ++layer_.eligible;
        surfaceTarget(ctx,rt.Get(),w,h,true);
        if(haveOpaque_) fxStart_=6;
    }
    // Some captures have blended geometry in the measured color pass
    // before Good Render reports AFTER_DECALS. Require the same target
    // pair as observed opaque geometry and a populated scene first.
    void onBlend(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,ID3D11DepthStencilView* z,UINT w,UINT h) {
        if(layer_.single) return observeBlend(ctx,w,h);
        if(!allowFx_ || fxStart_ || !enabled_ || sealed_ || !rt || !z ||
           overlays_.color!=reinterpret_cast<uintptr_t>(rt) || overlays_.depth!=reinterpret_cast<uintptr_t>(z) ||
           !EffectLayer::readyForScene(work_.size(),overlays_.staged)) return;
        fxStart_=layer_.begin(ctx,w,h)?2u:3u;
    }
    bool canCopyEffect() const noexcept {
        // AFTER_DECALS may precede the main color pass. Count opaque
        // draws actually retained in this packet, not hook invocations.
        return enabled_ && !sealed_ && layer_.active &&
               EffectLayer::readyForScene(work_.size(),overlays_.staged);
    }
    void startEffects(const good_render::Moment& m) {
        if(!layer_.single && enabled_ && !sealed_ && !fxStart_ && overlays_.enabled && !m.map && m.context &&
           (!camera_ || (m.width==camera_->width && m.height==camera_->height)))
            fxStart_=layer_.begin(m.context,m.width,m.height)?1u:3u;
    }
    OverlayCapture& overlays() noexcept {return overlays_;}
    void observeOpaque(ID3D11RenderTargetView* rt) {
        if(!haveOpaque_ || !background_.resumed(reinterpret_cast<uintptr_t>(rt))) return;
        // This is still the opaque pass. Its early blends already appear
        // in the new background. Retire their replay and depth together so
        // we cannot apply them twice. Leave all byte budgets charged.
        haveOpaque_=false;
        clearMarks();
        fxStart_=0;
        materials_.restartSurface();
        work_.erase(std::remove_if(work_.begin(),work_.end(),
            [](const Pending& p){return p.draw.surfaceOnly;}),work_.end());
#ifdef GW2VR_EYE_AUDIT
        if(sequence_%18==1) {
            FILE* fp=nullptr;
            if(!fopen_s(&fp,GW2VR_AUDIT_DIR "boundaries.tsv","a") && fp) {
                std::fprintf(fp,"%u %u %u\n",sequence_,coverage_.candidates,coverage_.count);
                std::fclose(fp);
            }
        }
        audit_.reset();
#endif
        coverage_.count=coverage_.candidates=0;
        coverage_.refused={};
    }
    void captureSurface(ID3D11DeviceContext* c,UINT w,UINT h,UINT n,UINT first,INT base,UINT copies,UINT start,
                        bool direct=false) {
        if(!layer_.single || !haveOpaque_ || !enabled_ || sealed_) {
            if(!allowFx_) ledger::mark(ledger::Disabled);
            return;
        }
#ifdef GW2VR_EYE_AUDIT
        auto before=coverage_;
#endif
        // The draw that froze the solid picture came past the marks' check
        // before the pass had begun.
        if(census_.fresh()) census_.draw(c,n,direct,false,overlays_.color,work_.size());
        if(n) observeSurface(c,w,h,n,first,base,copies,start,direct);
#ifdef GW2VR_EYE_AUDIT
        if(sequence_%18==1) {
            std::lock_guard guard(registry_);
            audit_.record(c,overlays_.color,n,base,copies,coverage_.candidates>before.candidates,
                coverage_.count>before.count,[this](auto* vs){return programs_.find(vs) || exactOnly_.find(vs);},
                sequence_,coverage_.count>before.count && !work_.empty() && work_.back().material.data &&
                (work_.back().material.data->screenInputs&Material::background)!=0);
        }
#endif
    }
    // The two scene-colour copies tell us which pixels actually changed.
    // Preserve the corresponding position programs even if their pixel
    // programs use inputs the private material renderer cannot reproduce.
    void observeSurface(ID3D11DeviceContext* c,UINT w,UINT h,UINT n,UINT first,INT base,UINT copies,UINT start,
                        bool direct=false,bool between=false) {
        ledger::mark(ledger::Primitive);
        if(!layer_.single || !allowFx_ || !enabled_ ||
           (between ? !betweenActive() : (!haveOpaque_ || sealed_))) return;
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        c->IAGetPrimitiveTopology(&topology);
        const DrawShape shape{direct,topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP};
        const bool shaped=(shape.strip || topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) && shape.valid(n);
        if(!shaped && between) return;
        if(shaped) ledger::mark(ledger::State);
        Ptr<ID3D11DepthStencilState> state;
        c->OMGetDepthStencilState(&state,nullptr);
        if(!state) return;
        D3D11_DEPTH_STENCIL_DESC depth{};
        state->GetDesc(&depth);
        // Solid scenery leaves here, as before. A draw without a depth test
        // is a ground mark's business and is counted there.
        const bool untaken=!between && std::exchange(heldBefore_,SIZE_MAX)==work_.size();
        if(!depth.DepthEnable) return;
        // A sheet that blends over the picture and writes depth as well,
        // drawn among the see-through effects (the bold rim of Chaos Storm:
        // 5220 indices, alpha blend, census of 24 December). Where the solid
        // route has not taken it, it is a see-through surface like the rest;
        // until now nobody drew it and its paint went with the effects in
        // front of it.
        if(depth.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO && (!untaken || !blendedWriter(c))) return;
        const auto refuse=[&](SurfaceRefusal::Reason why) {if(!between) ++coverage_.refused[why];};
        if(!shaped) return refuse(SurfaceRefusal::Shape);
        if(depth.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL && depth.DepthFunc!=D3D11_COMPARISON_LESS)
            return refuse(SurfaceRefusal::Comparison);
        Ptr<ID3D11RenderTargetView> rt;
        Ptr<ID3D11DepthStencilView> z;
        c->OMGetRenderTargets(1,&rt,&z);
        if(!rt || !z || (!between && overlays_.color!=reinterpret_cast<uintptr_t>(rt.Get())))
            return refuse(SurfaceRefusal::Target);
        if(between) {
            D3D11_RENDER_TARGET_VIEW_DESC view{};
            rt->GetDesc(&view);
            if(view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) return;
        }
        Ptr<ID3D11BlendState> bs;
        UINT mask{};
        c->OMGetBlendState(&bs,nullptr,&mask);
        D3D11_BLEND_DESC desc{};
        if(bs) bs->GetDesc(&desc);
        const bool replace=!desc.RenderTarget[0].BlendEnable;
        if(replace) {
            // Never infer an opaque boundary or an inter-frame flash
            // from a non-blended draw. It could be a depth prepass,
            // an auxiliary buffer or a postprocess.
            if(between || overlays_.depth!=reinterpret_cast<uintptr_t>(z.Get()) ||
               !OverlayCapture::replacement(bs.Get(),desc,mask)) return refuse(SurfaceRefusal::Unblended);
            Ptr<ID3D11PixelShader> ps;
            c->PSGetShader(&ps,nullptr,nullptr);
            if(!ps) return refuse(SurfaceRefusal::Unblended);
        }
        // Writes no colour: nothing an eye could miss.
        if(!(mask&1u) || !(desc.RenderTarget[0].RenderTargetWriteMask&7)) return;
        D3D11_VIEWPORT vp{};
        UINT count=1;
        c->RSGetViewports(&count,&vp);
        if(count!=1 || vp.TopLeftX || vp.TopLeftY || vp.Width!=w || vp.Height!=h ||
           vp.MinDepth!=0 || vp.MaxDepth!=1) return refuse(SurfaceRefusal::View);
        Ptr<ID3D11GeometryShader> gs;
        c->GSGetShader(&gs,nullptr,nullptr);
        if(gs) return refuse(SurfaceRefusal::Generated);
        // A clipped or generated primitive cannot be reconstructed by
        // rerunning the vertex stage alone. Reject partial scissors.
        auto cull=D3D11_CULL_BACK;
        Ptr<ID3D11RasterizerState> raster;
        c->RSGetState(&raster);
        if(raster) {
            D3D11_RASTERIZER_DESC rs{};
            raster->GetDesc(&rs);
            if(rs.FillMode!=D3D11_FILL_SOLID) return refuse(SurfaceRefusal::Generated);
            cull=rs.CullMode;
            if(rs.ScissorEnable) {
                D3D11_RECT area{};
                count=1;
                c->RSGetScissorRects(&count,&area);
                if(count!=1 || area.left>0 || area.top>0 || area.right<LONG(w) || area.bottom<LONG(h))
                    return refuse(SurfaceRefusal::View);
            }
        }
        const bool unmasked=OverlayCapture::independentStencil(depth,cull);
        if(replace && !unmasked) return refuse(SurfaceRefusal::Unblended);
        const bool strict=depth.DepthFunc==D3D11_COMPARISON_LESS;
        if(!between) {
            background_.blended();
            ++coverage_.candidates;
            if(depth.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO) ++coverage_.refused[SurfaceRefusal::Writers];
        }
        ledger::mark(ledger::Ceiling);
        if(!between && !SurfaceLimits::accepts(coverage_.count,coverage_.stored,coverage_.elements,
                                               shape.elements(n,1),shape.elements(n,copies))) {
#ifdef GW2VR_EYE_AUDIT
            ++coverage_.capacity;
#endif
            return;
        }
        Ptr<ID3D11VertexShader> vs;
        c->VSGetShader(&vs,nullptr,nullptr);
        SurfaceBlend factors;
        const auto blend=unmasked ? OverlayCapture::mode(desc,mask,&factors) : OverlayBlend::None;
        Ptr<ID3D11PixelShader> ps;
        Ptr<ID3D11ShaderResourceView> diffuse;
        BetweenFrames::Key key{};
        if(vs && historyGate_ && blend!=OverlayBlend::None) {
            c->PSGetShader(&ps,nullptr,nullptr);
            c->PSGetShaderResources(0,1,&diffuse);
            const auto& b=desc.RenderTarget[0];
            key={reinterpret_cast<uintptr_t>(vs.Get()),reinterpret_cast<uintptr_t>(ps.Get()),
                reinterpret_cast<uintptr_t>(diffuse.Get()),unsigned(b.SrcBlend)*256u+unsigned(b.DestBlend)};
#ifdef GW2VR_FRAME_AUDIT
            surveyEffect(c,vs.Get(),ps.Get(),diffuse.Get(),key.blend,n,first,base,copies,start,direct,shape.strip,
                         between?historyGate_->current():0);
#endif
            if(!between) historyGate_->full(key);
            else {
#ifdef GW2VR_LAB
                particles_.observe(c,key,vs.Get(),ps.Get(),bs.Get(),state.Get(),raster.Get(),rt.Get(),n,first,
                                   !direct && !shape.strip && !copies && !base,true);
#endif
                if(!historyGate_->eligible(key,reinterpret_cast<uintptr_t>(rt.Get()))) return;
                const auto group=historyGate_->current();
                if(!gap_) gap_=std::make_unique<Interval>();
                if(gap_->earlier(key,group) || gap_->work.size()>=BetweenFrame::maxDraws ||
                   shape.elements(n,copies)>BetweenFrame::maxElements-gap_->usage.elements) return;
                gap_->stamps[gap_->work.size()]={key,group,false};
                sample(c,vs.Get(),n,first,base,copies,start,blend,true,factors,shape,gap_.get(),strict);
                return;
            }
        }
        if(between) return;
#if defined(GW2VR_EYE_AUDIT) || defined(GW2VR_LAB)
        const auto staged=coverage_.count;
#endif
        if(vs) sample(c,vs.Get(),n,first,base,copies,start,blend,true,factors,shape,nullptr,strict);
#ifdef GW2VR_LAB
        if(key.valid()) {
            auto* item=coverage_.count>staged ? &work_.back():nullptr;
            particles_.observe(c,key,vs.Get(),ps.Get(),bs.Get(),state.Get(),raster.Get(),rt.Get(),n,first,
                               !direct && !shape.strip && !copies && !base,false,item?&item->draw:nullptr,
                               item?item->material.data.get():nullptr);
        }
#endif
#ifdef GW2VR_EYE_AUDIT
        if(coverage_.count>staged && work_.back().draw.overlay==OverlayBlend::None) {
            if(!unmasked) ++coverage_.stencil;
            else if(blend==OverlayBlend::None) ++coverage_.blend;
            else ++coverage_.raster;
        }
#endif
    }
    void sample(ID3D11DeviceContext* c,ID3D11VertexShader* vs,UINT n,UINT first,INT base,UINT copies=0,UINT start=0,
                OverlayBlend overlay=OverlayBlend::None,bool surfaceOnly=false,SurfaceBlend factors={},DrawShape shape={},
                Interval* interval=nullptr,bool strict=false
#ifdef GW2VR_TEST_DRAW_BINDINGS
                ,DrawBindings::Invocation* checked=nullptr
#endif
                ) {
#ifdef GW2VR_MOTION_AUDIT
        using Cost=audit::CollectionCost;
        Cost::Timer sampleCost(Cost::Reject);
#endif
        auto& charge=interval?interval->usage:coverage_;
        auto& queue=interval?interval->work:work_;
        auto& staging=interval?interval->pool:pool_;
        auto& pages=interval?interval->pages:pages_;
        const size_t inputUsed=interval?charge.bytes:bytes_;
        shape.shift=base<0?UINT(-int64_t(base)):0u;
        const uint64_t expanded=shape.elements(n,copies);
        ledger::mark(ledger::Ceiling);
        if(enabled_ && !sealed_ && !surfaceOnly) ++eligible_;
        if(copies && !interval) ++instanceCalls_;
        const bool rejected=!enabled_ || (interval ? (!surfaceOnly || !sealed_) : sealed_) || (!surfaceOnly && queue.size()>=1200+charge.count) ||
           (surfaceOnly?expanded>1200000:!geometry_.fits(shape.elements(n,1),expanded)) ||
           (shape.direct && base) || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE;
#ifdef GW2VR_MOTION_AUDIT
        audit::motion::coverageSeries.current().consent(copies,expanded,geometry_.invoked(),inputUsed,queue.size()-charge.count,
            surfaceOnly?3u:(overlay!=OverlayBlend::None?2u:1u),!rejected);
#endif
        if(rejected) return;
        Pending p;
        p.draw.surfaceOnly=surfaceOnly;
        p.draw.strictDepth=strict;
        if(!surfaceOnly && overlay!=OverlayBlend::None) {
            if(!overlays_.enabled || overlay>OverlayBlend::Add) return;
            Ptr<ID3D11PixelShader> ps;
            c->PSGetShader(&ps,nullptr,nullptr);
            if(!materials_.overlayProgram(ps.Get())) return;
            ++overlays_.original;
            // Leave headroom for any remaining opaque geometry.
            if(overlays_.staged>=128 || expanded+overlays_.elements>320000 ||
               queue.size()>=960 || !geometry_.overlayFits(expanded)) return;
            p.draw.overlay=overlay;
        }
        const auto stageStart=monotonicMs();
        if(!interval && !time_) {time_=GetTickCount64();startMs_=stageStart;}
        bool unfamiliar=false;
        PlacementInput placement;
        const bool explicitInstances=copies!=0;
        Ptr<ID3D11InputLayout> input;
        c->IAGetInputLayout(&input);
        {
            std::lock_guard guard(registry_);
#ifdef GW2VR_FRAME_AUDIT
            if(!interval && !surfaceOnly) inputs_.draw(sequence_,c,vs,input.Get(),copies,n);
#endif
            const auto* a=surfaceOnly?exactOnly_.find(vs):nullptr;
            if(!a) a=programs_.find(vs);
            if(!a) {
                ledger::mark(ledger::Shader);
#ifdef GW2VR_EYE_AUDIT
                if(surfaceOnly) ++charge.invalidVs;
#endif
                return;
            }
            unfamiliar=!surfaceOnly && !recalibrate_ && !primaryCalibration_.knows(a->program);
            if(unfamiliar) {
                ledger::mark(ledger::Learning);
                ++unknownDraws_;
                if(overlay==OverlayBlend::None) probe_.notice(a->program.get());
                if(!probing_ || !probe_.collect || overlay!=OverlayBlend::None || probe_.pending.size()>=16 ||
                   probe_.attempts>=24) return;
            }
            if(!interval && copies) ++instancedVS_;
            if(!interval) ++known_;
            ledger::mark(ledger::Layout);
            const auto b=layouts_.find(input.Get());
            if(!b) {
                if(!surfaceOnly) ++inputEvidence_.layouts;
#ifdef GW2VR_EYE_AUDIT
                if(surfaceOnly) ++charge.missingLayout;
#endif
                return;
            }
            placement=b->placement;
            const bool expectsInstance=placement.kind!=PlacementInput::Kind::None;
            // A single logical instance may be submitted through DrawInstanced
            // without binding per-instance data. Generated IDs were excluded.
            if(!expectsInstance && copies==1) copies=0;
            if(expectsInstance && !copies && !start) {
                copies=1;
                if(!surfaceOnly) ++inputEvidence_.ordinary;
            }
            if(expectsInstance!=bool(copies)) {
#ifdef GW2VR_EYE_AUDIT
                if(surfaceOnly) ++charge.instanceMismatch;
#endif
                return;
            }
            if(!interval && copies && explicitInstances) ++instancedLayouts_;
            if(!interval) ++knownLayout_;
            p.draw.vs=a->program;
#ifdef GW2VR_TEST_LAYOUT_SHARE
            p.draw.layout.capture(b->elements);
#else
            p.draw.layout=*b->elements;
#endif
        }
        ledger::mark(ledger::Streams);
        Ptr<ID3D11Buffer> cb, vb, ib;
#ifdef GW2VR_EYE_AUDIT
        if(surfaceOnly) ++charge.badStreams;
#endif
        Ptr<ID3D11DeviceContext1> newer;
        UINT begin{},length{};
        if(SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&newer)))) newer->VSGetConstantBuffers1(0,1,&cb,&begin,&length);
        else c->VSGetConstantBuffers(0,1,&cb);
        UINT stride{},vo{},io{};
        DXGI_FORMAT fmt{};
        c->IAGetVertexBuffers(0,1,&vb,&stride,&vo);
        if(!shape.direct) c->IAGetIndexBuffer(&ib,&fmt,&io);
        if(!vb || !cb || !stride || stride>256 || begin ||
           (!shape.direct && (!ib || (fmt!=DXGI_FORMAT_R16_UINT && fmt!=DXGI_FORMAT_R32_UINT)))) return;
        D3D11_BUFFER_DESC v{},i{},b{};
        vb->GetDesc(&v);
        if(ib) ib->GetDesc(&i);
        cb->GetDesc(&b);
        if(v.MiscFlags || i.MiscFlags || b.MiscFlags || !b.ByteWidth || b.ByteWidth>65536 ||
           (length && uint64_t(length)*16<b.ByteWidth)) return;
        const UINT indexSize=shape.direct?0:(fmt==DXGI_FORMAT_R16_UINT?2:4);
        if(indexSize==2 && shape.shift>=UINT16_MAX) return;
        const UINT firstVertex=shape.direct?first:UINT(std::max(0,base));
        const uint64_t startV=vo+uint64_t(firstVertex)*stride;
        const uint64_t startI=io+uint64_t(first)*indexSize;
        const auto ibSize=n*indexSize;
        if(startV>=v.ByteWidth || startI+ibSize>i.ByteWidth) return;
        // Begin with a bounded prefix. A private dynamic player buffer
        // can qualify for a larger copy below. Check every index either way.
        if(shape.direct && (startV+uint64_t(n)*stride>v.ByteWidth || n*stride>2097152u)) return;
        auto vbSize=shape.direct ? n*stride :
            std::min({v.ByteWidth-UINT(startV),stride*std::max(2048u,std::min(n+512u,65536u)),2097152u});
        vbSize-=vbSize%stride;
        if(!vbSize || inputUsed+vbSize+ibSize+b.ByteWidth>192*1024*1024) return;
        Ptr<ID3D11Buffer> perInstance;
        UINT instanceBytes=0,instanceStart=0;
        if(copies) {
            UINT step{},offset{};
            c->IAGetVertexBuffers(1,1,&perInstance,&step,&offset);
            if(!perInstance) {
                if(!surfaceOnly) ++inputEvidence_.unbound;
                return;
            }
            D3D11_BUFFER_DESC desc{};
            perInstance->GetDesc(&desc);
            PlacementInput::Range range{};
            if(desc.MiscFlags) return;
            if(placement.kind==PlacementInput::Kind::Vertex && step) {
                if(!surfaceOnly) ++inputEvidence_.varying;
                if(start || copies!=1 || !placement.vertices(step,offset,firstVertex,desc.ByteWidth,
                                                             vbSize/stride,shape.direct,range)) return;
                vbSize=(range.size/range.stride)*stride;
                p.draw.splitVertices=true;
                for(auto& a:p.draw.layout) a.step=0;
            } else {
                if(!placement.read(step,offset,start,copies,desc.ByteWidth,range)) return;
                p.draw.singlePlacement=!explicitInstances || placement.kind!=PlacementInput::Kind::Instance || !step;
            }
            if(inputUsed+vbSize+ibSize+b.ByteWidth+range.size>192*1024*1024) return;
            instanceBytes=range.size;
            instanceStart=range.offset;
            p.draw.instanceStride=range.stride;
            p.draw.instanceCount=copies;
        }
        p.draw.stride=stride;
        p.draw.transientGeometry=p.draw.splitVertices || v.Usage>=D3D11_USAGE_DYNAMIC || i.Usage>=D3D11_USAGE_DYNAMIC ||
                                 ((v.CPUAccessFlags|i.CPUAccessFlags)&D3D11_CPU_ACCESS_WRITE)!=0;
        if(p.draw.vs->vertex.active()) {
            // A position map can bend the same stream differently on
            // each tick. Keep its geometry and texture in this packet.
            if(surfaceOnly || overlay!=OverlayBlend::None) return;
            ++inputEvidence_.vertexReads;
            p.draw.transientGeometry=true;
        }
        // An unknown displacement program can be bound dozens of times
        // in one scene. Snapshot its writable map only for a selected
        // calibration draw or an accepted replay, once per invocation.
        bool attempted=false;
        auto prepare=[&](bool forEyes=false) {
            if(!p.draw.vs->vertex.active()) return true;
            if(!attempted) {
                attempted=true;
                // A probe consumes the same sample on a separate software
                // device. Only an already calibrated draw may skip the CPU.
                p.draw.vertexSample=materials_.vertex(c,p.draw.vs->vertex,forEyes && !recalibrate_ && streamTransferEnabled);
                if(unfamiliar && p.draw.vertexSample) ++inputEvidence_.position.probed;
            }
            return bool(p.draw.vertexSample);
        };
        if(!surfaceOnly && probing_ && probe_.collect && overlay==OverlayBlend::None) try {
            probe_.stage(c,pool_,p.draw,!unfamiliar && primaryCalibration_.knownBinding(p.draw,b.ByteWidth),prepare,
                         UINT(expanded),cb.Get(),b.ByteWidth,{ib.Get(),UINT(startI),ibSize},indexSize,
                         {vb.Get(),UINT(startV),vbSize},{perInstance.Get(),instanceStart,instanceBytes},shape);
        } catch(...) {probe_.collect=false;}
        if(unfamiliar) {ledger::mark(ledger::Learning);return;}
        if(!prepare(true)) return;
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        if(!surfaceOnly && shadowFrame_ && !p.draw.splitVertices && overlay==OverlayBlend::None && !shape.strip && !shape.direct && !shape.shift)
            p.draw.shadowId=shadows_.match(vb.Get(),ib.Get(),UINT(startV),UINT(startI),stride,n,indexSize);
#endif
        ledger::mark(ledger::Ceiling);
        bool inspectVertices=false;
#ifdef GW2VR_LAB
        if(!interval && !surfaceOnly && !copies && !p.draw.vertexSample && overlay==OverlayBlend::None && !shape.shift &&
           !shape.direct && !shape.strip && v.Usage==D3D11_USAGE_DYNAMIC && i.Usage==D3D11_USAGE_DYNAMIC &&
           n<=PlayerGeometry::maxIndices && vbSize<=PlayerGeometry::maxPrefix && b.ByteWidth<=4096 &&
           !scenery::skinned(p.draw) && PlayerGeometry::position(p.draw)!=UINT_MAX) {
            // A subrange of a ring must keep its ordinary prefix. Never
            // increase that read just because other vertices follow it.
            const bool whole=!base && !startV && !startI && ibSize==i.ByteWidth && !(v.ByteWidth%stride);
            const size_t spare=192u*1024*1024-inputUsed-ibSize-b.ByteWidth-vbSize;
            inspectVertices=animation_.reserveInspection(vbSize,whole?v.ByteWidth:0,spare);
        }
#endif
        const size_t inputBytes=size_t(vbSize)+ibSize+b.ByteWidth+instanceBytes;
#ifdef GW2VR_EYE_AUDIT
        if(surfaceOnly) { --charge.badStreams; ++charge.capacity; }
#endif
        if(interval && inputBytes+charge.bytes>BetweenFrame::geometryBytes) return;
        if(surfaceOnly && (inputBytes+charge.bytes>SurfaceLimits::bytes ||
                           inputBytes+inputUsed>176u*1024*1024)) return;
        if(!surfaceOnly && overlay!=OverlayBlend::None && (inputBytes+overlays_.geometry>16u*1024*1024 ||
           inputBytes+inputUsed>160u*1024*1024)) return;
        // Constants remain dedicated full-resource copies. Pack only the
        // individually validated vertex, index and instance source ranges.
        Ptr<ID3D11Device> device;
        c->GetDevice(&device);
        ledger::mark(ledger::Allocation);
        bool readSkin=false;
#ifdef GW2VR_LAB
        const bool refreshInstances=copies && explicitInstances && instanceBytes;
#ifdef GW2VR_MOTION_AUDIT
        // Observation must not change immutable draws into streamed
        // cloth. It only changes how a bounded vertex range is staged.
        if(!useJointDemand() && !interval && !surfaceOnly && !copies && !shape.direct && !shape.strip && !p.draw.vertexSample &&
           !p.draw.transientGeometry && b.ByteWidth>=16384 && v.Usage==D3D11_USAGE_IMMUTABLE &&
           i.Usage==D3D11_USAGE_IMMUTABLE && vbSize<=(4u<<20)-skinInspected_ &&
           overlay==OverlayBlend::None && (audit::skinSurvey.load(std::memory_order_relaxed) ||
            audit::checkJoints.load(std::memory_order_relaxed)) &&
           scenery::skinned(p.draw) && animation_.observeSkin(p.draw,vb.Get(),ib.Get(),vs,input.Get(),
               vo,io,n,first,base,fmt,b.ByteWidth)) {
            skinInspected_+=vbSize;readSkin=true;
        }
#endif
        if(!readSkin && !interval && !surfaceOnly && !p.draw.vertexSample && !shape.shift && !shape.direct && !shape.strip)
            residency_.acquire(p.draw,vb.Get(),v,UINT(startV),vbSize,ib.Get(),i,UINT(startI),indexSize,n,refreshInstances);
#endif
        const UINT available=interval?BetweenFrame::geometryBytes:192u*1024*1024-constantBytes_-b.ByteWidth;
        const GeometryPages::Range placements{perInstance.Get(),instanceStart,instanceBytes};
        if(p.draw.reuseMesh) {
            if(instanceBytes && !pages.stageInstances(c,staging,available,placements,p.slice)) return;
        } else if(!pages.stage(c,staging,available,{ib.Get(),UINT(startI),ibSize},indexSize,
                               {vb.Get(),UINT(startV),vbSize},placements,p.slice,shape,inspectVertices || readSkin)) return;
        // Intervening effects have independent lifetimes and keep
        // their private buffers. A full scene has one pair of readers.
        if(interval || !vertexReadback_.copy(device.Get(),c,cb.Get(),b.ByteWidth,p.vertex)) {
            if(!staging.buffer(device.Get(),b.ByteWidth,p.b))return;
            c->CopyResource(p.b.Get(),cb.Get());
        }
#ifdef GW2VR_TEST_COPY_TIME
        if(!interval)++audit::copyFrame.vertices;
        audit::copyFrame.fallback+=!p.vertex.page;
        if(p.vertex.page)audit::copyBindings.note(cb.Get(),b.ByteWidth,b.Usage==D3D11_USAGE_IMMUTABLE);
#endif
#ifdef GW2VR_EYE_AUDIT
        if(surfaceOnly) --charge.capacity;
#endif
        if(!interval) constantBytes_+=b.ByteWidth;
        // Winding is unchanged by the rigid eye transform. Preserve one-sided
        // surfaces when the viewer turns away from the original camera.
        Ptr<ID3D11RasterizerState> raster;
        c->RSGetState(&raster);
        D3D11_RASTERIZER_DESC state{};
        state.CullMode=D3D11_CULL_BACK; // D3D11 default when RS is null
        if(raster) raster->GetDesc(&state);
        Ptr<ID3D11RenderTargetView> target;
#ifdef GW2VR_TEST_DRAW_BINDINGS
        // Only the depth-writing branch can carry a checked PS and RT
        // format past eligibility. Surface, blend and interval paths
        // keep their independent bindings.
        const bool borrow=checked && !interval && !surfaceOnly && overlay==OverlayBlend::None &&
                          checked->opaque(c);
        if(borrow) {
            ++checked->targets;
            p.draw.displayEncoded=checked->format==DXGI_FORMAT_B8G8R8A8_UNORM;
        } else
#endif
        {
            c->OMGetRenderTargets(1,&target,nullptr);
            if(target) {
                D3D11_RENDER_TARGET_VIEW_DESC view{};
                target->GetDesc(&view);
                p.draw.displayEncoded=view.Format==DXGI_FORMAT_B8G8R8A8_UNORM;
            }
        }
        p.draw.cull=state.CullMode;
        p.draw.frontCCW=state.FrontCounterClockwise!=FALSE;
#ifdef GW2VR_TEST_CB_FACTS
        auto cbOwners=pixelReadback_.facts.borrow(c,newer,device);
#endif
        if(surfaceOnly) {
            ++charge.count;
            charge.elements+=UINT(expanded);
            charge.stored+=UINT(shape.elements(n,1));
            charge.bytes+=inputBytes;
            if(overlay!=OverlayBlend::None && (!raster || (state.DepthClipEnable && !state.SlopeScaledDepthBias &&
                !state.DepthBiasClamp))) {
                Ptr<ID3D11DepthStencilView> z;
                c->OMGetRenderTargets(0,nullptr,&z);
                D3D11_DEPTH_STENCIL_VIEW_DESC d{};
                if(z) z->GetDesc(&d);
                // D24 uses a constant depth unit. D32 uses the same step
                // to float precision for ordinary scene depths in [.5,1).
                if(!state.DepthBias || d.Format==DXGI_FORMAT_D24_UNORM_S8_UINT ||
                   d.Format==DXGI_FORMAT_D32_FLOAT || d.Format==DXGI_FORMAT_D32_FLOAT_S8X24_UINT) {
                    p.draw.sourceDepthBias=state.DepthBias*(1.f/16777216.f);
                    p.draw.overlay=overlay;
                    p.draw.factors=factors;
#ifdef GW2VR_MOTION_AUDIT
                    Cost::Timer materialCost(Cost::Material);
#endif
                    if(interval) interval->materials.sample(c,p.material,true,true,&materials_);
                    else materials_.sample(c,p.material,true,true,nullptr,&pixelReadback_);
                }
            }
        } else {
#ifdef GW2VR_MOTION_AUDIT
            Cost::Timer materialCost(p.draw.reuseMesh ? Cost::ResidentMat : Cost::Material);
#endif
#ifdef GW2VR_TEST_DRAW_BINDINGS
            if(checked && overlay==OverlayBlend::None) checked->material=true;
            if(borrow) ++checked->pixels;
            materials_.sample(c,p.material,overlay!=OverlayBlend::None,false,nullptr,&pixelReadback_,
                              borrow ? std::addressof(checked->pixel) : nullptr);
#else
            materials_.sample(c,p.material,overlay!=OverlayBlend::None,false,nullptr,&pixelReadback_);
#endif
        }
        const bool ordinary=!explicitInstances && !copies && !p.draw.vertexSample &&
                            !p.draw.transientGeometry && switches::ordinaryNormals.on();
        if(!surfaceOnly && !interval && !shape.direct && !shape.strip && (ordinary || (explicitInstances && copies)) &&
           !p.draw.splitVertices && !p.draw.singlePlacement && overlay==OverlayBlend::None &&
           p.material.data && p.material.data->program) {
#ifdef GW2VR_MOTION_AUDIT
            Cost::Timer matchCost(Cost::Match);
#endif
            p.shading=normals_.find(c,{n,first,base,copies,start},*p.draw.vs,*p.material.data->program);
        }
#ifdef GW2VR_LAB
        if(!surfaceOnly && !shape.direct && !shape.strip && !copies && !p.draw.vertexSample && overlay==OverlayBlend::None &&
           (inspectVertices || (v.Usage==D3D11_USAGE_IMMUTABLE && i.Usage==D3D11_USAGE_IMMUTABLE)) &&
           p.material.data && p.material.data->program)
            animation_.remember(c,p.draw,vb.Get(),ib.Get(),vs,input.Get(),vo,io,n,first,base,fmt,b.ByteWidth,
                                !inspectVertices,inspectVertices,time_,startMs_);
        if(p.draw.animationSlot && useJointDemand() && !interval && !inspectVertices && !shape.shift && base>=0 &&
           v.Usage==D3D11_USAGE_IMMUTABLE && i.Usage==D3D11_USAGE_IMMUTABLE)
            animation_.verifySkin(c,p.draw,vb.Get(),UINT(startV),vbSize,ib.Get(),UINT(startI),ibSize,indexSize,b.ByteWidth);
#ifdef GW2VR_MOTION_AUDIT
        if(p.draw.animationSlot && !useJointDemand())animation_.trackJoints(p.draw,readSkin);
#endif
#endif
        if(!surfaceOnly && overlay!=OverlayBlend::None) {
            ++overlays_.staged;
            overlays_.elements+=UINT(expanded);
            overlays_.geometry+=inputBytes;
        }
        if(!surfaceOnly) {
            inputEvidence_.placed+=p.draw.singlePlacement;
            inputEvidence_.split+=p.draw.splitVertices;
            inputEvidence_.vertexStaged+=bool(p.draw.vertexSample);
        }
        if(copies && explicitInstances && !interval){++instancedCaptured_;expanded_+=UINT(expanded);}
        if(!surfaceOnly) geometry_.add(shape.elements(n,1),expanded);
        if(!interval) bytes_+=vbSize+ibSize+b.ByteWidth+instanceBytes;
        p.draw.witness=ledger::current;
        queue.push_back(std::move(p));
#ifdef GW2VR_MOTION_AUDIT
        sampleCost.outcome(surfaceOnly ? Cost::Surface : queue.back().draw.reuseMesh ? Cost::Resident : Cost::Other);
#endif
        const bool withColor=queue.back().draw.overlay!=OverlayBlend::None;
        ledger::mark(surfaceOnly ? (withColor?ledger::Surface:ledger::Position) :
            (withColor?ledger::Overlay:ledger::Mesh));
        if(!interval) stageMs_+=monotonicMs()-stageStart;
    }
    void opaque(const good_render::Moment& m) {
        if(!enabled_ || sealed_ || !m.camera || !m.linear_depth || !m.context || m.map ||
            m.moment!=good_render::MOMENT_AFTER_OPAQUE) return;
        Ptr<ID3D11Resource> r;
        Ptr<ID3D11Texture2D> depth;
        m.linear_depth->GetResource(&r);
        if(FAILED(r.As(&depth))) return;
        D3D11_TEXTURE2D_DESC d{};
        depth->GetDesc(&d);
        if(d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1 || d.Width>4096 || d.Height>4096 ||
           (d.Format!=DXGI_FORMAT_R32_FLOAT && d.Format!=DXGI_FORMAT_R32_TYPELESS)) return;
        d.Format=DXGI_FORMAT_R32_FLOAT; d.Usage=D3D11_USAGE_STAGING;
        d.MiscFlags=d.BindFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        camera_=std::make_shared<Calibration>();
        camera_->width=d.Width; camera_->height=d.Height;
        camera_->lens=Lens::perspective(m.camera->fov,m.camera->aspect); camera_->zFar=m.z_far;
        pose_=*m.camera;
        avatar_=travel_.sample(WalkAvatar::read(m),CameraTrack::now(),switches::doubleReport.on());
        // This callback sometimes fires before ANY opaque colours are
        // drawn. Never subtract a clear colour from a complete scene.
        if(layer_.single && allowFx_ && !haveOpaque_ && overlays_.color && overlays_.depth) {
            Ptr<ID3D11RenderTargetView> rt;
            m.context->OMGetRenderTargets(1,&rt,nullptr);
            if(rt && overlays_.color==reinterpret_cast<uintptr_t>(rt.Get())) {
                surfaceTarget(m.context,rt.Get(),m.width,m.height,true);
                if(haveOpaque_) fxStart_=5;
            }
        }
        if(!recalibrate_) return;
        Ptr<ID3D11Device> dev;
        m.context->GetDevice(&dev);
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&depth_))) { camera_.reset();return; }
        m.context->CopyResource(depth_.Get(),depth.Get());
    }
    void world(const good_render::Moment& m,const DrawCamera::Ticket& view={}) {
        if(!enabled_ || sealed_ || !camera_ || matched_.color || !m.context || m.map || !m.linear_depth ||
           !m.camera || m.moment!=good_render::MOMENT_WORLD_FINISHED) return;
        Ptr<ID3D11RenderTargetView> rt;
        m.context->OMGetRenderTargets(1,&rt,nullptr);
        if(!rt) return;
        Ptr<ID3D11Resource> resource,z;
        Ptr<ID3D11Texture2D> color,depth;
        rt->GetResource(&resource);
        m.linear_depth->GetResource(&z);
        if(FAILED(resource.As(&color)) || FAILED(z.As(&depth))) return;
        fullView_=view;
        if(probing_) probe_.depth(m.context,depth.Get(),*camera_);
        FrameInfo f;
        f.lens=camera_->lens; f.zFar=camera_->zFar;
        f.width=camera_->width;f.height=camera_->height;
        f.camera=pose_;f.sequence=sequence_;f.capturedMs=time_;
        f.map=lab::MapIdentity::read(m).map;
        const bool copied=shared_.capture(m.context,color.Get(),depth.Get(),f,matched_);
        sameReport_=copied && view && scenery::CameraFit::sameReport(pose_,*camera_,m);
        if(copied && layer_.draws)
            layer_.publish(m.context,f,fx_);
        closeBetween(m);
    }
    // Finish the packet at the last necessary world callback. Try the
    // same nonflushing query again before the next PostRender. Only the
    // producer can issue context operations or surrender mapped storage.
    void advance(const good_render::Moment& m,bool live=false) {
        if(!m.context || !enabled_ || delivered_ || recalibrate_) return;
        if(m.moment==good_render::MOMENT_AFTER_OPAQUE) pickup_=Pickup::None;
        if(sealed_) post(m.context);
        else if(m.moment==good_render::MOMENT_WORLD_FINISHED && matched_.color)
            post(m.context,live && !m.map);
    }
    // There can be an entire game frame between PostRender and the
    // next opaque pass. Use two existing producer callbacks in that gap.
    // Neither callback can seal a partial scene or loop on the GPU.
    bool afterBridge(ID3D11DeviceContext* ctx) {
        if(!ctx || pickup_!=Pickup::AfterBridge) return false;
        pickup_=Pickup::None;
        if(!enabled_ || !sealed_ || delivered_ || FAILED(fenceStatus_)) return false;
        post(ctx);
        if(waitingForGpu()) pickup_=Pickup::NextDraw;
        return true;
    }
    bool nextDraw(ID3D11DeviceContext* ctx) {
        if(!ctx || pickup_!=Pickup::NextDraw) return false;
        pickup_=Pickup::None;
        if(!enabled_ || !waitingForGpu()) return false;
#ifdef GW2VR_MOTION_AUDIT
        audit::CollectionCost::Timer prior(audit::CollectionCost::Pickup);
#endif
        post(ctx);
        return true;
    }
    // Cheap enough for every hooked draw. No driver call until the GPU
    // has really finished, then one ordinary poll in that same draw.
    bool ready() const noexcept {
        if(!sealed_ || delivered_ || !signal_.ready() || held()) return false;
#ifdef GW2VR_TEST_DELAY
        if(test::sceneDelayMs && sequence_>3 && monotonicMs()-sealedAt_<test::sceneDelayMs) return false;
#endif
        return true;
    }
    void pickup(ID3D11DeviceContext* ctx) {
        if(!ctx || !enabled_ || !ready() || FAILED(fenceStatus_)) return;
        // A page can stay busy shortly after the signal. Do not ask at every draw.
        const auto now=monotonicMs();
        if(now<retryAt_) return;
        retryAt_=now+.5;
#ifdef GW2VR_MOTION_AUDIT
        audit::CollectionCost::Timer prior(audit::CollectionCost::Pickup);
#endif
        post(ctx);
        if(delivered_) scenePipeline.exact();
    }
    unsigned inFlight() const noexcept {return busy()?1:0;}
    void post(ID3D11DeviceContext* ctx,bool live=false) {
        if(delivered_ && mappedContext_ && readersDone_) drainReadback();
        if(!enabled_ || delivered_) return;
        if(!sealed_) {
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope sealCost(PostCost::Seal);
            PostCost::Scope sealNormals(PostCost::SealNormals);
#endif
            // Colour, geometry and effects get first claim on the pages.
            // Only now fill missing normal inputs while the paired views
            // still belong to this frame, before the same GPU handoff.
            if(!normals_.empty() && !work_.empty()) {
                MaterialCapture::NormalTiles tiles;
                // New layered inputs cannot spend the shared tile budget
                // until the existing grouped and single-stream inputs had
                // their turn. Keep grouped priority within each class.
                for(bool layered:{false,true}) for(bool ordinary:{false,true}) for(auto& p:work_)
                    if((p.shading.maps || p.shading.states) && p.shading.programs &&
                       p.shading.programs->ordinary==ordinary && p.shading.programs->layered()==layered)
                        normals_.complete(p.shading,[&](ID3D11ShaderResourceView* v) {
                            return materials_.normalTile(ctx,v,tiles);
                        });
#if defined(GW2VR_FRAME_AUDIT) && defined(GW2VR_LAB)
                materials_.auditNormals(tiles,sequence_);
#endif
            }
            normals_.reset();
#ifdef GW2VR_TEST_POST_COST
            sealNormals.finish();
#endif
            if(work_.empty()) {
#ifdef GW2VR_TEST_POST_COST
                PostCost::Scope sealEmpty(PostCost::SealEmpty);
#endif
                // A candidate can fail after reserving a GPU page. Do not
                // carry a producer lock across an empty capture interval.
                pages_.cancelGpu();
                materials_.cancelGpu();
                return;
            }
            sealed_=true;
            const auto publishBegin=monotonicMs();
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope sealStreams(PostCost::SealStreams);
#endif
            pages_.sealGpu(ctx);
#ifdef GW2VR_TEST_POST_COST
            sealStreams.finish();
            PostCost::Scope sealCompare(PostCost::SealComparison);
#endif
            materials_.finishComparison(ctx,live && !recalibrate_ && matched_.color && matched_.depth);
#ifdef GW2VR_TEST_POST_COST
            sealCompare.finish();
            PostCost::Scope sealBlocks(PostCost::SealBlocks);
#endif
            materials_.sealGpu(ctx);
#ifdef GW2VR_TEST_POST_COST
            sealBlocks.finish();
            PostCost::Scope sealFence(PostCost::SealFence);
#endif
            stageMs_+=monotonicMs()-publishBegin;
            ctx->End(fence_.Get());
#ifdef GW2VR_TEST_POST_COST
            sealFence.finish();
#endif
            sealedAt_=monotonicMs();
            signal_.forget();retryAt_=0;
            scenePipeline.sealed();
            if(live && !recalibrate_ && matched_.color && matched_.depth) {
                // Submit once, only after the last shared copies and key
                // releases. Earlier staging-only fences can race the scene.
                pickup_=Pickup::AfterBridge;
#ifdef GW2VR_TEST_POST_COST
                PostCost::Scope signalCost(PostCost::Signal);
#endif
                signal_.arm(ctx);
                ctx->Flush();
            }
        } else {
            // Live capture has a time deadline. A separate poll cutoff
            // could permanently ignore a fence once the GPU catches up.
            if(held()) return;
            ++polls_;
#ifdef GW2VR_TEST_DELAY
            if(test::sceneDelayMs && sequence_>3 && monotonicMs()-sealedAt_<test::sceneDelayMs)return;
#endif
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope pollCost(PostCost::Poll);
#endif
            fenceStatus_=ctx->GetData(fence_.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
#ifdef GW2VR_TEST_POST_COST
            pollCost.finish();
#endif
            if(fenceStatus_==S_OK) launch(ctx,ctx);
        }
    }
    std::string finish() {
        join();
        std::lock_guard guard(registry_);
        std::ostringstream out;
        out << "Transient staging | eligible VS " << programs_.size() << " | known layouts " << layouts_.size()
            << " | draw hits " << known_ << " | layout hits " << knownLayout_ << " | indices " << geometry_.invoked()
            << " | rejected snapshots " << rejected_ << '\n'
            << "Staged geometry bytes " << bytes_ << '\n'
            << "Geometry " << pool_.report() << '\n'
            << "Game readback retirement | batches " << retired_ << " | total unmap ms " << unmapMs_
            << " | average unmap ms " << (retired_?unmapMs_/retired_:0.) << '\n'
            << materials_.finish() << '\n' << history_ << (result_.empty()?"No completed private replay":result_);
        if(retired_) out<<" | game unmap ms "<<lastUnmapMs_;
        exactOnly_.clear();exactBytes_=0;
        programs_.clear(); registered_=0; layouts_.clear(); layoutBytes_=0; pool_.clear(); pages_.reset(); pages_.clearGpu(); indices_={};
#if defined(GW2VR_LAB) || (defined(GW2VR_SIM) && defined(GW2VR_SIM_FASTWALK))
        shadows_.clear();
#endif
        work_.clear(); camera_.reset(); depth_.Reset(); shared_={}; fence_.Reset();
        normals_.reset();
        vertexReadback_.clear();pixelReadback_.clear();
        return out.str();
    }
};
} // namespace vr
