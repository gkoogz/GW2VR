#pragma once
#include "SurfaceDepth.h"
#include "SurfaceMesh.h"
#include "SurfacePages.h"
#include "ShaderLink.h"
#include "Snapshot.h"
#include "BetweenFrames.h"
#include "SharedLight.h"
#include "LightField.h"
#include "NormalMatch.h"
#include "EyeNormals.h"
#include "NeutralLight.h"
#include "SharedBlocks.h"
#include "GpuStreams.h"
#include "MeshResidency.h"
#ifdef GW2VR_MOTION_AUDIT
#include "UpdateCost.h"
#endif
#ifdef GW2VR_TEST_INDEX_PAGES
#include "ResidentIndices.h"
#endif
#include "VertexInput.h"
#include "ProjectionRows.h"
#include "ViewHistory.h"
#include "SceneryCatalog.h"
#include "HistoryBounds.h"
#include "HistoryResources.h"
#include "../src/SceneryBudget.h"
#include "../src/SceneryTime.h"
#include "AngleOrder.h"
#include "StillScenery.h"
#include "AnimationPair.h"
#include "ParticlePair.h"
#include "PoseCoverage.h"
#include "PlayerPresentation.h"
#include "EyeOwners.h"
#include "LateTrace.h"
#include "OrbitCapture.h"
#include "PlainView.h"
#include "FirstUse.h"
#include "PlacementPage.h"
#include "../src/LiveSwitch.h"
#include "DriverCalls.h"
#include "LevelCull.h"
#include "good_render.h"
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <memory>
#include <cstring>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#ifdef GW2VR_FRAME_AUDIT
#include <sstream>
#include <cctype>
#endif
namespace vr {
namespace switches {
inline LiveSwitch keepIndices{"keep-indices"};
inline LiveSwitch reuseConstants{"reuse-constants"};
}
namespace program_cache {
// One head turn can briefly remove a shader from many consecutive captures.
// Allow a busy map to keep both opaque and late programs resident through
// a full turn. Textures and geometry retain their own ages.
inline constexpr unsigned maxAge=180;
inline constexpr size_t vertexLimit=384,pixelLimit=512;
// Only called on a miss, after successful compilation. Never drop an entry
// already used by this batch. An over-cap draw still owns its GPU programs.
template<class Map>
bool makeRoom(Map& table,unsigned serial,size_t limit) {
    if(table.size()<limit) return true;
    auto oldest=table.end();
    unsigned age=0;
    for(auto it=table.begin();it!=table.end();++it) {
        const unsigned elapsed=serial-it->second.frame;
        if(elapsed>age) {oldest=it;age=elapsed;}
    }
    if(oldest==table.end()) return false;
    table.erase(oldest);
    return true;
}
}
// Private-device geometry path, isolated from both the live immediate context
// and the color/depth-based renderer. Reuses original per-draw inputs.
class NativeStereo {
public:
    struct Submission {
#ifdef GW2VR_FRAME_AUDIT
        unsigned reserved{},submitted{},drawnInstances{},mergedInst{},ordinary{};
#endif
        // Per-eye, per-draw measurements. The old path issued ten binding
        // calls and one transform upload per draw, excluding raster changes
        // and fixed target/viewport setup and cleanup.
        unsigned draws{},transformUploads{},bindingCalls{},textureSlots{},samplerSlots{},supplemental{},merged{},neutralBinds{};
#ifdef GW2VR_TEST_INDEX_PAGES
        unsigned indexBinds{};
#endif
        unsigned backgroundCopies{},direct{};
        // Whole eye pictures moved to or from the scratch target, and those
        // a picture without a fixed type made unnecessary.
        unsigned eyeCopies{},eyeCopiesSaved{};
        unsigned historyCandidates{},historyMeasured{},outside{};
        uint64_t historyIndices{},outsideIndices{};
        unsigned leftOut{}; // kept scenery left out by a dynamic resolution level
        unsigned refreshed{},skinned{},skinUpdates{},poseOrdinal{},poseScene{};
#ifdef GW2VR_MOTION_AUDIT
        PoseBlend::ActorSlots actorSlots{},actorDrawn{},actorHeld{};
#endif
        uint64_t poseTime{};
        PlayerSubmission player;
        PoseCoverage::Mask moved;
        unsigned groupMoved{},groupTagged{};
        unsigned particleCalls{},particleUpdates{},particleElements{};
        scenery::PlayerSpread spread;
        uint64_t particleOrdinal{},particleTime{};
        unsigned placed{},mapped{},split{};
        unsigned geometry{}; // draws which went through a geometry shader
        uint64_t indices{};
#ifdef GW2VR_FRAME_AUDIT
        std::array<uint64_t,AnimationFrame::maxSlots> actors{};
        unsigned omitted{},generated{},sharedFields{};
        unsigned samples{};
#endif
        double cpuMs{};
    };
    const Submission& submission() const noexcept { return submission_; }
private:
    Submission submission_;
    AnimationPair animation_;
    ParticlePair particles_;
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    using Buffer=Ptr<ID3D11Buffer>;
    using View=Ptr<ID3D11ShaderResourceView>;
    using Ranges=ConstantRanges;
    struct Span { uint8_t first{},count{16}; };
    struct Slots { Span head,tail{0,0}; };
    // Deltas are relative to the immediately preceding *prepared* draw.
    // The first draw of each eye or a break in submission uses full state.
    struct Changes {
        bool transform=true,streams=true,instances=true,index=true,layout=true,vs=true,vertexConstants=true,
             gs=true,ps=true;
        Span pixel{0,4};
        Slots textures,samplers;
    };
    // A PS that samples the scene using SV_Position normalizes the pixel
    // coordinate by the source viewport. Patch only a complete reciprocal
    // pair in an independent private CB. Packed and game buffers stay intact.
    struct ScreenConstants {
        Buffer gpu;
        std::vector<uint8_t> bytes;
        ViewportScale scale{};
        UINT width{},height{};
        void set(ID3D11DeviceContext* ctx,UINT w,UINT h) {
            if(width==w && height==h) return;
            scale.apply(bytes,w,h);
            ctx->UpdateSubresource(gpu.Get(),0,nullptr,bytes.data(),0,0);
            width=w;height=h;
        }
    };
    struct Call {
        ledger::Submission witness{};
        UINT count{}, vbOffset{}, stride{},instanceCount{1},instanceStride{},streamedBytes{};
        UINT firstIndex{},instanceOffset{},vertices{};
        // Keep the source extent with each call across saved/rolling views.
        UINT lightW{},lightH{},auxLightW{},auxLightH{};
        uint64_t groupKey{},membership{},oldestInstance{};
        unsigned extraInstances{};
        scenery::Token token{};
        scenery::MotionPermits::Id stationary{};
        unsigned slot{}; // place in the size table of the kept scenery
        unsigned animationSlot{},animationBytes{},animatedVertices{};
        ParticleTag particle;
        uint8_t poseTag{},rider{};
        Ptr<ID3D11GeometryShader> paired,measure;
        bool skinned{};
#ifdef GW2VR_FRAME_AUDIT
        unsigned sample{},primaryOrdinal{};
        Ptr<ID3D11GeometryShader> historyGS;
#endif
#ifdef GW2VR_EYE_AUDIT
        std::shared_ptr<PixelProgram> origin;
#endif
        unsigned rasterIndex{};
        bool retainable{},hidden{};
        bool lendsLight() const noexcept {
            const scenery::SurfaceLife life{
                retainable && overlay==OverlayBlend::None && !surface,
                refractive || screenInputs || sourceDepthBias!=0,skinned,token==scenery::liveOnly,
                bool(animationSlot || animatedVertices || rider || poseTag),
                bool(surfaceLight || interval || particle.group)
            };
            return life.stable();
        }
        bool inPicture{}; // kept scenery: its place lies inside the game's picture
        OverlayBlend overlay{};
        Ptr<ID3D11BlendState> capturedBlend;
        bool surface{},surfaceLight{},refractive{},fixedCoverage{};
        uint8_t interval{};
        unsigned screenInputs{},backgroundVersion{};
        std::shared_ptr<ScreenConstants> viewport;
        float sourceDepthBias{};
        bool strictDepth{};
        ClipSource source;
        Ptr<ID3D11VertexShader> vs;
        VertexBinding vertexMap;
        bool singlePlacement{},splitVertices{};
#ifdef GW2VR_FRAME_AUDIT
        bool generated{};
#endif
        Ptr<ID3D11GeometryShader> gs;
        Ptr<ID3D11PixelShader> ps;
        Ptr<ID3D11InputLayout> layout;
        Buffer vb,ib,cb,perInstance;
#ifdef GW2VR_TEST_INDEX_PAGES
        ResidentIndices::Lease indexPage;
        Buffer stillIndex;
#endif
        PlacementPage::Key rows;
        Ranges ranges;
        ProjectionPage::Range projected;
        std::shared_ptr<EyeNormals::Stage> authored;
        std::array<Buffer,4> constants;
        std::array<View,16> textures;
        std::array<Ptr<ID3D11SamplerState>,16> samplers;
        Changes changes;
    };
    // A slot-1 stream is a placement hint, not an entity ID. Only
    // promote rigid groups with identical instance and index bytes across
    // successive observations. buffer() reuses immutable buffers after a
    // full byte comparison. A GPU vertex page is private and changes every
    // frame, so only its span, stride and layout can be compared.
    // Without a cache handoff, or on table overflow, fail closed. These
    // pointers never outlive rollAngles or refer to game-device objects.
    struct InstanceSet {
        std::array<const Call*,2048> entries{};
        const Call** locate(const Call& d) noexcept {
            const auto key=d.groupKey*0x9e3779b97f4a7c15ull;
            for(unsigned i=0;i<8;++i) {
                auto& e=entries[((key>>53)+i)&2047];
                if(!e || e->groupKey==d.groupKey) return &e;
            }
            return nullptr;
        }
        bool add(const Call& d) noexcept {
            auto slot=locate(d);
            if(!slot || *slot) return false;
            *slot=&d;
            return true;
        }
        // A partial return retires the entire old batch. Its surviving
        // members are already in the main view. Only the separately
        // validated rows may fill in the missing siblings.
        bool superseded(const Call& d) noexcept {
            if(!d.membership) return false;
            const auto slot=locate(d);
            return !slot || (*slot && (*slot)->membership!=d.membership);
        }
        bool contains(const Call& d) noexcept {
            auto slot=locate(d);
            if(!slot || !*slot) return false;
            const auto& e=**slot;
            // A packed stream no longer identifies a particular placement.
            // Mixed captures and storage failures conservatively miss.
            const bool same=(d.rows.page || e.rows.page) ? d.rows.equal(e.rows) :
                d.perInstance==e.perInstance && d.instanceOffset==e.instanceOffset;
            return same && d.instanceCount==e.instanceCount &&
                   d.instanceStride==e.instanceStride &&
                   d.stride==e.stride && d.ib==e.ib && d.vs==e.vs && d.ps==e.ps &&
                   d.layout==e.layout && d.rasterIndex==e.rasterIndex &&
                   d.streamedBytes==e.streamedBytes && (d.streamedBytes || d.vb==e.vb);
        }
    };
    template<class T>
    static Slots changedSlots(const std::array<Ptr<T>,16>& a,const std::array<Ptr<T>,16>& b,
                              bool lightChanged=false,bool auxChanged=false,unsigned screenChanges=0) {
        auto same=[&](UINT i) {return !(screenChanges&(1u<<i)) && !(i==14 && lightChanged) &&
                                      !(i==13 && auxChanged) && a[i].Get()==b[i].Get();};
        UINT first=0,end=16;
        while(first<end && same(first)) ++first;
        while(end>first && same(end-1)) --end;
        // A map at t0 and a light at t14 can change together. Avoid sending
        // all the intervening bindings again. Pay at most one extra call,
        // and only for a wide gap. Include explicit nulls on both sides.
        UINT left=0,gap=0;
        if(end-first>=8) for(UINT i=first+1;i+1<end;) {
            if(!same(i)) {++i;continue;}
            const auto start=i++;
            while(i+1<end && same(i)) ++i;
            if(i-start>gap) {left=start;gap=i-start;}
        }
        if(gap>=6) return {{uint8_t(first),uint8_t(left-first)},{uint8_t(left+gap),uint8_t(end-left-gap)}};
        return {{uint8_t(first),uint8_t(end-first)}};
    }
    // All COM pointers below are owned by their respective immutable draw
    // records. Compare bindings, not shader hashes or source buffer identity.
    static Changes compareBindings(const Call& a,const Call& b) {
        Changes c;
        c.transform=std::memcmp(&a.source,&b.source,sizeof(ClipSource))!=0 || a.sourceDepthBias!=b.sourceDepthBias ||
                    a.surface!=b.surface || a.interval!=b.interval;
        c.instances=a.perInstance!=b.perInstance || a.instanceStride!=b.instanceStride ||
                    a.instanceOffset!=b.instanceOffset;
        c.streams=c.instances || a.vb!=b.vb || a.vbOffset!=b.vbOffset || a.stride!=b.stride;
        c.index=a.ib!=b.ib;
        c.layout=a.layout!=b.layout;
        c.vs=a.vs!=b.vs;
        c.gs=a.gs!=b.gs;
        c.ps=a.ps!=b.ps;
        c.vertexConstants=a.cb!=b.cb || a.ranges.first[0]!=b.ranges.first[0] ||
                          a.ranges.count[0]!=b.ranges.count[0];
        if(bool(a.ranges.count[0])==bool(b.ranges.count[0])) {
            c.pixel={0,0};
            for(uint8_t k=0;k<4;++k) {
                const bool changed=!k && (a.viewport || b.viewport) ? a.viewport!=b.viewport :
                    a.constants[k]!=b.constants[k] || a.ranges.first[k+1]!=b.ranges.first[k+1] ||
                    a.ranges.count[k+1]!=b.ranges.count[k+1];
                if(!changed) continue;
                if(!c.pixel.count) c.pixel.first=k;
                c.pixel.count=uint8_t(k+1-c.pixel.first);
            }
        }
        // Include slots being unbound, not just slots newly populated.
        c.textures=changedSlots(a.textures,b.textures,a.lightW!=b.lightW || a.lightH!=b.lightH,
                               a.auxLightW!=b.auxLightW || a.auxLightH!=b.auxLightH,a.screenInputs^b.screenInputs);
        c.samplers=changedSlots(a.samplers,b.samplers);
        return c;
    }
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11DepthStencilView> z_;
    Ptr<ID3D11Texture2D> encoded_;
    Ptr<ID3D11RenderTargetView> encodedTarget_;
    DXGI_FORMAT encodedFormat_{};
    bool displayEncoded_{};
    View linearInput_;
    // Rotate the private source-reference depth with the eye depth. One
    // extra surface, no CopyResource or CPU read, valid for one scene.
    View referenceZ_;
    Ptr<ID3D11DepthStencilView> referenceTarget_;
    Lens referenceLens_{};
    PoseStencil sourcePose_;
    PoseStreams poses_;
    bool hasPoseLabels_{},measuredPoses_{};
    Ptr<ID3D11DepthStencilState> depthState_,overlayDepth_,strictOverlayDepth_;
    std::array<Ptr<ID3D11BlendState>,5> blend_;
    size_t overlayDraws_{};
    std::vector<uint8_t> surfaceMask_;
#ifdef GW2VR_EYE_AUDIT
    std::vector<std::string> surfaceErrors_;
#endif
    bool surfaceReady_{},intervalReady_{};
    unsigned screenInputs_{},refractiveInputs_{};
    struct Reflectors {
        uint64_t indices{};
        unsigned draws{};
        bool unknown{},sharedInputs{};
        // A 55k-index lake broke even in the visible case. At 194k
        // indices the extra draw was measurable even with no pixels saved.
        bool withinBudget() const noexcept {return !unknown && draws && draws<=48 && indices<=65536;}
    } reflectors_;
    struct MirrorProbe {
        Ptr<ID3D11Predicate> query;
        bool pending{};
        unsigned defer{};
    } mirrorVisibility_[2];
    bool initialBackground_{};
    std::array<BetweenFrame::Pose,BetweenFrame::maxIntervals> intervals_{};
    std::array<unsigned,BetweenFrame::maxIntervals> intervalInputs_{};
    unsigned visibleIntervals_{},intervalCount_{},visibleInputs_{};
    uint64_t firstPair_{};
    LightLease mirror_;
    LightLease normals_,sunShadow_,patterns_;
    std::shared_ptr<const NormalTicket> lamps_;
    LightField field_{};
    struct Lighting {LightLease source,atlas,comparison;};
    Lighting lighting_;
    void initOverlays(D3D11_DEPTH_STENCIL_DESC depth) {
        depth.DepthFunc=D3D11_COMPARISON_GREATER_EQUAL;
        depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        check(device_->CreateDepthStencilState(&depth,&overlayDepth_));
        depth.DepthFunc=D3D11_COMPARISON_GREATER;
        check(device_->CreateDepthStencilState(&depth,&strictOverlayDepth_));
        const D3D11_BLEND source[]={D3D11_BLEND_ZERO,D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_ONE,
                                    D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_ONE};
        for(UINT i=1;i<blend_.size();++i) {
            D3D11_BLEND_DESC desc{};
            auto& rt=desc.RenderTarget[0];
            rt.BlendEnable=TRUE;
            rt.SrcBlend=source[i];
            rt.DestBlend=i<=unsigned(OverlayBlend::Premultiplied) ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_ONE;
            rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
            rt.SrcBlendAlpha=D3D11_BLEND_ONE;
            rt.DestBlendAlpha=D3D11_BLEND_ZERO;
            rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
            check(device_->CreateBlendState(&desc,&blend_[i]));
        }
    }
    std::array<Ptr<ID3D11RasterizerState>,6> raster_;
    UINT width_{},height_{};
    Buffer transform_;
    std::vector<Call> draws_;
    // Each frozen angle keeps its original draw order, offsets and block
    // leases. No geometry or private resources are copied when the primary
    // changes. Stage bindings are always reset at the start of an angle.
    struct Angle {
        CameraDelta transform;
        std::shared_ptr<scenery::HistorySurvey> survey;
        unsigned reuses{};
        bool tooSmallForSurvey{},slotted{},neutralOnly{};
        std::vector<Call> draws;
        std::vector<std::shared_ptr<BlockTexture>> blocks;
        Lighting lighting;
        size_t bytes{};
        uint64_t acquiredMs{};
        bool packed{};
    };
    struct Saved {
        std::array<Angle,4> angles;
        size_t used{},count{},payload{},images{},overlayDraws{},packedDraws{},packedBytes{},packedRanges{};
        unsigned lightImports{},lightFailures{},mipViews{},instances{},instanceCalls{};
        size_t lightBytes{},blockImports{},blockBytes{},blockReuses{},blockFailures{};
        double blockMs{};
    } saved_;
    // A frozen sweep may hand off rigid draws to walking once. Preserve
    // the angle-to-start transform, never an accumulated camera delta.
    struct Keyframe : Angle {
        scenery::HistoryResources prices;
        good_render::Camera camera{};
        WalkAvatar avatar{};
        CameraDelta seedToStart{},toAvatar{};
        uint64_t time{};
        bool visible{},seeded{},maskAvatar{},edgeOnly{},locatedExpired{};
    };
    struct Rolling {
        // Up to three wide views, plus recent narrow ones that only fill
        // the gaps between them. A narrow view never displaces a wide one.
        static constexpr size_t wide=3,narrow=4;
        std::array<Keyframe,wide+narrow> frames;
        size_t used{},bytes{},views{},draws{};
        size_t instanceCalls{},instanceIndices{},suppressed{},budgetDrops{};
        scenery::HistoryPressure pressure;
        unsigned located{},early{},locatedIndices{},stationary{};
        unsigned narrowCalls{},narrowIndices{};
        bool packed{};
    } rolling_;
    scenery::StillScenery<Keyframe> still_;
    std::unique_ptr<scenery::HistoryBounds> bounds_;
    bool surveyHistory_{true};
#ifdef GW2VR_TEST_VISIBILITY
public:
    // Only the offline test can disable rejection or demand a tiny survey.
    bool ordinaryReplay{},testSmallBounds{};
private:
#endif
    static constexpr uint64_t minimumSurveyIndices=2048;
    static constexpr uint64_t minimumPacketIndices=262144;
    uint64_t surveyMinimum() const noexcept {
#ifdef GW2VR_TEST_VISIBILITY
        if(testSmallBounds) return 48;
#endif
        return minimumSurveyIndices;
    }
    static int winding(unsigned raster) noexcept {
        // 2*(CullMode-1) + FrontCounterClockwise. D3D11_CULL_NONE
        // keeps both sides of foliage, cloth and other two-sided assets.
        return raster<2 ? 0 : raster==4 || raster==3 ? 1 : -1;
    }
    scenery::Fringe fringe_;
    uint64_t instanceTime_{};
    static bool rigidPose(const CameraDelta& delta) {
        float m[16]{};
        return eyeClipMatrix({{1,1},1,1,-.1f},Eye{},m,&delta);
    }
    static CameraDelta compose(const CameraDelta& a,const CameraDelta& b) {
        // Row vectors in metres: (p*A + ta)*B + tb.
        CameraDelta result;
        for(UINT i=0;i<4;++i) for(UINT j=0;j<3;++j) {
            const float* row=i==3?a.translation:a.rotation+3*i;
            double value=i==3?b.translation[j]:0.;
            for(UINT k=0;k<3;++k) value+=double(row[k])*b.rotation[k*3+j];
            if(i==3) result.translation[j]=float(value);
            else result.rotation[i*3+j]=float(value);
        }
        return result;
    }
    // Compute once at adoption. Reusing a keyframe after a walk must still
    // remove equipment at its OLD position, including on a pitched camera.
    static void locateAvatar(Keyframe& frame) noexcept {
        if(!frame.avatar.valid) return;
        good_render::Camera feet{};
        feet.front[2]=feet.up[1]=1;
        std::copy_n(frame.avatar.position,3,feet.position);
        if(!relativeCamera(frame.camera,feet,frame.toAvatar)) return;
        if(frame.seeded) frame.toAvatar=compose(frame.seedToStart,frame.toAvatar);
        frame.maskAvatar=true;
    }
    static void avatarMatrix(const ClipSource& s,const CameraDelta& pose,float (&out)[16]) noexcept {
        // Undo the original perspective without dividing by clip.w. All
        // three source coordinates are in game units before this conversion.
        const float scale[]{s.lens.tanX/s.unitsPerMeter,s.lens.tanY/s.unitsPerMeter,1.f/s.unitsPerMeter};
        for(unsigned i=0;i<3;++i) {
            for(unsigned j=0;j<3;++j) out[4*i+j]=scale[i]*pose.rotation[3*i+j];
            out[12+i]=pose.translation[i];
        }
        out[15]=1;
    }
    unsigned failed_{},mipViews_{},instances_{},instanceCalls_{},hits_{};
    using Clock=std::chrono::steady_clock;
    double bufferMs_{},programMs_{},imageMs_{};
#ifdef GW2VR_MOTION_AUDIT
    double instanceMs_{},meshMs_{},indexMs_{},groupMs_{};
#endif
    unsigned bufferHits_{},bufferCreates_{},programHits_{},layoutHits_{};
    size_t bufferBytesReused_{},bufferCacheBytes_{};
    size_t placementRows_{},placementBytes_{};
    bool canOffset_{};
    ProjectionPage projections_,normalRows_;
    unsigned ordinaryNormals_{};
    EyeNormals eyeNormals_;
    size_t packedDraws_{},packedBytes_{},packedRanges_{};
    // The sampled key is a lookup hint only. Require identical bytes, size
    // and role before recycling a buffer. No game device object is retained.
    struct BufferEntry {
        UINT flags{};
        std::vector<uint8_t> bytes;
        Buffer gpu;
        unsigned frame{};
        // Weak identity is sufficient only after exact bytes have matched.
        // Eviction of a mesh range does not keep its CPU copy alive here.
        std::weak_ptr<const VerifiedIndices> verified;
    };
    std::unordered_multimap<uint64_t,BufferEntry> buffers_;
#ifdef GW2VR_TEST_INDEX_PAGES
    std::unique_ptr<ResidentIndices> resident_;
    ResidentIndices::Report indexReport_;
#endif
    std::vector<uint8_t> constantScratch_;
    std::vector<uint8_t>* scratch() noexcept {
        return switches::reuseConstants.on()?&constantScratch_:nullptr;
    }
    static uint64_t fingerprint(const uint8_t* data,size_t size,UINT kind) {
        uint64_t key=size+(uint64_t(kind)<<32);
        for(size_t i=0;i<16 && i<size;++i)
            key=key*131+data[i*(size-1)/15];
        return key;
    }
    // Reuse only when a local snapshot is byte-for-byte identical. Even
    // a mutable texture with the same binding can change between draws.
    struct CachedImage {
        std::shared_ptr<const TransientImage> source;
        View view;
        unsigned frame{};
    };
    std::unordered_multimap<uint64_t,CachedImage> recent_;
    size_t cacheBytes_{};
    unsigned serial_{};
    static uint64_t bucket(const TransientImage& t) {
        const auto size=t.pixels.size();
        uint64_t key=size+uint64_t(t.format)*0x100000000ull;
        for(size_t i=0;i<12 && i<size;i++)
            key=key*131+t.pixels[i*size/12];
        return key;
    }
    size_t images_{};
    size_t payload_{};
    unsigned lightImports_{},lightFailures_{};
    size_t lightBytes_{};
    std::vector<std::shared_ptr<BlockTexture>> blockRefs_;
    size_t fieldPayload_{};
    scenery::HistoryResources prices_;
    bool measurePages_{};
    size_t blockImports_{},blockBytes_{},blockReuses_{},blockFailures_{};
    double blockMs_{};
    // Retain private byte copies even if the next batch reuses addresses.
    using Layout=VertexInput;
    struct Vertex {
        std::vector<uint8_t> bytes;
        Ptr<ID3D11VertexShader> vs;
        std::array<Ptr<ID3D11GeometryShader>,2> gs;
        std::vector<Layout> layouts;
        unsigned frame{};
        ProjectionRows rows;
        Ptr<ID3D11GeometryShader> paired,measure;
        bool attemptedPair{},attemptedMeasure{};
    };
    struct Pixel {
        std::vector<uint8_t> bytes;
        Ptr<ID3D11PixelShader> gpu;
        unsigned frame{};
    };
    struct Sampler {
        D3D11_SAMPLER_DESC desc;
        Ptr<ID3D11SamplerState> gpu;
    };
    std::unordered_multimap<uint64_t,Vertex> vertices_;
    std::shared_ptr<MaterialLinkCache> links_;
    std::unordered_multimap<uint64_t,Pixel> pixels_;
    std::vector<Sampler> samplers_;
    // Draws in one immutable input packet can share the very same program
    // object. Compare its bytecode once per packet, then reuse the matching
    // node. Rehash preserves node addresses and makeRoom cannot evict a
    // program marked with this packet's serial. A slot collision simply
    // falls through to the full byte comparison.
    template<class T> struct BatchPrograms {
        using Code=std::vector<uint8_t>;
        struct Entry {const Code* source{};T* value{};};
        std::array<Entry,64> hot{};
        Entry& slot(const Code& code) noexcept {
            return hot[(reinterpret_cast<uintptr_t>(&code)>>4)&63];
        }
        T* find(std::unordered_multimap<uint64_t,T>& table,const Code& code,uint64_t& key) {
            auto& entry=slot(code);
            if(entry.source==&code) return entry.value;
            key=fingerprint(code.data(),code.size(),0);
            const auto range=table.equal_range(key);
            for(auto it=range.first;it!=range.second;++it) if(it->second.bytes==code) {
                entry={&code,&it->second};
                return entry.value;
            }
            return nullptr;
        }
    };
    // These addresses are valid only for the duration of init's input batch.
    struct BatchCache {
        BatchPrograms<Vertex> vertices;
        BatchPrograms<Pixel> pixels;
#ifdef GW2VR_TEST_INDEX_PAGES
        ResidentIndices::Batch indices;
#endif
        VertexMapCache vertexMaps;
        PlacementPage placements;
        Buffer vb;
        std::shared_ptr<StreamTicket> ticket;
        std::unordered_set<ID3D11Buffer*> charged;
        std::unordered_map<const TransientImage*,View> views;
        std::unordered_map<const TransientImage*,std::shared_ptr<BlockTexture>> blocks;
        Buffer packed;
        std::vector<Ranges> ranges;
        const SurfacePages* pages{};
        std::unordered_multimap<uint64_t,std::shared_ptr<ScreenConstants>> viewport;
        std::unordered_map<UINT,Ptr<ID3D11BlendState>> blends;
    };
    void adaptViewport(Call& call,const Material& m,BatchCache& cache) {
        if(!m.screenInputs) return;
        if((!call.surface && !m.refractive) || !m.sourceW || !m.sourceH || (m.screenInputs & ~m.program->textures) ||
           (m.refractive && (call.surface || call.overlay!=OverlayBlend::None ||
                             (m.screenInputs&(Material::softDepth|Material::background))!=(Material::softDepth|Material::background))))
            throw std::runtime_error("Missing source viewport");
        // Change only components participating in the pixel-to-screen UV conversion.
        const auto& raw=m.constant(0);
        if(!(m.program->constants&1) || raw.empty() || raw.size()>65536 || raw.size()%16 ||
           (m.screenInputs&~(Material::background|Material::softDepth|(m.refractive?Material::reflection:0u))))
            throw std::runtime_error("Missing screen constants");
        ViewportScale scale{};
        unsigned found=0;
        for(auto binding:m.program->viewport) if(binding.matches(raw,m.sourceW,m.sourceH)) {
            scale=binding;++found;
        }
        if(m.program->viewport.empty() && !m.refractive) {
            scale={0,1,false};
            found=scale.matches(raw,m.sourceW,m.sourceH);
        }
        if(found!=1) throw std::runtime_error("Unknown screen-coordinate convention");
        const auto key=fingerprint(raw.data(),raw.size(),D3D11_BIND_CONSTANT_BUFFER);
        auto range=cache.viewport.equal_range(key);
        auto& v=call.viewport;
        for(auto it=range.first;it!=range.second;++it)
            if(it->second->scale==scale && it->second->bytes==raw) {v=it->second;break;}
        if(!v) {
            v=std::make_shared<ScreenConstants>();
            v->scale=scale;
            v->bytes=raw;
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth=UINT(raw.size());desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            check(device_->CreateBuffer(&desc,nullptr,&v->gpu));
            cache.viewport.emplace(key,v);
        }
        call.screenInputs=m.screenInputs;
        call.backgroundVersion=m.backgroundVersion;
        if(m.refractive) {
            call.refractive=true;
            // Reflective colour and soft depth require the current eye's
            // opaque scene. Never retain an old water plane over a new one.
            call.retainable=false;
        }
    }
    // Build one immutable buffer for the whole packet. Never change an
    // earlier packet's constants while the XR thread is rendering it.
    // A failure here leaves all draws on their original per-buffer path.
    struct PackedInputs {
        Buffer packed;
        std::vector<Ranges> ranges;
        size_t bytes{},unique{};
    };
    static void makeConstants(ID3D11Device* device,const std::vector<Snapshot>& batch,
                              const SurfaceMesh& mesh,std::vector<uint8_t>* reuse,PackedInputs& out) {
        if(mesh.parts.size()<2 || batch.size()>8192) return;
        std::vector<Ranges> ranges(batch.size());
        ConstantPage packed(16u<<20,reuse);
        size_t included=0;
        for(const auto& part:mesh.parts) if(part.draw<batch.size()) {
            const auto& s=batch[part.draw];
            auto& row=ranges[part.draw];
            if(!s.material || !s.material->program || row.count[0]) continue;
            Ranges candidate;
            if(!packed.add(s.cb,candidate,0) || !packed.material(s,candidate)) continue;
            row=candidate;
            ++included;
        }
        if(included<2) return;
        auto page=packed.upload(device);
        if(!page) return;
#ifdef GW2VR_MOTION_AUDIT
        packed.observe(false);
#endif
        out={std::move(page),std::move(ranges),packed.bytes(),packed.unique()};
    }
    void useConstants(PackedInputs& packed,BatchCache& cache) {
        if(!packed.packed)return;
        cache.packed=std::move(packed.packed);
        cache.ranges=std::move(packed.ranges);
        ++bufferCreates_;
        packedBytes_+=packed.bytes;
        packedRanges_+=packed.unique;
        payload_+=packed.bytes;
    }
    void packConstants(const std::vector<Snapshot>& batch,const SurfaceMesh& mesh,BatchCache& cache) {
        if(!canOffset_)return;
        PackedInputs packed;
        makeConstants(device_.Get(),batch,mesh,scratch(),packed);
        useConstants(packed,cache);
    }
    static void check(HRESULT hr) {
        if(FAILED(hr)) throw std::runtime_error("Material resource on private device");
    }
    Buffer buffer(UINT flags,size_t bytes,const void* data,
                  const std::shared_ptr<const VerifiedIndices>& indices={}) {
        if(!bytes || bytes>8*1024*1024) throw std::runtime_error("Invalid material input length");
        if(indices && (flags!=D3D11_BIND_INDEX_BUFFER || indices->values.data()!=data ||
                       indices->values.size()*4!=bytes)) throw std::runtime_error("Wrong index identity");
        const auto* srcBytes=static_cast<const uint8_t*>(data);
        const auto key=data?fingerprint(srcBytes,bytes,flags):0;
        if(data) {
            const auto range=buffers_.equal_range(key);
            for(auto it=range.first;it!=range.second;++it) {
                auto& b=it->second;
                if(b.flags!=flags || b.bytes.size()!=bytes) continue;
                if(!indices || b.verified.lock()!=indices) {
                    if(std::memcmp(b.bytes.data(),data,bytes)!=0) continue;
                    if(indices) b.verified=indices;
                }
                b.frame=serial_;
                ++bufferHits_;
                payload_+=bytes;
                bufferBytesReused_+=bytes;
                return b.gpu;
            }
        }
        D3D11_BUFFER_DESC d{};
        d.BindFlags=flags; d.ByteWidth=UINT(bytes);
        if(data) d.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA src{data,0,0};
        Buffer b;
        check(device_->CreateBuffer(&d,data?&src:nullptr,&b));
        if(data) {
            ++bufferCreates_;
            if(cachedBufferBytes()+bytes<=64ull*1024*1024 && bufferCount()<4096) {
                buffers_.emplace(key,BufferEntry{flags,std::vector<uint8_t>(srcBytes,srcBytes+bytes),b,serial_,indices});
                bufferCacheBytes_+=bytes;
            }
        }
        payload_+=bytes;
        return b;
    }
    View image(const std::shared_ptr<TransientImage>& ptr,BatchCache& cache) {
        const auto& t=*ptr;
        auto existing=cache.views.find(&t);
        if(existing!=cache.views.end()) return existing->second;
        if(t.blocks) {
            const auto it=cache.blocks.find(&t);
            if(it==cache.blocks.end()) throw std::runtime_error("Unavailable private compressed texture");
            blockRefs_.push_back(it->second);
            payload_+=it->second->size;
            prices_.note(it->second->view.Get(),it->second->size);
            if(t.level) ++mipViews_;
            return cache.views[&t]=it->second->view;
        }
        if(t.light) {
            // A one-shot light is valid only in the batch that imported it.
            // Never hit the byte cache with an empty GPU-backed image.
            lightFailures_=1;
            throw std::runtime_error("Unavailable private light");
        }
        if(t.pixels.empty() || t.pitch==0 || !t.w || !t.h)
            throw std::runtime_error("Incomplete private texture");
        const auto key=bucket(t);
        auto range=recent_.equal_range(key);
        for(auto it=range.first;it!=range.second;++it) {
            const auto& old=*it->second.source;
            if(old.w==t.w && old.h==t.h && old.pitch==t.pitch && old.format==t.format &&
               old.cubeMips==t.cubeMips && old.pixels==t.pixels) {
                ++hits_;
                if(t.level) ++mipViews_;
                it->second.frame=serial_;
                payload_+=t.pixels.size();
                prices_.note(it->second.view.Get(),t.pixels.size());
                return cache.views[&t]=it->second.view;
            }
        }
        D3D11_TEXTURE2D_DESC d{};
        d.Width=t.w; d.Height=t.h; d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=t.format; d.Usage=D3D11_USAGE_IMMUTABLE; d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        const bool comparison=t.format==DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        if(comparison) {
            if(t.w>2048 || t.w!=t.h || t.cubeMips || t.pitch!=t.w*4 || t.pixels.size()!=size_t(t.pitch)*t.h)
                throw std::runtime_error("Invalid comparison texture");
            d.Format=DXGI_FORMAT_R24G8_TYPELESS;
        }
        D3D11_SUBRESOURCE_DATA data{t.pixels.data(),t.pitch,0};
        std::vector<D3D11_SUBRESOURCE_DATA> faces;
        if(t.cubeMips) {
            if(t.w!=t.h || t.w>512 || !cubes::supported(t.format) || t.pitch!=cubes::pitch(t.format,t.w) ||
               t.cubeMips>10 || !(t.w>>(t.cubeMips-1)))
                throw std::runtime_error("Invalid reflection texture");
            d.MipLevels=t.cubeMips;d.ArraySize=6;d.MiscFlags=D3D11_RESOURCE_MISC_TEXTURECUBE;
            size_t offset=0;
            for(UINT face=0;face<6;++face) for(UINT level=0;level<t.cubeMips;++level) {
                const size_t size=size_t(t.pitch)*cubes::rows(t.format,t.h>>level);
                if(size>t.pixels.size()-offset) throw std::runtime_error("Incomplete reflection texture");
                faces.push_back({t.pixels.data()+offset,t.pitch,0});
                offset+=size;
            }
            if(offset!=t.pixels.size()) throw std::runtime_error("Unexpected reflection texture size");
        }
        Ptr<ID3D11Texture2D> surface;
        View view;
        check(device_->CreateTexture2D(&d,faces.empty()?&data:faces.data(),&surface));
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURECUBE;srv.Format=t.format;srv.TextureCube.MipLevels=t.cubeMips;
        if(comparison) {
            srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
            srv.Texture2D.MostDetailedMip=0;srv.Texture2D.MipLevels=1;
        }
        check(device_->CreateShaderResourceView(surface.Get(),faces.empty() && !comparison?nullptr:&srv,&view));
        payload_+=t.pixels.size();
        prices_.note(view.Get(),t.pixels.size());
        if(t.level) ++mipViews_;
        if(!comparison && t.format!=DXGI_FORMAT_R32G32_FLOAT && cacheBytes_+t.pixels.size()<=96ull*1024*1024 && recent_.size()<2048) {
            recent_.emplace(key,CachedImage{std::make_shared<const TransientImage>(t),view,serial_});
            cacheBytes_+=t.pixels.size();
        }
        return cache.views[&t]=view;
    }
    Ptr<ID3D11PixelShader> pixel(const std::vector<uint8_t>& code,BatchCache& cache) {
        uint64_t key{};
        if(auto* cached=cache.pixels.find(pixels_,code,key)) {
            ++programHits_;
            cached->frame=serial_;
            return cached->gpu;
        }
        if(code.size()>256*1024 || !supportsMaterialInputs(code.data(),code.size()))
            throw std::runtime_error("Unsupported material inputs");
        Ptr<ID3D11PixelShader> ps;
        check(device_->CreatePixelShader(code.data(),code.size(),nullptr,&ps));
        if(program_cache::makeRoom(pixels_,serial_,program_cache::pixelLimit))
            cache.pixels.slot(code)={&code,&pixels_.emplace(key,Pixel{code,ps,serial_})->second};
        return ps;
    }
    using LinkUse=MaterialLinkCache::Use;
    // Current-only draws never enter rolling_. The avatar mask and the
    // comparison against the primary depth are exclusive to that history.
    // Both versions retain the far-plane test and the same clip math.
    static LinkUse linkUse(OverlayBlend overlay,bool skinned) noexcept {
        return skinned || overlay!=OverlayBlend::None ? LinkUse::CurrentOnly:LinkUse::History;
    }
    // Scan each distinct use of a vertex program once per asynchronous build.
    // Include the first effects packet together with its opaque partner.
    void prepareLinks(const std::vector<Snapshot>& batch,const SurfaceMesh& mesh,
                      const std::vector<Snapshot>* surfaces,const std::vector<BetweenFrame>* gaps) noexcept {
        try {
            std::unordered_set<const Program*> seen[2];
            std::vector<MaterialLinkCache::Source> sources;
            auto include=[&](const Snapshot& s) {
                if(!s.material || !s.vs) return;
                const auto use=linkUse(s.overlay,scenery::skinned(s));
                if(!seen[size_t(use)].insert(s.vs.get()).second) return;
                const auto& code=s.vs->code;
                if(code.empty() || code.size()>256*1024) return;
                const auto range=vertices_.equal_range(fingerprint(code.data(),code.size(),0));
                for(auto it=range.first;it!=range.second;++it)
                    if(it->second.bytes==code && it->second.gs[size_t(use)]) return;
                sources.push_back({code.data(),code.size(),use});
            };
            for(const auto& part:mesh.parts) if(part.draw<batch.size()) include(batch[part.draw]);
            if(surfaces && surfaces->size()<=SurfaceLimits::draws) {
                for(const auto& s:*surfaces) if(s.surfaceOnly && s.overlay!=OverlayBlend::None) include(s);
                if(gaps && gaps->size()<=intervals_.size()) {
                    size_t remaining=BetweenFrame::maxDraws;
                    for(const auto& gap:*gaps) if(gap.draws.size()<=remaining) {
                        remaining-=gap.draws.size();
                        for(const auto& s:gap.draws) include(s);
                    }
                }
            }
            if(sources.size()>1) links_->prepare(sources);
        } catch(...) {} // vertex() still validates every program on use
    }
    Ptr<ID3D11GeometryShader> materialShader(const std::vector<uint8_t>& code,LinkUse use) {
        auto make=[&](LinkUse kind) {
            ShaderLink link;
            Ptr<ID3D11GeometryShader> stage;
            if(links_->get(code.data(),code.size(),link,kind))
                check(device_->CreateGeometryShader(link.bytecode->GetBufferPointer(),
                                                    link.bytecode->GetBufferSize(),nullptr,&stage));
            if(stage) FirstUse::count();
            return stage;
        };
        if(use==LinkUse::CurrentOnly) try {
            if(auto shorter=make(use)) return shorter;
        } catch(...) {} // A missing specialization must never drop a draw.
        if(auto full=make(LinkUse::History)) return full;
        throw std::runtime_error("Material linkage");
    }
#ifdef GW2VR_FRAME_AUDIT
    void compareProgram(LinkUse use,Vertex* cached,const std::vector<uint8_t>& code,Call& d) {
        static const bool compare=GetFileAttributesA(GW2VR_AUDIT_DIR "compare-links")!=INVALID_FILE_ATTRIBUTES;
        if(!compare || use!=LinkUse::CurrentOnly) return;
        auto& control=cached?cached->gs[size_t(LinkUse::History)]:d.historyGS;
        if(!control) control=materialShader(code,LinkUse::History);
        d.historyGS=control;
    }
#endif
    // CurrentOnly never drops or expands an opaque, indexed triangle.
    // Asking for stream output on this variant leaves the normal shader
    // and the history/transparent paths unaffected.
    void pairShader(const std::vector<uint8_t>& code,Vertex* cached,Call& d) {
        if(!cached || (!d.rider && ((!d.skinned && !d.animatedVertices) || !d.animationSlot)) || d.overlay!=OverlayBlend::None ||
           d.surface || d.refractive) return;
        if(!cached->attemptedPair) {
            cached->attemptedPair=true;
            try {
                ShaderLink link;
                if(!links_->get(code.data(),code.size(),link,LinkUse::CurrentOnly)) return;
                const D3D11_SO_DECLARATION_ENTRY entry{0,"SV_Position",0,0,4,0};
                const UINT stride=16;
                device_->CreateGeometryShaderWithStreamOutput(link.bytecode->GetBufferPointer(),
                    link.bytecode->GetBufferSize(),&entry,1,&stride,1,0,nullptr,&cached->paired);
                if(cached->paired) FirstUse::count();
            } catch(...) {} // Ordinary rendering remains available.
        }
        d.paired=cached->paired;
    }
    void measurementShader(Vertex* cached,Call& d,const Snapshot& s) noexcept {
        const uint64_t count=uint64_t(d.count)*d.instanceCount;
#ifndef GW2VR_TEST_VISIBILITY
        if(count<minimumSurveyIndices && !(keepStill && d.stationary)) return;
#endif
        if(!cached || !d.retainable || d.surface || s.material->refractive || d.vertexMap.texture ||
           d.vertices>(keepStill && d.stationary?d.count:d.count/2) ||
           count>scenery::HistoryBounds::capacity) return;
        if(!cached->attemptedMeasure) {
            cached->attemptedMeasure=true;
            cached->measure=scenery::HistoryBounds::output(device_.Get(),cached->bytes);
        }
        d.measure=cached->measure;
    }
    ProjectionRows vertex(const Snapshot& s,Call& d,BatchCache& cache,const NormalDraw* normal=nullptr) {
        // Read the matching program's original declaration in place. Copy
        // the vector and its strings only when adding a new cached layout.
        const bool projectOnly=normal!=nullptr;
        const auto& code=normal?normal->vertex->code:s.vs->code;
        const auto& fields=normal?*normal->layout:s.layout;
        uint64_t key{};
        const auto use=linkUse(d.overlay,d.skinned);
        auto* cached=cache.vertices.find(vertices_,code,key);
        if(cached) {
            ++programHits_;
            cached->frame=serial_;
            d.vs=cached->vs;
            if(!projectOnly) {
                auto& stage=cached->gs[size_t(use)];
                if(!stage) stage=materialShader(code,use);
                d.gs=stage;
                pairShader(code,cached,d);
                measurementShader(cached,d,s);
#ifdef GW2VR_FRAME_AUDIT
                compareProgram(use,cached,code,d);
#endif
            }
            for(const auto& l:cached->layouts) if(l.matches(fields)) {
                ++layoutHits_;
                d.layout=l.gpu;
                return cached->rows;
            }
        } else {
            if(code.size()>256*1024) throw std::runtime_error("Material linkage");
            if(!projectOnly) d.gs=materialShader(code,use);
            check(device_->CreateVertexShader(code.data(),code.size(),nullptr,&d.vs));
            if(program_cache::makeRoom(vertices_,serial_,program_cache::vertexLimit)) {
                auto rows=(normal?normal->vertex:s.vs)->projection;
                if(!rows) rows=ProjectionRows::inspect(code.data(),code.size());
                cached=&vertices_.emplace(key,Vertex{code,d.vs,{},{},serial_,rows})->second;
                cache.vertices.slot(code)={&code,cached};
                if(!projectOnly) {
                    cached->gs[size_t(use)]=d.gs;
                    pairShader(code,cached,d);
                    measurementShader(cached,d,s);
                }
            }
#ifdef GW2VR_FRAME_AUDIT
            if(!projectOnly) compareProgram(use,cached,code,d);
#endif
        }
        check(VertexInput::create(device_.Get(),fields,code,&d.layout));
        if(cached && cached->layouts.size()<16) cached->layouts.push_back({fields,d.layout});
        return cached?cached->rows:ProjectionRows{};
    }
    void prepareDirections(const Snapshot& s,Call& d,ProjectionRows colorRows,BatchCache& cache) noexcept try {
        // We can reuse the displayed geometry even if the two instance
        // uploads were at different offsets. Neither a second transform
        // nor the first pass's object positions cross this boundary.
        const auto& n=*s.authored;
        if(!n.vertex || !n.layout || !n.pixel || !NormalMatch::compatible(n,*s.vs,*s.material->program) ||
           d.screenInputs || d.singlePlacement || d.splitVertices || n.ordinary==bool(d.perInstance) ||
           bool(n.pixel->constants)!=!n.ps.empty() || (n.ps.size()&15)) return;
        if(n.ordinary) {
            if(ordinaryNormals_>=NormalMatch::ordinaryLimit || d.instanceCount!=1 ||
               d.vertexMap.texture || s.transientGeometry || d.skinned) return;
        } else if(normalRows_.size()-ordinaryNormals_>=NormalMatch::instances) return;
        Call program;
        const auto rows=vertex(s,program,cache,&n);
        if(!EyeNormals::sameLens(colorRows,s.cb,rows,n.vs)) return;
        auto stage=std::make_shared<EyeNormals::Stage>();
        stage->vs=program.vs;
        stage->layout=program.layout;
        stage->ps=pixel(n.pixel->code,cache);
        if(!n.ps.empty()) stage->constants=buffer(D3D11_BIND_CONSTANT_BUFFER,n.ps.size(),n.ps.data());
        if(n.extra) for(UINT i=0;i<NormalDraw::slots;++i) {
            if(n.extra->maps[i]) stage->maps[i]=image(n.extra->maps[i],cache);
            if(n.extra->samplers&(1u<<i)) stage->samples[i]=sampler(n.extra->states[i]);
        }
        // Separate page, with a unique start key. The game is free to vary
        // the rest of its constants independently of the colour draw.
        stage->rows=normalRows_.add(rows,n.vs,d.source,normalRows_.size());
        if(stage->rows.count) {
            d.authored=std::move(stage);
            if(n.ordinary) ++ordinaryNormals_;
        }
    } catch(...) {} // a missing input must never cost us a colour draw
    Ptr<ID3D11SamplerState> sampler(const D3D11_SAMPLER_DESC& desc) {
        for(const auto& entry:samplers_)
            if(!std::memcmp(&entry.desc,&desc,sizeof(desc))) return entry.gpu;
        Ptr<ID3D11SamplerState> state;
        check(device_->CreateSamplerState(&desc,&state));
        if(samplers_.size()<64) samplers_.push_back({desc,state});
        return state;
    }
    void prepare(const Snapshot& s,const ClipSource& source,BatchCache& cache,unsigned drawIndex,
                 uint8_t interval=0) {
        const auto& faces=s.triangles();
        const bool custom=s.overlay==OverlayBlend::Captured && s.surfaceOnly && s.factors.valid();
        if((unsigned(s.overlay)>=blend_.size() && !custom) || !source.valid() || !s.vs || !s.material || !s.material->program ||
           s.material->program->needsDiffuse || (!s.material->program->textures &&
           !(s.surfaceOnly && s.material->program->colorOnly)) || faces.empty() || faces.size()%3 ||
           s.layout.empty() || s.layout.size()>32 ||
           !s.stride)
            throw std::runtime_error("Incomplete original material draw");
        const bool instanced=!s.instances.empty();
        if(!s.validInputRows()) throw std::runtime_error("Incomplete vertex or instance stream");
        Call d;
        if(s.borrowed && (!s.reuseMesh || !s.meshRange || !s.meshRange->ready.load(std::memory_order_acquire) ||
           s.meshRange->topology!=s.borrowed || s.borrowed->stride!=s.stride || !s.indices.empty()))
            throw std::runtime_error("Unverified mesh topology");
        const auto last=s.borrowed?s.borrowed->last:*std::max_element(faces.begin(),faces.end());
        if(last>=(s.vertexRange()?s.vbBytes:s.vb.size())/s.stride)
            throw std::runtime_error("Incomplete original material draw");
        d.vertices=last+1;
        d.witness.ticket=s.witness;
        if(s.cull<D3D11_CULL_NONE || s.cull>D3D11_CULL_BACK)
            throw std::runtime_error("Invalid cull mode");
        d.rasterIndex=2u*(unsigned(s.cull)-1u)+unsigned(s.frontCCW);
        d.overlay=s.overlay;
        d.singlePlacement=s.singlePlacement;
        d.splitVertices=s.splitVertices;
        if(s.vs->vertex.active()) {
#ifdef GW2VR_FRAME_AUDIT
            d.generated=s.vertexSample && s.vertexSample->generated;
#endif
            View field;
            if(s.vertexSample && s.vertexSample->field) {
                auto it=cache.blocks.find(s.vertexSample->field.get());
                if(it==cache.blocks.end() || !it->second->field)
                    throw std::runtime_error("Missing private displacement field");
                d.vertexMap.lease=it->second;
                field=it->second->view;
            }
            if(!d.vertexMap.prepare(device_.Get(),cache.vertexMaps,s.vs->vertex,s.vertexSample,
                [this](const D3D11_SAMPLER_DESC& desc){return sampler(desc);},std::move(field)))
                throw std::runtime_error("Missing position texture");
        }
        if(custom) {
            auto& state=cache.blends[(UINT(s.factors.src)<<8)|UINT(s.factors.dst)];
            if(!state) {
                D3D11_BLEND_DESC desc{};
                blend_[unsigned(OverlayBlend::Alpha)]->GetDesc(&desc);
                desc.RenderTarget[0].SrcBlend=s.factors.src;
                desc.RenderTarget[0].DestBlend=s.factors.dst;
                check(device_->CreateBlendState(&desc,&state));
            }
            d.capturedBlend=state;
        }
        d.surface=s.surfaceOnly;
        d.interval=interval;
        d.sourceDepthBias=s.sourceDepthBias;
        d.strictDepth=s.strictDepth;
        // Omit alpha/effect passes, single-instance draws and explicit
        // skinning. Repeated groups need another check at adoption.
        const bool skeletal=scenery::skinned(s);
        d.skinned=skeletal;
        if(!interval && s.animationSlot && !instanced && AnimationFeed::eligible(s,fringe_.motion.tag(drawIndex))) {
            d.animationSlot=s.animationSlot;
            d.animationBytes=UINT(s.cb.size());d.animatedVertices=s.animatedVertices;
        }
        if(!interval && !instanced && !s.particle.group) d.rider=s.rider;
        d.retainable=s.overlay==OverlayBlend::None && (!instanced || s.instanceCount>=2) && !skeletal && !s.vertexSample;
        d.instanceCount=s.instanceCount;
        d.instanceStride=s.instanceStride;
        d.source=source; d.count=UINT(faces.size()); d.stride=s.stride;
        const auto& data=*s.material;
        using Ms=std::chrono::duration<double,std::milli>;
        const auto programs=Clock::now();
        d.ps=pixel(data.program->code,cache);
        d.fixedCoverage=data.program->fixedCoverage;
        if(!interval && !s.surfaceOnly) {
            d.token=(skeletal || s.transientGeometry)?scenery::liveOnly:fringe_.tag(drawIndex);
            if(d.token==scenery::unlocated && fringe_.motion.active && !instanced) {
                d.stationary=fringe_.motion.tag(drawIndex);
                if(!d.stationary) d.token=scenery::liveOnly;
            }
        }
#ifdef GW2VR_EYE_AUDIT
        d.origin=data.program;
#ifdef GW2VR_FRAME_AUDIT
        d.sample=fringe_.sample;d.primaryOrdinal=drawIndex;
#endif
#endif
        const auto cameraRows=vertex(s,d,cache);
        const auto buffers=Clock::now();
        programMs_+=Ms(buffers-programs).count();
        const auto* page=cache.pages;
        const auto* row=page ? &page->rows.at(drawIndex) : nullptr;
        if(row && (!s.surfaceOnly || s.instances.size()>(8u<<20) || s.vb.size()>(8u<<20)))
            throw std::runtime_error("Invalid surface stream");
        if(instanced && row) {
            d.perInstance=page->vertices;d.instanceOffset=row->instances;
        } else if(instanced && !cache.placements.bind(drawIndex,d.perInstance,d.instanceOffset,d.rows)) {
            // A short immutable tail can restore missing static placements
            // with the current mesh, material, lighting and draw order.
            // Source calibration, saved groups and camera clearance use
            // the original prefix only. Failure keeps the ordinary stream.
            const auto* extra=!interval && !s.surfaceOnly && !s.splitVertices ? fringe_.instances.find(drawIndex) : nullptr;
            if(extra && extra->stride==s.instanceStride && extra->oldest &&
               !extra->bytes.empty() && extra->bytes.size()%s.instanceStride==0 &&
               extra->bytes.size()/s.instanceStride<=scenery::InstancePlan::maxPlacements) try {
                std::vector<uint8_t> rows;
                rows.reserve(s.instances.size()+extra->bytes.size());
                rows.insert(rows.end(),s.instances.begin(),s.instances.end());
                rows.insert(rows.end(),extra->bytes.begin(),extra->bytes.end());
                d.perInstance=buffer(D3D11_BIND_VERTEX_BUFFER,rows.size(),rows.data());
                d.extraInstances=unsigned(extra->bytes.size()/s.instanceStride);
                d.oldestInstance=extra->oldest;
            } catch(...) {}
            if(!d.perInstance) d.perInstance=buffer(D3D11_BIND_VERTEX_BUFFER,s.instances.size(),s.instances.data());
        }
#ifdef GW2VR_MOTION_AUDIT
        const auto afterInstance=Clock::now();
        instanceMs_+=Ms(afterInstance-buffers).count();
#endif
        if(s.reuseMesh) {
            if(!s.meshRange || !s.meshRange->ready.load(std::memory_order_acquire) || s.streamedVB ||
               s.meshRange->bytes!=s.vbBytes || s.meshRange->offset!=s.vbOffset ||
               uint64_t(s.vbOffset)+s.vbBytes>s.meshRange->pageBytes || !s.meshRange->vertex)
                throw std::runtime_error("Invalid resident range");
            d.vb=s.meshRange->vertex;
            d.vbOffset=s.vbOffset;d.streamedBytes=s.vbBytes;
            if(!cache.charged.count(d.vb.Get())) {
                Ptr<ID3D11Device> owner;
                d.vb->GetDevice(&owner);
                if(owner!=device_) throw std::runtime_error("Expired private device");
                payload_+=s.meshRange->pageBytes;
                if(measurePages_) prices_.note(d.vb.Get(),s.meshRange->pageBytes);
                cache.charged.insert(d.vb.Get());
            }
        } else if(s.streamedVB) {
            if(!cache.vb || cache.ticket!=s.streamedVB ||
               uint64_t(s.vbOffset)+s.vbBytes>cache.ticket->bytes)
                throw std::runtime_error("Invalid private vertex range");
            d.vb=cache.vb;
            d.vbOffset=s.vbOffset;
            d.streamedBytes=s.vbBytes;
        } else if(row) {
            d.vb=page->vertices;d.vbOffset=row->vertices;
        } else d.vb=buffer(D3D11_BIND_VERTEX_BUFFER,s.vb.size(),s.vb.data());
#ifdef GW2VR_MOTION_AUDIT
        const auto afterMesh=Clock::now();
        meshMs_+=Ms(afterMesh-afterInstance).count();
#endif
        if(row) {d.ib=page->indices;d.firstIndex=row->indices;}
#ifdef GW2VR_TEST_INDEX_PAGES
        else if(resident_ && resident_->bind(cache.indices,drawIndex,s,d.ib,d.firstIndex,d.indexPage,indexReport_)) {
            // Stationary objects can move to an individually priced shelf.
            // Preserve their original immutable identity and charge. Other
            // objects can bypass the per-draw index cache entirely.
            if(d.stationary && d.retainable)
                d.stillIndex=buffer(D3D11_BIND_INDEX_BUFFER,faces.size()*sizeof(UINT),faces.data(),s.borrowed);
            else payload_+=faces.size()*sizeof(UINT);
        }
#endif
        else d.ib=buffer(D3D11_BIND_INDEX_BUFFER,faces.size()*4,faces.data(),s.borrowed);
        const bool matrixRows=instanced && !s.splitVertices && !skeletal && s.overlay==OverlayBlend::None &&
                              (s.instanceStride==48 || s.instanceStride==64);
#ifdef GW2VR_MOTION_AUDIT
        const auto afterIndex=Clock::now();
        indexMs_+=Ms(afterIndex-afterMesh).count();
#endif
        if(instanced && (d.retainable || matrixRows)) {
            // A group can return after the buffer cache has expired. Its
            // signature may suppress stale copies, never authorize a draw.
            uint64_t key=fingerprint(reinterpret_cast<const uint8_t*>(faces.data()),faces.size()*4,s.stride);
            key=key*131+fingerprint(s.vs->code.data(),s.vs->code.size(),s.instanceStride);
            key=key*131+fingerprint(data.program->code.data(),data.program->code.size(),d.rasterIndex);
            key=key*131+(s.vertexRange()?s.vbBytes:s.vb.size());
            const auto shape=key;
            for(uint8_t v:s.instances) key=(key^v)*1099511628211ull;
            d.groupKey=matrixRows ? shape:key;
            if(matrixRows) d.membership=key ? key:1;
        }
        if(cache.packed && (row ? row->complete : cache.ranges[drawIndex].count[0]!=0)) {
            d.ranges=row?row->cb:cache.ranges[drawIndex];
            d.cb=cache.packed;
            for(unsigned i=0;i<4;++i) if(d.ranges.count[i+1]) d.constants[i]=cache.packed;
        } else {
            d.cb=buffer(D3D11_BIND_CONSTANT_BUFFER,s.cb.size(),s.cb.data());
            for(unsigned i=0;i<4;++i) if(data.program->constants&(1u<<i))
                d.constants[i]=buffer(D3D11_BIND_CONSTANT_BUFFER,data.constant(i).size(),data.constant(i).data());
        }
        const auto imageStart=Clock::now();
#ifdef GW2VR_MOTION_AUDIT
        groupMs_+=Ms(imageStart-afterIndex).count();
#endif
        adaptViewport(d,data,cache);
        // A late blend can still consume the SAME deferred lighting as
        // the solid receiver. Preserve the shader and original UV remap
        // but feed it the same neutral light as the rest of the material.
        if(data.surfaceLight && d.surface && !interval && d.screenInputs==Material::background) {
            d.surfaceLight=true;
            d.lightW=data.sourceW;
            d.lightH=data.sourceH;
        }
        bufferMs_+=Ms(imageStart-buffers).count();
        for(unsigned i=0;i<16;++i) {
            // Screen images are substituted at draw time. Their samplers
            // are independent bindings and can use the same slot number.
            if((data.program->textures&(1u<<i)) && !(d.screenInputs&(1u<<i))) {
                if(!data.textures[i]) throw std::runtime_error("Missing texture");
                if(bool(data.textures[i]->cubeMips)!=bool(data.program->cubes&(1u<<i)))
                    throw std::runtime_error("Texture dimension mismatch");
                d.textures[i]=image(data.textures[i],cache);
                if(i==14 && (data.viewLight14 || data.textures[i]->light)) {
                    d.lightW=data.textures[i]->w;
                    d.lightH=data.textures[i]->h;
                }
                if(i==13 && data.viewLight13) {
                    d.auxLightW=data.textures[i]->w;
                    d.auxLightH=data.textures[i]->h;
                }
            }
            if(data.program->samplers&(1u<<i))
                d.samplers[i]=sampler(data.samplers[i]);
        }
        if(d.surfaceLight) d.screenInputs=0;
        imageMs_+=Ms(Clock::now()-imageStart).count();
        if(instanced) {instances_+=s.instanceCount;++instanceCalls_;}
        if(d.ranges.count[0]) ++packedDraws_;
        if(d.ranges.count[0] && !d.surface && !d.refractive && !skeletal && !interval &&
           d.overlay==OverlayBlend::None && !d.sourceDepthBias)
            d.projected=projections_.add(cameraRows,s.cb,d.source,d.ranges.first[0]);
        if(d.projected.count && s.authored && normalRows_.size()<NormalMatch::limit)
            prepareDirections(s,d,cameraRows,cache);
        if(draws_.empty()) displayEncoded_=s.displayEncoded;
        else d.changes=compareBindings(draws_.back(),d);
        // The clip projection can be identical while the game camera
        // moved between draws. Never reuse that earlier eye transform.
        if(interval) {
            d.changes.transform=true;
            intervalInputs_[interval-1]|=d.screenInputs;
        }
        else if(d.refractive) {
            refractiveInputs_|=d.screenInputs;
            if(d.screenInputs&Material::reflection) {
                reflectors_.indices+=uint64_t(d.count)*d.instanceCount;
                ++reflectors_.draws;
                reflectors_.unknown|=!d.fixedCoverage;
            } else reflectors_.sharedInputs=true;
        }
        else {
            screenInputs_|=d.screenInputs;
            if((d.screenInputs&Material::background) && !d.backgroundVersion) initialBackground_=true;
        }
        if(canOffset_ && s.particle.group && d.surface && !d.surfaceLight && !interval && !instanced && !d.refractive) {
            d.particle=s.particle;
            particles_.include(s,d.viewport?&d.viewport->scale:nullptr);
        }
        if(d.vertexMap.lease) {
            fieldPayload_+=d.vertexMap.lease->size;
            payload_+=d.vertexMap.lease->size;
        }
        draws_.push_back(std::move(d));
        s.witness.add(ledger::Prepared);
        if(s.overlay!=OverlayBlend::None) ++overlayDraws_;
    }
public:
#ifdef GW2VR_MOTION_AUDIT
    // Only immutable inputs and the device. No views, stream tickets,
    // keyed mutexes, mesh-cache publications or immediate-context calls.
    struct PreparedPages {
        PackedInputs opaque;
        PlacementPage placements;
        SurfacePages late;
        std::vector<uint8_t> scratch;
        ID3D11Device* owner{};
        const std::vector<Snapshot>* draws{};
        const SurfaceMesh* geometry{};
        double ms{};
        void prepare(ID3D11Device* device,const std::vector<Snapshot>& batch,const SurfaceMesh& mesh,
                     const scenery::InstancePlan& extra,const std::vector<Snapshot>* surfaces) {
            const auto start=Clock::now();
            auto* reuse=switches::reuseConstants.on()?&scratch:nullptr;
            makeConstants(device,batch,mesh,reuse,opaque);
            const auto placed=Clock::now();
            if(switches::placementPages.on())placements.build(device,batch,mesh,extra);
            const auto surface=Clock::now();
            if(surfaces && !late.build(device,*surfaces,true,true,reuse))late={};
            const auto end=Clock::now();
            auto& costs=audit::updateCost;
            costs.elapsed(costs.pack,start,placed);
            costs.elapsed(costs.placements,placed,surface);
            costs.elapsed(costs.surface,surface,end);
            ms=std::chrono::duration<double,std::milli>(end-start).count();
            owner=device;draws=&batch;geometry=&mesh;
        }
    };
    bool canPrepareAhead(ID3D11Device* device) const noexcept {
        return device && device==device_.Get() && canOffset_ &&
               !(device->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED);
    }
    std::vector<uint8_t> takeScratch() noexcept {return std::move(constantScratch_);}
#endif
    struct LightViews {
        std::shared_ptr<const TransientImage> source;
        LightLease view;
        LightLease mirror;
        std::shared_ptr<const TransientImage> atlas;
        LightLease atlasView;
        std::shared_ptr<const TransientImage> comparison;
        LightLease comparisonView;
        LightLease normals;
        LightLease sunShadow,patterns;
        BlockViews blocks;
        Buffer vb;
        std::shared_ptr<StreamTicket> ticket;
    };
    // Run once on the XR thread, before starting the resource builder and
    // acknowledging the packet. A subsequent capture may overwrite the
    // export, but both eyes and every appended view retain a private copy.
    static LightViews acquireLights(ID3D11Device* device,ID3D11DeviceContext* ctx,
                                    const std::vector<Snapshot>& batch,LightReader* imports=nullptr,
                                    BlockReader* blocks=nullptr,StreamReader* streams=nullptr,
                                    const std::vector<Snapshot>* surfaces=nullptr,LightReader* reflections=nullptr,
                                    LightReader* maps=nullptr,LightReader* normals=nullptr,LightReader* shadows=nullptr,
                                    LightReader* sun=nullptr,LightReader* patterns=nullptr) {
        LightViews result;
        for(const auto& draw:batch) if(auto& m=draw.material; m && m->refractive && m->mirror) {
            LightReader temporary;
            auto& reader=reflections?*reflections:temporary;
            if(reader.open(device,m->mirror,m->sourceW,m->sourceH) && reader.copy(ctx))
                result.mirror=reader.view();
            break;
        }
        for(const auto& draw:batch) if(draw.streamedVB) { result.ticket=draw.streamedVB;break; }
        if(surfaces && !result.ticket)
            for(const auto& draw:*surfaces) if(draw.streamedVB) {result.ticket=draw.streamedVB;break;}
        if(result.ticket) {
            StreamReader temporary;
            result.vb=(streams?*streams:temporary).copy(device,ctx,result.ticket);
            if(result.vb) for(const auto& draw:batch)
                if(draw.meshRange && !draw.reuseMesh)
                    draw.meshRange->publish(draw,result.vb.Get(),result.ticket);
        }
        std::vector<std::shared_ptr<TransientImage>> images;
        std::unordered_set<const TransientImage*> seen;
        auto collect=[&](const std::vector<Snapshot>& packet) {
            for(const auto& draw:packet) if(draw.vertexSample && draw.vertexSample->field) {
                const auto& t=draw.vertexSample->field;
                if(t->blocks && seen.emplace(t.get()).second) images.push_back(t);
            }
            for(const auto& draw:packet) if(draw.authored && draw.authored->extra)
                for(const auto& t:draw.authored->extra->maps)
                    if(t && t->blocks && seen.emplace(t.get()).second) images.push_back(t);
            for(const auto& draw:packet) if(draw.material) for(const auto& t:draw.material->textures) {
                if(t && t->blocks && seen.emplace(t.get()).second) images.push_back(t);
                if(!t || !t->light) continue;
                if(t->format==DXGI_FORMAT_B8G8R8A8_UNORM) result.source=t;
                if(t->format==DXGI_FORMAT_R32G32_FLOAT) result.atlas=t;
                if(t->format==DXGI_FORMAT_R24_UNORM_X8_TYPELESS) result.comparison=t;
            }
        };
        collect(batch);
        if(surfaces) collect(*surfaces);
        if(!images.empty()) {
            BlockReader temporary;
            result.blocks=(blocks?*blocks:temporary).read(device,ctx,images);
        }
        if(auto image=result.atlas;image && image->pitch==image->w*8 && image->pixels.empty() && !image->level) {
            LightReader temporary;
            auto& reader=maps?*maps:temporary;
            if(reader.open(device,image->light,image->w,image->h,DXGI_FORMAT_R32G32_FLOAT) && reader.copy(ctx))
                result.atlasView=reader.view();
        }
        if(auto image=result.comparison;image && image->pitch==image->w*4 &&
           image->w==image->h && image->pixels.empty() && !image->level) {
            LightReader temporary;
            auto& reader=shadows?*shadows:temporary;
            if(reader.open(device,image->light,image->w,image->h,DXGI_FORMAT_R32_FLOAT) && reader.copy(ctx))
                result.comparisonView=reader.view();
        }
        if(auto image=result.source;image && image->pitch==image->w*4 && image->pixels.empty() && !image->level) {
            LightReader temporary;
            auto& reader=imports?*imports:temporary;
            if(reader.open(device,image->light,image->w,image->h) && reader.copy(ctx))
                result.view=reader.view();
            if(result.view && image->normals && image->normals->image) try {
                LightReader backup;
                auto& read=normals?*normals:backup;
                if(read.open(device,image->normals->image,image->w,image->h) && read.copy(ctx))
                    result.normals=read.view();
                const auto& ticket=*image->normals;
                LightReader spare;
                auto& map=sun?*sun:spare;
                if(ticket.shadow && map.open(device,ticket.shadow,ticket.shadowWidth,ticket.shadowHeight,DXGI_FORMAT_R16_UNORM) &&
                   map.copy(ctx)) result.sunShadow=map.view();
                LightReader patternBackup;
                auto& sheet=patterns?*patterns:patternBackup;
                if(ticket.patterns && sheet.open(device,ticket.patterns,LightPatterns::width,ticket.patternHeight,DXGI_FORMAT_R8G8B8A8_UNORM) &&
                   sheet.copy(ctx)) result.patterns=sheet.view();
            } catch(...) {} // Optional light evidence must never invalidate the surface.
        }
        return result;
    }
    void init(ID3D11Device* device,const std::vector<Snapshot>& batch,const SurfaceMesh& mesh,
              LightViews lights={},bool allowPacking=true,const std::vector<Snapshot>* surfaces=nullptr,
              ClipSource projection={},const std::vector<BetweenFrame>* gaps=nullptr,SurfacePages* positions=nullptr,
              scenery::Fringe fringe={},std::shared_ptr<MaterialLinkCache> sessionLinks={},
              std::shared_ptr<AnimationFeed> animation={}
#ifdef GW2VR_MOTION_AUDIT
              ,PreparedPages* prepared=nullptr
#endif
              ) {
        if(positions) *positions={};
        if(device_.Get()!=device || !raster_.back()) {
            const bool still=keepStill;
            const auto bounds=stillLimits;
            *this=NativeStereo{};
            keepStill=still;stillLimits=bounds;
            if(!device) throw std::runtime_error("Missing private device");
            device_=device;
            Ptr<ID3D11Device1> newer;
            D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
            canOffset_=SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&newer))) &&
                SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof(options))) &&
                options.ConstantBufferOffsetting;
            transform_=buffer(D3D11_BIND_CONSTANT_BUFFER,sizeof(MaterialTransform),nullptr);
            D3D11_DEPTH_STENCIL_DESC depth{};
            depth.DepthEnable=TRUE; depth.DepthFunc=D3D11_COMPARISON_GREATER;
            depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
            check(device->CreateDepthStencilState(&depth,&depthState_));
            initOverlays(depth);
            D3D11_RASTERIZER_DESC r{};
            r.FillMode=D3D11_FILL_SOLID; r.CullMode=D3D11_CULL_NONE; r.DepthClipEnable=TRUE;
            for(unsigned i=0;i<raster_.size();++i) {
                r.CullMode=D3D11_CULL_MODE(1u+i/2);
                r.FrontCounterClockwise=(i&1)!=0;
                check(device->CreateRasterizerState(&r,&raster_[i]));
            }
        }
        draws_.clear();
        projections_.reset(canOffset_ && allowPacking);
        normalRows_.reset(canOffset_ && allowPacking);
        ordinaryNormals_=0;
        saved_={};
        rolling_={};
        still_={};
        fringe_=std::move(fringe);
        instanceTime_=0;
        animation_.scene(canOffset_?std::move(animation):nullptr);
        particles_.reset();
        hasPoseLabels_=measuredPoses_=false;
        poses_.reset();
        referenceLens_={};
        overlayDraws_=0;
        surfaceMask_.clear();surfaceReady_=intervalReady_=false;screenInputs_=refractiveInputs_=0;
        reflectors_={};
        initialBackground_=false;
        intervalCount_=visibleIntervals_=visibleInputs_=0;
        intervalInputs_={};firstPair_=0;
        mirror_=std::move(lights.mirror);
        lighting_={};normals_.reset();sunShadow_.reset();patterns_.reset();lamps_.reset();field_={};
#ifdef GW2VR_EYE_AUDIT
        surfaceErrors_.clear();
#endif
        blockRefs_.clear();
        // Appending the first late surface should not move every prepared
        // opaque draw, with all of its smart pointers, into a larger vector.
        size_t capacity=mesh.parts.size();
        if(surfaces && surfaces->size()<=SurfaceLimits::draws && projection.valid() && capacity) {
            capacity+=surfaces->size();
            if(gaps && gaps->size()<=intervals_.size()) {
                size_t remaining=BetweenFrame::maxDraws;
                for(const auto& g:*gaps) if(g.draws.size()<=remaining) {
                    capacity+=g.draws.size();
                    remaining-=g.draws.size();
                }
            }
        }
        draws_.reserve(capacity);
        fieldPayload_=payload_=0;
        prices_.begin(switches::compactHistory.on());
        measurePages_=switches::sharePages.on();
        failed_=mipViews_=instances_=instanceCalls_=hits_=0;
        bufferHits_=bufferCreates_=programHits_=layoutHits_=0;
        bufferMs_=programMs_=imageMs_=0;
#ifdef GW2VR_MOTION_AUDIT
        instanceMs_=meshMs_=indexMs_=groupMs_=0;
        if(prepared && (!allowPacking || !canOffset_ || prepared->owner!=device ||
           prepared->draws!=&batch || prepared->geometry!=&mesh))prepared=nullptr;
        if(prepared) {
            constantScratch_=std::move(prepared->scratch);
            bufferMs_+=prepared->ms;
        }
#endif
        bufferBytesReused_=0;
        ++serial_;
        // An index array is immutable geometry, not evidence of a live
        // object. Only an exact match on a returning draw can use it.
        // Keep previous-frame entries first. At most half of the existing
        // pool can be occupied by old indices. No extra global allowance.
        const bool revisit=switches::keepIndices.on();
        if(!switches::reuseConstants.on()) std::vector<uint8_t>{}.swap(constantScratch_);
        size_t cold=0,coldBytes=0;
        for(auto it=buffers_.begin();it!=buffers_.end();) {
            const auto age=serial_-it->second.frame;
            if(age<=1) {++it;continue;}
            if(revisit && it->second.flags==D3D11_BIND_INDEX_BUFFER && age<=96 && cold<2048 &&
               coldBytes+it->second.bytes.size()<=(32ull<<20)) {
                ++cold;
                coldBytes+=it->second.bytes.size();
                ++it;
                continue;
            }
            bufferCacheBytes_-=it->second.bytes.size();
            it=buffers_.erase(it);
        }
        for(auto it=vertices_.begin();it!=vertices_.end();) {
            if(serial_-it->second.frame<=program_cache::maxAge) ++it;
            else it=vertices_.erase(it);
        }
        for(auto it=pixels_.begin();it!=pixels_.end();) {
            if(serial_-it->second.frame<=program_cache::maxAge) ++it;
            else it=pixels_.erase(it);
        }
        for(auto it=recent_.begin();it!=recent_.end();) {
            if(serial_-it->second.frame<=1) {++it;continue;}
            cacheBytes_-=it->second.source->pixels.size();
            it=recent_.erase(it);
        }
        if(sessionLinks) {
            links_=std::move(sessionLinks);
            const auto begin=Clock::now();
            prepareLinks(batch,mesh,surfaces,gaps);
            programMs_+=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
        } else if(!links_) links_=std::make_shared<MaterialLinkCache>();
        images_=0;
        BatchCache cache;
#ifdef GW2VR_TEST_INDEX_PAGES
        indexReport_={};
        const bool resident=allowPacking && switches::residentIndices.on();
        if(resident || resident_) {
            const auto start=Clock::now();
            if(!resident_) try {resident_=std::make_unique<ResidentIndices>();} catch(const std::bad_alloc&) {}
            if(resident_) resident_->prepare(device,batch,mesh,resident,(64ull<<20)-bufferCacheBytes_,
                                              4096-buffers_.size(),cache.indices,indexReport_);
            bufferCreates_+=indexReport_.uploads;
            bufferMs_+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        }
#endif
        if(lights.ticket && lights.vb) {
            Ptr<ID3D11Device> owner;
            lights.vb->GetDevice(&owner);
            D3D11_BUFFER_DESC d{};
            lights.vb->GetDesc(&d);
            if(owner.Get()==device && lights.ticket->bytes<=d.ByteWidth && (d.BindFlags&D3D11_BIND_VERTEX_BUFFER)) {
                cache.vb=std::move(lights.vb);
                cache.ticket=std::move(lights.ticket);
                payload_+=cache.ticket->bytes;
                if(measurePages_) prices_.note(cache.vb.Get(),cache.ticket->bytes);
            }
        }
        blockImports_=0;
        blockBytes_=lights.blocks.bytes;
        blockReuses_=lights.blocks.reuses;
        blockFailures_=lights.blocks.failures;
        blockMs_=lights.blocks.ms;
        cache.blocks.reserve(lights.blocks.tiles.size());
        for(auto& r:lights.blocks.tiles) if(r.texture) {
            Ptr<ID3D11Device> owner;
            r.texture->surface->GetDevice(&owner);
            if(owner.Get()==device && r.image && r.image->blocks) {
                cache.blocks.emplace(r.image.get(),r.texture);
                ++blockImports_;
            } else ++blockFailures_;
        }
        packedDraws_=packedBytes_=packedRanges_=0;
        if(allowPacking && canOffset_) {
            const auto start=Clock::now();
            try {
#ifdef GW2VR_MOTION_AUDIT
                if(prepared && prepared->opaque.packed)useConstants(prepared->opaque,cache);
                else
#endif
                packConstants(batch,mesh,cache);
            }
            catch(const std::bad_alloc&) {} // retain ordinary per-draw creation
#ifdef GW2VR_MOTION_AUDIT
            vr::audit::updateCost.elapsed(vr::audit::updateCost.pack,start,Clock::now());
#endif
            bufferMs_+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        }
        placementRows_=placementBytes_=0;
        if(allowPacking && switches::placementPages.on()) {
            const auto start=Clock::now();
            try {
#ifdef GW2VR_MOTION_AUDIT
                if(prepared && prepared->placements.rows())cache.placements=std::move(prepared->placements);
#endif
                if(cache.placements.rows() || cache.placements.build(device,batch,mesh,fringe_.instances)) {
                    ++bufferCreates_;
                    placementRows_=cache.placements.rows();
                    placementBytes_=cache.placements.bytes();
                    // The history key keeps one CPU copy for exact equality.
                    payload_+=2*placementBytes_;
                }
            } catch(const std::bad_alloc&) {} // fall back to the existing buffers
#ifdef GW2VR_MOTION_AUDIT
            vr::audit::updateCost.elapsed(vr::audit::updateCost.placements,start,Clock::now());
#endif
            bufferMs_+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        }
        lightImports_=lightFailures_=0;
        lightBytes_=0;
        if(lights.comparison) {
            Ptr<ID3D11Device> owner;
            if(lights.comparisonView && lights.comparisonView->srv)lights.comparisonView->srv->GetDevice(&owner);
            if(owner.Get()==device && lights.comparison->light &&
               lights.comparison->format==DXGI_FORMAT_R24_UNORM_X8_TYPELESS) {
                lighting_.comparison=std::move(lights.comparisonView);
                cache.views.emplace(lights.comparison.get(),lighting_.comparison->srv);
                payload_+=size_t(lights.comparison->pitch)*lights.comparison->h;
                prices_.note(lighting_.comparison->srv.Get(),size_t(lights.comparison->pitch)*lights.comparison->h);
            } else ++lightFailures_;
        }
        if(lights.atlas) {
            Ptr<ID3D11Device> owner;
            if(lights.atlasView && lights.atlasView->srv) lights.atlasView->srv->GetDevice(&owner);
            if(owner.Get()==device && lights.atlas->light && lights.atlas->format==DXGI_FORMAT_R32G32_FLOAT) {
                lighting_.atlas=std::move(lights.atlasView);
                cache.views.emplace(lights.atlas.get(),lighting_.atlas->srv);
                payload_+=size_t(lights.atlas->pitch)*lights.atlas->h;
                prices_.note(lighting_.atlas->srv.Get(),size_t(lights.atlas->pitch)*lights.atlas->h);
            } else ++lightFailures_;
        }
        if(lights.source) {
            Ptr<ID3D11Device> owner;
            if(lights.view && lights.view->srv) lights.view->srv->GetDevice(&owner);
            if(owner.Get()==device && lights.source->light) {
                lighting_.source=std::move(lights.view);
                cache.views.emplace(lights.source.get(),lighting_.source->srv);
                if(lights.normals && lights.normals->srv && lights.source->normals) {
                    lights.normals->srv->GetDevice(owner.ReleaseAndGetAddressOf());
                    if(owner.Get()==device) {
                        normals_=std::move(lights.normals);
                        sunShadow_=std::move(lights.sunShadow);
                        patterns_=std::move(lights.patterns);
                        lamps_=lights.source->normals;
                        field_=lights.source->normals->field;
                    }
                }
                lightImports_=1;
                lightBytes_=size_t(lights.source->pitch)*lights.source->h;
                payload_+=lightBytes_;
                prices_.note(lighting_.source->srv.Get(),lightBytes_);
            } else lightFailures_=1;
        }
        for(auto& part:mesh.parts) if(part.draw<batch.size() && batch[part.draw].material) {
            try { prepare(batch[part.draw],part.source,cache,part.draw); }
            catch([[maybe_unused]] const std::runtime_error& error) {
#ifdef GW2VR_EYE_AUDIT
                if(batch[part.draw].material->refractive && serial_%30==1) {
                    FILE* fp=nullptr;
                    if(!fopen_s(&fp,GW2VR_AUDIT_DIR "refraction.log","a") && fp) {
                        std::fprintf(fp,"rejected %s\n",error.what());std::fclose(fp);
                    }
                }
#endif
                ++failed_;
            }
        }
        cache.placements={}; // surface and interval ordinals are unrelated
        // The stencil has 255 distinct nonzero labels. Give the player
        // first choice, then other articulated models, then moving props.
        // Unlabelled draws retain normal repair. Never reuse a label for
        // a different draw, even when the animation buffers are shared.
        unsigned label=0;
        for(auto& d:draws_) {
            if(!d.rider || d.overlay!=OverlayBlend::None || d.surface || d.refractive) continue;
            d.poseTag=uint8_t(++label);
            if(d.paired) poses_.reserve(d.poseTag,d.count);
            if(label==255) break;
        }
        for(unsigned pass=0;pass<3 && label<255;++pass) for(auto& d:draws_) {
            if(!d.animationSlot || d.poseTag || !animation_.selected(d.animationSlot)) continue;
            if(!pass && !animation_.priority(d.animationSlot)) continue;
            if(pass==1 && !d.skinned && !d.animatedVertices) continue;
            d.poseTag=uint8_t(++label);
#ifdef GW2VR_FRAME_AUDIT
            static const bool nearOnly=GetFileAttributesA(GW2VR_AUDIT_DIR "near-light")!=INVALID_FILE_ATTRIBUTES;
            if(!nearOnly || !pass)
#endif
            if(d.paired && !d.perInstance) poses_.reserve(d.poseTag,d.count);
            if(label==255) break;
        }
        hasPoseLabels_=label!=0;
        if(hasPoseLabels_) poses_.prepare(device);
        projections_.reserve(device);
        normalRows_.reserve(device);
        auto finishImages=[&] {
#ifdef GW2VR_MOTION_AUDIT
            auto& costs=vr::audit::updateCost;
            ++costs.builds;
            costs.uniformBytes+=packedBytes_;
            costs.ranges+=packedRanges_;
            costs.ms(costs.instances,instanceMs_);
            costs.ms(costs.geometry,meshMs_);
            costs.ms(costs.indices,indexMs_);
            costs.ms(costs.group,groupMs_);
#endif
            images_=cache.views.size();
            if(prices_.seal(payload_-std::min(payload_,fieldPayload_)))
                for(const auto& d:draws_) {
                    if(measurePages_ && d.streamedBytes) prices_.own(d.vb.Get());
                    for(const auto& t:d.textures) if(t) prices_.own(t.Get());
                }
        };
        if(!surfaces || surfaces->size()>SurfaceLimits::draws || !projection.valid() || draws_.empty()) {
            finishImages();
            return;
        }
        // The original VS runs unchanged. The material link remaps clip
        // coordinates before clipping, retaining the complete PS signature.
        // Only successful preparations may claim the source contribution.
        surfaceMask_.resize(surfaces->size());
#ifdef GW2VR_EYE_AUDIT
        surfaceErrors_.resize(surfaces->size());
#endif
        SurfaceMesh ordered;
        for(unsigned i=0;i<surfaces->size();++i) {
            const auto& s=(*surfaces)[i];
            if(s.surfaceOnly && s.overlay!=OverlayBlend::None && s.material && s.displayEncoded==displayEncoded_)
                ordered.parts.push_back({i,projection});
        }
        cache.packed.Reset();cache.ranges.clear();
        SurfacePages local;
        auto& page=positions?*positions:local;
        if(allowPacking) {
            const auto start=Clock::now();
            try {
#ifdef GW2VR_MOTION_AUDIT
                if(prepared && prepared->late.matches(device,*surfaces))page=std::move(prepared->late);
#endif
                if(page.matches(device,*surfaces) || page.build(device,*surfaces,canOffset_,true,scratch())) {
                    cache.pages=&page;
                    cache.packed=page.constants;
                    bufferCreates_+=1+unsigned(page.vertices.Get()!=nullptr)+unsigned(page.constants.Get()!=nullptr);
                    payload_+=page.geometryBytes+page.constantBytes;
                    packedBytes_+=page.constantBytes;
                    packedRanges_+=page.constantCount;
                } else if(canOffset_) packConstants(*surfaces,ordered,cache);
            } catch(const std::bad_alloc&) {page={};}
#ifdef GW2VR_MOTION_AUDIT
            vr::audit::updateCost.elapsed(vr::audit::updateCost.surface,start,Clock::now());
#endif
            bufferMs_+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        }
        for(const auto& part:ordered.parts) {
            try {
                prepare((*surfaces)[part.draw],part.source,cache,part.draw);
                surfaceMask_[part.draw]=1;
            } catch([[maybe_unused]] const std::runtime_error& error) {
#ifdef GW2VR_EYE_AUDIT
                surfaceErrors_[part.draw]=error.what();
#endif
                // Source observations still apply.
            }
        }
        // These calls have no corresponding pixel in this frame's flat
        // image. Never feed them into receiver separation, source parity,
        // lighting measurements or a retained scenery layer.
        if(gaps && gaps->size()<=intervals_.size()) {
            cache.packed.Reset();cache.ranges.clear();cache.pages=nullptr;
            unsigned count=0;
            for(const auto& g:*gaps) {
                if(g.draws.empty() || g.draws.size()>BetweenFrame::maxDraws-count || !g.captured ||
                   !rigidPose(g.toCurrent)) continue;
                count+=unsigned(g.draws.size());
                intervals_[intervalCount_++]={g.toCurrent,g.captured};
                for(const auto& s:g.draws) {
                    if(!s.surfaceOnly || s.overlay==OverlayBlend::None || !s.material ||
                       s.displayEncoded!=displayEncoded_ || s.material->refractive || s.streamedVB) continue;
                    try {prepare(s,projection,cache,0,uint8_t(intervalCount_));}
                    catch(const std::runtime_error&) {++failed_;}
                }
            }
        }
        finishImages();
    }
    // Take one time sample for the pair so an effect never expires
    // between the left and right draw calls.
    const scenery::TravelEvidence& poseTravel() const noexcept {return animation_.travel();}
    PoseBlend::Report poseMotion() const noexcept {return animation_.motion();}
    const scenery::ShownEvidence& poseShown() const noexcept {return animation_.shown();}
#ifdef GW2VR_MOTION_AUDIT
    audit::ActorDelta actorDelta(const PoseBlend::ActorSlots& submitted,double period,const PoseBlend::ActorSlots& drawn,
                                 const PoseBlend::ActorSlots& held) const noexcept {
        return animation_.actorDelta(submitted,period,drawn,held);
    }
#endif
    void animate(ID3D11DeviceContext* ctx,const good_render::Camera& base,const WalkAvatar& player,
                 uint64_t start,uint64_t now,double clock=0,const WalkAvatar* seat=nullptr,bool smooth=true) noexcept {
        animation_.select(ctx,base,player,start,now);
        animation_.glide(ctx,base,now?clock:0,seat,smooth);
        particles_.select(base,player,start,now);
    }
    void inheritAnimation(const NativeStereo& old) noexcept {animation_.inherit(old.animation_);}
    // Survey programs drawn for the first time: all so far, and the most in one packet.
    unsigned surveyFirstUses() const noexcept {return bounds_?bounds_->firstUses():0;}
    unsigned surveyMostFirstUses() const noexcept {return bounds_?bounds_->mostFirstUses():0;}
    // Only the private XR thread calls this, once before both eyes. First
    // accept outstanding results, then sample at most one retained angle.
    // Extra VS work only pays for large, reused side/rear packets. The
    // angle and budget select measurements, never visibility. A packet
    // outside this policy still gets the exact per-eye triangle checks.
    void measureHistory(ID3D11DeviceContext* ctx) noexcept {
        if(!ctx || !surveyHistory_ || (!rolling_.views && !saved_.used)) return;
        if(!still_.empty()) try {still_.compact(device_.Get(),ctx);} catch(...) {} // the pages stay whole
        if(bounds_ && !bounds_->accept(ctx)) return;
        auto ready=[&] {
            if(bounds_) return true;
            auto query=std::make_unique<scenery::HistoryBounds>();
            if(!query->create(device_.Get())) return surveyHistory_=false;
            bounds_=std::move(query);
            return true;
        };
        auto measure=[&](Angle& frame) {
            if(frame.tooSmallForSurvey) return false;
            if(frame.reuses<2) {++frame.reuses;return false;}
            if(frame.survey && frame.survey->depleted) return false;
            const uint64_t minimum=surveyMinimum();
            if(minimum==minimumSurveyIndices) {
                if(frame.transform.rotation[8]>.42f) return false;
                if(!frame.survey) {
                    uint64_t indices=0;
                    for(const auto& draw:frame.draws) {
                        if(scenery::HistoryBounds::eligible(draw,minimum))
                            indices+=uint64_t(draw.count)*draw.instanceCount;
                        if(indices>=minimumPacketIndices) break;
                    }
                    // All source buffers and instance counts are immutable.
                    if(indices<minimumPacketIndices) {frame.tooSmallForSurvey=true;return false;}
                }
            }
            if(!frame.survey) frame.survey=std::make_shared<scenery::HistorySurvey>(frame.draws.size());
            if(!ready()) return true;
            Ptr<ID3D11DeviceContext1> ranged;
            if(frame.packed) ctx->QueryInterface(IID_PPV_ARGS(&ranged));
            return bounds_->submit(ctx,ranged.Get(),frame,minimum);
        };
        try {
            if(still_.waiting()) {
                if(!ready()) return;
                auto probe=still_.probe();
                Ptr<ID3D11DeviceContext1> ranged;
                if(probe.packed) ctx->QueryInterface(IID_PPV_ARGS(&ranged));
                // Kept scenery without a measured size is let go after
                // 1.6 s (StillScenery.h): its survey cannot wait a pair per
                // new program. Experimental option, off unless chosen.
                if(bounds_->submit(ctx,ranged.Get(),probe,3,scenery::HistoryBounds::wholePacket)) return;
            }
            for(size_t i=0;i<rolling_.used;++i)
                if(rolling_.frames[i].visible && measure(rolling_.frames[i])) return;
            for(size_t i=0;i<saved_.used;++i) if(measure(saved_.angles[i])) return;
        } catch(...) {surveyHistory_=false;}
    }
    void beginPair(uint64_t now) noexcept {
        visibleIntervals_=visibleInputs_=0;
        instanceTime_=!now || now<instanceTime_ ? UINT64_MAX:now;
        try {still_.beginPair(now);} catch(...) {still_={};}
        // A capture stall must not prolong object retention. Once an
        // observed prop has expired, a clock reset cannot bring it back.
        if(rolling_.located || rolling_.stationary) for(size_t i=0;i<rolling_.used;++i) {
            auto& frame=rolling_.frames[i];
            if(now && !frame.seeded && (now<frame.time || now-frame.time>scenery::MotionPermits::duration))
                frame.visible=false;
            frame.locatedExpired|=now<frame.time || now-frame.time>scenery::Fringe::maxAge;
            if(frame.edgeOnly && frame.locatedExpired) frame.visible=false;
        }
        if(!now || !intervalCount_) return;
        if(!firstPair_) firstPair_=now;
        for(unsigned i=0;i<intervalCount_;++i)
            if(intervals_[i].visible(firstPair_,now)) {
                visibleIntervals_|=1u<<i;
                visibleInputs_|=intervalInputs_[i];
            }
    }
    const std::vector<uint8_t>& surfaceMask() const {return surfaceMask_;}
#ifdef GW2VR_EYE_AUDIT
    const std::vector<std::string>& surfaceErrors() const {return surfaceErrors_;}
#endif
    void enableSurfaces(bool valid,bool intervalOnly=false) {
        surfaceReady_=valid;intervalReady_=valid || intervalOnly;
    }
#ifdef GW2VR_TEST_SCENE_JOB
    bool referenceSurfaces() const noexcept {return surfaceReady_;}
    // A source reference uses surfaceLight, which cannot be an interval.
    // Predict only the permission to replay that class. Do not mark
    // other effects ready or publish the prediction to either eye.
    ID3D11ShaderResourceView* drawPending(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,
                   UINT w,UINT h,const Eye& eye,NeutralLight* stable,ID3D11ShaderResourceView** directions,
                   bool expected) {
        struct Restore {bool& value;bool original;~Restore(){value=original;}} restore{surfaceReady_,surfaceReady_};
        surfaceReady_=expected;
        return drawReference(ctx,rt,w,h,eye,stable,directions);
    }
#endif
    bool encodedOutput() const noexcept {return displayEncoded_;}
    unsigned screenInputs() const {
        return (surfaceReady_?screenInputs_:0) | (intervalReady_?visibleInputs_:0);
    }
    unsigned refractiveInputs() const {return refractiveInputs_;}
    ID3D11ShaderResourceView* mirror() const {return mirror_?mirror_->srv.Get():nullptr;}
    // A read-only view can belong to a measurement or another pass. Only
    // explicitly supplied pass-local storage may be populated during this draw.
    struct SceneInput {
        ID3D11ShaderResourceView* view{};
        bool writable{};
        SceneInput(ID3D11ShaderResourceView* image=nullptr) noexcept : view(image) {}
        static SceneInput localScratch(ID3D11ShaderResourceView* image) noexcept {
            SceneInput result(image);
            result.writable=true;
            return result;
        }
    };
    struct Refraction {
        ID3D11ShaderResourceView* background;
        ID3D11ShaderResourceView* depth;
        ID3D11ShaderResourceView* reflection;
        bool visibilityOnly{};
    };
    // Move lookup tables, never the currently displayed draw list. Each
    // call owns its resources until that eye pair has finished rendering.
    // The builder already has a separate transform buffer and depth target.
    void handOffCache(NativeStereo& spare) {
        if(&spare==this || !device_) return;
        if(spare.device_.Get()!=device_.Get() || !spare.raster_.back())
            spare.init(device_.Get(),{},{});
        spare.buffers_=std::move(buffers_);
#ifdef GW2VR_TEST_INDEX_PAGES
        spare.resident_=std::move(resident_);
#endif
        spare.constantScratch_=std::move(constantScratch_);
        spare.vertices_=std::move(vertices_);
        spare.links_=std::move(links_);
        spare.pixels_=std::move(pixels_);
        spare.samplers_=std::move(samplers_);
        spare.recent_=std::move(recent_);
        spare.serial_=serial_;
        spare.bufferCacheBytes_=bufferCacheBytes_;
        spare.cacheBytes_=cacheBytes_;
        bufferCacheBytes_=cacheBytes_=0;
    }
    // Merge independently calibrated, static views into one eye-depth pass.
    // Each VS emits the clip coordinates of its own original camera.
    static constexpr size_t manualDrawLimit=4800,rollingDrawLimit=3840;
    static constexpr bool fitsMerge(size_t used,size_t incoming,bool allowFourAngles=false) noexcept {
        const size_t budget=(allowFourAngles?896ull:256ull)*1024*1024;
        return used<=budget && incoming<=budget-used;
    }
    bool append(NativeStereo&& other,const CameraDelta& toAnchor,bool allowFourAngles=false,
                uint64_t acquiredMs=0) {
        if(this==&other || rolling_.used || other.rolling_.used || !still_.empty() || !other.still_.empty() ||
           displayEncoded_!=other.displayEncoded_ || device_.Get()!=other.device_.Get() ||
           draws_.empty() || other.draws_.empty() || other.saved_.used || saved_.used>=saved_.angles.size() ||
           !fitsMerge(payload_+saved_.payload,other.payload_,allowFourAngles) ||
           count()+other.count()>manualDrawLimit || !rigidPose(toAnchor)) return false;
        auto& entry=saved_.angles[saved_.used++];
        entry.transform=toAnchor;
        entry.bytes=other.payload_;
        entry.packed=other.packedDraws_!=0;
        entry.acquiredMs=acquiredMs;
        entry.draws=std::move(other.draws_);
        // A saved angle has no current permit. It may contain a former
        // primary, including a character that has since moved away.
        for(auto& call:entry.draws) if(call.token!=scenery::unlocated) call.hidden=true;
        entry.blocks=std::move(other.blockRefs_);
        entry.lighting=std::move(other.lighting_);
        saved_.count+=entry.draws.size();
        saved_.payload+=other.payload_;
        saved_.images+=other.images_;
        saved_.overlayDraws+=other.overlayDraws_;
        saved_.packedDraws+=other.packedDraws_;
        saved_.packedBytes+=other.packedBytes_;
        saved_.packedRanges+=other.packedRanges_;
        saved_.lightImports+=other.lightImports_;
        saved_.lightFailures+=other.lightFailures_;
        saved_.lightBytes+=other.lightBytes_;
        saved_.blockImports+=other.blockImports_;
        saved_.blockBytes+=other.blockBytes_;
        saved_.blockReuses+=other.blockReuses_;
        saved_.blockFailures+=other.blockFailures_;
        saved_.blockMs+=other.blockMs_;
        saved_.mipViews+=other.mipViews_;
        saved_.instances+=other.instances_;
        saved_.instanceCalls+=other.instanceCalls_;
        return true;
    }
    // XR adoption only. Validate the entire move first, so failure leaves
    // the old display and the new stand-alone primary independently usable.
    // A front replacement and the original manual sweep have the same cap.
    static constexpr bool fitsRefresh(size_t front,size_t saved) noexcept {
        return fitsMerge(front,saved,true);
    }
    // This is independent of the initial manual panorama. Freeze the
    // selected rolling limit across a whole adoption and both eyes.
    static constexpr bool fitsRolling(size_t front,size_t saved,
                                      unsigned limit=scenery::SceneryBudget::base) noexcept {
        return scenery::SceneryBudget::fits(front,saved,limit);
    }
    const scenery::HistoryPressure& historyAccounting() const noexcept {return rolling_.pressure;}
    size_t primaryBytes() const {return payload_;}
    size_t savedBytes() const {return saved_.payload;}
    bool inheritAngles(NativeStereo& old,const CameraDelta& oldToNew,const char** reason=nullptr) {
        const auto reject=[&](const char* why){if(reason) *reason=why;return false;};
        if(reason) *reason="ok";
        if(this==&old || saved_.used || !old.saved_.used || rolling_.used || !still_.empty() || draws_.empty()) return reject("packet");
        if(displayEncoded_!=old.displayEncoded_) return reject("encoding");
        if(device_.Get()!=old.device_.Get()) return reject("device");
        if(!fitsRefresh(payload_,old.saved_.payload)) return reject("memory");
        if(count()+old.saved_.count>manualDrawLimit) return reject("draw count");
        if(!rigidPose(oldToNew)) return reject("camera");
        std::array<CameraDelta,4> adjusted;
        for(size_t i=0;i<old.saved_.used;++i) {
            adjusted[i]=compose(old.saved_.angles[i].transform,oldToNew);
            if(!rigidPose(adjusted[i])) return reject("composition");
        }
        saved_=std::move(old.saved_);
        // The survey belongs to the immutable source, even when the
        // current camera changes before its asynchronous result arrives.
        if(old.bounds_) bounds_=std::move(old.bounds_);
        old.saved_={};
        for(size_t i=0;i<saved_.used;++i) saved_.angles[i].transform=adjusted[i];
        // The previous front packet is retired, never kept as a fifth view.
        old.draws_.clear();
        old.blockRefs_.clear();
        old.lighting_={};
        old.overlayDraws_=0;
        old.payload_=0;
        return true;
    }
    // One-way transition at the first fresh front. Frozen viewpoints have
    // no second observation to confirm an instance stream. Transfer only
    // opaque, unskinned, non-instanced calls and charge their full packet.
    // No manual lighting, old primary, or extra sweep budget is inherited.
    bool seedWalking(NativeStereo& old,const good_render::Camera& anchor,
                     const good_render::Camera& current,uint64_t currentMs,const WalkAvatar& avatar={},
                     unsigned limitMiB=scenery::SceneryBudget::base) noexcept {
        CameraDelta step;
        if(this==&old || rolling_.used || saved_.used || old.rolling_.used || !old.saved_.used ||
           draws_.empty() || old.draws_.empty() || device_.Get()!=old.device_.Get() ||
           displayEncoded_!=old.displayEncoded_ || !nearStart(anchor,current) ||
           !relativeCamera(anchor,current,step)) return false;
        auto eligible=[](const Call& d) {return d.retainable && !d.perInstance && d.token==scenery::unlocated;};
        struct Candidate {CameraDelta pose{};size_t count{};};
        std::array<Candidate,4> candidates{};
        for(size_t i=0;i<old.saved_.used;++i) {
            const auto& angle=old.saved_.angles[i];
            if(!angle.acquiredMs || angle.acquiredMs>currentMs || currentMs-angle.acquiredMs>120000 ||
               ViewHistory::distance(angle.transform)>42.f || !ViewHistory::turned(angle.transform)) continue;
            auto& c=candidates[i];
            c.pose=compose(angle.transform,step);
            if(rigidPose(c.pose) && ViewHistory::visible(c.pose))
                c.count=size_t(std::count_if(angle.draws.begin(),angle.draws.end(),eligible));
        }
        rolling_.pressure.begin(limitMiB);
        // Choose the opposite view first. Subsequent picks maximize the
        // smallest heading separation from the fresh front and prior picks.
        // All failed candidates leave their resources in the original sweep.
        size_t dropped=0;
        for(;;) {
            float best=2.f;
            size_t chosen=0;
            for(size_t i=0;i<old.saved_.used;++i) if(candidates[i].count) {
                const auto& a=old.saved_.angles[i];
                const auto used=draws_.size()+rolling_.draws;
                if(!rolling_.pressure.admit(payload_+rolling_.bytes,a.bytes,rolling_.used>=Rolling::wide,
                     used>rollingDrawLimit || candidates[i].count>rollingDrawLimit-used)) {
                    ++dropped;
                    candidates[i].count=0;
                    continue;
                }
                const float* f=candidates[i].pose.rotation+6;
                float nearest=f[2];
                for(size_t j=0;j<rolling_.used;++j) {
                    const float* g=rolling_.frames[j].seedToStart.rotation+6;
                    nearest=std::max(nearest,f[0]*g[0]+f[1]*g[1]+f[2]*g[2]);
                }
                if(nearest<=.819153f && nearest<best) {best=nearest;chosen=i;}
            }
            if(best>1.f) break;
            auto& frame=rolling_.frames[rolling_.used++];
            static_cast<Angle&>(frame)=std::move(old.saved_.angles[chosen]);
            // Removing individual draws changes every later survey index.
            frame.survey.reset();
            frame.reuses=0;
            frame.camera=current;
            frame.avatar=avatar;
            frame.time=currentMs;
            frame.transform=frame.seedToStart=candidates[chosen].pose;
            frame.visible=frame.seeded=true;
            locateAvatar(frame);
            auto& list=frame.draws;
            list.erase(std::remove_if(list.begin(),list.end(),[&](const Call& d){return !eligible(d);}),list.end());
            for(size_t j=1;j<list.size();++j) list[j].changes=compareBindings(list[j-1],list[j]);
            rolling_.bytes+=frame.bytes;
            rolling_.draws+=list.size();
            rolling_.packed|=frame.packed;
            ++rolling_.views;
            candidates[chosen].count=0;
        }
        rolling_.pressure.finish(payload_+rolling_.bytes,payload_);
        if(!rolling_.used) return false;
        rolling_.budgetDrops=dropped;
        old.saved_={};
        old.draws_.clear();
        old.blockRefs_.clear();
        old.lighting_={};
        old.overlayDraws_=old.payload_=0;
        return true;
    }
    // Still scenery that just left the picture, one copy each, in place of
    // the short lived narrow views. The wide views keep at least two thirds
    // of the memory and half of the free draw records.
    bool adoptStill(NativeStereo& old,const good_render::Camera& previous,uint64_t previousMs,
                    const good_render::Camera& current,uint64_t currentMs,
                    const WalkAvatar& previousAvatar,const WalkAvatar& avatar) noexcept {
        try {
            auto limit=stillLimits;
            limit.calls=std::min(limit.calls,draws_.size()<rollingDrawLimit?(rollingDrawLimit-draws_.size())/2:0);
            const size_t total=scenery::SceneryBudget::bytes(rolling_.pressure.high);
            limit.bytes=std::min(limit.bytes,payload_<total?(total-payload_)/3:0);
            still_.roll(std::move(old.still_),old.draws_,old.blockRefs_,old.lighting_,old.packedDraws_!=0,
                        previous,previousMs,previousAvatar,current,currentMs,avatar,fringe_.motion,limit,locateAvatar);
            still_.relink(compareBindings);
        } catch(...) {still_={};}
        for(const auto& shelf:still_.shelves()) {
            rolling_.packed|=shelf.packed;
            const auto n=size_t(std::count_if(shelf.draws.begin(),shelf.draws.end(),[](const Call& d){return !d.hidden;}));
            rolling_.draws+=n;
            rolling_.stationary+=unsigned(n);
        }
        rolling_.bytes+=still_.bytes();
        rolling_.views+=!still_.empty();
        return true;
    }
    // Adopt on the XR worker before swapping primary scenes. All rejection
    // paths precede any transfer. A false result leaves both packets usable.
    bool rollAngles(NativeStereo& old,const good_render::Camera& previous,uint64_t previousMs,
                    const good_render::Camera& current,uint64_t currentMs,
                    const WalkAvatar& previousAvatar={},const WalkAvatar& avatar={},
                    const StereoFraming& optics={},bool neutralHistory=false,
                    unsigned limitMiB=scenery::SceneryBudget::base) noexcept {
        CameraDelta step;
        if(this==&old || rolling_.used || saved_.used || old.saved_.used ||
           draws_.empty() || old.draws_.empty() || displayEncoded_!=old.displayEncoded_ ||
           device_.Get()!=old.device_.Get() || !relativeCamera(previous,current,step) ||
           !ViewHistory::step(step,previousMs,currentMs,previousAvatar,avatar)) return false;

        rolling_.pressure.begin(limitMiB);
        // Preserve the first sample across many small steps, even while it
        // is too close to submit. Start a new one after enough travel or yaw.
        constexpr size_t views=Rolling::wide+Rolling::narrow;
        std::array<CameraDelta,views> poses{};
        std::array<float,views> travel{};
        std::array<bool,views> valid{};
        std::array<bool,views> replace{};
        const auto qualified=[](const Call& d) {return d.retainable && d.stationary!=0;};
        const bool measured=std::any_of(old.draws_.begin(),old.draws_.end(),qualified);
        bool distinct=true;
        for(size_t i=0;i<old.rolling_.used;++i) {
            const auto& frame=old.rolling_.frames[i];
            CameraDelta prior;
            valid[i]=(!frame.neutralOnly || neutralHistory) &&
                     frame.time<=previousMs && relativeCamera(frame.camera,current,poses[i]) &&
                     ViewHistory::valid(poses[i],frame.time,currentMs,frame.avatar,avatar);
            if(!valid[i]) continue;
            // The third-person boom can span 42 m. The walking radius is
            // measured from the fresh start, independent of that offset.
            travel[i]=ViewHistory::travel(poses[i],frame.avatar,avatar);
            if(frame.seeded) {
                poses[i]=compose(frame.seedToStart,poses[i]);
                valid[i]=rigidPose(poses[i]);
            }
            if(valid[i] && frame.edgeOnly) {
                valid[i]=!keepStill && currentMs-frame.time<=scenery::Fringe::maxAge &&
                    std::any_of(frame.draws.begin(),frame.draws.end(),[&](const auto& d){
                        return d.stationary || fringe_.available(d.token);
                    });
            }
            if(valid[i] && !frame.edgeOnly && relativeCamera(frame.camera,previous,prior) && !ViewHistory::distinct(prior)) {
                // The first view can predate motion classification. A packet
                // containing only instances must not block the first verified
                // stationary geometry at this heading for the next 12 s.
                // Replace it only after the new packet fits in the budget.
                replace[i]=measured && !frame.seeded && prior.rotation[8]>.9781476f &&
                    ViewHistory::distance(prior)<3.f &&
                    std::none_of(frame.draws.begin(),frame.draws.end(),qualified);
                if(!replace[i]) distinct=false;
            }
        }
        const bool keepingStill=keepStill && adoptStill(old,previous,previousMs,current,currentMs,previousAvatar,avatar);
        InstanceSet groups;
        for(const auto& call:draws_)
            if(call.perInstance && (call.retainable || call.membership)) groups.add(call);
        // Stable, located objects can survive a source cull that is too
        // small for a whole history angle. A new capture explicitly names
        // the allowed objects. Never keep a fresh-only or unconfirmed draw.
        auto permitted=[&](const Call& d) {
            return d.retainable && fringe_.available(d.token);
        };
        auto keep=[&](const Call& d) {
            if(d.token!=scenery::unlocated) return permitted(d);
            if(!d.retainable) return false;
            // A narrow view keeps every verified still surface. One that
            // is visible now may be the next to go missing.
            return distinct ? !d.perInstance || groups.contains(d) : d.stationary!=0;
        };
        // Shared images and streamed vertex pages qualify for credit
        // only by exact allocation identity. Keep the remaining geometry,
        // indices, constants and dormant draws inside the same limits.
        const bool compact=prices_.ready() && old.prices_.ready();
        const bool share=prices_.ready() && switches::shareHistory.on();
        // Hold only pointers to already admitted packets. No source is
        // moved again before the last reservation is complete.
        static_assert(views<=scenery::HistoryResources::maxAngles);
        scenery::HistoryResources::Reserved paid{};
        size_t owners=0;
        const bool accumulate=share && switches::shareAngles.on();
        auto account=[&](const Keyframe& frame) {
            if(accumulate && frame.prices.ready()) paid[owners++]=&frame.prices;
        };
        auto cost=[&](size_t full,const scenery::HistoryResources& resources) {
            return share ? resources.marginal(full,prices_,paid) : full;
        };
        size_t records=draws_.size()+still_.calls(),charged=payload_+still_.bytes(),dropped=0;
        size_t slots[2]{};
        auto reserve=[&](size_t n,size_t bytes,bool edge=false) {
            if(!rolling_.pressure.admit(charged,bytes,slots[edge]>=(edge?Rolling::narrow:Rolling::wide),
                  records>rollingDrawLimit || n>rollingDrawLimit-records)) {++dropped;return false;}
            records+=n;
            charged+=bytes;
            ++slots[edge];
            return true;
        };
        auto activate=[&](Keyframe& frame,const CameraDelta& pose) {
            frame.transform=pose;
            const bool broad=!frame.edgeOnly && ViewHistory::visible(pose);
            const size_t before=rolling_.draws;
            for(auto& call:frame.draws) {
                if(call.membership && (!call.retainable || groups.superseded(call))) {
                    call.retainable=false;
                    call.hidden=true;
                    ++rolling_.suppressed;
                    continue;
                }
                if(call.token!=scenery::unlocated) {
                    // At most one old copy for both eyes, youngest first.
                    // The duration is bounded by capture time, independently
                    // of how often the same pair is submitted to OpenXR.
                    call.hidden=frame.locatedExpired || currentMs-frame.time>scenery::Fringe::maxAge ||
                                rolling_.located>=128 || call.count>500000-rolling_.locatedIndices ||
                                !fringe_.claim(call.token);
                    if(call.hidden) continue;
                    ++rolling_.located;
                    rolling_.early+=!broad;
                    rolling_.locatedIndices+=call.count;
                } else if(call.stationary && frame.edgeOnly) {
                    call.hidden=rolling_.narrowCalls>=256 || call.count>600000-rolling_.narrowIndices ||
                                !fringe_.motion.claim(call.stationary);
                    if(call.hidden) continue;
                    ++rolling_.narrowCalls;
                    rolling_.narrowIndices+=call.count;
                } else if(call.stationary ? !fringe_.motion.claim(call.stationary) : !broad) {
                    // A current permit confirms both a stable pose and
                    // absence in this frame. A small turn can expose that
                    // surface even without a metre of camera travel.
                    call.hidden=true;
                    continue;
                } else {
                    call.hidden=false;
                }
                if(call.perInstance) {
                    // Prefer the current scene, then newer history. Bound
                    // extra work even when many repeated groups disappear.
                    const auto expanded=uint64_t(call.count)*call.instanceCount;
                    call.hidden=rolling_.instanceCalls>=192 || expanded>1200000-rolling_.instanceIndices ||
                                !groups.add(call);
                    if(call.hidden) {++rolling_.suppressed;continue;}
                    ++rolling_.instanceCalls;
                    rolling_.instanceIndices+=expanded;
                }
                ++rolling_.draws;
                rolling_.stationary+=call.stationary!=0;
            }
            frame.visible=rolling_.draws>before;
            if(frame.visible) {
                ++rolling_.views;
                rolling_.packed|=frame.packed;
            }
        };
        // Skip the narrow packet when an existing one can already supply
        // everything that just went missing.
        bool needNarrow=false;
        if(!distinct && !keepingStill && (!fringe_.missing.empty() || !fringe_.motion.absent.empty())) {
            for(size_t i=0;i<old.rolling_.used;++i) if(valid[i]) {
                const auto& frame=old.rolling_.frames[i];
                for(const auto& d:frame.draws) if(d.retainable) fringe_.motion.resident(d.stationary);
                if(!frame.locatedExpired && currentMs-frame.time<=scenery::Fringe::maxAge)
                    for(const auto& d:frame.draws) if(d.token>scenery::liveOnly) fringe_.resident(d.token);
            }
            needNarrow=std::any_of(old.draws_.begin(),old.draws_.end(),[&](const auto& d) {
                return d.retainable && (d.token>scenery::liveOnly ? fringe_.needs(d.token) :
                                        fringe_.motion.needs(d.stationary));
            });
        }
        // Select on the same predicate used by erase below. Until a
        // reservation succeeds these marks never release any resource.
        // The solid receiver always substitutes the live neutral light.
        // Its history needs the original dimensions, not the original
        // screen texture. Other bindings of the same image still own it.
        const bool stripLights=neutralHistory && compact && switches::releaseViewLights.on();
        auto substituted=[&](const Call& d,size_t slot) {
            return stripLights && ((slot==14 && d.lightW) || (slot==13 && d.auxLightW)) &&
                   !(d.screenInputs&(1u<<slot));
        };
        if(compact) old.prices_.resetSelection();
        size_t eligible=0;
        if(distinct || needNarrow) for(const auto& d:old.draws_) if(keep(d)) {
            ++eligible;
            if(compact) {
                if(old.measurePages_ && d.streamedBytes) old.prices_.select(d.vb.Get());
                for(size_t i=0;i<d.textures.size();++i)
                    if(d.textures[i] && !substituted(d,i)) old.prices_.select(d.textures[i].Get());
            }
        }
        const size_t gross=old.payload_-std::min(old.payload_,old.fieldPayload_);
        const size_t keptBytes=compact ? old.prices_.standalone(gross) : gross;
        auto needed=[&] {return compact ? cost(keptBytes,old.prices_) : keptBytes;};
        auto adopt=[&] {
            auto& frame=rolling_.frames[rolling_.used++];
            frame.edgeOnly=!distinct;
            frame.camera=previous;
            frame.avatar=previousAvatar;
            locateAvatar(frame);
            frame.time=previousMs;
            frame.bytes=keptBytes;
            frame.packed=old.packedDraws_!=0;
            frame.blocks=std::move(old.blockRefs_);
            frame.lighting=std::move(old.lighting_);
            frame.draws=std::move(old.draws_);
            auto& list=frame.draws;
            list.erase(std::remove_if(list.begin(),list.end(),[&](const Call& d){return !keep(d);}),list.end());
            if(compact) {
                // A surviving view retains its pool lease even if another
                // frame already pays for the image. COM alone cannot keep
                // a tile or a light out of a writable pool.
                if(stripLights) for(auto& d:list) for(unsigned i:{13u,14u}) {
                    if(d.textures[i] && substituted(d,i)) {
                        frame.neutralOnly=true;
                        d.textures[i].Reset();
                    }
                }
                auto& prices=old.prices_;
                auto& blocks=frame.blocks;
                blocks.erase(std::remove_if(blocks.begin(),blocks.end(),
                    [&](const auto& b){return b && prices.unused(b->view.Get());}),blocks.end());
                auto drop=[&](LightLease& lease) {
                    if(lease && prices.unused(lease->srv.Get())) lease.reset();
                };
                drop(frame.lighting.source);
                drop(frame.lighting.atlas);
                drop(frame.lighting.comparison);
                prices.trim();
                frame.prices=std::move(prices);
            }
            // Filtering can break the original delta-binding chain.
            for(size_t i=1;i<list.size();++i) list[i].changes=compareBindings(list[i-1],list[i]);
            account(frame);
            activate(frame,step);
            if(distinct) for(size_t i=0;i<old.rolling_.used;++i)
                if(replace[i]) valid[i]=false;
        };
        std::array<ViewHistory::Fringe,views> edges{};
        for(size_t i=0;i<old.rolling_.used;++i) if(valid[i] && !old.rolling_.frames[i].seeded && !old.rolling_.frames[i].edgeOnly &&
                                                    ViewHistory::visible(poses[i]))
            edges[i]=ViewHistory::fringe(current,old.rolling_.frames[i].camera,poses[i],optics);
        std::array<bool,views> selected{};
        // Separate admission from rendering. Previously every departing
        // packet got the first reservation even when a turn was carrying
        // us straight toward a much more useful observation.
        const bool departing=distinct && eligible;
        bool planned=false;
        if(switches::spanHistory.on() && !keepingStill && avatar.valid && previousAvatar.valid &&
           ViewHistory::travel(step,previousAvatar,avatar)<.65f &&
           std::none_of(replace.begin(),replace.end(),[](bool b){return b;})) {
            static_assert(Rolling::wide==3);
            scenery::AngleOrder order(step);
            bool other=false,manual=false;
            for(size_t i=0;i<old.rolling_.used;++i) if(valid[i]) {
                const auto& frame=old.rolling_.frames[i];
                if(frame.edgeOnly) continue;
                if(frame.seeded) {manual=true;continue;}
                const auto age=currentMs-frame.time;
                if(frame.avatar.valid && travel[i]<=2.f && age<=4200) {
                    order.add(i,poses[i],unsigned(age),edges[i]);
                    other=true;
                }
            }
            if(other && !manual) {
                planned=true;
                if(departing) order.add(views,step,0,ViewHistory::visible(step) ?
                    ViewHistory::fringe(current,previous,step,optics) : ViewHistory::Fringe{});
                order.reserve([&](size_t i) {
                    if(i==views) {
                        if(!reserve(eligible,needed())) return false;
                        adopt();
                        return true;
                    }
                    valid[i]=false;
                    const auto& frame=old.rolling_.frames[i];
                    selected[i]=reserve(frame.draws.size(),cost(frame.bytes,frame.prices));
                    if(selected[i]) account(frame);
                    return selected[i];
                });
            }
        }
        if(!planned && departing && reserve(eligible,needed())) adopt();
        // Under pressure the newest two observations often contain nearly
        // identical geometry. Reserve room first for a different heading,
        // then for a farther view along the path. Favor a fresher alternative
        // when the 25 m or 12 s limit is close. Keep submission newest first.
        // A newly adopted packet is often too close to draw. Keep the
        // neighbour that covers an exposed edge before a redundant rear
        // view. Deduct rays the other selected views already cover.
        ViewHistory::Fringe covered;
        if(rolling_.used && !rolling_.frames[0].edgeOnly && rolling_.frames[0].visible)
            covered=ViewHistory::fringe(current,previous,step,optics);
        if(planned) for(size_t i=0;i<old.rolling_.used;++i)
            if(selected[i]) covered|=edges[i];
        for(size_t pick=0;pick<old.rolling_.used;++pick) {
            float best=-1.f;
            size_t chosen=0;
            for(size_t i=0;i<old.rolling_.used;++i) if(valid[i] && !old.rolling_.frames[i].edgeOnly) {
                const auto& d=poses[i];
                const float distance=travel[i];
                const bool nearLimit=distance>22.f || currentMs-old.rolling_.frames[i].time>10500;
                const bool rear=old.rolling_.frames[i].seeded && d.rotation[8]<-.5f;
                const auto extra=(edges[i]&~covered).count();
                const float score=(nearLimit?0.f:256.f)+(ViewHistory::turned(d)?32.f:0.f)+
                                  (rear?160.f:0.f)+(extra?64.f+float(extra):0.f)+distance;
                if(score>best) {best=score;chosen=i;}
            }
            if(best<0) break;
            valid[chosen]=false;
            const auto& frame=old.rolling_.frames[chosen];
            selected[chosen]=reserve(frame.draws.size(),cost(frame.bytes,frame.prices));
            if(selected[chosen]) {account(frame);covered|=edges[chosen];}
        }
        // Wide views have taken their share. Narrow ones use what is left,
        // newest first, so the youngest copy of a surface wins its permit.
        if(!distinct && eligible && reserve(eligible,needed(),true)) adopt();
        for(size_t i=0;i<old.rolling_.used;++i) if(valid[i] && old.rolling_.frames[i].edgeOnly) {
            const auto& frame=old.rolling_.frames[i];
            selected[i]=reserve(frame.draws.size(),cost(frame.bytes,frame.prices),true);
            if(selected[i]) account(frame);
        }
        for(size_t i=0;i<old.rolling_.used;++i) {
            auto& prior=old.rolling_.frames[i];
            if(!selected[i]) continue;
            auto& frame=rolling_.frames[rolling_.used++];
            frame=std::move(prior);
            activate(frame,poses[i]);
        }
        rolling_.pressure.finish(charged,payload_);
        if(!rolling_.used && still_.empty()) return false;
        rolling_.bytes=charged-payload_;
        rolling_.budgetDrops=dropped;
        if(old.bounds_) bounds_=std::move(old.bounds_);
        old.rolling_={};
        old.draws_.clear();
        old.blockRefs_.clear();
        old.lighting_={};
        old.overlayDraws_=old.payload_=0;
        return true;
    }
    // Set before init(). Keep still scenery beyond the game's picture.
    bool keepStill{};
    scenery::StillLimits stillLimits;
    const scenery::StillScenery<Keyframe>& stillScenery() const noexcept {return still_;}
    size_t rollingViews() const noexcept {return rolling_.views;}
    unsigned replayedObjects() const noexcept {return rolling_.stationary;}
    unsigned heldObjects() const noexcept {return rolling_.located;}
    unsigned earlyObjects() const noexcept {return rolling_.early;}
#if defined(GW2VR_SIM_WALK) && defined(GW2VR_SIM_EYE_PAIRS)
    // Diagnostic copy on the simulated headset's private D3D11 device only.
    ID3D11Texture2D* diagnosticPrimaryDepth{};
    uint64_t oldestVisibleTime(uint64_t primary) const noexcept {
        for(size_t i=0;i<rolling_.used;++i)
            if(rolling_.frames[i].visible) primary=std::min(primary,rolling_.frames[i].time);
        return primary;
    }
#endif
    size_t rollingSeeds() const noexcept {
        return size_t(std::count_if(rolling_.frames.begin(),rolling_.frames.begin()+rolling_.used,
            [](const Keyframe& f){return f.seeded;}));
    }
#ifdef GW2VR_FRAME_AUDIT
    // The diagnostic build inspects CPU records already owned by the XR
    // thread. Never map a device buffer or retain it after the snapshot.
    template<class Visit> void historySlots(Visit visit) const {
        for(size_t i=0;i<rolling_.used;++i) {
            const auto& v=rolling_.frames[i];
            unsigned rigid=0,instanced=0,skipped=0;
            for(const auto& call:v.draws) {
                if(call.hidden || call.refractive || call.surface) ++skipped;
                else if(call.perInstance) ++instanced;
                else ++rigid;
            }
            visit(unsigned(i+1),v.time,v.visible,v.camera,v.bytes,rigid,instanced,skipped);
        }
    }
#endif
    size_t rollingDraws() const noexcept {return rolling_.draws;}
    size_t rollingBytes() const noexcept {return rolling_.bytes;}
    size_t rollingInstanceCalls() const noexcept {return rolling_.instanceCalls;}
    size_t rollingSuppressed() const noexcept {return rolling_.suppressed;}
    size_t rollingBudgetDrops() const noexcept {return rolling_.budgetDrops;}
    size_t count() const { return draws_.size()+saved_.count+rolling_.draws; }
    size_t mergedCount() const { return saved_.count; }
    size_t overlayDraws() const { return overlayDraws_+saved_.overlayDraws; }
    // Reversed infinite depth. Positive eye distance in metres = .08 / sample.
    ID3D11ShaderResourceView* depthView() const { return linearInput_.Get(); }
    bool hasPoseDraws() const noexcept {return hasPoseLabels_;}
    PoseCoverage poseCoverage() const noexcept {
        if(!measuredPoses_) return {};
        return {sourcePose_.depth(),sourcePose_.labels(),submission_.moved,&poses_};
    }
    void keepPrimaryDepth(Lens lens) noexcept {
        if(!rolling_.views || !z_ || !linearInput_ || !lens.valid()) return;
        if(!measuredPoses_) {
            referenceZ_.Swap(linearInput_);
            referenceTarget_.Swap(z_);
        }
        referenceLens_=lens;
    }
    ID3D11DepthStencilView* walkingDepth() const {return z_.Get();}
    size_t images() const { return images_+saved_.images; }
    unsigned lightImports() const {return lightImports_+saved_.lightImports;}
    unsigned lightFailures() const {return lightFailures_+saved_.lightFailures;}
    size_t lightBytes() const {return lightBytes_+saved_.lightBytes;}
    size_t blockImports() const {return blockImports_+saved_.blockImports;}
    size_t blockBytes() const {return blockBytes_+saved_.blockBytes;}
    size_t blockReuses() const {return blockReuses_+saved_.blockReuses;}
    size_t blockFailures() const {return blockFailures_+saved_.blockFailures;}
    double blockMs() const {return blockMs_+saved_.blockMs;}
    unsigned instances() const {return instances_+saved_.instances;}
    unsigned instanceCalls() const {return instanceCalls_+saved_.instanceCalls;}
    unsigned hits() const {return hits_;}
    unsigned bufferHits() const {return bufferHits_;}
    size_t constantCapacity() const {return constantScratch_.capacity();}
    unsigned bufferCreates() const {return bufferCreates_;}
#ifdef GW2VR_TEST_INDEX_PAGES
    size_t bufferCount() const {return buffers_.size()+indexReport_.pages;}
    size_t cachedBufferBytes() const {return bufferCacheBytes_+indexReport_.retainedBytes;}
    const ResidentIndices::Report& residentIndices() const noexcept {return indexReport_;}
#else
    size_t bufferCount() const {return buffers_.size();}
    size_t cachedBufferBytes() const {return bufferCacheBytes_;}
#endif
    size_t packedDraws() const {return packedDraws_+saved_.packedDraws;}
    size_t placementRows() const {return placementRows_;}
    size_t placementBytes() const {return placementBytes_;}
    size_t packedBytes() const {return packedBytes_+saved_.packedBytes;}
    size_t packedRanges() const {return packedRanges_+saved_.packedRanges;}
    size_t bufferBytesReused() const {return bufferBytesReused_;}
    unsigned programHits() const {return programHits_;}
    unsigned layoutHits() const {return layoutHits_;}
    double programMs() const {return programMs_;}
    double bufferMs() const {return bufferMs_;}
    double imageMs() const {return imageMs_;}
    const LightField& field() const noexcept {return field_;}
    const std::shared_ptr<const NormalTicket>& lamps() const noexcept {return lamps_;}
    ID3D11ShaderResourceView* sunShadow() const noexcept {return sunShadow_?sunShadow_->srv.Get():nullptr;}
    ID3D11ShaderResourceView* lightPatterns() const noexcept {return patterns_?patterns_->srv.Get():nullptr;}
    ID3D11ShaderResourceView* normals() const noexcept {return normals_?normals_->srv.Get():nullptr;}
    ID3D11ShaderResourceView* primaryLight() const noexcept {return lighting_.source?lighting_.source->srv.Get():nullptr;}
    unsigned failed() const { return failed_; }
    unsigned mipViews() const { return mipViews_+saved_.mipViews; }
#ifdef GW2VR_EYE_AUDIT
    lab::EyeOwners* ownership{};
#ifdef GW2VR_FRAME_AUDIT
    lab::LateTrace* trace{};
    bool omitRestored{},fieldsOnly{};
    bool historyProgram{};
    unsigned historyDraws{};
    struct ControlPass {
        const ledger::EyeScope excluded{2};
        NativeStereo& view;
        Submission saved;
        lab::LateTrace* previous;
        bool previousMode;
        bool previousInputs;
        unsigned previousDraws;
        explicit ControlPass(NativeStereo& source)
            :view(source),saved(view.submission_),previous(view.trace),
             previousMode(view.historyProgram),previousInputs(view.omitRestored),previousDraws(view.historyDraws) {}
        ~ControlPass() {
            view.submission_=saved;
            view.trace=previous;
            view.historyProgram=previousMode;
            view.omitRestored=previousInputs;
            view.historyDraws=previousDraws;
        }
    };
    template<class Render>
    unsigned compareLinks(Render draw) {
        ControlPass guard(*this);
        trace=nullptr;
        historyDraws=0;
        historyProgram=true;
        draw();
        return historyDraws;
    }
    template<class Render>
    void measureLate(lab::LateTrace& control,Render render) {
        ControlPass guard(*this);
        trace=&control;
        render();
    }
#endif
#endif
    // Do not depend on a display surface or on whether any transparent
    // draw was seen in this packet. The next normal draw reuses the DSV.
    ID3D11ShaderResourceView* reflectedDepth(ID3D11DeviceContext* ctx,UINT w,UINT h,
                                           const ReflectionPlane& plane,NeutralLight* stable=nullptr) {
        if(!plane.valid()) return nullptr;
        draw(ctx,nullptr,w,h,Eye{},false,true,false,false,stable,false,
             nullptr,nullptr,nullptr,&plane);
        return depthView();
    }
    // Background and linear depth can be shared with non-reflective
    // refraction. Only guard them when every consumer was tested.
    bool exclusiveMirror() const noexcept {return !reflectors_.sharedInputs;}
    // Test the actual mirror consumers against this eye's opaque depth.
    // Read-only GREATER_EQUAL admits even depth ties. Later opaque writes
    // can hide more samples but cannot reveal a failed one. No CPU wait
    // and no reuse of a visibility decision from a previous eye or pose.
    ID3D11Predicate* mirrorVisibility(ID3D11DeviceContext* ctx,UINT w,UINT h,const Eye& eye,
                                     unsigned side) noexcept {
        if(side>1 || !reflectors_.withinBudget() || !ctx || !overlayDepth_ || !z_ ||
           width_!=w || height_!=h || !mirror()) return nullptr;
        auto& test=mirrorVisibility_[side];
        auto& predicate=test.query;
        // Earlier coverage may only elect to render the full mirror.
        // Suppressing it always requires a fresh predicate in this eye.
        if(test.defer) {--test.defer;return nullptr;}
        if(test.pending) {
            BOOL seen{};
            const auto status=ctx->GetData(predicate.Get(),&seen,sizeof(seen),D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(status==S_FALSE) return nullptr;
            test.pending=false;
            if(status!=S_OK || seen) {test.defer=2;return nullptr;}
        }
        const D3D11_QUERY_DESC q{D3D11_QUERY_OCCLUSION_PREDICATE,0};
        if(!predicate && FAILED(device_->CreatePredicate(&q,&predicate))) return nullptr;
        const auto prior=submission_;
        const Refraction inputs{nullptr,nullptr,nullptr,true};
        bool complete=false;
        ctx->Begin(predicate.Get());
        try {
            draw(ctx,nullptr,w,h,eye,false,true,false,false,nullptr,false,nullptr,nullptr,
                 &inputs,nullptr,z_.Get());
            complete=submission_.draws==prior.draws+reflectors_.draws;
        } catch(...) {} // Incomplete evidence must leave the full reflection live.
        ctx->End(predicate.Get());
        test.pending=complete;
        submission_=prior;
        return complete?predicate.Get():nullptr;
    }
    // Re-run only successfully linked scene readers at the original
    // lens. The neutral depth witness never borrows or clears an eye.
    // A colour target is supplied only for a diagnostic composite.
    void sourceTransmission(ID3D11DeviceContext* ctx,ID3D11DepthStencilView* depth,
                            UINT w,UINT h,const Eye& source,ID3D11ShaderResourceView* incident,
                            ID3D11ShaderResourceView* linear,ID3D11RenderTargetView* color=nullptr) {
        if(!depth || !incident || !linear || !refractiveInputs_) return;
        const auto prior=submission_;
        const Refraction inputs{incident,linear,mirror()};
        draw(ctx,color,w,h,source,false,true,false,false,nullptr,false,nullptr,nullptr,&inputs,nullptr,depth);
        submission_=prior;
    }
    // A depth-only view of the static world, with its own target. It
    // must not allocate, clear or resize either full-resolution eye.
    void boomDepth(ID3D11DeviceContext* ctx,ID3D11DepthStencilView* depth,UINT size,
                   const Eye& fromPlayer,bool history) {
        if(!depth || !size) return;
        const auto prior=submission_;
        draw(ctx,nullptr,size,size,fromPlayer,true,true,false,history,nullptr,
             false,nullptr,nullptr,nullptr,nullptr,depth);
        submission_=prior;
    }
    // Which draws of this scene carry a label, for the next scene to find
    // the same models again. Labels themselves belong to one scene only.
    DrawLabels::Models labelledModels() const {
        DrawLabels::Models models;
        for(const auto& d:draws_) if(d.poseTag) models[d.poseTag]={d.count,d.vs.Get()};
        return models;
    }
    // Labels and depth of the animated draws alone, with the pose this eye
    // shows (`moving`) or the one the game drew. No colour, no other pass
    // of this scene is touched. Returns the number of draws.
    unsigned drawLabels(ID3D11DeviceContext* ctx,const DrawLabels& labels,UINT w,UINT h,const Eye& eye,bool moving) {
        if(!hasPoseLabels_ || !labels.to.target()) return 0;
        struct Keep {
            NativeStereo& scene;Submission saved;
            ~Keep() {scene.submission_=saved;}
        } keep{*this,submission_};
        draw(ctx,nullptr,w,h,eye,false,true,false,false,nullptr,false,{},nullptr,
             nullptr,nullptr,nullptr,false,moving,false,&labels);
        return submission_.draws;
    }
    ID3D11ShaderResourceView* drawReference(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,
                  UINT w,UINT h,const Eye& eye,NeutralLight* stable,ID3D11ShaderResourceView** directions=nullptr) {
        measuredPoses_=false;
        referenceLens_={};
        const bool tag=hasPoseLabels_ && sourcePose_.prepare(device_.Get(),w,h);
        poses_.begin(true);
        if(!tag) hasPoseLabels_=false; // No repeat reference work on unsupported devices.
        draw(ctx,rt,w,h,eye,false,true,false,false,stable,false,{},nullptr,
              nullptr,nullptr,nullptr,false,false,tag,nullptr,{},directions);
        if(!tag) return depthView();
        // The tagged reference already has separate storage. Keep the
        // ordinary eye depth available for reflection and stereo draws.
        referenceZ_.Reset();referenceTarget_.Reset();
        measuredPoses_=true;
        return sourcePose_.depth();
    }
    void drawEye(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Eye& eye,
                 bool supplemental,bool history,NeutralLight* stable,scenery::SurfaceMask markLive={},
                 ID3D11ShaderResourceView** directions=nullptr,float smallest=0) {
        poses_.begin(false);
        draw(ctx,rt,w,h,eye,false,true,supplemental,history,stable,false,{},nullptr,
             nullptr,nullptr,nullptr,false,true,false,nullptr,markLive,directions,smallest);
    }
    void draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Eye& eye,
              bool untextured=false,bool reuseState=true,bool includeSupplemental=false,bool includeMerged=true,
              NeutralLight* stable=nullptr,bool effectsOnly=false,
              SceneInput scene={},ID3D11ShaderResourceView* softDepth=nullptr,
              const Refraction* transmission=nullptr,const ReflectionPlane* reflected=nullptr,
              ID3D11DepthStencilView* privateDepth=nullptr,bool integratedSky=false,bool refreshPose=false,
              bool tagSource=false,const DrawLabels* labelled=nullptr,scenery::SurfaceMask markLive={},
              ID3D11ShaderResourceView** directions=nullptr,float smallest=0) {
        if(directions) *directions=nullptr;
        // The scene itself and everything checked against the game's own
        // image stay in place. In the eyes the player is at the seat.
        const auto* ride=(refreshPose || effectsOnly || transmission) && !privateDepth && !reflected && !tagSource ?
                         animation_.ride() : nullptr;
        refreshPose=refreshPose && animation_.active() && !privateDepth && !reflected &&
                    !transmission && !effectsOnly;
        auto* background=scene.view;
        const bool boom=privateDepth && !rt && !effectsOnly && !transmission && !reflected;
        if(privateDepth && !boom && (effectsOnly==bool(transmission) || reflected)) return;
        const bool measureTransmission=privateDepth && transmission && !rt;
        const bool visibility=measureTransmission && transmission->visibilityOnly;
        const auto start=Clock::now();
        if(reflected) {
            if(!reflected->valid() || effectsOnly || transmission) return;
            // Reflect only the source packet. Retained geometry and
            // transparent draws have no matching pixel in this capture.
            includeMerged=includeSupplemental=false;
        }
        if(transmission) {
            if(effectsOnly || (!privateDepth && (!z_ || width_!=w || height_!=h)) || !refractiveInputs_) return;
            background=transmission->background;
            softDepth=transmission->depth;
            includeMerged=false;
            includeSupplemental=false;
        } else if(effectsOnly) {
            if((!privateDepth && (!z_ || width_!=w || height_!=h)) || !overlayDraws_) return;
            includeMerged=false;
            includeSupplemental=true;
        } else submission_={};
#ifdef GW2VR_MOTION_AUDIT
        const auto startDraws=submission_.draws;
#endif
        ID3D11ShaderResourceView* substitute=nullptr;
        UINT neutralW=0,neutralH=0;
        Ptr<ID3D11DeviceContext1> ranged;
        const bool movingEffects=effectsOnly && !privateDepth && !reflected && canOffset_ &&
                                 particles_.prepare(ctx,device_.Get(),w,h);
        if(refreshPose || movingEffects || packedDraws_ || (includeMerged && (saved_.packedDraws || rolling_.packed)))
            check(ctx->QueryInterface(IID_PPV_ARGS(&ranged)));
        if(!privateDepth && !labelled && (!z_ || width_!=w || height_!=h)) {
            if(width_!=w || height_!=h) {
                referenceZ_.Reset();referenceTarget_.Reset();referenceLens_={};
                measuredPoses_=false;
            }
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=w;desc.Height=h;
            desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_R32_TYPELESS;
            desc.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
            Ptr<ID3D11Texture2D> z;
            check(device_->CreateTexture2D(&desc,nullptr,&z));
            D3D11_DEPTH_STENCIL_VIEW_DESC ds{};
            ds.Format=DXGI_FORMAT_D32_FLOAT;ds.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format=DXGI_FORMAT_R32_FLOAT;view.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
            view.Texture2D.MipLevels=1;
            Ptr<ID3D11DepthStencilView> out;
            View readable;
            check(device_->CreateDepthStencilView(z.Get(),&ds,&out));
            check(device_->CreateShaderResourceView(z.Get(),&view,&readable));
            encoded_.Reset();encodedTarget_.Reset();encodedFormat_=DXGI_FORMAT_UNKNOWN;
            z_=out;linearInput_=readable;
            width_=w;height_=h;
        }
        // Match the source shader's plain UNORM output convention. Writing
        // display values through an sRGB view would encode them a second time.
        Ptr<ID3D11Resource> destination;
        Ptr<ID3D11RenderTargetView> plain;
        if(displayEncoded_ && !reflected && !privateDepth && !labelled) {
            D3D11_RENDER_TARGET_VIEW_DESC view{};
            rt->GetDesc(&view);
            const auto fmt=view.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ? DXGI_FORMAT_B8G8R8A8_UNORM :
                           view.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_UNKNOWN;
            if(fmt!=DXGI_FORMAT_UNKNOWN && view.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D && !view.Texture2D.MipSlice) {
                rt->GetResource(&destination);
                plain=plainView(device_.Get(),destination.Get(),fmt);
            }
            if(plain) {
                // Same memory, same numbers, no copy of the eye.
                rt=plain.Get();
                destination.Reset();
                submission_.eyeCopiesSaved+=effectsOnly || transmission ? 2 : 1;
            } else if(destination) {
                if(!encoded_ || encodedFormat_!=fmt) {
                    D3D11_TEXTURE2D_DESC output{};
                    output.Width=w;output.Height=h;
                    output.MipLevels=output.ArraySize=output.SampleDesc.Count=1;
                    output.Format=fmt;output.BindFlags=D3D11_BIND_RENDER_TARGET;
                    Ptr<ID3D11Texture2D> tex;
                    Ptr<ID3D11RenderTargetView> target;
                    check(device_->CreateTexture2D(&output,nullptr,&tex));
                    check(device_->CreateRenderTargetView(tex.Get(),nullptr,&target));
                    encoded_=tex;encodedTarget_=target;encodedFormat_=fmt;
                }
                rt=encodedTarget_.Get();
            }
        }
        auto* opaqueTarget=labelled?labelled->to.target():tagSource?sourcePose_.target():z_.Get();
        const float black[4]{0,0,0,1};
        // Recovery may just have written both buffers. The late pass reads
        // that depth and blends over the completed eye in the game's encoding.
        if(!effectsOnly && !transmission) {
            if(!reflected && !boom && !labelled) ctx->ClearRenderTargetView(rt,black);
            ctx->ClearDepthStencilView(boom?privateDepth:opaqueTarget,
                                       D3D11_CLEAR_DEPTH|(tagSource || labelled?D3D11_CLEAR_STENCIL:0),0,0);
        } else if(destination) {
            ctx->CopySubresourceRegion(encoded_.Get(),0,0,0,0,destination.Get(),0,nullptr);
            ++submission_.eyeCopies;
        }
#ifdef GW2VR_FRAME_AUDIT
        // Display-encoded programs draw into a private UNORM scratch
        // target until the end of the pass. This is the actual attachment.
        if(trace && effectsOnly) trace->start(ctx,rt);
#endif
        if(boom || measureTransmission) ctx->OMSetRenderTargets(0,nullptr,privateDepth);
        else if(reflected) ctx->OMSetRenderTargets(0,nullptr,z_.Get());
        else if(labelled) ctx->OMSetRenderTargets(0,nullptr,opaqueTarget);
        else ctx->OMSetRenderTargets(1,&rt,privateDepth?privateDepth:opaqueTarget);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        auto* opaqueDepth=visibility?overlayDepth_.Get():depthState_.Get();
        ctx->OMSetDepthStencilState(opaqueDepth,0);
        unsigned currentRaster=UINT_MAX;
        const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->GSSetConstantBuffers(0,1,transform_.GetAddressOf());
        const bool updateBackdrop=scene.writable && background && effectsOnly && !untextured;
        unsigned sceneVersion=0;
        bool painted=true;
        auto refreshBackground=[&]() {
            // Copy the actual attachment. A display-encoded shader can be
            // writing a plain UNORM intermediate for an sRGB swapchain.
            Ptr<ID3D11Resource> src,dst;
            rt->GetResource(&src);background->GetResource(&dst);
            ID3D11ShaderResourceView* empty=nullptr;
            ctx->PSSetShaderResources(14,1,&empty);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->CopySubresourceRegion(dst.Get(),0,0,0,0,src.Get(),0,nullptr);
            ctx->OMSetRenderTargets(1,&rt,privateDepth?privateDepth:z_.Get());
            ++submission_.backgroundCopies;
            painted=false;
        };
        // Save the initial image only when an unversioned reader needs it.
        // Otherwise the first observed version pays for the first copy.
        if(updateBackdrop && (initialBackground_ || (visibleInputs_&Material::background))) refreshBackground();
        const Changes full;
        auto overlay=OverlayBlend::None;
        ID3D11BlendState* activeBlend=nullptr;
        auto* activeDepth=opaqueDepth;
        UINT activeTag=0;
        auto* measuredZ=measuredPoses_?sourcePose_.depth():referenceZ_.Get();
        const bool comparePrimary=includeMerged && rolling_.views && !privateDepth &&
                                  measuredZ && referenceLens_.valid();
        // The reflection guide preserves the game's clip z, including
        // its rounding near the waterline. Only project ordinary eyes.
        auto* projected=ranged && !effectsOnly && !transmission && !privateDepth && !reflected ?
            projections_.upload(ctx,eye) : nullptr;
        EyeNormals::Visible<Call> visible[NormalMatch::limit];
        UINT normalCount=0;
        const bool collect=directions && projected && normalRows_.size() && !labelled;
        DriverCalls::Count calls;
        auto submit=[&](const std::vector<Call>& packet,const CameraDelta& pose,const Angle* angle,
                        const CameraDelta* toAvatar=nullptr,bool expired=false,bool rolling=false) {
            const bool merged=angle!=nullptr;
            bool clipHistory=merged && !privateDepth && !reflected && !tagSource && !boom && !effectsOnly;
#ifdef GW2VR_TEST_VISIBILITY
            if(ordinaryReplay) clipHistory=false;
#endif
            const float tolerance=clipHistory && w>=32 && h>=32 ? .064f/std::min(w,h)+.000005f : 0;
            const auto* survey=clipHistory && surveyHistory_ &&
                angle->survey && (angle->slotted || angle->survey->items.size()==packet.size()) ? angle->survey.get():nullptr;
            scenery::EyePlanes planes;
            const ClipSource* lens=nullptr;
            const Call* previous=nullptr;
            const VertexBinding* boundMap=nullptr;
            const CameraDelta* priorPose=nullptr;
            int windingBound=0;
            bool priorProjection=false,priorStream=false,priorParticle=false;
            bool priorPair=false,wrotePairs=false;
            for(const auto& call:packet) {
                if(labelled && !labelled->includes(call.poseTag,call.count,call.vs.Get())) continue;
                if(boom && (!call.retainable || !call.fixedCoverage || call.screenInputs)) continue;
                // Only the depth of this scene tells hidden from destroyed.
                if(call.inPicture && !comparePrimary) continue;
                if(call.hidden || (expired && call.token>scenery::liveOnly) ||
                   call.refractive!=bool(transmission)) continue;
                if(visibility && !(call.screenInputs&Material::reflection)) continue;
                if((call.screenInputs&Material::reflection) && (!transmission || !transmission->reflection) &&
                   !(measureTransmission && call.fixedCoverage)) continue;
                if(call.surface) {
                    if(merged || !(call.interval?intervalReady_:surfaceReady_)) continue;
                    // Composite light consumers before light recovery at
                    // both lenses and the source lens. Drawing them again
                    // over finished colour would light the receiver twice.
                    if(call.surfaceLight) {
                        if(effectsOnly || !stable || !rt || reflected || privateDepth || untextured) continue;
                    } else if(!effectsOnly) continue;
                }
                if(call.interval && (privateDepth || !(visibleIntervals_&(1u<<(call.interval-1))))) continue;
                if(!visibility && (call.screenInputs&Material::background) && !background) continue;
                if(!visibility && (call.screenInputs&Material::softDepth) && !softDepth) continue;
                if(effectsOnly && call.overlay==OverlayBlend::None) continue;
                if(!includeSupplemental && call.overlay!=OverlayBlend::None && !call.surfaceLight) continue;
                if(merged) {
                    // A kept surface has no light of its own any more.
                    if((angle->slotted || angle->neutralOnly) && (call.lightW || call.auxLightW) && !stable) continue;
                    const uint64_t indices=uint64_t(call.count)*call.instanceCount;
                    ++submission_.historyCandidates;
                    submission_.historyIndices+=indices;
                    if(survey) {
                        const auto& box=survey->items[angle->slotted ? call.slot : &call-packet.data()].extent;
                        if(box.valid()) {
                            ++submission_.historyMeasured;
                            if(!lens || std::memcmp(lens,&call.source,sizeof(ClipSource))) {
                                lens=&call.source;
                                planes.set(*lens,eye,pose);
                            }
                            if(planes.outside(box)) {
                                ++submission_.outside;
                                submission_.outsideIndices+=indices;
                                continue;
                            }
                            // A dynamic resolution level leaves out kept scenery that looks small from this eye.
                            if(smallInEye(planes,box,smallest,eye.left,eye.right,eye.down,eye.up)) {
                                ++submission_.leftOut;
                                continue;
                            }
                        } else if(angle->slotted && expired) continue;
                    }
                }
#ifdef GW2VR_FRAME_AUDIT
                if(omitRestored && (fieldsOnly ? call.generated :
                                    (call.singlePlacement || call.splitVertices || call.vertexMap.texture))) {
                    ++submission_.omitted;
                    continue;
                }
#endif
                if(updateBackdrop && call.surface && !call.interval &&
                   (call.screenInputs&Material::background) && call.backgroundVersion>sceneVersion) {
                    sceneVersion=call.backgroundVersion;
                    if(painted) {
                        refreshBackground();
                        previous=nullptr; // Restore t14 even when the two bindings match.
                    }
                }
                // A culled draw changes no state. Compare the next retained
                // mesh against the last one actually submitted. Using the
                // adjacent delta across a gap risks inheriting the wrong
                // binding, and forcing every slot costs more than the skip.
                // No colour target in the planar depth pass. Keep pixel
                // programs which can change coverage (e.g. foliage), and
                // rebind fully after an omitted set of pixel resources.
                const bool depthOnly=(boom || reflected || measureTransmission || labelled) && call.fixedCoverage;
                const bool transition=(reflected || measureTransmission || labelled) && previous &&
                                      previous->fixedCoverage!=call.fixedCoverage;
                // Reuse the same comparison across interleaved primary,
                // refraction and effect draws. Interval samples may change
                // the camera even if the two clip sources are identical.
                bool compareGap=!privateDepth && !reflected && !call.interval &&
                                previous && !previous->interval;
#ifdef GW2VR_TEST_VISIBILITY
                if(ordinaryReplay) compareGap=false;
#endif
                Changes afterGap;
                const auto& c=!reuseState || !previous || transition ? full :
                    previous+1==&call ? call.changes :
                    compareGap ? (afterGap=compareBindings(*previous,call)) : full;
                const auto* particle=movingEffects && call.surface && !merged ? particles_.lookup(call.particle):nullptr;
                if(effectsOnly && call.particle.group) ++submission_.particleCalls;
                auto updated=refreshPose && !merged ?
                    animation_.lookup(call.animationSlot,call.animationBytes) : PoseContinuity::Binding{};
                if(updated && projected && call.authored && !call.rider && !call.animatedVertices &&
                   !call.skinned && !particle && !tagSource && !animation_.priority(call.animationSlot)) {
                    const auto* row=animation_.stationaryRows(call.animationSlot,call.animationBytes,updated);
                    if(projections_.unchanged(call.projected,row,call.animationBytes)) updated={};
                }
                ID3D11Buffer* stream=nullptr;
                if(updated && (call.animatedVertices || updated.slice->vertexBytes)) {
                    if(call.animatedVertices==updated.slice->vertexBytes) stream=animation_.stream(*updated.slice);
                    if(!stream) updated={};
                }
                // The normal binding deltas describe the original scene.
                // Consecutive updates can belong to different camera
                // samples when only part of a pose was refreshed.
                const bool rides=ride && call.rider && !merged && !particle && !updated;
                const auto* refreshedCamera=particle?particles_.camera():rides?ride:updated.camera;
                const bool retarget=priorPose!=refreshedCamera;
                const bool paired=!merged && !labelled && (tagSource || updated || rides) && call.paired &&
                                  poses_.records(call.poseTag,tagSource);
                const bool direct=projected && !merged && !updated && !rides && !paired && call.projected.count;
                const bool switchProjection=direct!=priorProjection;
                // Alternating raster modes must not force a matrix upload
                // per draw. On the first mismatch fall back to hardware
                // winding until the next naturally different transform.
                const bool changeTransform=c.transform || retarget || switchProjection;
                const bool mixed=windingBound && windingBound!=winding(call.rasterIndex);
                if(!direct && (changeTransform || mixed)) {
                    MaterialTransform transform{};
                    auto& matrix=transform.clip;
                    if(reflected) {
                        if(!reflectionClipMatrix(call.source,*reflected,matrix)) continue;
                    } else {
                        const auto* transformPose=refreshedCamera ? refreshedCamera :
                            call.interval ? &intervals_[call.interval-1].toCurrent : &pose;
#ifdef GW2VR_FRAME_AUDIT
                        // Give actual animation draws a known lateral lead over
                        // the reference, in metres, on the private device only.
                        CameraDelta displaced{};
                        if(updated && PoseCoverage::motionControl()) {
                            displaced=*transformPose;
                            displaced.translation[0]+=.36f;
                            transformPose=&displaced;
                        }
#endif
                        if(!eyePointMatrix(call.source,eye,matrix,transformPose)) continue;
                        transform.depth[2]=call.source.zScale;
                        transform.depth[3]=call.source.zBias;
                        const float k=.08f*call.source.unitsPerMeter/call.source.zBias;
                        // Convert the source's constant forward-Z offset to
                        // eye reversed-Z units. Never bias the position itself.
                        if(call.sourceDepthBias) for(unsigned j=0;j<16;j+=4)
                            matrix[j+2]+=k*call.sourceDepthBias*matrix[j+3];
                    }
                    if(toAvatar) avatarMatrix(call.source,*toAvatar,transform.avatar);
                    if(rolling && comparePrimary) {
                        auto& primary=transform.primary;
                        avatarMatrix(call.source,pose,primary);
                        for(unsigned row=0;row<16;row+=4) {
                            primary[row]/=referenceLens_.tanX;
                            primary[row+1]/=referenceLens_.tanY;
                        }
                        primary[11]=angle && angle->slotted && still_.mayHide() ? 1.f : 0.f;
                    }
                    if(clipHistory) {
                        // Even at the smallest supported size this exceeds
                        // rasterizer vertex snapping and projection roundoff.
                        windingBound=changeTransform?winding(call.rasterIndex):0;
                        transform.primary[3]=windingBound*tolerance;
                        // For a near-forward packet that alternates raster
                        // states, hardware clipping alone is cheaper.
                        // Keep the plane checks for side and rear views.
                        transform.primary[7]=mixed && !changeTransform && pose.rotation[8]>.8f ? 0.f : 1.f;
                    }
                    if(integratedSky && effectsOnly && !privateDepth && call.surface && !call.interval) {
                        transform.depth[0]=1.f;
                        transform.depth[1]=SurfaceDepth::clipTolerance;
                    }
                    ctx->UpdateSubresource(transform_.Get(),0,nullptr,&transform,0,0);
                    ++submission_.transformUploads;
                    ++calls.uploads;
                }
                auto* nextBlend=call.capturedBlend?call.capturedBlend.Get():blend_[unsigned(call.overlay)].Get();
                if(markLive && call.overlay==OverlayBlend::None) nextBlend=markLive.opaque(call.lendsLight());
                if(call.overlay!=overlay || nextBlend!=activeBlend) {
                    overlay=call.overlay;
                    activeBlend=nextBlend;
                    ctx->OMSetBlendState(activeBlend,nullptr,~0u);
                    ++calls.blends;
                }
                // Read-only effects can share a blend equation and still
                // disagree on fragments coplanar with an opaque surface.
                auto* nextDepth=overlay==OverlayBlend::None ? opaqueDepth :
                                (call.strictDepth?strictOverlayDepth_.Get():overlayDepth_.Get());
                // REPLACE runs only when the original material survived
                // clipping, alpha test and depth. A nearer static surface
                // must also erase the previous label.
                if(tagSource && !call.surfaceLight) nextDepth=sourcePose_.write();
                if(labelled) nextDepth=labelled->to.write();
                const UINT tag=tagSource || labelled?call.poseTag:0;
                if(nextDepth!=activeDepth || tag!=activeTag) {
                    activeDepth=nextDepth;
                    activeTag=tag;
                    ctx->OMSetDepthStencilState(activeDepth,tag);
                    ++calls.other;
                }
                // A barrier may be one-sided in the main camera view.
                const auto raster=boom?0u:call.rasterIndex;
                if(raster!=currentRaster) {
                    currentRaster=raster;
                    ctx->RSSetState(raster_[currentRaster].Get());
                    ++calls.other;
                }
                const bool bindStreams=c.streams || stream || priorStream || particle || priorParticle;
                if(bindStreams) {
                    ID3D11Buffer* streams[]={particle?particles_.buffer():stream?stream:call.vb.Get(),call.perInstance.Get()};
                    const UINT strides[]={call.stride,call.instanceStride};
                    const UINT offsets[]={particle?particle->vertex:stream?updated.slice->vertexOffset:call.vbOffset,call.instanceOffset};
                    ctx->IASetVertexBuffers(0,c.instances?2:1,streams,strides,offsets);
                }
                if(particle) ctx->IASetIndexBuffer(particles_.buffer(),DXGI_FORMAT_R16_UINT,particle->index);
                else if(c.index || priorParticle) ctx->IASetIndexBuffer(call.ib.Get(),DXGI_FORMAT_R32_UINT,0);
#ifdef GW2VR_TEST_INDEX_PAGES
                submission_.indexBinds+=particle || c.index || priorParticle;
#endif
                if(c.layout) ctx->IASetInputLayout(call.layout.Get());
                if(c.vs) ctx->VSSetShader(call.vs.Get(),nullptr,0);
                if(call.vertexMap.texture || boundMap) {
                    const auto* next=call.vertexMap.texture?&call.vertexMap:nullptr;
                    submission_.bindingCalls+=VertexBinding::switchTo(ctx,boundMap,next);
                    boundMap=next;
                }
                const bool changeBuffer=direct ?
                    (!previous || !reuseState || switchProjection || previous->projected.first!=call.projected.first) :
                    (c.vertexConstants || updated || retarget || switchProjection || particle || priorParticle);
                if(direct) {
                    if(changeBuffer) ranged->VSSetConstantBuffers1(0,1,&projected,&call.projected.first,&call.projected.count);
                    ++submission_.direct;
                } else if(particle) {
                    particles_.bind(ranged.Get(),*particle,*call.particle.group);
                    ++submission_.particleUpdates;
                    submission_.particleElements+=particle->count;
                    submission_.particleOrdinal=particles_.ordinal();
                    submission_.particleTime=particles_.time();
                } else if(updated) {
                    animation_.bind(ranged.Get(),*updated.slice);
                    submission_.moved.add(call.poseTag);
                    ++submission_.refreshed;
                    submission_.skinUpdates+=call.skinned;
                    submission_.poseOrdinal=animation_.ordinal();
                    submission_.poseScene=animation_.sceneId();
                    submission_.poseTime=animation_.captured();
                } else if(changeBuffer) {
                    if(call.ranges.count[0])
                        ranged->VSSetConstantBuffers1(0,1,call.cb.GetAddressOf(),call.ranges.first,call.ranges.count);
                    else ctx->VSSetConstantBuffers(0,1,call.cb.GetAddressOf());
                }
                if(rides && !effectsOnly && !transmission) submission_.moved.add(call.poseTag);
                if(call.rider && !merged && (refreshPose || ride)) submission_.spread.add(bool(updated),rides,
                    animation_.miss(call.animationSlot,updated));
                const bool changeGS=direct ? (!previous || switchProjection || !reuseState) : (c.gs || switchProjection);
                auto* gs=direct?nullptr:call.gs.Get();
#ifdef GW2VR_FRAME_AUDIT
                if(historyProgram && gs && call.historyGS && gs!=call.historyGS.Get()) {
                    gs=call.historyGS.Get();
                    ++historyDraws;
                }
#endif
                if(paired) {
                    poses_.emit(ctx,call.poseTag,tagSource);
                    wrotePairs=true;
                    gs=call.paired.Get();
                }
                const bool setGS=changeGS || paired!=priorPair;
                if(setGS) ctx->GSSetShader(gs,nullptr,0);
                priorPair=paired;
                if(c.ps) ctx->PSSetShader(depthOnly?nullptr:call.ps.Get(),nullptr,0);
                if(!depthOnly && c.textures.head.count && (!untextured || !previous || !reuseState)) {
                    const auto bindTextures=[&](Span span) {
                        ID3D11ShaderResourceView* srvs[16]{};
                        View keepAux;
                        if(!untextured) for(UINT i=0;i<span.count;++i) {
                            const UINT slot=span.first+i;
                            srvs[i]=call.textures[slot].Get();
                            if(call.screenInputs&(1u<<slot)) {
                                srvs[i]=slot==12?softDepth:slot==10?transmission->reflection:background;
                                continue;
                            }
                            if(stable && ((slot==14 && call.lightW) || (slot==13 && call.auxLightW))) {
                                const UINT sw=slot==13?call.auxLightW:call.lightW;
                                const UINT sh=slot==13?call.auxLightH:call.lightH;
                                if(neutralW!=sw || neutralH!=sh) {
                                    neutralW=sw;
                                    neutralH=sh;
                                    substitute=stable->get(ctx,neutralW,neutralH);
                                }
                                srvs[i]=substitute;
                                if(slot==13 && call.lightW && (sw!=call.lightW || sh!=call.lightH)) keepAux=substitute;
                                if(substitute) ++submission_.neutralBinds;
                            }
                        }
                        ctx->PSSetShaderResources(span.first,span.count,srvs);
                        submission_.textureSlots+=span.count;
                        ++submission_.bindingCalls;
                        ++calls.textures;
                        calls.slots+=span.count;
                    };
                    bindTextures(c.textures.head);
                    if(c.textures.tail.count) bindTextures(c.textures.tail);
                }
                if(!depthOnly && c.samplers.head.count) {
                    const auto bindSamplers=[&](Span span) {
                        ID3D11SamplerState* samplers[16];
                        for(UINT i=0;i<span.count;++i) samplers[i]=call.samplers[span.first+i].Get();
                        ctx->PSSetSamplers(span.first,span.count,samplers);
                        submission_.samplerSlots+=span.count;
                        ++submission_.bindingCalls;
                        ++calls.other;
                    };
                    bindSamplers(c.samplers.head);
                    if(c.samplers.tail.count) bindSamplers(c.samplers.tail);
                }
                if(!depthOnly && !particle && (c.pixel.count || priorParticle)) {
                    // A moving particle substitutes b0. Restore all slots
                    // after it, even if its captured ranges look unchanged.
                    auto span=priorParticle?full.pixel:c.pixel;
                    // A screen-space material overrides b0. Bind that slot
                    // once, without first installing an unused game buffer.
                    if(auto& v=call.viewport;v && !span.first) {
                        v->set(ctx,w,h);
                        ctx->PSSetConstantBuffers(0,1,v->gpu.GetAddressOf());
                        ++submission_.bindingCalls;
                        ++calls.constants;
                        ++span.first;--span.count;
                    }
                    if(span.count) {
                        ID3D11Buffer* constants[4];
                        for(UINT i=0;i<span.count;++i) constants[i]=call.constants[span.first+i].Get();
                        if(call.ranges.count[0])
                            ranged->PSSetConstantBuffers1(span.first,span.count,constants,
                                call.ranges.first+1+span.first,call.ranges.count+1+span.first);
                        else ctx->PSSetConstantBuffers(span.first,span.count,constants);
                        ++submission_.bindingCalls;
                        ++calls.constants;
                    }
                }
#ifdef GW2VR_EYE_AUDIT
                if(ownership) ownership->bind(ctx,call,merged);
#endif
                UINT submitted=1;
                if(call.perInstance) {
                    const bool extend=call.extraInstances && includeMerged && !merged && !privateDepth &&
                        instanceTime_>=call.oldestInstance &&
                        instanceTime_-call.oldestInstance<=scenery::InstancePlan::lifetime;
                    const auto n=call.instanceCount+(extend?call.extraInstances:0);
                    ctx->DrawIndexedInstanced(call.count,n,call.firstIndex,0,0);
                    submitted=n;
                }
                else if(particle) ctx->DrawIndexed(particle->count,0,0);
                else ctx->DrawIndexed(call.count,call.firstIndex,0);
#ifdef GW2VR_MOTION_AUDIT
                if(!particle && !depthOnly && call.count && submitted && call.animationSlot && call.animationSlot<PoseBlend::slots) {
                    submission_.actorDrawn[call.animationSlot]=true;
                    if(updated) (updated.retained?submission_.actorHeld:submission_.actorSlots)[call.animationSlot]=true;
                }
#endif
                const bool eligible=direct && !particle && call.authored;
#ifdef GW2VR_FRAME_AUDIT
                if(directions) {
                    submission_.reserved=normalRows_.size();
                    submission_.submitted+=eligible;
                    if(eligible) submission_.drawnInstances+=submitted;
                    if(call.perInstance) {
                        if(merged) submission_.mergedInst+=submitted;
                        else submission_.ordinary+=submitted;
                    }
                }
#endif
                if(collect && eligible && normalCount<NormalMatch::limit)
                    visible[normalCount++]={&call,submitted};
                submission_.placed+=call.singlePlacement;
                submission_.split+=call.splitVertices;
                submission_.mapped+=bool(call.vertexMap.texture);
#ifdef GW2VR_FRAME_AUDIT
                submission_.generated+=call.generated;
                submission_.sharedFields+=bool(call.vertexMap.lease);
                if(trace && effectsOnly) trace->drawn(ctx,call);
                if(!merged && call.skinned && submission_.samples<submission_.actors.size() &&
                   call.primaryOrdinal<32767) {
                    uint64_t encoded=2*call.primaryOrdinal+bool(updated);
                    if(updated.retained) {
                        // Low 16 bits stay compatible with the original audit.
                        // The upper fields identify the actual old constants,
                        // even for poses that share a millisecond timestamp.
                        static_assert(AnimationFrame::lifetime<255);
                        const auto* sample=animation_.sample(call.animationSlot);
                        const auto gap=sample->time-updated.time;
                        encoded|=(gap+1)<<16;
                        encoded|=uint64_t(sample->scene-updated.scene)<<24;
                        encoded|=uint64_t(updated.ordinal)<<25;
                    }
                    submission_.actors[submission_.samples++]=encoded;
                }
#endif
                if(!depthOnly && !merged && !privateDepth && !labelled) call.witness.issue(ledger::eyeIndex);
                if(!merged && call.animationSlot && animation_.priority(call.animationSlot)) {
                    const auto group=animation_.group(call.animationSlot);
                    submission_.player.note(group,call.animatedVertices!=0,updated?updated.time:0,updated.retained);
                    if(group && updated) {
                        ++submission_.groupMoved;
                        submission_.groupTagged+=call.poseTag!=0;
                    }
                }
                if(!merged) submission_.skinned+=call.skinned;
                priorPose=refreshedCamera;priorStream=stream!=nullptr;priorParticle=particle!=nullptr;
                priorProjection=direct;
                submission_.bindingCalls+=bindStreams+c.index+c.layout+c.vs+changeBuffer+changeGS+c.ps;
                ++submission_.draws;
                // What the driver was asked, by kind (src/DriverCalls.h).
                ++calls.draws;
                calls.programs+=c.vs || setGS || c.ps;
                calls.constants+=changeBuffer+bool(particle);
                calls.other+=bindStreams+c.index+c.layout;
                submission_.geometry+=gs!=nullptr;
                submission_.indices+=uint64_t(particle?particle->count:call.count)*(call.perInstance?call.instanceCount:1);
                if(overlay!=OverlayBlend::None) {++submission_.supplemental;painted=true;}
                if(merged) ++submission_.merged;
                previous=&call;
            }
            if(wrotePairs) ctx->SOSetTargets(0,nullptr,nullptr);
            if(boundMap) submission_.bindingCalls+=VertexBinding::switchTo(ctx,boundMap,nullptr);
        };
        submit(draws_,CameraDelta{{1,0,0,0,1,0,0,0,1},{}},nullptr);
#if defined(GW2VR_SIM_WALK) && defined(GW2VR_SIM_EYE_PAIRS)
        if(diagnosticPrimaryDepth && !effectsOnly && !reflected && !privateDepth && !tagSource) {
            Ptr<ID3D11Resource> depth;
            z_->GetResource(&depth);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->CopyResource(diagnosticPrimaryDepth,depth.Get());
            ctx->OMSetRenderTargets(1,&rt,z_.Get());
        }
#endif
        if(includeMerged) for(size_t i=0;i<saved_.used;++i)
            submit(saved_.angles[i].draws,saved_.angles[i].transform,&saved_.angles[i]);
        if(comparePrimary) ctx->GSSetShaderResources(0,1,&measuredZ);
        if(includeMerged) for(auto shelf=still_.shelves().rbegin();shelf!=still_.shelves().rend();++shelf)
            if(shelf->visible) submit(shelf->draws,shelf->transform,&*shelf,shelf->maskAvatar ? &shelf->toAvatar : nullptr,
                                      shelf->locatedExpired,true);
        if(includeMerged) for(size_t i=0;i<rolling_.used;++i) {
            const auto& frame=rolling_.frames[i];
            if(frame.visible) submit(frame.draws,frame.transform,&frame,frame.maskAvatar ? &frame.toAvatar : nullptr,
                                     frame.locatedExpired,true);
        }
        if(comparePrimary) {
            ID3D11ShaderResourceView* clear=nullptr;
            ctx->GSSetShaderResources(0,1,&clear);
        }
        if(activeBlend || overlay!=OverlayBlend::None || tagSource || labelled) {
            ctx->OMSetBlendState(nullptr,nullptr,~0u);
            ctx->OMSetDepthStencilState(depthState_.Get(),0);
        }
        ID3D11ShaderResourceView* blank[16]{};
        ctx->PSSetShaderResources(0,16,blank);
        ctx->GSSetShader(nullptr,nullptr,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        if(normalCount) {
            *directions=eyeNormals_.draw(device_.Get(),ranged.Get(),w,h,opaqueTarget,normalRows_.upload(ctx,eye),
                                         visible,normalCount,raster_);
            ctx->OMSetDepthStencilState(depthState_.Get(),0);
        }
        if(destination) {
            ctx->CopySubresourceRegion(destination.Get(),0,0,0,0,encoded_.Get(),0,nullptr);
            ++submission_.eyeCopies;
        }
        // Only the opaque submission starts its own count. Supplemental
        // passes accumulate into it and must never publish it again.
        if(includeMerged && submission_.leftOut)keptLeftOut.fetch_add(submission_.leftOut,std::memory_order_relaxed);
        DriverCalls::add(calls);
        const auto issueMs=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        submission_.cpuMs+=issueMs;
#ifdef GW2VR_MOTION_AUDIT
        auto& counts=vr::audit::updateCost;
        ++counts.eyePasses;
        counts.ms(counts.issue,issueMs);
        counts.eyeDraws+=submission_.draws-startDraws;
#endif
    }
};
}
