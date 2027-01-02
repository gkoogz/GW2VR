#pragma once
#include "SolidCount.h"
#include "LateImage.h"
#include "StereoGpuTime.h"
#include "../src/LiveSwitch.h"
#include "../src/DynamicLevels.h"
#include "CapturedBatch.h"
#include "BoomProbe.h"
#include "SceneClock.h"
#include "StereoPacing.h"
#include "NativeStereo.h"
#include "WorldStereo.h"
#include "SurfaceReplay.h"
#include "LitStereo.h"
#include "EdgeSmooth.h"
#include "TargetOutline.h"
#include "SceneAngles.h"
#include "Heading.h"
#include "SceneGate.h"
#include "WalkingPosition.h"
#include "OrbitCapture.h"
#include "CasterLayer.h"
#include "ConeOverlap.h"
#include "PointerPress.h"
#include "PointerPresentation.h"
#include "HudDraw.h"
#include "WorldSurface.h"
#include "ScenePictures.h"
#include "WorldObserver.h"
#include "WorldParity.h"
#ifdef GW2VR_MOTION_AUDIT
#include "MotionLayers.h"
#include "PrepareAhead.h"
#include "PairRoom.h"
#endif
#ifdef GW2VR_TEST_SCENE_JOB
#include "ScenePromise.h"
#include "SceneReference.h"
#endif
#ifdef GW2VR_EYE_AUDIT
#include "EyeAudit.h"
#endif
#include <functional>
#include <future>
#include <chrono>
#include <cmath>
#include <limits>

namespace vr {struct NameCoverTest;struct MapHandoffTest;struct TargetOutlineTest;} // in MaterialTests

namespace vr::lab {
// This runs only in the opt-in lab. The private OpenXR D3D device permits
// multithreaded creation. Its immediate context stays on the XR worker.
inline std::atomic<bool> show{}, discard{}, panorama{};
inline std::atomic<bool> retired{};
inline std::atomic<bool> basicGeometry{};
inline constexpr unsigned solidSurfaces=3;
inline std::atomic<bool> recoverSurfaces{true};
inline std::atomic<bool> smoothCharacters{true}; // fill the time between two poses
inline std::atomic<unsigned> sceneryLimitMiB{scenery::SceneryBudget::base};
inline std::atomic<scenery::LightingRate> lightingRate{scenery::LightingRate::EveryFrame};
inline std::atomic<bool> keepScenery{}; // still scenery beyond the game's picture
#ifdef GW2VR_RIG
// Rig only: "flag keep-scenery 1" keeps it whatever the setting says. Starts off.
inline LiveSwitch keepSceneryTest{"keep-scenery"};
inline const bool keepSceneryStartsOff=LiveSwitch::set("keep-scenery",false);
// Rig only: "flag smooth-motion 1" fills the time between two poses whatever the
// owner's setting says, which stays untouched. Starts off.
inline LiveSwitch smoothMotionTest{"smooth-motion"};
inline const bool smoothMotionStartsOff=LiveSwitch::set("smooth-motion",false);
#endif
// Soften the staircases on edges of the finished world, as the game does
// on the monitor. The counts say whether that really happened.
inline std::atomic<unsigned long long> edgesSmoothed{},edgesRefused{};
// The outline around the figure under the pointer (TargetOutline.h), for the
// log: scenes measured, scenes whose line was taken off, eyes that got one,
// marked pixels of the last measurement, those that labelled draws explain,
// draws labelled in an eye, failures.
inline std::array<std::atomic<unsigned>,7> outlineCounts{};
// Of the smoothed pictures, those that were smoothed at the smaller size
// of the world, before they were enlarged for the headset.
inline std::atomic<unsigned long long> edgesBeforeEnlarging{};
inline std::atomic<bool> scanAllPixels{true};
// Keep the previous scene while the draws of a new one dispute its camera.
// Off, because a scene that is never displayed breaks the chain of poses:
// characters would hold still for one more scene and then jump. Disputed
// scenes are counted for the log either way. Only tests turn this on.
inline std::atomic<bool> withholdDisputed{false};
struct SurfaceReport {
    unsigned id{},eligible{},unknown{},staged{},inputs{},fitted{},prepared{},failed{};
    ULONGLONG adoptedAt{};
    // The last complete scene that arrived, including a withheld one. For
    // steering only. The age of the picture still counts from adoptedAt.
    ULONGLONG progressedAt{};
    int left{-1},right{-1};
    bool paired{},dense{},prefetched{};
    unsigned effectsTested{},effectsStaged{},effectsRendered{};
    std::array<unsigned,6> effectsPath{};
    unsigned surfaceCandidates{},surfaceStaged{},surfaceReady{},surfaceSubmitted{};
    std::array<unsigned,SurfaceRefusal::Reasons> surfaceRefused{};
    // Of the surfaces drawn in the eyes: those the add-on draws again with
    // their own picture (nativeReady), and those that only mark where the
    // game's picture changed, by the reason they cannot be drawn again.
    unsigned stateFallback{},materialFallback{},linkFallback{},nativeReady{};
    SourceProjection projection{};
    unsigned fxSeen{},fxDraws{},fxAdd{},fxSolid{},fxStart{},eyeMode{},neutralBinds{};
    bool fxSingle{};
    HRESULT fxResult{};
    unsigned fxReadOnly{},fxBlendable{},fxEligible{};
    unsigned marksRead{};
#ifdef GW2VR_FRAME_AUDIT
    unsigned captureLane{};
#endif
    // Private pictures made since the start for the marks and for the pair
    // around the see-through pass. Steady once every lane has its own.
    unsigned picturesMade{};
    unsigned markRuns{},markDraws{};
    std::array<unsigned,GroundMarks::Refusals> markRefused{};
    bool fxSent{},fxRead{};
    bool fxLoaded{},fxLeft{},fxRight{};
    int fxPixels[2]{-1,-1};
    LitStereo::SkyEvidence sky{};
    bool dome{};
    SceneClock::Sample sceneClock{};
    StereoFraming::Aim aim{};
};
inline std::atomic<SurfaceReport> surfaceReport{};
inline std::atomic<unsigned> draws{}, shown{}, failed{}, shading{solidSurfaces}, ageMs{};
inline std::atomic<bool> atmosphere{false},rememberTurns{},mergeFull{};
inline std::atomic<unsigned> angles{},historyViews{},historyDraws{};
// A single primary packet bridges a completed manual sweep into walking.
// Only the display worker switches modes, after both eyes finish the old pair.
inline std::atomic<unsigned> walkPacket{},surveyViews{};
inline std::atomic<float> walkAdvance{0.f};
inline std::atomic<bool> followPosition{};
inline std::atomic<bool> followAvatar{},avatarActive{};
inline std::atomic<ConeOverlap::Reading> coneReading{ConeOverlap::Reading{}};
// The locked observer's world yaw, in XR radians (positive to the left).
// Read only while avatarActive, and reject a reset between the two loads.
inline std::atomic<float> observerYaw{std::numeric_limits<float>::quiet_NaN()};
inline std::atomic<unsigned> shadowLayers{};
inline std::atomic<float> avatarMargin{};
inline std::atomic<float> fittedBack{},fittedHeight{},sourceFov{};
inline std::atomic<PointerPress::Report> pointerPresses{};
inline std::atomic<OrbitSample> wheelOrbit{}; // coherent absolute wheel sample for both eyes
inline std::atomic<float> offCameraLight{.15f};
inline std::atomic<float> orbitMetres{},closer{};
inline std::atomic<bool> liveFront{},frontHeld{},frontStopped{};
inline std::atomic<bool> levelHorizon{true};
inline std::atomic<bool> hasLighting{}, continuous{}, extendSky{true};
// Draw a world of full size into the add-on's own picture (see Eyes::ownPicture).
inline std::atomic<bool> ownWorld{true};
inline std::atomic<unsigned> staleAfterMs{650};
// Last sequence belonging to the previous uninterrupted view of the map.
inline std::atomic<unsigned> mapThrough{};
inline std::atomic<ULONGLONG> mapPauseTime{};
inline unsigned maxAge(int refreshHz) {
    return std::max(650u,1000u/unsigned(std::max(1,refreshHz))+250u);
}

// A healthy capture stream can arrive late under GPU contention. Distinguish
// time in transit from time with no new scene. Allow only a previously live
// view to bridge the gap. Input and camera feedback keep the shorter limit.
struct SceneContinuity {
    uint64_t generation{};
    void reset() noexcept {generation=0;}
    bool bridge(bool enabled,uint64_t current,bool late,uint64_t capture,
                uint64_t adopted,uint64_t now) noexcept {
        if(!enabled || !current || !capture || !adopted || adopted<capture || now<adopted) {
            reset();
            return false;
        }
        if(!late) {
            generation=current;
            return false;
        }
        // Bound both a stuck importer and a backlogged producer. Redrawing
        // a scene for another pose never renews either timestamp.
        if(current!=generation || now-adopted>=1000 || now-capture>=2000) {
            reset();
            return false;
        }
        return true;
    }
};

// The game lost the Windows foreground. Written by the headset worker.
inline std::atomic<bool> backgroundGame{};
// False while another program has the graphics card, and shortly after.
inline std::atomic<bool> ownLoad{true};
// Age of the scene on display while the world has its own thread, or -1.
// ageMs is then only as new as the last pair that was started, although the
// headset goes on showing that pair. Written by the headset worker.
inline std::atomic<int> displayedAgeMs{-1};
inline unsigned steeringAge() noexcept {
    const int displayed=displayedAgeMs.load();
    return displayed<0?ageMs.load():unsigned(displayed);
}
// A game in the background delivers older scenes. Show those rather than
// change between the live view, a held one and the flat picture. Display
// only: they are treated as late, which keeps pointer and steering off.
struct BackgroundAge {
    static constexpr unsigned limitMs=1500;
    static constexpr uint64_t settleMs=2000;
    uint64_t seen{};
    unsigned limit(bool background,unsigned ordinary,uint64_t age,uint64_t now) noexcept {
        if(background)seen=now;
        // Once back in front, wait for the first scene of ordinary age.
        else if(age<=ordinary || now-seen>=settleMs)seen=0;
        return seen ? std::max(ordinary,limitMs) : ordinary;
    }
};

// Retiring a capture can free thousands of buffers and texture leases.
// Keep this off the presentation path, and never allow a queue to grow.
// Only CPU-side data crosses this boundary, after the renderer has stopped
// reading it. Waiting is permitted only during final shutdown.
class RetiredBatch {
    std::future<void> release_;
public:
    bool ready() {
        if(!release_.valid()) return true;
        if(release_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return false;
        release_={};
        return true;
    }
    void handoff(std::shared_ptr<CapturedBatch> batch) noexcept {
        if(!batch) return;
        try {
            if(!ready()) return; // previous cleanup busy, free this one inline
            release_=std::async(std::launch::async,[packet=std::move(batch)]() mutable {packet.reset();});
        } catch(...) {} // No thread-pool capacity. Destruction still releases the entire packet.
    }
};

class Eyes {
    friend struct vr::NameCoverTest;
    friend struct vr::MapHandoffTest;
    friend struct vr::TargetOutlineTest;
    RetiredBatch retiredBatch_,withheldBatch_;
    std::atomic<float> buildMs_{}; // the last builder's own time; declared before pending_ to outlive the builder
#ifdef GW2VR_MOTION_AUDIT
    audit::SceneDelivery intakeClock_{},displayClock_{};
#endif
#ifdef GW2VR_EYE_AUDIT
    std::atomic<ULONGLONG> auditFinished_{}; // must outlive the builder
#endif
    // Only one build can be pending. Keep verified, device-independent
    // material links through scene retirement and map transitions.
    std::shared_ptr<MaterialLinkCache> programs_=std::make_shared<MaterialLinkCache>();
#ifdef GW2VR_TEST_SCENE_JOB
    audit::ScenePromise<NativeStereo> pending_;
    audit::SceneReference neutralJob_;
#else
    std::future<std::unique_ptr<NativeStereo>> pending_;
#endif
    struct BuildScene {
        Microsoft::WRL::ComPtr<ID3D11Device> dev;
        ClipSource clip;
        std::shared_ptr<MaterialLinkCache> programs;
        std::shared_ptr<SurfacePages> positions;
        NativeStereo::LightViews lights;
        std::shared_ptr<CapturedBatch> batch;
        std::unique_ptr<NativeStereo> old;
        std::atomic<float>* built;
#ifdef GW2VR_EYE_AUDIT
        std::atomic<ULONGLONG>* finished;
#endif
        std::unique_ptr<NativeStereo> operator()(
#ifdef GW2VR_MOTION_AUDIT
            NativeStereo::PreparedPages* pages=nullptr,double prefixMs=0
#endif
        ) {
            const auto from=monotonicMs();
            auto result=old ? std::move(old) : std::make_unique<NativeStereo>();
            result->keepStill=keepScenery.load();
#ifdef GW2VR_RIG
            result->keepStill=result->keepStill || keepSceneryTest.on();
#endif
            result->init(dev.Get(),batch->draws,batch->mesh,std::move(lights),true,&batch->surfaces,clip,
                         &batch->between,positions.get(),std::move(batch->fringe),std::move(programs),
                         std::move(batch->animation)
#ifdef GW2VR_MOTION_AUDIT
                         ,pages
#endif
                         );
            double elapsed=monotonicMs()-from;
#ifdef GW2VR_MOTION_AUDIT
            elapsed+=prefixMs; // active time only, handoff wait is not build work
            audit::motion::costs.finished=monotonicMs();
#endif
            built->store(float(elapsed),std::memory_order_relaxed);
#ifdef GW2VR_EYE_AUDIT
            finished->store(GetTickCount64());
#endif
            return result;
        }
    };
#ifdef GW2VR_MOTION_AUDIT
    using Ahead=audit::PrepareAhead<NativeStereo::PreparedPages,BuildScene,std::unique_ptr<NativeStereo>>;
    Ahead ahead_;
#endif
    std::unique_ptr<NativeStereo> live_, spare_;
#ifdef GW2VR_MOTION_AUDIT
    PoseBlend::ActorSlots actorSlots_[2]{},actorDrawn_[2]{},actorHeld_[2]{};
#endif
#ifdef GW2VR_TEST_SIBLING_AUDIT
    audit::motion::SiblingAudit sibling_;
#endif
    Sample lighting_,nextLight_;
    study::Recorder record_;
    LitStereo lit_;
#ifdef GW2VR_RIG
    SolidCount solidCount;
#endif
    EdgeSmooth edges_;
    TargetOutline outline_;
    ledger::WorldParity parity_;
    SurfaceReplay surfaceReplay_;
    SceneAngles scenes_;
    // Overlapping captures alternate between two sets of shared surfaces.
    std::array<MatchedFrame::Imports,2> imports_,fxImports_;
    std::array<std::array<MatchedFrame::Imports,GroundMarks::limit>,2> markImports_;
    std::array<LightReader,2> lightReader_,reflectionReader_,atlasReader_,normalReader_,comparisonReader_,sunReader_,patternReader_;
    struct SurfaceInputs {
        std::shared_ptr<CapturedBatch> packet;
        std::shared_ptr<StreamTicket> ticket;
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb;
        std::shared_ptr<SurfacePages> positions;
    } pendingSurfaces_;
    std::array<BlockReader,2> blocks_;
    std::array<StreamReader,2> streams_;
    unsigned mode_{};
    bool soften_{},aerial_{},level_{},aligned_{},recover_{};
    bool dense_{};
    SurfaceReport incomingStats_,stats_;
    bool manual_{},history_{},combined_{},overlays_{};
    PairQuality quality_{};
    WalkingPosition offset_{};
    WalkAvatar player_{},nextPlayer_{};
    WalkAnchor walkAnchor_;
    WalkFollow walkFollow_;
    SeatPose seatPose_;
    PanWindow panWindow_{};
#ifdef GW2VR_MOTION_AUDIT
    unsigned panGate_{};
#endif
    BoomProbe boom_;
    ZoomSmoothing zoomSmoothing_;
    bool boomContact_{};
    SeatFit seatFit_;
    StereoFraming optics_{};
    WalkObserver observer_{};
    PointerPress pointerPress_{};
    PointerPresentation presentation_{};
    OrbitSample pairOrbit_{};
    float pairDeskYaw_=DeskTurn::unset;
    ULONGLONG menuThrough_{};
    bool menuActive_{};
    ConeOverlap::Reading leftCone_{};
    CasterHistory casters_;
    NeutralLight stableLight_;
    std::shared_ptr<CapturedBatch> pendingShadow_;
    ULONGLONG pairTime_{};
    scenery::SceneryLight::Request lightingRequest_{};
    uint64_t lightingGeneration_{};
    scenery::SceneryPacing lightPacing_{};
    PlayerPresentation playerPresentation_;
    unsigned shadowPair_{};
    // The complete decision behind the last displayed pair. While the map
    // covers the game its scene can be drawn again at a new head pose.
    // Nothing here reaches input, camera feedback or the producer.
    struct Held {
        unsigned sequence{};
        bool manual{},history{},combined{},overlays{},level{},recover{},dense{},soften{},aerial{};
        unsigned mode{},shadowPair{};
        float advance{},deskYaw=DeskTurn::unset;
        ULONGLONG time{};
        WalkObserver observer{};
        OrbitSample orbit{};
        WalkingPosition offset{};
        Heading heading{};
    } held_{};
    bool replay_{};
    Eye placed_[2];
    // The game's own depth has the bed of a river, not its surface, and that
    // is what it tests names against. Keep the same for each eye.
    Microsoft::WRL::ComPtr<ID3D11Texture2D> solid_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> solidView_;
    bool clear_{}; // the last eye has water or glass in its depth
    void keepSolid(ID3D11DeviceContext* ctx) noexcept {
        Microsoft::WRL::ComPtr<ID3D11Resource> from;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> image;
        if(!live_->depthView())return;
        live_->depthView()->GetResource(&from);
        if(FAILED(from.As(&image)))return;
        D3D11_TEXTURE2D_DESC d{},have{};
        image->GetDesc(&d);
        if(solid_)solid_->GetDesc(&have);
        if(have.Width!=d.Width || have.Height!=d.Height) {
            solid_.Reset();solidView_.Reset();
            Microsoft::WRL::ComPtr<ID3D11Device> device;
            ctx->GetDevice(&device);
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            live_->depthView()->GetDesc(&view);
            if(FAILED(device->CreateTexture2D(&d,nullptr,&solid_)) ||
               FAILED(device->CreateShaderResourceView(solid_.Get(),&view,&solidView_))) {solid_.Reset();return;}
        }
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(solid_.Get(),image.Get());
        clear_=true;
    }
    void resetShadows() {
        pendingShadow_.reset();
        casters_.reset();
        shadowPair_=0;
        shadowLayers=0;
    }
    ULONGLONG liveTime_{},nextTime_{};
    SceneContinuity continuity_;
    BackgroundAge backgroundAge_;
    SceneGate gate_;
    bool delayed_{},pointerReady_{},complete_[2]{};
    // sequence_ identifies the pictures. A cancelled import can finish
    // later while the same picture stays on screen for the entire map.
    // Keep that producer acknowledgement until a new scene replaces it.
    unsigned sequence_{}, building_{}, retiredOnMap_{};
#ifdef GW2VR_EYE_AUDIT
    EyeAudit audit_;
    unsigned coverageSequence_{};
    ULONGLONG auditReceived_{},auditBuild_{};
#endif
    // origin_ is the fixed sweep reference. anchor_ follows only successful
    // front replacements and is the coordinate frame used by the renderer.
    good_render::Camera origin_{},anchor_{},incoming_{};
    CameraDelta originToFront_{{1,0,0,0,1,0,0,0,1},{}};
    Heading heading_;
    static void releaseHeading() {
        avatarActive=false;
        pointerRig.store({});
        presentedPick.store({});
        coneReading.store(ConeOverlap::Reading{});
        observerYaw=std::numeric_limits<float>::quiet_NaN();
    }
    float advance_{};
    StereoPacing::Work::Import lastImport_{};
    double receivedAt_{};
    bool refreshing_{},importedThisFrame_{},deferredToEnd_{};
    // Only the XR thread owns the immediate context. The producer has
    // completed its fence before publishing this single, immutable packet.
    // Import the textures and launch at most one builder per display frame.
    // Visibility and the current pair always change in prepare(), never here.
    void beginImport(ID3D11Device* device,ID3D11DeviceContext* ctx,bool prefetch) {
        if(importedThisFrame_ || pending_.valid() || failed || discard) return;
#ifdef GW2VR_MOTION_AUDIT
        if(!ahead_.drain())return;
#endif
        auto batch=takeBatch();
        if(!batch) return;
        importedThisFrame_=true;
#ifdef GW2VR_TEST_SCENE_JOB
        neutralJob_.cancel();
#endif
        building_=batch->sequence;
        const auto received=receivedAt_=monotonicMs();
#ifdef GW2VR_MOTION_AUDIT
        intakeClock_={building_,batch->began,batch->sealedAt,batch->readAt,batch->publishedAt,received};
#endif
        lastImport_.evidence=batch->evidence;
        if(batch->sealedAt>0 && batch->sealedAt<=batch->readAt &&
           batch->readAt<=batch->publishedAt && batch->publishedAt<=received) {
            lastImport_.fence=float(batch->readAt-batch->sealedAt);
            lastImport_.decode=float(batch->publishedAt-batch->readAt);
            lastImport_.queue=float(received-batch->publishedAt);
            if(batch->began>0 && batch->began<=batch->sealedAt) lastImport_.draw=float(batch->sealedAt-batch->began);
            if(batch->gpuDoneAt>=batch->sealedAt && batch->gpuDoneAt<=batch->readAt) {
                lastImport_.gpu=float(batch->gpuDoneAt-batch->sealedAt);
                lastImport_.pickup=float(batch->readAt-batch->gpuDoneAt);
            }
        }
#ifdef GW2VR_EYE_AUDIT
        eyeState(sequence_,2);
        auditReceived_=GetTickCount64();
        if((building_%3)==0) {
            FILE* log=nullptr;
            if(!fopen_s(&log,GW2VR_AUDIT_DIR "capture.tsv","a") && log) {
                std::fprintf(log,"%u %llu %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n",building_,batch->time,
                    batch->began,batch->sealedAt,batch->readAt,batch->readMs,batch->publishedAt,received,batch->stagingMs);
                std::fclose(log);
            }
        }
#endif
        incomingStats_={};
        incomingStats_.prefetched=prefetch;
        incomingStats_.id=building_;incomingStats_.eligible=batch->eligible;
        incomingStats_.unknown=batch->unknown;incomingStats_.staged=batch->staged;
        incomingStats_.inputs=unsigned(batch->draws.size());incomingStats_.fitted=unsigned(batch->mesh.parts.size());
        incomingStats_.effectsTested=batch->effectsTested;
        incomingStats_.effectsStaged=batch->effectsStaged;
        incomingStats_.effectsPath=batch->effectsPath;
        incomingStats_.surfaceCandidates=batch->surfaceCandidates;
        incomingStats_.surfaceStaged=batch->surfaceStaged;
        incomingStats_.surfaceRefused=batch->surfaceRefused;
        incomingStats_.surfaceReady=unsigned(batch->surfaces.size());
        const auto projection=incomingStats_.projection=SourceProjection::from(batch->mesh);
        incomingStats_.fxSeen=batch->fxSeen;incomingStats_.fxDraws=batch->fxDraws;
        incomingStats_.fxStart=batch->fxStart;
        incomingStats_.fxSingle=batch->fxSingle;incomingStats_.fxResult=batch->fxResult;
        incomingStats_.fxReadOnly=batch->fxReadOnly;incomingStats_.fxBlendable=batch->fxBlendable;
        incomingStats_.fxEligible=batch->fxEligible;incomingStats_.fxSent=bool(batch->fx.color);
        incomingStats_.markRuns=batch->marks.count;incomingStats_.markDraws=batch->marks.draws;
        incomingStats_.markRefused=batch->marks.refused;
#ifdef GW2VR_FRAME_AUDIT
        incomingStats_.captureLane=batch->lane;
#endif
        incomingStats_.fxAdd=batch->fxAdd;incomingStats_.fxSolid=batch->fxSolid;
        refreshing_=liveFront.load() && panorama.load() && !batch->mergeAngle;
        incoming_=batch->camera;
        nextPlayer_=batch->avatar;
        nextLight_={};
        nextTime_=batch->time;
        try {
            stage(10);
            const auto lane=batch->lane&1;
#ifdef GW2VR_MOTION_AUDIT
            Ahead::Permit approval;
            if(audit::motion::prepareAhead && !displays && live_ && !panorama && !refreshing_ &&
               continuous && rememberTurns && followAvatar && !menuActive_ && sequence_>mapThrough.load() &&
               !(withholdDisputed && batch->evidence.fit.conflict) && live_->canPrepareAhead(device)) {
                // Hold a read-only reference to this exact packet through the
                // prefix. Only BuildScene moves fringe/animation, after approval.
                Microsoft::WRL::ComPtr<ID3D11Device> workerDevice=device;
                const bool surfaces=audit::motion::prepareLate && projection && batch->fx.color && batch->fx.colorPair;
                ahead_.start(approval,[workerDevice,batch,surfaces,scratch=live_->takeScratch()]
                             (NativeStereo::PreparedPages& pages) mutable {
                    pages.scratch=std::move(scratch);
                    pages.prepare(workerDevice.Get(),batch->draws,batch->mesh,batch->fringe.instances,
                                  surfaces?&batch->surfaces:nullptr);
                });
            }
            auto& stream=streams_[lane];
            stream.prebuild=streamPrebuild;
            stream.cost={};
#endif
            auto lights=NativeStereo::acquireLights(device,ctx,batch->draws,&lightReader_[lane],&blocks_[lane],&streams_[lane],
                &batch->surfaces,&reflectionReader_[lane],&atlasReader_[lane],&normalReader_[lane],&comparisonReader_[lane],
                &sunReader_[lane],&patternReader_[lane]);
#ifdef GW2VR_MOTION_AUDIT
            if(stream.cost.requested) {
                ++audit::motion::streamRequests;
                if(stream.cost.hit) ++audit::motion::streamHits;
                audit::motion::streamCreateUs+=stream.cost.createUs;
            }
            // takeBatch may have advanced the front to a following packet.
            if(streamPrebuild && std::atomic_load(&queuedBatch)) batchChanged.notify_all();
#endif
            stage(11);
#ifdef GW2VR_EYE_AUDIT
            if((building_%9)==0) {
                FILE* fp=nullptr;
                if(!fopen_s(&fp,GW2VR_AUDIT_DIR "uploads.tsv","a") && fp) {
                    std::fprintf(fp,"%u %llu %u %u %u %u\n",building_,batch->time,
                         unsigned(lights.atlas!=nullptr),unsigned(lights.atlasView!=nullptr),
                         unsigned(lights.view!=nullptr),unsigned(lights.mirror!=nullptr));
                    std::fclose(fp);
                }
            }
#endif
            // The scene's own colour and depth: written into pictures that
            // no scene shows any more (src/ScenePictures.h).
            imports_[lane].keep(switches::scenePictures.on()?4u:0u);
            if(batch->matched.read(device,ctx,nextLight_,&imports_[lane])) {
                Sample effect;
                // The pictures before and after the see-through pass are let go
                // by the separation too: write into the last scene's again.
                fxImports_[lane].reuse(batch->fx.color && batch->fx.colorPair);
                if(batch->fx.color && batch->fx.info.sequence==batch->matched.info.sequence &&
                   batch->fx.read(device,ctx,effect,&fxImports_[lane])) {
                    incomingStats_.fxRead=true;
                    if(batch->fx.colorPair) {
                        nextLight_.opaqueColor=std::move(effect.opaqueColor);
                        nextLight_.surfaceColor=std::move(effect.surfaceColor);
                        // The separation lets go of a mark's two pictures, so the
                        // next scene writes into them again. A run that is no
                        // longer there gives its pictures back.
                        for(unsigned i=0;i<GroundMarks::limit;++i)
                            markImports_[lane][i].reuse(i<batch->marks.count);
                        for(unsigned i=0;i<batch->marks.count;++i) {
                            Sample mark;
                            if(batch->marks.runs[i].info.sequence!=batch->matched.info.sequence ||
                               !batch->marks.runs[i].read(device,ctx,mark,&markImports_[lane][i])) continue;
                            const auto at=nextLight_.marks++;
                            nextLight_.markBefore[at]=std::move(mark.opaqueColor);
                            nextLight_.markAfter[at]=std::move(mark.surfaceColor);
                        }
                        incomingStats_.marksRead=nextLight_.marks;
                        unsigned made=0;
                        for(const auto& both:fxImports_) made+=both.color.made+both.depth.made;
                        for(const auto& runs:markImports_) for(const auto& both:runs) made+=both.color.made+both.depth.made;
                        incomingStats_.picturesMade=made;
                    } else {
                    // Derive the game depth curve from the current
                    // calibrated meshes. Good Render's near and far
                    // planes belong to a different projection.
                    if(projection) {
                        nextLight_.effectColor=effect.world;nextLight_.effectDepth=effect.depth;
                        nextLight_.effectSlope=projection.slope;
                        nextLight_.effectOffset=projection.offset;
                        incomingStats_.fxLoaded=true;
                    }
                    }
                }
                try {
                    lit_.init(device);
                    if(nextLight_.surfaceColor) {
#ifdef GW2VR_EYE_AUDIT
                        nextLight_.auditSource=nextLight_.world;
#else
                        if(auto* log=ledger::observer;log && log->recording && log->recording->pending())
                            nextLight_.auditSource=nextLight_.world;
#endif
                    }
                }
                catch(...) { nextLight_={}; }
            }
            stage(12);
            lastImport_.upload=float(monotonicMs()-received);
#ifdef GW2VR_MOTION_AUDIT
            intakeClock_.uploaded=received+lastImport_.upload;
#endif
            Microsoft::WRL::ComPtr<ID3D11Device> dev=device;
            const bool incomplete=(lights.ticket && !lights.vb) ||
                                  (lights.comparison && !lights.comparisonView);
            // The disputed packet has released its shared surfaces like any
            // other. Its motion history does not depend on the camera, but
            // the poses on display do need every scene in between.
            const bool walking=live_ && shown.load() && show && continuous && rememberTurns &&
                               followAvatar && !panorama && !refreshing_ && !menuActive_ && sequence_>mapThrough.load();
            const bool disputed=gate_.withhold(withholdDisputed && batch->evidence.fit.conflict,GetTickCount64(),
                                               walking?liveTime_:0,staleAfterMs.load());
            lastImport_.evidence.fit.withheld=disputed;
            if(disputed && batch->animation && batch->animation->journal) batch->animation->journal->cut(batch->animation->game);
            if(refreshing_ && live_ && (frontStopped || !nearStart(origin_,incoming_) || incomplete)) {
                rejectFront();
            } else if(live_ && (incomplete || disputed)) {
                // Retain both prior eyes. The rejected ticket forces
                // the producer back to ordinary staging next time.
                nextLight_={};
                importedBatch=building_;
                if(!incomplete) stats_.progressedAt=GetTickCount64();
                // The scene adopted just before can still be on its way out.
                (withheldBatch_.ready()?withheldBatch_:retiredBatch_).handoff(std::move(batch));
            } else {
                if((!panorama || refreshing_) && live_) {
                    if(!spare_) spare_=std::make_unique<NativeStereo>();
                    live_->handOffCache(*spare_);
                }
                if(shadowScenery && !batch->supplement.points.empty()) pendingShadow_=batch;
                if(nextLight_.surfaceColor) pendingSurfaces_={batch,lights.ticket,lights.vb,std::make_shared<SurfacePages>()};
                const auto clip=nextLight_.surfaceColor?projection.clip:ClipSource{};
#ifdef GW2VR_EYE_AUDIT
                auditBuild_=GetTickCount64();
#endif
                BuildScene job{dev,clip,programs_,pendingSurfaces_.positions,
                    std::move(lights),std::move(batch),std::move(spare_),&buildMs_
#ifdef GW2VR_EYE_AUDIT
                    ,&auditFinished_
#endif
                };
#ifdef GW2VR_MOTION_AUDIT
                if(approval)pending_=ahead_.commit(approval,std::move(job));
                else
#endif
                pending_=std::async(std::launch::async,std::move(job));
                if(continuous && (!panorama || refreshing_) && live_) importedBatch=building_;
            }
        } catch(...) {
            pendingShadow_.reset();
            pendingSurfaces_={};
            if(refreshing_ && live_) rejectFront();
            else { failed=building_; nextLight_={}; }
        }
    }
    void rejectFront() {
        nextLight_={};
        frontHeld=true;
        // Release the producer without reporting the rejected packet as
        // shown. Both eyes keep rendering the preceding complete panorama.
        importedBatch=building_;
    }
    // Feed the same versioned local target to both the normal aggregate
    // comparison and the developer's frame-matched reference trace.
    auto originalPass(ID3D11DeviceContext* ctx,NativeStereo& view,const Sample& light,
                      ID3D11ShaderResourceView* before,bool readers) {
        return [this,ctx,&view,&light,before,readers](auto* rt,auto* z,const Eye& camera,
                                                     UINT w,UINT h,auto* scratch) {
            if(readers) view.sourceTransmission(ctx,z,w,h,camera,before,light.depth.Get(),rt);
            view.draw(ctx,rt,w,h,camera,false,true,true,false,&stableLight_,true,
                      NativeStereo::SceneInput::localScratch(scratch),light.depth.Get(),nullptr,nullptr,z);
        };
    }
    bool replaceFront(ID3D11Device* device,std::unique_ptr<NativeStereo>& result) {
        CameraDelta change{},fromOrigin{};
        if(frontStopped || !nearStart(origin_,incoming_) ||
           !relativeCamera(anchor_,incoming_,change) || !relativeCamera(origin_,incoming_,fromOrigin)) return false;
        const bool hadPrimary=lighting_.world && lighting_.depth;
        const bool newPrimary=nextLight_.world && nextLight_.depth;
        if((hadPrimary || scenes_.count()) && !newPrimary) return false;
        // Try lighting on an independent list of private SRVs. The actual
        // move of saved geometry is the last operation allowed to fail.
        auto candidate=scenes_;
        if(scenes_.count()) {
            if(!candidate.rebase(device,nextLight_) || candidate.count()<scenes_.count()) return false;
        } else if(newPrimary) candidate.start(device,nextLight_);
        if(live_->mergedCount() && !result->inheritAngles(*live_,change)) return false;
        scenes_=std::move(candidate);
        spare_=std::move(live_);
        live_=std::move(result);
        lighting_=std::move(nextLight_);
        anchor_=incoming_;
        originToFront_=fromOrigin;
        liveTime_=nextTime_;
        hasLighting=newPrimary || scenes_.count()!=0;
        frontHeld=false;
        return true;
    }
public:
#ifdef GW2VR_MOTION_AUDIT
    StreamPrebuild* streamPrebuild{};
#endif
    void submitted(bool projected) noexcept {
        presentedPick.store(presentation_.take(projected));
    }
    bool orbiting() const noexcept {return pairOrbit_.valid && observer_.valid;}
    void locateOrbit(const Eye& left,const Eye& right,OrbitOffset pivot={}) noexcept {
        if(!orbiting()) return;
        observer_.orbitOffset=pivot;
#ifdef GW2VR_EYE_AUDIT
        const auto control=observer_;
#endif
        const bool applied=observer_.orbit(anchor_,pairOrbit_,left,right);
        if(applied) avatarMargin=observer_.margin;
#ifdef GW2VR_EYE_AUDIT
        audit_.orbit(control.pos,pairOrbit_.reach,pairOrbit_.rise,pairOrbit_.side,applied);
#endif
    }
    bool followsDepth(const good_render::Camera& camera,DepthDrive driver) const noexcept {
        return !replay_ && observer_.follows(camera,driver);
    }
    PointerRig locateHand(const Eye& left,const Eye& right,uint64_t generation) const {
        if(!pointerReady_ || !observer_.valid || delayed_) return {};
        return PointerRig::locate(headSample.read(),left,right,pairDeskYaw_,observer_.pos,
                                  observer_.avatar,orbiting() || observer_.depthCamera==DepthDrive::Head,generation,observer_.tuning);
    }
    bool align(Eye& eye) {
        aligned_=false;
        // WalkObserver already handles the locked level heading in draw().
        if(observer_.valid) return true;
        if(!manual_) {
            // A temporary loss of the avatar still leaves a valid scene
            // camera. Use the same measured desk direction for both eyes.
            if(std::isfinite(pairDeskYaw_)) {
                aligned_=Heading::desk(anchor_,pairDeskYaw_,eye);
                return aligned_;
            }
            if(level_) {
                auto horizontal=anchor_;
                float n=std::hypot(horizontal.front[0],horizontal.front[2]);
                if(n>.01f) {
                    horizontal.front[0]/=n;horizontal.front[1]=0;horizontal.front[2]/=n;
                    horizontal.up[0]=horizontal.up[2]=0;horizontal.up[1]=1;
                    // Lock the azimuth of the first view. Transform from a level
                    // world basis to the actual pitched capture after alignment.
                    if(heading_.align(horizontal,eye)) {
                        aligned_=Heading::level(anchor_,eye);
                        return aligned_;
                    }
                }
            }
            return heading_.align(anchor_,eye);
        }
        // Locked panorama poses start in the original sweep basis, even
        // after hiding, recentering or replacing the primary camera.
        Eye local=eye;
        if(level_) Heading::level(origin_,local);
        Heading locked;
        if(!locked.align(origin_,local) || !locked.align(anchor_,local)) return false;
        eye=local;
        aligned_=true;
        return true;
    }
    // With heading lock disabled the current stereo pair is still valid.
    // Acquire a new heading only at the next pair boundary.
    void unlockHeading() {pairOrbit_={};heading_.reset();walkAnchor_.reset();walkFollow_.reset();seatPose_.reset();seatFit_.reset();boom_.reset();aligned_=false;}
    void recenter() {lit_.forgetScenery();continuity_.reset();releaseHeading();unlockHeading();}
    // A temporary Screen view can drop the source frame. Retain only the
    // neutral heading and wait for a new walking pair on the way back.
    void missingProjection(bool screen,bool lockHeading) {
        continuity_.reset();
        if((screen || menuActive_) && continuous && show && !panorama && !discard && followAvatar && rememberTurns) {
            if(screen) {menuActive_=true;menuThrough_=GetTickCount64();}
            releaseHeading();
            if(!lockHeading) unlockHeading();
            shown=0;
        } else recenter();
    }
    // Called on the XR worker after both eyes have completed. Match the
    // light and material decision to this pair, including optional passes
    // that are intentionally disabled during early calibration.
    bool arrivalMaterialsReady() const noexcept {
        return !overlays_ || mode_!=solidSurfaces || basicGeometry.load() ||
               (stats_.paired && stats_.fxLoaded);
    }
    void optics(StereoFraming value) noexcept {optics_=value;}
    ~Eyes() { draws=shown=ageMs=angles=historyViews=historyDraws=surveyViews=shadowLayers=0;hasLighting=false;releaseHeading();surfaceReport.store({}); }
    // Called even when the headset is asleep or projection has fallen back
    // to Screen. Drain a late build without waiting on the display worker.
    void retireIfClosed() {
        if(!discard.load() || retired.load() || !retiredBatch_.ready() || !withheldBatch_.ready()) return;
#ifdef GW2VR_MOTION_AUDIT
        if(!ahead_.drain())return;
#endif
        if(pending_.valid()) {
            if(pending_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
            pending_={};
        }
        resetShadows();
        record_.abort();
#ifdef GW2VR_TEST_SIBLING_AUDIT
        sibling_.retire();
#endif
        solid_.Reset();solidView_.Reset();clear_=false;
#ifdef GW2VR_TEST_SCENE_JOB
        neutralJob_={};
#endif
        live_.reset();spare_.reset();lighting_={};nextLight_={};lit_={};parity_={};scenes_={};imports_={};fxImports_={};markImports_={};
        for(auto& picture:own_) picture={};
        for(auto& reader:blocks_) reader={};
        for(auto& reader:streams_) reader={};
        pendingSurfaces_={};
        for(auto* readers:{&lightReader_,&reflectionReader_,&atlasReader_,&normalReader_,&comparisonReader_,&sunReader_,&patternReader_})
            for(auto& reader:*readers) reader.reset();
        stableLight_={};
        surfaceReplay_={};boom_={};seatFit_.reset();zoomSmoothing_={};
        fittedBack=fittedHeight=sourceFov=0.f;
        recenter();
        observer_={};player_={};nextPlayer_={};offset_={};
        sequence_=building_=retiredOnMap_=0;liveTime_=nextTime_=menuThrough_=0;held_={};
        deferredToEnd_=false;lastImport_={};gate_.reset();playerPresentation_={};
#ifdef GW2VR_MOTION_AUDIT
        intakeClock_={};displayClock_={};
#endif
        menuActive_=refreshing_=false;pairDeskYaw_=DeskTurn::unset;
        draws=shown=ageMs=angles=historyViews=historyDraws=surveyViews=0;hasLighting=false;
        surfaceReport.store({});
        // The producer must see this acknowledgement before reusing sequence
        // numbers or releasing a single borrowed DXGI handle.
        retired=true;
    }
    StereoPacing::Work::Import takeImport() noexcept {return std::exchange(lastImport_,{});}
#ifdef GW2VR_MOTION_AUDIT
    audit::ActorDelta actorDelta(double period) const noexcept {
        if(!live_)return {};
        auto out=live_->actorDelta(actorSlots_[0]&actorSlots_[1],period,actorDrawn_[0]&actorDrawn_[1],
                                   actorHeld_[0]&actorHeld_[1]);
        if(displayClock_.sequence==sequence_)out.delivery=displayClock_;
        return out;
    }
#endif
    bool boomContact() const noexcept {return boomContact_;}
    unsigned lightReuses() const noexcept {
        size_t total=0;
        for(const auto* readers:{&lightReader_,&atlasReader_,&reflectionReader_,&comparisonReader_})
            for(const auto& reader:*readers) total+=reader.reuses();
        return unsigned(total);
    }
    // A game frame can finish while we are rendering the eyes. If the
    // builder is idle, let it run during the normal wait for the next
    // headset frame. Neither a map pause nor a manual sweep can start it.
    bool acceptsEarlyPacket() const {
#ifdef GW2VR_MOTION_AUDIT
        if(!ahead_.idle())return false;
#endif
        return !importedThisFrame_ && !pending_.valid() && !failed && !discard &&
            sequence_ && live_ && show && continuous && rememberTurns && followAvatar &&
            !panorama && !liveFront && !menuActive_ && (!displays || shown.load()==sequence_) &&
            consumedBatch.load()==sequence_ && sequence_>mapThrough.load();
    }
#ifdef GW2VR_MOTION_AUDIT
    bool buildingPacket() const noexcept {return pending_.valid();}
    template<class Margin>
    bool fitsBuild(double due,double end) const noexcept {
        return displayClock_.sequence && displayClock_.sequence==sequence_ &&
            intakeClock_.sequence==building_ && building_>sequence_ &&
            Margin::fits(due,end,intakeClock_.uploaded,displayClock_.uploaded,displayClock_.built);
    }
#endif
    bool packetReady() const {
        return pending_.valid() && pending_.wait_for(std::chrono::seconds(0))==std::future_status::ready;
    }
#ifdef GW2VR_TEST_SCENE_JOB
    bool tryReference(ID3D11Device* device,ID3D11DeviceContext* ctx,unsigned w,unsigned h,DXGI_FORMAT format) {
        if(displays || !live_ || !show || failed || discard || panorama || !continuous || !rememberTurns ||
           !followAvatar || liveFront || menuActive_ || refreshing_ || shading.load()!=solidSurfaces ||
           basicGeometry || building_<=mapThrough.load() || !packetReady() || !neutralJob_.claim(building_))
            return false;
        auto* subject=pending_.peek();
        if(!subject || !subject->count() || !nextLight_.surfaceColor || !nextLight_.opaqueColor ||
           !nextLight_.depth || !subject->encodedOutput())return false;
        const bool normals=subject->lamps() && subject->primaryLight() && !subject->normals() &&
                           switches::lightRest.on();
        return neutralJob_.render(device,ctx,*subject,nextLight_.info,building_,w,h,format,
                                  offCameraLight.load(),normals);
    }
#endif
    // Only the separate world worker, in place of one idle poll. While
    // this slot is occupied we cannot start another packet anyway.
    bool waitForBuilder(double remainingMs) const {
        if(displays || !pending_.valid())return false;
        if(remainingMs>0)
            (void)pending_.wait_for(std::chrono::duration<double,std::milli>(std::min(1.,remainingMs)));
        return true; // recheck the request and timing even after a timeout
    }
    bool afterProjection(ID3D11Device* device,ID3D11DeviceContext* ctx) {
        deferredToEnd_=false;
        if(!acceptsEarlyPacket()) return false;
        beginImport(device,ctx,true);
        return importedThisFrame_;
    }
    bool prepare(ID3D11Device* device,ID3D11DeviceContext* ctx,FrameInfo& fresh,Bridge& bridge,bool lockHeading=true,
                 unsigned cameraOrigin=0,bool preferSubmission=false,bool fullZoom=true,PlayerCamera camera={},
                 DepthDrive cameraDriver=DepthDrive::Separate) {
#ifdef GW2VR_MOTION_AUDIT
        audit::preparing[audit::Preparation::Entry]=CameraTrack::now();
        for(auto& slots:actorSlots_) slots.reset();
        for(auto& slots:actorDrawn_) slots.reset();
        for(auto& slots:actorHeld_) slots.reset();
#endif
        presentation_.begin();
#ifdef GW2VR_TEST_SCENE_JOB
        if(!displays && audit::earlyReference.mode && audit::earlyReference.mode!=2)neutralJob_.retire(ctx);
#endif
        panWindow_={};
#ifdef GW2VR_MOTION_AUDIT
        panGate_=audit::motion::PanGate::NoWorld;
#endif
        importedThisFrame_=replay_=false;
        if(discard.load()) {
            // Another thread first has to disown the pairs it still shows.
            if(displays)retireIfClosed();
            return false;
        }
        // Decide ownership at one boundary per pair. If the map opens
        // during surface preparation, apply its cutoff to the next pair.
        // Mixing two cutoffs could replace the live scene just before
        // refusing to display its replacement, leaving neither to hold.
        const unsigned mapEnd=mapThrough.load();
        if(packetReady()) {
#ifdef GW2VR_MOTION_AUDIT
#ifdef GW2VR_TEST_COPY_TIME
            const unsigned admissionRun=!displays ? audit::copyTimeline.active() : 0;
#endif
            const auto pickingUp=monotonicMs();
#endif
#ifdef GW2VR_EYE_AUDIT
            const auto auditReady=GetTickCount64();
            eyeState(building_,1);
#endif
            stage(3);
            auto shadows=std::move(pendingShadow_);
            auto surfaces=std::move(pendingSurfaces_);
            try {
                auto result=pending_.get();
                if(mapEnd && building_<=mapEnd && canHold()) {
                    // The second lane can finish after the last displayed
                    // pair. Drain it and let GW2 reuse the lane without
                    // overwriting that pair's geometry, seat or lighting.
                    spare_=std::move(result);
                    nextLight_={};
                    retiredOnMap_=building_;
                    importedBatch=building_;
                } else if(result && result->count()) {
                    if(auto* log=ledger::observer)
                        parity_.select(ctx,log->spatial,nextLight_.info,log->elapsed());
                    // Resolve draw ownership only after the builder has
                    // verified shader links and every required resource.
                    if(surfaces.packet && nextLight_.surfaceColor) try {
                        const auto projection=incomingStats_.projection;
                        ID3D11ShaderResourceView* coverage=nullptr;
#ifdef GW2VR_EYE_AUDIT
                        coverageSequence_=0;
#endif
                        if(projection) try {
                            const auto& mesh=surfaces.packet->surfaces;
                            auto* labels=ledger::observer ? parity_.trace(device,ctx,nextLight_.info,
                                ledger::observer->elapsed(),mesh) : nullptr;
                            coverage=surfaceReplay_.render(device,ctx,nextLight_.info.width,nextLight_.info.height,
                                mesh,surfaces.ticket.get(),surfaces.vb.Get(),result->surfaceMask(),labels,surfaces.positions.get());
                            if(labels) parity_.depthTags(coverage,projection.slope,projection.offset);
                            incomingStats_.surfaceSubmitted=surfaceReplay_.submitted;
                        } catch(...) {coverage=nullptr;}
                        stage(4);
                        // Read once per scene. Off: no see-through effect is drawn
                        // again, each stays as the game painted it (the route of a
                        // scene whose effects cannot be linked).
                        auto* native=coverage && switches::nativeEffects.on()?surfaceReplay_.nativeDepth():nullptr;
                        const auto& mask=result->surfaceMask();
                        for(size_t i=0;i<surfaces.packet->surfaces.size();++i) {
                            const auto& s=surfaces.packet->surfaces[i];
                            if(s.overlay==OverlayBlend::None) ++incomingStats_.stateFallback;
                            else if(!s.material) ++incomingStats_.materialFallback;
                            else if(!native || i>=mask.size() || !mask[i]) ++incomingStats_.linkFallback;
                            else ++incomingStats_.nativeReady;
                        }
#ifdef GW2VR_EYE_AUDIT
                        if(coverage) coverageSequence_=building_;
                        if(building_%18==1) {
                            FILE* fp=nullptr;
                            const auto& errors=result->surfaceErrors();
                            if(incomingStats_.linkFallback &&
                               !fopen_s(&fp,GW2VR_AUDIT_DIR "preparation.log","a") && fp) {
                                for(size_t i=0;i<errors.size();++i) if(!errors[i].empty())
                                    std::fprintf(fp,"%u %zu %s\n",building_,i,errors[i].c_str());
                                std::fclose(fp);
                                fp=nullptr;
                            }
                            if(!fopen_s(&fp,GW2VR_AUDIT_DIR "replay.tsv","a") && fp) {
                                for(size_t i=0;i<surfaces.packet->surfaces.size();++i) {
                                    auto& s=surfaces.packet->surfaces[i];
                                    std::fprintf(fp,"%u %zu %zu %u %u %u %u %u %u",building_,i,s.triangles().size(),unsigned(s.overlay),
                                        s.material?s.material->program->textures:0,s.material?s.material->program->cubes:0,
                                        i<result->surfaceMask().size()?result->surfaceMask()[i]:0,native?1u:0u,
                                        s.material?s.material->screenInputs:0);
                                    std::fprintf(fp," %u %u\n",UINT(s.factors.src),UINT(s.factors.dst));
                                }
                                std::fclose(fp);
                            }
                        }
#endif
                        ID3D11ShaderResourceView* readers=nullptr;
                        if(shading.load()==solidSurfaces && result->refractiveInputs())
                            readers=lit_.measureReaders(ctx,nextLight_.info,[&](auto* depth,const Eye& source) {
                                result->sourceTransmission(ctx,depth,nextLight_.info.width,nextLight_.info.height,
                                    source,nextLight_.opaqueColor.Get(),nextLight_.depth.Get());
                            });
                        if(auto* log=ledger::observer)
                            parity_.submit(ctx,log->spatial,log->elapsed(),ledger::View::Surface,
                                nextLight_.info,Eye{},nextLight_.info.width,nextLight_.info.height,
                                nextLight_.depth.Get(),nextLight_.opaqueColor.Get(),coverage,
                                nextLight_.surfaceColor.Get(),native,readers);
                        ComPtr<ID3D11ShaderResourceView> before,after;
                        if(ledger::observer && parity_.compare(nextLight_.info,ledger::observer->elapsed())) {
                            before=nextLight_.opaqueColor;
                            after=nextLight_.surfaceColor;
                        }
                        outline_.scene(device,ctx,*result,nextLight_,lighting_.displayCurve.Get());
#ifdef GW2VR_FRAME_AUDIT
                        audit_.groundInputs(ctx,nextLight_,incomingStats_);
#endif
                        incomingStats_.fxLoaded=lit_.separate(ctx,nextLight_,coverage,projection.slope,
                                                              projection.offset,native,readers,SurfaceDepth::end);
                        if(!incomingStats_.fxLoaded) outline_.keepPicture();
                        result->enableSurfaces(native && incomingStats_.fxLoaded,incomingStats_.fxLoaded);
                        if(before && after && ledger::observer) {
                            auto* log=ledger::observer;
                            parity_.composite(ctx,log->spatial,log->elapsed(),nextLight_.info,nextLight_.depth.Get(),
                                before.Get(),after.Get(),result->encodedOutput(),
                                originalPass(ctx,*result,nextLight_,before.Get(),readers!=nullptr));
                        }
                        stage(5);
                    } catch(...) {nextLight_={};}
                    bool adopted=true;
                    incomingStats_.prepared=unsigned(result->count());
                    incomingStats_.effectsRendered=unsigned(result->overlayDraws());
                    incomingStats_.failed=result->failed();
                    const bool leaving=refreshing_ && live_ && walkPacket.load()==building_;
                    if(leaving && (frontStopped || !nearStart(origin_,incoming_) ||
                        (lighting_.world && lighting_.depth && (!nextLight_.world || !nextLight_.depth)))) {
                        adopted=false;
                        rejectFront();
                    } else if(!leaving && refreshing_ && live_) {
                        adopted=replaceFront(device,result);
                        if(!adopted) rejectFront();
                    } else if(!leaving && panorama && live_) {
                        CameraDelta delta;
                        if(relativeCamera(incoming_,anchor_,delta) &&
                           std::hypot(delta.translation[0],delta.translation[1],delta.translation[2])<=42.f) {
                            // A complete scene can outgrow the geometry budget.
                            // Keep the previous draws and use the observed pair
                            // for lighting and gaps even when that happens.
                            const float range=orbitRange(anchor_,incoming_);
                            if(range>0) orbitMetres=range;
                            const bool mesh=live_->append(std::move(*result),delta,true,nextTime_);
                            const bool color=scenes_.append(device,nextLight_,delta);
                            if(!mesh && !color) mergeFull=true;
                            hasLighting=bool(lighting_.world && lighting_.depth) || scenes_.count()>0;
                        } else mergeFull=true;
                        nextLight_={};
                    } else {
                        const bool tracking=followAvatar.load() &&
                            (leaving || (!panorama && continuous && rememberTurns));
                        const auto historyAvatar=tracking ? nextPlayer_ : WalkAvatar{};
                        const unsigned limitMiB=sceneryLimitMiB.load(std::memory_order_relaxed);
                        if(leaving) {
                            // A valid new front is useful even when every side
                            // is over budget, too old or unsuitable for walking.
                            result->seedWalking(*live_,anchor_,incoming_,nextTime_,historyAvatar,limitMiB);
                            walkAdvance=std::clamp(orbitMetres.load()*closer.load()*.01f,0.f,12.f);
                            recenter();
                            rememberTurns=continuous=true;
                            panorama=false;
                        } else if(mapEnd && sequence_<=mapEnd) {
                            scenes_.clear();
                            resetShadows();
                        } else if(live_ && !panorama && continuous && rememberTurns)
                            result->rollAngles(*live_,anchor_,liveTime_,incoming_,nextTime_,
                                               tracking ? player_ : WalkAvatar{},historyAvatar,optics_,shading.load()==solidSurfaces,limitMiB);
                        stage(6);
                        surveyViews=unsigned(result->rollingSeeds());
                        lastImport_.evidence.pressure=result->historyAccounting();
                        historyViews=unsigned(result->rollingViews());
                        historyDraws=unsigned(result->rollingDraws());
                        lastImport_.evidence.held=result->heldObjects();
                        lastImport_.evidence.early=result->earlyObjects();
                        lastImport_.evidence.replayed=result->replayedObjects();
                        if(const auto& still=result->stillScenery();result->keepStill)
                            lastImport_.evidence.kept={1,unsigned(still.calls()),unsigned(still.bytes()>>20),
                                still.report.added,still.report.gone,still.report.evicted};
                        origin_=anchor_=incoming_;
                        player_=nextPlayer_;
                        // A solve can arrive on a later scene. Adopt its
                        // original camera and time only after the matching
                        // delivery packet has passed ordinary validation.
                        if(shadows && shadows->supplementTime>mapPauseTime.load() &&
                           shadowScenery && followAvatar && !panorama &&
                           continuous && rememberTurns && player_.valid) {
                            try { casters_.adopt(device,*shadows); }
                            catch(...) { resetShadows(); }
                        }
                        originToFront_={{1,0,0,0,1,0,0,0,1},{}};
                        stage(7);
                        if(live_ && !panorama && !leaving && continuous && sequence_>mapEnd)
                            result->inheritAnimation(*live_);
                        spare_=std::move(live_);
                        live_=std::move(result);
                        lighting_=std::move(nextLight_);
                        liveTime_=nextTime_;
                        hasLighting=bool(lighting_.world && lighting_.depth);
                        if(panorama) scenes_.start(device,lighting_);
                        else if(continuous && rememberTurns) {
                            if(!sequence_ && hasLighting) {scenes_.start(device,lighting_);scenes_.clear();}
                            if(leaving) scenes_.seedWalk(device,lighting_,liveTime_,historyAvatar);
                            else scenes_.update(device,lighting_,liveTime_,true,historyAvatar);
                        }
                        else scenes_.clear();
                    }
                    stage(8);
                    if(adopted) {
                        sequence_=building_;retiredOnMap_=0;stats_=incomingStats_;
                        stats_.adoptedAt=stats_.progressedAt=GetTickCount64();
                        lastImport_.adopt=float(monotonicMs()-receivedAt_);
                        lastImport_.build=buildMs_.load(std::memory_order_relaxed);
#ifdef GW2VR_MOTION_AUDIT
                        audit::motion::costs.sample(*live_);
                        displayClock_=intakeClock_;
                        displayClock_.built=audit::motion::costs.finished.load();
                        displayClock_.joined=pickingUp;
#ifdef GW2VR_TEST_COPY_TIME
                        audit::copyTimeline.shadow.adopt(admissionRun,sequence_);
#endif
                        audit::motion::costs.waiting=float(pickingUp-displayClock_.built);
                        audit::motion::costs.joining=float(monotonicMs()-pickingUp);
#endif
#ifdef GW2VR_EYE_AUDIT
                        if(sequence_%18==1 || stats_.adoptedAt-nextTime_>=250) {
                            FILE* file=nullptr;
                            if(!fopen_s(&file,GW2VR_AUDIT_DIR "latency.tsv","a") && file) {
                                const auto finished=auditFinished_.load();
                                std::fprintf(file,"%u %llu %llu %llu %llu %llu %llu %.3f %.3f %.3f %.3f\n",
                                    sequence_,nextTime_,auditReceived_-nextTime_,auditBuild_-auditReceived_,
                                    finished-auditBuild_,auditReady-finished,stats_.adoptedAt-auditReady,
                                    live_->programMs(),live_->bufferMs(),live_->imageMs(),live_->blockMs());
                                std::fclose(file);
                            }
                        }
#endif
                    }
                    draws=unsigned(live_->count());
                    angles=std::max(scenes_.count(),hasLighting.load()?1u:0u);
                } else if(refreshing_ && live_) rejectFront();
                else failed=building_;
            } catch(...) {
                if(refreshing_ && live_) rejectFront();
                else failed=building_;
            }
            // These are two aliases of the same capture if both passes
            // referenced it. Transfer its final owner to the recycler.
            if(surfaces.packet) shadows.reset();
            else surfaces.packet=std::move(shadows);
            retiredBatch_.handoff(std::move(surfaces.packet));
        }
        stage(9);
        eyeMark(1);
#ifdef GW2VR_MOTION_AUDIT
        audit::preparing[audit::Preparation::Adopt]=CameraTrack::now();
#endif
        // A newly arrived packet cannot change this pair. Its resource
        // copies and builder would compete with the pending eye draws.
        // Submit first whenever a live walking pair can already be drawn.
        // One missed end callback (tracking loss, reset, etc.) restores
        // the normal import path so a queued packet can never starve.
        const bool defer=preferSubmission && !deferredToEnd_ && !pending_.valid() &&
#ifdef GW2VR_MOTION_AUDIT
            !audit::motion::importFirst &&
#endif
            live_ && show && sequence_>mapEnd && !failed && !discard &&
            continuous && rememberTurns && followAvatar && !menuActive_ && !panorama &&
            !liveFront && GetTickCount64()-liveTime_<=staleAfterMs.load();
        deferredToEnd_=defer;
        if(!defer) beginImport(device,ctx,false);
        stage(13);
#ifdef GW2VR_MOTION_AUDIT
        audit::preparing[audit::Preparation::Import]=CameraTrack::now();
#endif
        // Latch per-pair settings together. Changes from the UI must
        // never affect only the second eye.
        const bool manual=manual_=panorama.load();
        const bool walking=!manual && rememberTurns && continuous;
        history_=manual || walking;
        combined_=history_ && scenes_.count()>(lighting_.world && lighting_.depth?1u:0u);
        overlays_=captureOverlays.load();
        level_=history_ && levelHorizon.load();
        // Resource adoption can stall for a frame. Read the hand, heading
        // and walking position together AFTER that work, once per pair.
#ifdef GW2VR_MOTION_AUDIT
        const auto tracked=audit::motion::deskTrial.sample(bridge.latest(fresh));
#else
        const auto tracked=bridge.latest(fresh);
#endif
        if(fresh.generation!=lightingGeneration_) {
            lit_.forgetScenery();
            lightingGeneration_=fresh.generation;
        }
        const auto now=GetTickCount64();
        const auto age=now-liveTime_;
        if(menuActive_ && liveTime_>menuThrough_) menuActive_=false;
        const bool oldWorld=mapEnd && sequence_<=mapEnd;
        const bool chase=walking && followAvatar;
        const unsigned ordinaryAge=staleAfterMs.load();
        const bool late=age>backgroundAge_.limit(backgroundGame.load(),ordinaryAge,age,now);
        const bool blocked=menuActive_ || oldWorld;
        // The new pose still renders both eyes from the same native scene.
        // Never let a late packet start a world, bridge a map or authorize aim.
        const bool active=preferSubmission && chase && live_ && sequence_>1 && player_.valid &&
                          show && !blocked && !failed && !discard;
        delayed_=continuity_.bridge(active,fresh.generation,late,liveTime_,stats_.adoptedAt,now);
        const bool stale=continuous && !manual && (blocked || (late && !delayed_));
        if(active && !stale && age>ordinaryAge)delayed_=true;
        // A held scene keeps the timing of its last live pair. Starting a
        // null pair would expire objects that are still on display.
        const bool holding=stale && canHold();
        if(!chase || !lockHeading || !player_.valid) walkAnchor_.reset();
#ifdef GW2VR_EYE_AUDIT
        cameraOrigin=audit_.cameraMode(cameraOrigin);
#endif
        // The last displayed seat can outlive a dropped camera packet,
        // but a held pose never reauthorizes input or changes the world.
        const bool followSeat=chase && lockHeading && player_.valid && !stale && !blocked;
        seatPose_.sample(followSeat,fresh.generation,cameraOrigin,fresh.capturedMs,tracked);
        const bool aligned=std::isfinite(seatPose_.desk);
        pairDeskYaw_=followSeat ? (aligned?seatPose_.desk:fresh.deskYaw) : DeskTurn::unset;
        // True Depth uses the actual camera of the pre-HUD packet. There
        // is no fitted arm, second contact solver, or predicted orbit.
        const bool followDepth=chase && cameraDriver!=DepthDrive::Separate;
        const bool fixed=chase && !cameraOrigin && !followDepth;
        const double zoomTime=CameraTrack::now();
        const auto zoom=zoomSmoothing_.pair(fixed?wheelOrbit.load():OrbitSample{},zoomTime);
        const bool orbit=chase && !followDepth && cameraOrigin==2 && std::isfinite(pairDeskYaw_);
        const bool lateFeet=(fixed || orbit || followDepth) && followSeat;
        if(!lateFeet) walkFollow_.reset();
        const auto seat=lateFeet ? walkFollow_.sample(player_,liveTime_,fresh.generation,tracked) : player_;
#ifdef GW2VR_FRAME_AUDIT
        if(lateFeet) audit::MotionSources::pair(CameraTrack::now(),now,fresh.generation,liveTime_,
                                               sequence_,tracked,player_,seat,pairDeskYaw_);
#endif
        observer_=chase && !stale ? walkAnchor_.measure(anchor_,seat,2.8f,1.9f,
            pairDeskYaw_,followDepth?2u:cameraOrigin,!followDepth && aligned?seatPose_.position:nullptr) : WalkObserver{};
        if(followDepth && observer_.valid) {
            float yaw=fresh.deskYaw;
            if(fresh.trueDepth && fresh.cameraOnly && fresh.panel==GamePanel::Ordinary &&
               observer_.depthPosition(anchor_,fresh.camera,yaw,cameraDriver,fresh.mousePitch))
                pairDeskYaw_=yaw;
            else {
                // A missing packet should not switch the player to an
                // independently fitted boom during map entry or recovery.
                if(!observer_.depthPosition(anchor_,anchor_,pairDeskYaw_,cameraDriver,fresh.mousePitch))
                    observer_={};
            }
        }
        // Sample the arm from a single game frame. Never measure it
        // between an old scene camera and newer avatar coordinates.
        pairOrbit_={};
        if(orbit && lateFeet && observer_.valid) {
            if(aligned && seatPose_.arm.valid && seatPose_.tick>=liveTime_)
                pairOrbit_=seatPose_.arm;
            else pairOrbit_=OrbitSample::read(anchor_.position,anchor_.front,player_.position);
        }
        // A missed packet or loss of focus cannot change the chosen zoom.
        if(!fixed) seatFit_.reset();
        else if(observer_.valid) seatFit_.apply(anchor_,observer_,zoom,optics_,fullZoom,zoomTime);
        if(observer_.valid && (fixed || orbit)) {
            camera.drag=fresh.mousePitch;
            observer_.adjust(anchor_,camera);
        }
        // Measure before any VR boom contact. The guide is for the
        // game camera only. It must not feed a stair bounce back into it.
        stats_.aim=seatFit_.aim(observer_,anchor_);
        boomContact_=false;
#ifdef GW2VR_MOTION_AUDIT
        const bool checkArc=!displays && audit::motion::contactTurn.load(std::memory_order_relaxed);
#else
        const bool checkArc=!displays;
#endif
        if(observer_.valid && fixed && live_ && show && !failed)
            boomContact_=boom_.update(device,ctx,*live_,anchor_,observer_,history_,now,sequence_,checkArc);
        // A transient gap in geometry must not discard confirmed wall
        // clearance. World, mode and avatar changes still retire it.
        else if(!fixed || !live_ || !show || failed || !player_.valid ||
                menuActive_ || age>1000 || oldWorld)
            boom_.reset();
        pointerReady_=lateFeet && !delayed_ && tracked.valid && observer_.valid && (fixed || orbiting() || followDepth);
        avatarMargin=observer_.margin;
        fittedBack=observer_.valid ? std::hypot(observer_.pos[0]-observer_.avatar[0],
                                               observer_.pos[2]-observer_.avatar[2]) : 0.f;
        fittedHeight=observer_.valid ? observer_.pos[1]-observer_.avatar[1] : 0.f;
        sourceFov=observer_.valid ? anchor_.fov*57.2957795f : 0.f;
        pairTime_=now;
#ifdef GW2VR_MOTION_AUDIT
        audit::preparing[audit::Preparation::Seat]=CameraTrack::now();
#endif
        if(live_ && !holding) {
            const auto pair=chase && !stale ? now : 0;
            live_->beginPair(pair);
            const double glide=CameraTrack::now();
#ifdef GW2VR_RIG
            const bool smooth=smoothCharacters.load() || smoothMotionTest.on();
#else
            const bool smooth=smoothCharacters.load();
#endif
#ifdef GW2VR_FRAME_AUDIT
            static const bool skipPoses=GetFileAttributesA(GW2VR_AUDIT_DIR "disable-poses")!=INVALID_FILE_ATTRIBUTES;
            live_->animate(ctx,anchor_,player_,liveTime_,skipPoses || audit_.noAnimation()?0:pair,glide,lateFeet?&seat:nullptr,smooth);
#else
            live_->animate(ctx,anchor_,player_,liveTime_,pair,glide,lateFeet?&seat:nullptr,smooth);
#endif
        }
        // A held picture moves nothing. Its last report is not repeated.
#ifdef GW2VR_MOTION_AUDIT
        audit::preparing[audit::Preparation::Animate]=CameraTrack::now();
#endif
        if(holding) {lastImport_.evidence.poses={};lastImport_.evidence.motion={};}
        else if(live_) {
            lastImport_.evidence.poses=live_->poseTravel();
            const auto m=live_->poseMotion();
            lastImport_.evidence.motion={m.blended || m.seated || m.riding,m.blended,m.seated,m.snapped,m.carry,m.span,m.refused,m.ms,{m.sway[0],m.sway[1]},m.swayed,{},live_->poseShown()};
            lastImport_.evidence.motion.sampled=1;
            static_assert(PoseBlend::whys==8,"MotionEvidence::why");
            for(unsigned i=0;i<PoseBlend::whys;++i) {lastImport_.evidence.motion.why[i]=m.why[i];lastImport_.evidence.motion.halt[i]=m.halt[i];}
            lastImport_.evidence.motion.alone=m.alone;lastImport_.evidence.motion.stopped=m.stopped;
        }
        const bool allowShadows=chase && shadowScenery;
        shadowPair_=allowShadows && observer_.valid ? casters_.usable(anchor_,now) : 0;
        if(!allowShadows && (casters_.count() || pendingShadow_)) resetShadows();
        // Prefer current materials and the calibrated caster surfaces.
        // Keep rolling inputs ready for a missing or expired shadow layer.
        if(shadowPair_) history_=false;
        else shadowLayers=0;
        offset_=walking && !chase && followPosition ? WalkingPosition::measure(anchor_,liveTime_,fresh,now) : WalkingPosition{};
        aligned_=false;
        advance_=manual ? std::min(18.f,orbitMetres.load()*closer.load()*.01f) :
            (walking && !chase ? std::clamp(walkAdvance.load(),0.f,12.f) : 0.f);
        mode_=shading.load();
        recover_=chase && recoverSurfaces.load();
        dense_=scanAllPixels.load();
        stats_.left=stats_.right=-1;
        stats_.dense=stats_.paired=false;
        if(mode_ || shadowPair_) stableLight_.intensity(offCameraLight.load());
        soften_=extendSky.load() && !basicGeometry.load();
        aerial_=atmosphere.load();
        ageMs=liveTime_ ? unsigned(std::min<ULONGLONG>(age,UINT_MAX)) : 0;
        const bool hidden=!show || !live_ || failed;
        if(hidden || stale) {
            // The pair is already private. A hidden or stale pair can be
            // retired without presentation and the next capture may proceed.
            if(live_) consumedBatch=retiredOnMap_ ? retiredOnMap_ : sequence_;
            // Stop publishing immediately. A transient builder stall should
            // not silently recenter on the next (possibly orbited) camera.
            if(!hidden && chase && player_.valid && lockHeading && (menuActive_ || age<=12000)) {
                releaseHeading();
                heading_.reset();
                aligned_=false;
            } else recenter();
            shadowLayers=0;
            shown=0;
            return false;
        }
        // Defer optional work until both eyes will use the held geometry.
        // A blocked map, a late pose bridge or caster-only rendering can
        // reuse existing bounds without scheduling a new measurement.
        if(history_ && !blocked && !discard && !delayed_) live_->measureHistory(ctx);
#ifdef GW2VR_MOTION_AUDIT
        audit::preparing[audit::Preparation::Survey]=CameraTrack::now();
#endif
        if(observer_.valid && !delayed_) {
            observerYaw=-std::atan2(observer_.forward[0],observer_.forward[2]);
            avatarActive=true;
        } else releaseHeading();
        const float safeTurn=boomContact_?boom_.turnArc():1.f;
        if(!displays && active && followSeat && aligned && !delayed_ && safeTurn>0 &&
           (fixed || (orbit && pairOrbit_.valid)) && tracked.valid && tracked.hasFeet &&
           tracked.sourceTick==seatPose_.tick && tracked.desk==pairDeskYaw_) {
            panWindow_=tracked.turn;
            panWindow_.turnArc=safeTurn;
        }
#ifdef GW2VR_MOTION_AUDIT
        using G=audit::motion::PanGate;
        panGate_=(!active?G::NoWorld:0u) | (!followSeat?G::NoSeat:0u) | (!aligned?G::NoAlignment:0u) |
            (delayed_?G::Delayed:0u) | (boomContact_?G::Wall:0u) |
            (boomContact_ && safeTurn>0?G::ClearedTurn:0u) |
            (!(fixed || (orbit && pairOrbit_.valid))?G::Mode:0u) |
            (!tracked.valid || !tracked.hasFeet?G::NoView:0u) |
            (tracked.sourceTick!=seatPose_.tick?G::DifferentFeet:0u) |
            (tracked.desk!=pairDeskYaw_?G::DifferentYaw:0u) | (!(tracked.turn.clock>0)?G::NoClock:0u);
#endif
        held_={sequence_,manual_,history_,combined_,overlays_,level_,recover_,dense_,soften_,aerial_,
               mode_,shadowPair_,advance_,pairDeskYaw_,pairTime_,observer_,pairOrbit_,offset_,heading_};
        return true;
    }
    // Center a worker pair on the same bounded turn curve sampled by the
    // display. Do this after camera feedback and the boom collision test.
    // The direct renderer and the producer keep their normal camera time.
    void frameTurn(float ahead,const Eye (&views)[2]) noexcept {
        if(!panWindow_.covers(views)) {panWindow_={};return;}
        const float advance=panWindow_.advance(ahead);
        if(!displays && observer_.pan(anchor_,advance,pairDeskYaw_)) {
            if(boomContact_) panWindow_.turnArc=std::max(0.f,panWindow_.turnArc-std::abs(advance));
            held_.observer=observer_;
            held_.deskYaw=pairDeskYaw_;
        }
    }
    // Off when another thread displays the pairs and reports them.
    bool displays=true;
    // The previous scene is complete, belongs to this visit and has not
    // been replaced or retired since it was last displayed.
    bool canHold() const noexcept {
        return held_.sequence && held_.sequence==sequence_ && live_ && live_->count() && show && !failed &&
               !discard && !panorama && continuous && rememberTurns;
    }
    unsigned pictureSequence() const noexcept {return sequence_;}
    // Restore that decision for one pair. Follow with align() and draw().
    bool hold(const Eye& left,const Eye& right) {
        if(!canHold()) return false;
        manual_=held_.manual;history_=held_.history;combined_=held_.combined;overlays_=held_.overlays;
        level_=held_.level;recover_=held_.recover;dense_=held_.dense;soften_=held_.soften;aerial_=held_.aerial;
        mode_=held_.mode;shadowPair_=held_.shadowPair;advance_=held_.advance;pairDeskYaw_=held_.deskYaw;
        pairTime_=held_.time;observer_=held_.observer;pairOrbit_=held_.orbit;offset_=held_.offset;heading_=held_.heading;
        // Optional shadow layers can be released while the map is open.
        if(shadowPair_ && !casters_.count()) {shadowPair_=0;history_=true;}
        aligned_=false;
        delayed_=replay_=true;
        locateOrbit(left,right);
        return true;
    }
    // Where the seat of the last drawn pair was in the game world, so that
    // another thread can continue the same pair at a newer head pose.
    struct Seat {
        WalkObserver observer{};
        OrbitSample orbit{};
        good_render::Camera source{};
        Eye placed[2];
        float desk=DeskTurn::unset;
        bool aim{},lit{},delayed{};
        bool complete[2]{}; // no depth means sky, see HudDraw::Scene
        PanWindow turn{};
#ifdef GW2VR_MOTION_AUDIT
        unsigned panGate{};
#endif
    };
#ifdef GW2VR_RIG
    const auto& cameraCheck() const noexcept {return lastImport_.evidence.fit;}
#endif
    Seat seat() const noexcept {
        return {held_.observer,held_.orbit,anchor_,{placed_[0],placed_[1]},pairDeskYaw_,
                pointerReady_ && !delayed_,hasLighting && mode_,delayed_,{complete_[0],complete_[1]},panWindow_
#ifdef GW2VR_MOTION_AUDIT
                ,panGate_
#endif
        };
    }
    ID3D11ShaderResourceView* depth() const noexcept {return live_?live_->depthView():nullptr;}
    // The same without water and glass, which never hide a name.
    ID3D11ShaderResourceView* solidDepth() const noexcept {return clear_?solidView_.Get():depth();}
    // Another thread draws the names into these pictures. It gets the depth
    // here, just before water and glass go into it.
    std::function<void(ID3D11ShaderResourceView*)> beforeWater;
    // On the finished world of one eye, before anything of the interface:
    // target, its size, the eye in the space of the game's camera, that
    // camera, and what the eye sees as reversed depth. Empty: nothing.
    using ZView=ID3D11ShaderResourceView*;
    std::function<ZView(ID3D11RenderTargetView*,unsigned,unsigned,const Eye&,const good_render::Camera&,
                        ZView,ZView,unsigned)> beforeHud;
    // Set for one eye: the headset's picture is not taken yet, and the target
    // given to draw() only shows its kind. Asked once, after the world was
    // handed to the card, or at the start if there is no own picture to draw
    // the world into. lateTakes counts the first case.
    std::function<ID3D11RenderTargetView*()> takeDisplay;
    unsigned lateTakes{};
    void quality(PairQuality value) noexcept {quality_=value;}
    float lensCover(unsigned index,const LensBands* visible) noexcept {return lit_.selectCover(index,visible);}
    bool canResolveWorld() const noexcept {return lit_.canResolve();}
    // The last pass of the world, the display response, reads the whole eye
    // and writes it again. In the headset picture itself that takes a copy
    // of the eye to read from. From a picture of the add-on's own it goes
    // straight into the headset picture, as a scaled world already does
    // (LitStereoTests finishRoutes: the same colours). That picture has no
    // fixed type, so display-encoded materials need no copies either,
    // whatever kind of picture the headset software hands out. Eyes of one
    // size share one picture.
    WorldSurface own_[2];
    unsigned ownResolves_{};
    WorldSurface::Target ownPicture(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,unsigned index) noexcept {
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        rt->GetDesc(&view);
        if(view.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || view.Texture2D.MipSlice || index>=2) return {};
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        const EyeSizePair sizes{{{w,h},{w,h}}};
        unsigned use=index;
        for(unsigned k=0;k<2;++k) if(const auto t=own_[k].get(0);t.view && t.size==sizes.eye[0]) {use=k;break;}
        return own_[use].prepare(device.Get(),view.Format,sizes) ? own_[use].get(0) : WorldSurface::Target{};
    }
    void draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Eye& pose,unsigned index,
              const Sample* pointer=nullptr,WorldStereo::Offset offsets={},
              const HudDraw* hud=nullptr,const HudDraw::Pair* overlay=nullptr,const Eye* deskEye=nullptr,
              float worldScale=1,WorldSurface::Target scene={},bool* later=nullptr) {
        // later: the pointer is left out, point() has to follow for this eye.
        // It then says whether the HUD was drawn.
        if(index>=2) return;
        auto* display=rt;
        const UINT outputW=w,outputH=h;
#ifndef GW2VR_EYE_AUDIT // the audit records the eye before its display response, in place
        if(!scene.view && ownWorld.load(std::memory_order_relaxed) && switches::ownPicture.on() && mode_ && hasLighting &&
           lit_.canResolve() && lit_.grades(lighting_)) {
            scene=ownPicture(ctx,rt,w,h,index);
            ownResolves_+=scene.view!=nullptr;
        }
#endif
        if(takeDisplay && !scene.view) display=rt=takeDisplay();
        if(scene.view) {rt=scene.color;w=scene.size.width;h=scene.size.height;}
        if(delayed_) pointer=nullptr;
        const unsigned step=3+7*index;
#ifdef GW2VR_TEST_COPY_TIME
        using StagePath=audit::StageEye;
        auto* const stageEye=StereoGpuTime::traceEye(index);
        if(stageEye) {stageEye->w=w;stageEye->h=h;}
#endif
        eyeState(sequence_,0);
        eyeMark(step);
        Eye eye=pose;
        if(observer_.valid) {
            const bool transformed=observer_.apply(anchor_,eye);
            const float v=std::tan(.5f*anchor_.fov);
            const auto lens=transformed ? ConeOverlap::measure(eye,anchor_.aspect*v,v) : ConeOverlap::Reading{};
#ifdef GW2VR_EYE_AUDIT
            audit_.lens(index,eye,anchor_.aspect*v,v);
#endif
            if(!index) leftCone_=lens;
            else if(!delayed_) coneReading.store(ConeOverlap::both(leftCone_,lens));
        }
        else if(level_ && !aligned_) Heading::level(anchor_,eye);
        aligned_=false;
        offset_.apply(eye);
        if(advance_>0) {
            // Move along the original sweep axis, expressed in the current
            // front frame. Never integrate offsets from previous refreshes.
            const auto& r=originToFront_.rotation;
            eye.position[0]+=advance_*(r[6]-.20f*r[3]);
            eye.position[1]+=advance_*(r[7]-.20f*r[4]);
            eye.position[2]-=advance_*(r[8]-.20f*r[5]);
        }
#ifdef GW2VR_TEST_SIBLING_AUDIT
        auto* sibling=!displays && audit::motion::siblingLog.take.load()?&sibling_:nullptr;
        if(sibling) {
            sibling->begin(ctx,eye,index,w,h,sequence_,lightingGeneration_,pairTime_,lighting_,
                           !delayed_ && !replay_ && !menuActive_ && mode_==solidSurfaces && hasLighting &&
                           lighting_.separated && recover_ && dense_);
            if(!mode_ || !hasLighting)sibling->finish(ctx,false);
        }
#endif
#ifdef GW2VR_MOTION_AUDIT
        if(index==1)audit::motion::setReference(placed_[0],eye);
#ifdef GW2VR_TEST_LIGHT_CARRY
        audit::motion::controlEye=index==0 && audit::motion::matchedLight.load();
#endif
#endif
        placed_[index]=eye;
        complete_[index]=clear_=false;
#ifdef GW2VR_MOTION_AUDIT
        // Capture-only ceiling. Adopt the ordinary scene, skip the worker's
        // world passes and retire it on the same two-eye boundary. The host
        // still publishes a cleared pair and runs the display compositor.
        if(!displays && audit::motion::captureAlone && audit::motion::emptyEyes.load()>0) {
            if(index==1 && !replay_)consumedBatch=sequence_;
            return;
        }
#endif
        const bool solid=mode_==solidSurfaces;
        const bool late=mode_ && overlays_ && live_->overlayDraws();
        if(auto* log=ledger::observer;log && log->recording && !replay_)
            record_.begin(ctx,log->recording,lighting_,eye,index,solid && hasLighting && !menuActive_,
                          stats_.fxStart,pairTime_);
#ifdef GW2VR_EYE_AUDIT
        audit_.begin(observer_.valid && hasLighting && mode_,index,eye,anchor_,!lit_.hasReference(lighting_));
#ifdef GW2VR_FRAME_AUDIT
        live_->omitRestored=audit_.omitRestored();
        live_->fieldsOnly=audit_.fieldsOnly();
#endif
        if(!index && sequence_ && coverageSequence_==sequence_ && lighting_.separated) {
            audit_.step(ctx,surfaceReplay_.coverageDepth(),0,"coverage");
            audit_.step(ctx,surfaceReplay_.nativeDepth(),0,"accepted");
        }
#endif
#ifdef GW2VR_FRAME_AUDIT
        if(!index && late && solid && hasLighting && lighting_.separated && lighting_.opaqueColor) {
            LateTrace trace;
            if(audit_.traceLate(trace,LateTrace::Pass::Original)) {
                struct Clear {NativeStereo& object; ~Clear(){object.trace=nullptr;}} clear{*live_};
                live_->trace=&trace;
                auto* before=lighting_.opaqueColor.Get();
                if(parity_.reference(ctx,lighting_.info,lighting_.depth.Get(),before,live_->encodedOutput(),
                                     originalPass(ctx,*live_,lighting_,before,live_->refractiveInputs()!=0)))
                    trace.finish(ctx);
            }
        }
#endif
        if(!index && solid && hasLighting && (lighting_.separated || live_->hasPoseDraws())) {
            bool captured=false;
            const ShineInput shine=live_->encodedOutput() && !basicGeometry.load() ?
                ShineInput::from(live_->field(),live_->primaryLight(),live_->normals(),
                                 eye,offsets.scene,stableLight_.value()).with(live_->lamps(),live_->sunShadow(),live_->lightPatterns()):ShineInput{};
            const bool ready=lit_.measureReference(ctx,rt,w,h,lighting_,[&](auto* reference,const Eye& camera) {
                captured=true;
                ID3D11ShaderResourceView* normals=nullptr;
#ifdef GW2VR_TEST_SCENE_JOB
                if(!displays && lighting_.separated && audit::earlyReference.mode==4 && neutralJob_.claim(sequence_)) {
                    D3D11_RENDER_TARGET_VIEW_DESC desc{};reference->GetDesc(&desc);
                    ComPtr<ID3D11Device> dev;ctx->GetDevice(&dev);
                    neutralJob_.render(dev.Get(),ctx,*live_,lighting_.info,sequence_,w,h,desc.Format,stableLight_.value(),
                                       shine.lamps && shine.light && !shine.normals && switches::lightRest.on());
                }
                if(!displays && lighting_.separated && audit::earlyReference.mode &&
                   neutralJob_.match(ctx,*live_,lighting_.info,sequence_,reference,w,h,stableLight_.value(),
                                    shine.lamps && shine.light && !shine.normals && switches::lightRest.on()))
                    return LitStereo::ReferenceBuffers(neutralJob_.depth(),neutralJob_.normals());
#endif
                auto* sourceDepth=live_->drawReference(ctx,reference,w,h,camera,&stableLight_,
                    // A live light includes its pixel-aligned direction.
                    // Avoid replaying a second, differently sampled normal
                    // pass for the neutral camera. Keep it for older input.
                    shine.lamps && shine.light && !shine.normals && switches::lightRest.on()?&normals:nullptr);
#ifdef GW2VR_TEST_SCENE_JOB
                if(!displays && audit::earlyReference.mode && audit::earlyReference.mode!=2)
                    neutralJob_.verify(ctx,reference,sourceDepth,normals);
#endif
#ifdef GW2VR_TEST_SHADE_POOL
                const auto& work=live_->submission();
                audit::shadeStats.saves+=work.eyeCopiesSaved;
                audit::shadeStats.copies+=work.eyeCopies;
                audit::shadeStats.savedBytes+=4ull*w*h*work.eyeCopiesSaved;
#endif
                if(auto* log=ledger::observer)
                    parity_.submit(ctx,log->spatial,log->elapsed(),ledger::View::Desktop,lighting_.info,
                        camera,w,h,lighting_.depth.Get(),lighting_.world.Get(),sourceDepth);
#ifdef GW2VR_EYE_AUDIT
                audit_.step(ctx,reference,0,"reference");
                audit_.step(ctx,sourceDepth,0,"reference-depth");
                if(normals) audit_.step(ctx,normals,0,"reference-directions");
#endif
                return LitStereo::ReferenceBuffers(sourceDepth,normals);
            },shine,live_->hasPoseDraws());
#ifdef GW2VR_TEST_SIBLING_AUDIT
            if(sibling && ready && captured)sibling->adapted(lighting_);
#endif
            if(ready && captured && history_) live_->keepPrimaryDepth(lighting_.info.lens);
#ifdef GW2VR_FRAME_AUDIT
            if(ready) audit_.observeLight(ctx,lit_,lighting_,w,h,shine,live_->refractiveInputs()!=0);
#endif
        }
        passMark(5);
        if(!index && solid && hasLighting &&
           (live_->refractiveInputs()&Material::reflection) && live_->mirror()) {
            lit_.measureReflection(ctx,w,h,lighting_.info,live_->mirror(),[&](const ReflectionPlane& plane){
                return live_->reflectedDepth(ctx,w,h,plane,&stableLight_);
            });
        }
#ifdef GW2VR_EYE_AUDIT
        if(!index) audit_.owners(ctx,rt,*live_,w,h,eye,history_,&stableLight_);
#endif
        eyeMark(step+1);
        const ledger::EyeScope visible(index);
#ifdef GW2VR_FRAME_AUDIT
        if(!index && audit_.checkInputs()) {
            if(auto copy=LateTrace::copyTarget(ctx,rt)) {
                NativeStereo::ControlPass guard(*live_);
                live_->omitRestored=!live_->omitRestored;
                live_->drawEye(ctx,copy.Get(),w,h,eye,overlays_ && !late,history_,
                               (mode_ || shadowPair_)?&stableLight_:nullptr,{},nullptr,quality_.smallest);
                audit_.inputDepth(ctx,*live_);
            }
        }
        if(audit_.checkLinks()) {
            if(auto copy=LateTrace::copyTarget(ctx,rt)) {
                const unsigned tested=live_->compareLinks([&] {
                    live_->drawEye(ctx,copy.Get(),w,h,eye,overlays_ && !late,history_,
                                   (mode_ || shadowPair_)?&stableLight_:nullptr,{},nullptr,quality_.smallest);
                });
                audit_.compareLinks(ctx,copy.Get(),index,"links-main-full",tested);
                audit_.compareLinks(ctx,live_->depthView(),index,"links-z-full");
            }
        }
#endif
#ifdef GW2VR_RIG
        solidCount.begin(ctx,index,w,h);
#endif
        // Only the private, opaque eye is eligible. Controls, the game
        // reference, mirrors and all transparent submissions run unchanged.
        if(!index) {
            lightingRequest_={};
            if(solid && hasLighting && lighting_.separated && !menuActive_ &&
               switches::lightTwoPass.on() && !switches::lightMemory.on())
                lightingRequest_={lightingRate.load(std::memory_order_relaxed),GetTickCount64(),lightingGeneration_};
#ifdef GW2VR_FRAME_AUDIT
            if(audit_.uncached()) lightingRequest_.rate=scenery::LightingRate::EveryFrame;
            else if(audit_.cached() && lightingRequest_.rate!=scenery::LightingRate::EveryFrame)
                lightingRequest_.rate=scenery::LightingRate::Scene;
#endif
#ifdef GW2VR_TEST_SIBLING_AUDIT
            if(sibling)lightingRequest_.rate=scenery::LightingRate::EveryFrame;
#endif
            if(lightingRequest_.rate==scenery::LightingRate::Adaptive && scenery::LightSchedule::fits(w,h)) {
                const auto& f=lighting_.info;
                const auto choice=lightPacing_.begin({lightingRequest_.clock,f.sequence,f.capturedMs,
                    lightingGeneration_,f.map,w,h},StereoGpuTime::takeLightTiming());
                StereoGpuTime::timeLighting(choice.trial);
                lightingRequest_.paused=!choice.reuse;
                if(!choice.reuse) ++scenery::lightCounts.paused;
            } else lightPacing_.reset();
        }
        const auto liveMask=lit_.sceneryMask(lightingRequest_,w,h);
        ID3D11ShaderResourceView* directions=nullptr;
        live_->drawEye(ctx,rt,w,h,eye,overlays_ && !late,history_,(mode_ || shadowPair_)?&stableLight_:nullptr,liveMask,
                       mode_ && hasLighting && lit_.usesTrueLight()?&directions:nullptr,quality_.smallest);
#ifdef GW2VR_MOTION_AUDIT
        actorSlots_[index]=live_->submission().actorSlots;
        actorDrawn_[index]=live_->submission().actorDrawn;
        actorHeld_[index]=live_->submission().actorHeld;
        const audit::motion::Layers layers{index?0u:audit::motion::Layers::requested.exchange(0)};
        layers.save(ctx,live_->depthView(),"mesh");
#endif
#ifdef GW2VR_FRAME_AUDIT
        audit_.measuredNormals(live_->submission(),unsigned(index),unsigned(lighting_.info.sequence),bool(directions));
#endif
#ifdef GW2VR_RIG
        solidCount.end(ctx);
#endif
        Microsoft::WRL::ComPtr<ID3D11Device> ownDevice;
        ctx->GetDevice(&ownDevice);
        const bool outlined=solid && hasLighting && lighting_.separated &&
            outline_.label(ownDevice.Get(),ctx,*live_,lighting_.info,w,h,eye);
        if(!replay_) playerPresentation_.submit(index,live_->submission().player,liveTime_,pairTime_,lastImport_.evidence.actor);
        {
            const auto& eyeWork=live_->submission();
            lastImport_.evidence.inputs.eye[index]={eyeWork.placed,eyeWork.mapped,eyeWork.split,
                eyeWork.historyCandidates,eyeWork.historyMeasured,eyeWork.outside,eyeWork.historyIndices,eyeWork.outsideIndices};
            lastImport_.evidence.inputs.eye[index].issue(eyeWork,{},false);
        }
        if(!replay_) lastImport_.evidence.motion.noteEye(live_->submission().spread);
        auto& repair=lastImport_.evidence.actor.repair[index];
        repair.moved+=live_->submission().groupMoved;
#ifdef GW2VR_FRAME_AUDIT
        audit_.compareLinks(ctx,rt,index,"links-main-live");
        audit_.inputStats(index,false,*live_);
        audit_.compareLinks(ctx,live_->depthView(),index,"links-z-live");
        {
            const auto& p=live_->submission();
            FILE* file=nullptr;
            if(!fopen_s(&file,GW2VR_AUDIT_DIR "animation-eyes.tsv","a") && file) {
                std::fprintf(file,"%llu %llu %u %u %u %u %u %u %u %llu",pairTime_,liveTime_,sequence_,index,
                             p.poseOrdinal,p.refreshed,p.skinned,p.skinUpdates,p.poseScene,p.poseTime);
                // Draw index, pose flag and optional per-draw pose age.
                // See tools/MeasureAnimation.py for the packed layout.
                for(unsigned j=0;j<p.samples;++j) std::fprintf(file," %llu",p.actors[j]);
                std::fputc('\n',file);
                std::fclose(file);
            }
        }
#endif
        stats_.eyeMode=mode_;
        stats_.neutralBinds=unsigned(live_->submission().neutralBinds);
        // Both eyes use one timestamp and setting. A layer expiring during
        // a stereo pair must never disappear from just the second eye.
        if(shadowPair_) {
            const bool drawn=casters_.draw(ctx,rt,live_->walkingDepth(),w,h,eye,anchor_,pairTime_);
            if(index==1) shadowLayers=drawn ? shadowPair_ : 0;
        }
#ifdef GW2VR_EYE_AUDIT
#ifdef GW2VR_FRAME_AUDIT
        if(!index) {
            audit_.history(sequence_,*live_,history_);
            audit_.observeLight(ctx,*live_,lighting_);
            audit_.character(ctx,lighting_.auditSource?lighting_.auditSource.Get():lighting_.world.Get(),
                             lighting_.info.camera,observer_.avatar,nullptr,
                             audit::AvatarTrace::Game,sequence_,lighting_.info.lens);
            audit_.character(ctx,rt,anchor_,observer_.avatar,&eye,audit::AvatarTrace::Opaque,sequence_);
        }
        if(audit_.tracingEye(index)) {
            audit_.inspectPasses(ctx,lighting_,sequence_,eye,live_->depthView(),index);
            audit_.inspectWindow(ctx,directions,audit::PassTrace::Normals);
        }
#endif
        if(directions) audit_.step(ctx,directions,index,"eye-directions");
        audit_.step(ctx,rt,index,"native");
        audit_.step(ctx,live_->depthView(),index,"native-depth");
#endif
        if(record_.active() && !index) {
            record_.copy(ctx,rt,"native",true);
            record_.copy(ctx,live_->depthView(),"native-depth",true);
        }
        eyeMark(step+2);
        if(auto* log=ledger::observer)
            parity_.submit(ctx,log->spatial,log->elapsed(),index?ledger::View::NativeRight:ledger::View::NativeLeft,
                lighting_.info,eye,w,h,lighting_.depth.Get(),lighting_.world.Get(),live_->depthView());
        bool finish=false;
        if(mode_ && hasLighting) {
            const bool primary=bool(lighting_.world && lighting_.depth);
            // Lay down the single-view fallback first for unobstructed sky.
            const bool fill=solid || mode_==2;
            // Share the pass decision between opaque lighting and the
            // actual refractive submission. The former supplies the
            // latter's background even with planar reflections disabled.
            const auto refraction=solid ? live_->refractiveInputs() : 0u;
#ifdef GW2VR_TEST_COPY_TIME
            if(stageEye)stageEye->refMask=refraction;
#endif
            const auto layer=refraction ? LitStereo::Layer::OpaqueBeforeRefraction : LitStereo::Layer::Combined;
            auto actorCoverage=live_->poseCoverage();
#ifdef GW2VR_FRAME_AUDIT
            if(PoseCoverage::motionControl() || (!index && audit_.inspectPlayer()))
                actorCoverage.beforeTransport=[&]{
                    if(PoseCoverage::motionControl()) audit_.step(ctx,rt,index,"unmapped");
                    if(!index) audit_.character(ctx,rt,anchor_,observer_.avatar,&eye,
                                                audit::AvatarTrace::BeforePose,sequence_);
                };
            if(!index && audit_.inspectPlayer())
                actorCoverage.directOnly=[&]{
                    audit_.character(ctx,rt,anchor_,observer_.avatar,&eye,
                                     audit::AvatarTrace::Direct,sequence_);
                };
#endif
#ifdef GW2VR_TEST_SIBLING_AUDIT
            if(sibling) {
                const auto& p=live_->submission();
                sibling->native(ctx,rt,live_->depthView(),directions,p.poseOrdinal,p.refreshed,p.skinUpdates,p.groupMoved);
            }
#endif
            const bool keep=primary && lit_.draw(ctx,rt,w,h,eye,lighting_,live_->depthView(),fill,false,fill && soften_,aerial_,solid,
                                                solid && recover_ ? live_->walkingDepth() : nullptr,dense_,index,layer,
                                                actorCoverage,liveMask?lightingRequest_:scenery::SceneryLight::Request{},
                                                directions
#ifdef GW2VR_TEST_SIBLING_AUDIT
                                                ,sibling
#endif
                                                );
#ifdef GW2VR_TEST_SIBLING_AUDIT
            if(sibling)sibling->finish(ctx,keep);
#endif
            const bool full=keep && lit_.denseActive();
#ifdef GW2VR_MOTION_AUDIT
            layers.save(ctx,live_->depthView(),"lit");
            if(full)layers.save(ctx,lit_.repairSources(),"filled");
#endif
            if(keep && lit_.poseRepair()) repair.tagged+=live_->submission().groupTagged;
#ifdef GW2VR_FRAME_AUDIT
            audit_.lightStep(index,unsigned(lighting_.info.sequence),keep?lit_.lastLightAction:0u);
            if(const auto* stream=live_->poseCoverage().streams) {
                FILE* out=nullptr;
                if(!fopen_s(&out,GW2VR_AUDIT_DIR "pose-light.tsv","a") && out) {
                    std::fprintf(out,"%llu %u %u %u %u %u %u %u\n",pairTime_,sequence_,index,
                        live_->submission().skinUpdates,live_->submission().groupTagged,stream->pairs(),
                        unsigned(keep && lit_.poseRepair()),unsigned(keep && lit_.poseLighting()));
                    std::fclose(out);
                }
            }
#endif
            finish=keep && lighting_.separated && lighting_.displayCurve;
            if(index==0) {
                stats_.paired=keep;stats_.dense=full;
                if(full) stats_.left=lit_.repairedPerMille(0);
            } else {
                stats_.paired&=keep;stats_.dense&=full;
                if(full) stats_.right=lit_.repairedPerMille(1);
            }
            // Retain the rolling meshes, never repaint them with stale
            // scene images. The current frame may still supply missing sky.
            // In shadow mode only shade previous views where depth matches.
            if(combined_ && !solid) scenes_.draw(ctx,rt,w,h,eye,live_->depthView(),mode_==2 && !shadowPair_,soften_,keep);
            stats_.dome=solid && keep && lit_.domeActive();
            complete_[index]=stats_.dome;
            stats_.sky=stats_.dome?lit_.skyEvidence():LitStereo::SkyEvidence{};
            if(combined_ && solid && keep && soften_ && !stats_.dome) scenes_.sky(ctx,rt,w,h,eye,live_->depthView());
#ifdef GW2VR_EYE_AUDIT
            audit_.step(ctx,rt,index,"recovered");
#ifdef GW2VR_FRAME_AUDIT
            if(!index) audit_.character(ctx,rt,anchor_,observer_.avatar,&eye,audit::AvatarTrace::Lit,sequence_);
#endif
            audit_.step(ctx,live_->depthView(),index,"visible-depth");
#ifdef GW2VR_FRAME_AUDIT
            if(!index && stats_.dome) audit_.step(ctx,lit_.skyObservations(),index,"sky-atlas");
#endif
#endif
            if(record_.active() && !index) record_.copy(ctx,rt,"recovered",true);
            // Refractive solids own their depth. Their pixel programs read
            // the opaque result, not the later particles and layers. All
            // three screen resources have this eye's size and projection.
            if(keep && refraction) {
                ID3D11Predicate* mirrorTest=nullptr;
#if !defined(GW2VR_EYE_AUDIT) && !defined(GW2VR_FRAME_AUDIT)
                if(refraction&Material::reflection)
                    mirrorTest=live_->mirrorVisibility(ctx,w,h,eye,index);
#endif
                auto* sharedTest=live_->exclusiveMirror()?mirrorTest:nullptr;
                auto* background=lit_.background(ctx,rt,w,h,sharedTest);
                passMark(8,index);
                auto* mirror=refraction&Material::reflection ?
                    lit_.reflection(ctx,w,h,eye,lighting_.info,live_->mirror(),mirrorTest):nullptr;
                // As with soft particles, the unmodified material interpolates
                // surface depth along the original camera axis. Compare that
                // distance with this eye's opaque hit in the same coordinates.
#ifdef GW2VR_FRAME_AUDIT
                if(!index && audit_.probeReaders() && (refraction&Material::reflection)) {
                    auto* raw=lit_.linearDepth(ctx,live_->depthView(),w,h,lighting_.info.zFar);
                    audit_.mirrorProbe(ctx,*live_,eye,{background,raw,mirror},true);
                }
#endif
                auto* depth=lit_.linearDepth(ctx,live_->depthView(),w,h,lighting_.info.zFar,eye,sharedTest);
                const NativeStereo::Refraction inputs{background,depth,mirror};
                if(nameCover && beforeWater)beforeWater(live_->depthView());
                else if(nameCover && hud && overlay && overlay->names)keepSolid(ctx);
#ifdef GW2VR_TEST_COPY_TIME
                const unsigned priorRefDraws=stageEye?live_->submission().draws:0;
                if(stageEye) {
                    stageEye->note(StagePath::Refraction);
                    stageEye->note(StagePath::Predicate,mirrorTest!=nullptr);
                    stageEye->note(StagePath::Shared,sharedTest!=nullptr);
                    stageEye->note(StagePath::NameCopy,nameCover && beforeWater);
                    stageEye->note(StagePath::MirrorView,mirror!=nullptr);
                    stageEye->note(StagePath::BackgroundView,background!=nullptr);
                    stageEye->note(StagePath::DepthView,depth!=nullptr);
                }
#endif
                passMark(9,index);
                live_->draw(ctx,rt,w,h,eye,false,true,false,false,nullptr,false,nullptr,nullptr,&inputs);
#ifdef GW2VR_TEST_COPY_TIME
                if(stageEye)stageEye->refDraws=live_->submission().draws-priorRefDraws;
#endif
#ifdef GW2VR_FRAME_AUDIT
                audit_.surface(ctx,depth,live_->depthView(),lighting_.info.zFar,w,h,index,sequence_,eye);
                if(!index) audit_.mirrorProbe(ctx,*live_,eye,inputs);
#endif
#ifdef GW2VR_EYE_AUDIT
                audit_.step(ctx,mirror,index,"mirror");
                if(!index) {
                    audit_.step(ctx,live_->mirror(),0,"mirror-source");
                    audit_.step(ctx,lit_.reflectionDepth(lighting_.info,live_->mirror()),0,"mirror-depth");
                }
                audit_.step(ctx,rt,index,"refracted");
                audit_.step(ctx,live_->depthView(),index,"refracted-depth");
#endif
                if(record_.active() && !index) record_.copy(ctx,rt,"refracted");
            }
#ifdef GW2VR_FRAME_AUDIT
            if(!keep || !refraction)
                audit_.surface(ctx,nullptr,live_->depthView(),lighting_.info.zFar,w,h,index,sequence_,eye);
#endif
            passMark(10,index);
#ifdef GW2VR_MOTION_AUDIT
            layers.save(ctx,live_->depthView(),"final");
#endif
            const bool fx=keep && overlays_ && lighting_.effectColor &&
                lit_.effects(ctx,rt,w,h,eye,lighting_,live_->depthView(),index);
#ifdef GW2VR_EYE_AUDIT
            audit_.step(ctx,rt,index,"fx");
#endif
            if(record_.active() && !index) record_.copy(ctx,rt,"fx");
            if(index<2) stats_.fxPixels[index]=fx ? lit_.effectCount(index) : -1;
            (index?stats_.fxRight:stats_.fxLeft)=fx;
#ifdef GW2VR_TEST_COPY_TIME
            if(stageEye)stageEye->note(StagePath::Fx,fx);
#endif
        }
        eyeMark(step+5);
#ifdef GW2VR_FRAME_AUDIT
        if(!index) audit_.character(ctx,rt,anchor_,observer_.avatar,&eye,
                                    audit::AvatarTrace::BeforeLate,sequence_);
#endif
        if(late) {
            const auto inputs=live_->screenInputs();
            const auto background=NativeStereo::SceneInput::localScratch(
                (inputs&Material::background)?lit_.reserveBackground(ctx,rt,w,h):nullptr);
            // Only a frame with measured, separated far-plane coverage
            // can own the sky. Preserve the original material otherwise.
            const auto& source=stats_.projection;
            const bool integrated=finish && solid && stats_.fxLoaded && stats_.surfaceSubmitted &&
                SurfaceDepth::farPlane(source.slope,source.offset,lighting_.info.zFar);
#ifdef GW2VR_FRAME_AUDIT
            // Same pose, input, depth, and draw order. Only the distance
            // presented to the soft-particle shader differs.
            LateTrace control;
            if(!index && (inputs&Material::softDepth) &&
               audit_.traceLate(control,LateTrace::Pass::Control)) {
                if(auto copy=LateTrace::copyTarget(ctx,rt)) {
                    auto* raw=lit_.linearDepth(ctx,live_->depthView(),w,h,lighting_.info.zFar);
                    if(raw) live_->measureLate(control,[&]{
                        live_->draw(ctx,copy.Get(),w,h,eye,false,true,true,false,&stableLight_,true,
                                    background,raw,nullptr,nullptr,nullptr,integrated);
                        control.finish(ctx);
                    });
                }
            }
            LateTrace trace;
            struct Clear {NativeStereo& object; ~Clear(){object.trace=nullptr;}} clear{*live_};
            if(!index && audit_.traceLate(trace)) live_->trace=&trace;
#endif
            auto* depth=(inputs&Material::softDepth)?
                lit_.linearDepth(ctx,live_->depthView(),w,h,lighting_.info.zFar,eye):nullptr;
#ifdef GW2VR_FRAME_AUDIT
            if(audit_.checkLinks()) {
                if(auto copy=LateTrace::copyTarget(ctx,rt)) {
                    const unsigned tested=live_->compareLinks([&] {
                        live_->draw(ctx,copy.Get(),w,h,eye,false,true,true,false,&stableLight_,true,
                                    background,depth,nullptr,nullptr,nullptr,integrated);
                    });
                    audit_.compareLinks(ctx,copy.Get(),index,"links-effects-full",tested);
                }
            }
#endif
            passMark(11,index);
            const auto solids=live_->submission();
            live_->draw(ctx,rt,w,h,eye,false,true,true,false,&stableLight_,true,background,depth,
                        nullptr,nullptr,nullptr,integrated);
            lastImport_.evidence.inputs.eye[index].issue(live_->submission(),solids,true);
#ifdef GW2VR_TEST_COPY_TIME
            if(stageEye) {
                stageEye->note(StagePath::Late);
                stageEye->lateMask=inputs;
                stageEye->lateDraws=live_->submission().draws-solids.draws;
            }
#endif
#ifdef GW2VR_FRAME_AUDIT
            {
                FILE* out=nullptr;
                if(!fopen_s(&out,GW2VR_AUDIT_DIR "particle-pair.tsv","a") && out) {
                    const auto& s=live_->submission();
                    std::fprintf(out,"%llu %u %u %llu %llu %llu %u %u %u\n",pairTime_,sequence_,unsigned(index),
                                 liveTime_,s.particleOrdinal,s.particleTime,s.particleCalls,s.particleUpdates,s.particleElements);
                    std::fclose(out);
                }
            }
            audit_.compareLinks(ctx,rt,index,"links-effects-live");
            if(live_->trace) trace.finish(ctx);
#endif
        }
        passMark(12,index);
        bool smooth=quality_.smooth,smoothed=false;
        if(scene.view) {
            // Preserve the world-sized intermediate even if the submitted
            // eye is larger. Arming the recorder must not change quality.
            if(record_.active() && !index) record_.copy(ctx,rt,"composed");
            auto* curve=finish ? lighting_.displayCurve.Get() : nullptr;
            if(curve && ledger::observer) {
                auto* log=ledger::observer;
                parity_.submit(ctx,log->spatial,log->elapsed(),index?ledger::View::FinalRight:ledger::View::FinalLeft,
                    lighting_.info,eye,w,h,lighting_.depth.Get(),lighting_.world.Get(),live_->depthView(),scene.view,
                    nullptr,nullptr,&lit_.lightObservations());
            }
            // A world drawn smaller than the eye is smoothed before it is
            // enlarged. Enlarged, each step of a staircase is several
            // soft pixels wide, which no longer counts as an edge, and
            // the passes would run on all pixels of the eye for nothing.
            if(smooth && (w!=outputW || h!=outputH)) {
                smoothed=edges_.apply(ctx,rt,live_->depthView());
                ++(smoothed?edgesSmoothed:edgesRefused);
                if(smoothed) ++edgesBeforeEnlarging;
                smoothMark();
                smooth=false;
            }
            if(takeDisplay) {
                display=LateImage::handOver(ctx,takeDisplay);
                ++lateTakes;
                StereoGpuTime::mark(GpuParts::headsetImage);
            }
            lit_.resolveWorld(ctx,display,outputW,outputH,scene.view,w,h,curve,
                              lighting_.displayBloom.Get(),eye,lighting_.info.lens);
            rt=display;w=outputW;h=outputH;
        } else if(finish) {
#ifdef GW2VR_EYE_AUDIT
            audit_.step(ctx,rt,index,"composed");
#endif
            if(record_.active() && !index) record_.copy(ctx,rt,"composed");
            if(lit_.finishEye(ctx,rt,w,h,lighting_,eye) && ledger::observer) {
                auto* log=ledger::observer;
                parity_.submit(ctx,log->spatial,log->elapsed(),index?ledger::View::FinalRight:ledger::View::FinalLeft,
                    lighting_.info,eye,w,h,lighting_.depth.Get(),lighting_.world.Get(),live_->depthView(),lit_.preGradeEye(),
                    nullptr,nullptr,&lit_.lightObservations());
            }
        }
        passMark(13,index);
        // The world is finished and the interface not yet drawn: its
        // letters must stay as sharp as they are.
#ifdef GW2VR_FRAME_AUDIT
        if(audit_.tracingEye(index)) audit_.inspectWindow(ctx,rt,audit::PassTrace::BeforeEdges);
#endif
        if(smooth) {
            ++(edges_.apply(ctx,rt,live_->depthView())?edgesSmoothed:edgesRefused);
            smoothMark();
        }
        // The game draws its line over the finished world as well. It is
        // soft already and needs no smoothing.
        if(outlined && finish) outline_.draw(ownDevice.Get(),ctx,rt,w,h,eye,live_->depthView());
        if(index) {
            const auto& n=outline_.count();
            const unsigned now[]{n.looked,n.cleaned,n.eyes,outline_.marks,outline_.explained,n.draws,n.failed};
            for(unsigned i=0;i<outlineCounts.size();++i) outlineCounts[i].store(now[i],std::memory_order_relaxed);
        }
        stats_.effectsRendered=live_->submission().supplemental;
#ifdef GW2VR_EYE_AUDIT
        audit_.step(ctx,rt,index,"graded");
#ifdef GW2VR_FRAME_AUDIT
        audit_.character(ctx,rt,anchor_,observer_.avatar,&eye,index?audit::AvatarTrace::Right:audit::AvatarTrace::Left,sequence_);
#endif
#endif
        if(record_.active()) record_.end(ctx,rt,index);
        // The ordinary scene recorder must never save chat or the HUD.
        // Keep the original recentered pose for desk UI and the final
        // aligned pose for labels. Post-processing is already complete.
        // The registered UI has its own generation, camera and clock.
        // A long scene build must not blink an otherwise current HUD.
        auto* labelDepth=solidDepth();
        if(beforeHud)labelDepth=beforeHud(rt,w,h,eye,anchor_,live_?live_->depthView():nullptr,labelDepth,index);
        const HudDraw::Scene surroundings{labelDepth,eye,complete_[index]};
#ifdef GW2VR_NAME_PROBE
        if(hud && overlay && deskEye)
            audit_.names.measure(ctx,w,h,audit_.labelRun(),audit_.labelPicture(),index,
                                 *hud,*overlay,*deskEye,eye,anchor_,offsets.scene,surroundings);
        // No label, panel or pointer may enter the movie or the world proof.
        const bool displayed=false;
        pointer=nullptr;
#else
        const bool displayed=hud && overlay && deskEye &&
            hud->draw(ctx,rt,w,h,*deskEye,eye,anchor_,*overlay,offsets.scene,&surroundings);
#endif
        const bool pointed=!later && point(ctx,rt,w,h,eye,index,pointer,offsets.hand,overlay,deskEye,worldScale,displayed,false);
        if(later)*later=displayed;
#ifdef GW2VR_EYE_AUDIT
        if(index) audit_.observe(sequence_,liveTime_,pairDeskYaw_,observer_,anchor_,
            pointer?&pointer->info:nullptr,coneReading.load(),stats_.prefetched);
        audit_.pointer(index,pointed?&pointer->info:nullptr,observer_,anchor_);
        audit_.contact(ctx,index,pointed?pointer:nullptr);
        audit_.finish(ctx,rt,index,eye,sequence_,lighting_,stats_);
#else
        (void)pointed;
#endif
        stage(14+index);
        eyeMark(step+6);
        if(index==1 && !replay_) {
            eyeMark(17);
            stats_.sceneClock={liveTime_,-std::atan2(anchor_.front[0],anchor_.front[2]),
                               std::asin(std::clamp(anchor_.front[1],-1.f,1.f))};
            if(auto* log=ledger::observer; log && observer_.valid)
                log->pairs.submit(GetTickCount64(),liveTime_,sequence_,coneReading.load());
            surfaceReport.store(stats_);
            if(displays)shown=sequence_;
            consumedBatch=sequence_;
        }
    }
    // Where this eye stands in the scene of the last draw().
    const Eye& placed(unsigned index) const noexcept {return placed_[index];}
    // The pointer of one eye. late: above everything drawn since, also above
    // the opening for the keyboard.
    bool point(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,const Eye& eye,unsigned index,
               const Sample* pointer,float eyeOffset,const HudDraw::Pair* overlay,const Eye* deskEye,
               float worldScale,bool displayed,bool late) {
        if(delayed_) pointer=nullptr;
        HudPlacement contact;
        const auto* control=pointer && overlay && deskEye ? overlay->contact(pointer->info,displayed,contact):nullptr;
        // A missing panel transfer cannot turn a HUD pick into a
        // terrain ray. Preserve the registered physical sheet.
        const bool hasSurface=control ? displayed || pointer->info.grid.route==PointerRoute::Panel :
            !pointer || pointer->info.grid.route!=PointerRoute::Panel;
        // A producer transition may still send a perfectly valid desktop
        // cursor for Depth Mode. It has no registered pick in this world.
        const bool pointed=hasSurface && observer_.valid && pointer && pointer->info.mapped && hasLighting && mode_ &&
            pointer->info.capturedMs<=pairTime_ && pairTime_-pointer->info.capturedMs<=150 &&
            lit_.pointer(ctx,rt,w,h,control?*deskEye:eye,anchor_,*pointer,eyeOffset,control,
                         control && overlay->scale>0 ? overlay->scale:worldScale,
                         overlay?overlay->emitter:HudPlacement::neutralEmitter,0,late);
        presentation_.observe(index,pointed && !control?&pointer->info:nullptr,pairTime_);
        auto counts=pointerPresses.load();
        if(pointerPress_.eye(index,eye,anchor_,pointed?&pointer->info:nullptr,pairTime_,counts,control))
            pointerPresses.store(counts);
        return pointed;
    }
};
} // namespace vr::lab
