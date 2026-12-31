#pragma once
#include "LabEyes.h"
#include "DrawSurvey.h"
#include "imgui.h"
#include "LabHeadInput.h"
#include "MapPause.h"
#include "TravelScreen.h"
#include "WheelZoom.h"
#include "GeometryStart.h"
#include "SceneryCadence.h"
#include "CaptureDeadline.h"
#include <utility>
namespace vr::lab {
// One producer, one queued capture at most. The display can build in parallel.
struct Control {
    GeometryStart startup;
    LayoutChange layouts;
    void fullGeometry() {startup={};basicGeometry=false;sceneryDelay=WorldArrival::settleMs;}
    unsigned timeout() const {return startup.budget(captures,autoRefresh,captures==scanSequence);}
    void trace(AddonAPI_t* api,const char* event) {
        if(!api->Log) return;
        char text[420];
        const auto progress=drawsurvey::graphics().batch.progress();
        snprintf(text,sizeof text,"Geometry %s %u. %s. Imported %u, consumed %u, displayed %u, failed %u, basic %u.",
            event,captures,progress.c_str(),importedBatch.load(),consumedBatch.load(),shown.load(),failed.load(),unsigned(startup.basic));
        api->Log(LOGL_INFO,"GW2 VR",text);
    }
    void recoverOrStop(AddonAPI_t* api,const char* why,bool pendingWork=false) {
        trace(api,"interrupted");
        if(startup.recover(walking() && !parked && !mapPaused,captures,pendingWork)) {
            end("Retrying True VR Mode without optional effects and sky extension.");
            basicGeometry=true;
            queueStart();
            if(api->Log) api->Log(LOGL_WARNING,"GW2 VR","Retrying True VR Mode once with optional effects and sky extension paused.");
        } else captureFailed(why);
    }
    HeadInput headInput;
    scenery::SceneryCadence pacing;
    scenery::SceneryCadence::View pacingView{};
    scenery::SceneryCadence::Rate pace{};
    static unsigned activitySerial() noexcept {
        return axis::worldClicks.load()+axis::grip.starts.load()+axis::actions.starts.load()+axis::keyTap.keys.load()+
               unsigned(axis::wheelAt.load());
    }
    static float turnSpeed(const HeadPoseSample& h) noexcept {
        return std::hypot(h.yawRate,h.pitchRate);
    }
    static bool manualTravel() noexcept {
        // A physical drag also counts while the game is draining queued
        // input. Its free-look left button alone can be headset-driven.
        return axis::manualDrag.load() || axis::held(VK_RBUTTON) || axis::held('W') ||
               axis::held('A') || axis::held('S') || axis::held('D');
    }
    bool deferLate(uint64_t now) noexcept {
        if(pace==scenery::SceneryCadence::Rate::Unrestricted || !pacing.settled()) return false;
        const auto h=headSample.read();
        if(!h.valid || manualTravel() || changes.load() || drawsurvey::graphics().batch.needsEffectFrame()) {
            pacing.clear();return false;
        }
        return pacing.late(now,activitySerial(),h.stamp,h.epoch,h.yaw,h.pitch,turnSpeed(h));
    }
    bool initialized{}, request{}, closed{}, waiting{}, merge{};
    ID3D11Device* source{}; // identity only, never dereferenced
    unsigned captures{};
    bool autoRefresh{},sweepEnabled{true},atStart{},carryFailed{};
    bool preferShadows{};
    MapIdentity worldId{};
    WorldArrival arrival{};
    CaptureProjection worldProjection{};
    WorldContinuity continuity{};
    enum Change : unsigned { incomplete=1, overlayOpen=2, changedWorld=4, changedSurface=8 };
    std::atomic<unsigned> changes{};
    bool acceptsWorld(const good_render::Moment& m) noexcept {
        const auto owner=drawsurvey::renderThread.load();
        if(!owner || owner==GetCurrentThreadId()) {
            if(!drawsurvey::inDraw) return true;
            // Good Render can announce both boundaries inside our first
            // context query. Their borrowed depth/camera are valid only
            // now. Capture them without advancing or retiring a packet.
            if(!m.map && m.context && m.context==drawsurvey::arming.load() &&
               (m.moment==good_render::MOMENT_AFTER_OPAQUE ||
                m.moment==good_render::MOMENT_AFTER_DECALS)) return true;
        }
        // Do not dereference or retain D3D resources outside the producer.
        if(m.map || (m.moment==good_render::MOMENT_WORLD_FINISHED && MapIdentity::read(m).mapOpen))
            changes.fetch_or(overlayOpen);
        return false;
    }
    // Accept translation before world finish only from an established
    // producer and the same map, instance and mount. This callback must
    // never advance world identity, hand tracking or the scene queue.
    WalkAvatar earlyAvatar(const good_render::Moment& m) const noexcept {
        if(m.moment!=good_render::MOMENT_AFTER_OPAQUE || m.map || !m.camera ||
           !walking() || !currentPair() || changes.load() || overlayThisPost)return {};
        const auto id=MapIdentity::read(m);
        return !id.mapOpen && id.same(worldId) && id.mount==worldId.mount ? WalkAvatar::read(m):WalkAvatar{};
    }
    bool overlayThisPost{},worldThisPost{},mapInterface{};
    GamePanel gamePanel(bool gameplay) noexcept {
        // The first fully covered map frame may have no callback of its
        // own. The opening packet can be skipped by the shared bridge.
        if(overlayThisPost) mapInterface=true;
        else if(worldThisPost || !gameplay) mapInterface=false;
        if(mapInterface) return GamePanel::WorldMap;
        if(!gameplay && !worldThisPost && wantsGeometry()) return GamePanel::Loading;
        return GamePanel::Ordinary;
    }
    bool withholdWorld(bool gameplay) const {
        return mapPaused || (!gameplay && !continuity.holding);
    }
    uint64_t sceneryDelay=WorldArrival::settleMs;
    bool mapPaused{},retryAfterMap{},learnNext{},pendingStart{},completeWorld{};
    bool mapReady{},parked{},feedGap{};
    bool autoLearn{true},mountChanged{};
    unsigned startMarkers{},startEligible{};
    unsigned scanSequence{};
    AngleSweep sweep;
    unsigned recorded{};
    float yaw=-1.f;
    // The one-packet import handshake is the real limit. Don't miss
    // a ready frame by quantising a second 33 ms gate at ~15.6 ms.
    static constexpr int walkingHz=60;
    int refreshHz=6;
    ULONGLONG earliest{};
    CaptureDeadline sceneClock;
    bool phasePermission{};
    void allowPhase(bool ok) noexcept {
        if(!ok)sceneClock.clear();
        phasePermission=ok;
    }
#ifdef GW2VR_MOTION_AUDIT
    double nextSceneMs{};
    SceneDemand::Source sourceClock;
    bool waitingForTurn() const noexcept {
        if(!audit::motion::onDemand || !walking() || !earliest || refreshHz!=walkingHz ||
           captures<8 || !show || !shown || request || parked || mapPaused || learnNext ||
           shadowScenery || scanning() || retryAfterMap || liveFront || changes.load() ||
           drawsurvey::graphics().batch.needsShadowFrame() ||
           drawsurvey::graphics().batch.needsEffectFrame())return false;
        if(!audit::motion::capturePlan.read().defer(monotonicMs(),captures,sourceClock.period()))return false;
        ++audit::motion::delayedStarts;
        return true;
    }
#endif
    void nextScene(ULONGLONG now) noexcept {
        if(!earliest)sceneClock.clear();
        earliest=now+1000/std::max(1,refreshHz);
#ifdef GW2VR_MOTION_AUDIT
        const double at=monotonicMs();
        nextSceneMs=at+1000./std::max(1,refreshHz);
#endif
        if(phasePermission && refreshHz==walkingHz && walking()) {
#ifdef GW2VR_MOTION_AUDIT
            sceneClock.started(at);
            ++audit::motion::phaseStarts;
#else
            sceneClock.started(monotonicMs());
#endif
        } else sceneClock.clear();
    }
    bool sceneDue(ULONGLONG now) const noexcept {
        const bool due=now>=earliest;
#ifdef GW2VR_MOTION_AUDIT
        if(waitingForTurn())return false;
        // Change only the clock used to measure the 60 Hz limit, keeping
        // the ordinary approval from each capture lane and the import gate.
        if(earliest && nextSceneMs && refreshHz==walkingHz && walking()) {
            const double at=monotonicMs();
            const bool precise=at>=nextSceneMs;
            if(precise && !due)++audit::motion::timeGain;
            if(!precise && due)++audit::motion::timeHold;
            if(!phasePermission && audit::motion::fineClock)return precise;
        }
#endif
        if(earliest && phasePermission && refreshHz==walkingHz && walking()) {
            const double at=monotonicMs();
            if(sceneClock.active(at))return sceneClock.due(at);
        }
        return due;
    }
    ULONGLONG deadline{}, lastWorld{};
    const char* reason{};
    bool walking() const {return captures && !closed && !merge && autoRefresh && !walkPacket && show && continuous;}
    bool wantsGeometry() const {return pendingStart || (!closed && show && (request || captures));}
    bool currentPair() const {return !closed && !mapPaused && show && shown.load()>mapThrough.load();}
    // Consume the native origin and avatar from the same world callback.
    // PostRender decides whether the wheel belonged to the game. A menu
    // pulse can never be replayed against a later world or a new mount.
    OrbitSample currentOrbit{};
    MapIdentity zoomWorld{};
    WheelZoom zoom{};
    uint64_t focusWheel{};
    bool updateZoom(bool enabled,bool input,uint64_t wheel) noexcept {
        const auto sample=std::exchange(currentOrbit,OrbitSample{});
        if(!enabled || !wantsGeometry()) {
            zoom.reset();
            zoomWorld={};
            focusWheel=0;
            wheelOrbit=OrbitSample{};
            return false;
        }
        if(worldId.valid()) {
            if(!zoomWorld.same(worldId)) {zoom.reset();focusWheel=0;}
            else if(zoomWorld.mount!=worldId.mount) {zoom.pause();focusWheel=0;}
            zoomWorld=worldId;
        }
        const auto now=GetTickCount64();
        const bool world=input && walking() && currentPair() && worldId.valid();
        const bool active=world && worldId.gameInput;
        // Windows can return foreground ownership a frame before the
        // Mumble UI flag catches up. Keep only that foreground scroll,
        // never a menu, chat, background or previous-map event.
        if(!world || (!active && !worldId.focusPending) || now-focusWheel>150) focusWheel=0;
        if(active) {
            zoom.observe(sample,now,wheel?wheel:focusWheel?now:0);
            focusWheel=0;
        } else {
            if(world && worldId.focusPending && wheel) focusWheel=wheel;
            zoom.pause(now);
        }
        wheelOrbit=zoom.target();
        return active;
    }
    void queueStart() {pendingStart=true;arrival={};}
    void selectDepth() {
        pendingStart=learnNext=false;
        reason=nullptr;
        if(closed || parked) return;
        if(!captures) {
            request=false;
            show=continuous=false;
            return;
        }
        // Finish any in-flight submission. The two eyes use live depth
        // while we keep the validated shader layouts for a fast resume.
        if(walking() && !mapPaused && !retryAfterMap && !failed) {
            parked=true;
            request=false;
            show=false;
            drawsurvey::schedule(nullptr,nullptr);
        } else end(nullptr);
    }
    void walkingDefaults() {
        rememberTurns=levelHorizon=true;
        refreshHz=walkingHz;
    }
    void selectGeometry() {
        if(wantsGeometry()) return;
        if(parked) {
            parked=false;
            earliest=0;
            continuous=show=true;
            return;
        }
        if(captures && !closed) end("Rebuilding the view.");
        fullGeometry();
        followAvatar=true;
        walkingDefaults();
        queueStart();
    }
    void startWalking() {
        layouts={};
        parked=false;
        merge=false;panorama=false;
        autoRefresh=continuous=true;
        staleAfterMs=maxAge(refreshHz);
        show=request=true;
    }
    void end(const char* why) {
        headInput.retireGeometry();
        preferShadows=shadowScenery=false;
        walkPacket=0;
        frontHeld=frontStopped=liveFront=false;
        continuous=false;
        show=false;
        mapPaused=mapReady=feedGap=parked=retryAfterMap=learnNext=pendingStart=false;
        completeWorld=mountChanged=false;
        continuity={};
        {
            std::lock_guard guard(batchMutex);
            retired=false;
            closed=discard=true;
        }
        batchChanged.notify_all();
        request=waiting=false;
        reason=why;
        drawsurvey::stop(false);
    }
    // A new map needs fresh per-world resources. Only the continuous
    // Geometry selection crosses this boundary. Frozen captures and a
    // calibration explicitly parked in Live Depth must remain inactive.
    void leaveWorld(const char* why) {
        const bool resume=walking() || (request && autoRefresh && !merge && continuous && show);
        const bool shadows=preferShadows;
        end(parked ? nullptr : why);
        lastWorld=0;
        worldId={};
        if(resume) {
            preferShadows=shadows;
            fullGeometry();
            queueStart();
        }
    }
    void waitForScenery(AddonAPI_t* api) {
        const bool changed=drawsurvey::graphics().batch.projectionChanged();
        if(sceneryDelay==WorldArrival::settleMs || changed)
            trace(api,changed ? "waiting for stable projection" : "waiting for scenery");
        // GW2 may restore its camera before streaming in usable meshes.
        // Stay on the game image and back off while it is effectively empty.
        // A failed GPU operation still follows the bounded error path.
        const bool shadows=preferShadows;
        end(changed ? "Waiting for the new camera." : "Waiting for scenery.");
        preferShadows=shadows;
        // A replacement capture starts numbering from one. Sequence-local
        // retry markers cannot leak into the next world. Keep actual GPU
        // failure history and the backoff until the second pair is usable.
        startup.retried=startup.reported=startup.extended=0;
        sceneryDelay=std::min<uint64_t>(sceneryDelay*2,2800);
        queueStart();
    }
    void captureFailed(const char* why) {
        if(!merge || !liveFront || !captures) {end(why);return;}
        // The producer can no longer guarantee a complete new packet.
        // Keep the last private panorama available, including after a
        // switch back to live depth. A world/device change still ends it.
        frontStopped=true;
        frontHeld=true;
        request=waiting=autoRefresh=continuous=false;
        sweep.clearCandidate();
        drawsurvey::stop(false);
    }
    bool scanning() const {return scanSequence && scanSequence==captures;}
    bool established() const {
        return walking() && (captures>1 || canRecapture(1));
    }
    void pauseWorld(bool gap) {
        mapPaused=true;
        feedGap=gap;
        mapReady=learnNext=request=false;
        drawsurvey::schedule(nullptr,nullptr);
        drawsurvey::surfaceEnd();
        retryAfterMap=drawsurvey::graphics().batch.interruptRefresh();
        if(retryAfterMap && captures==scanSequence) scanSequence=0;
        mapThrough=captures-unsigned(retryAfterMap);
        mapPauseTime=GetTickCount64();
    }
    void interruptWorld(bool gap) {
        if(!established() || !worldId.valid()) {
            leaveWorld("World interrupted before calibration finished.");
            return;
        }
        pauseWorld(gap);
    }
    void tick(AddonAPI_t* api, bool running, bool sourceReady, bool rendererChanged=false) {
        // Retire an unfinished interval at the producer's PostRender
        // boundary, never from a nested world/map callback in a GPU copy.
        const unsigned change=changes.exchange(0);
#ifdef GW2VR_MOTION_AUDIT
        if(audit::motion::onDemand) {
            if(change || rendererChanged || !running || !sourceReady || mountChanged || !walking() || parked || mapPaused)
                sourceClock={};
            else sourceClock.post(monotonicMs());
        }
#endif
        if(change || rendererChanged || !running || !sourceReady || mountChanged || !walking() || parked || mapPaused)
            pacing.clear();
        overlayThisPost=(change&overlayOpen)!=0;
        worldThisPost=completeWorld || (change&changedWorld)!=0;
        if(change) {
            completeWorld=mapReady=false;
            continuity={};
            if(!closed && (captures || request)) {
                if(!mapPaused && (change&overlayOpen) && api->Log)
                    api->Log(LOGL_INFO,"GW2 VR","Geometry suspended for the world map.");
                if(change&changedWorld) leaveWorld("Map or instance changed.");
                else if(change&changedSurface) {
                    if(api->Log) api->Log(LOGL_INFO,"GW2 VR","World size changed. Fitting the new view.");
                    leaveWorld("Fitting the new world size.");
                }
                else if(!mapPaused) interruptWorld(!(change&overlayOpen));
            }
            if(change&overlayOpen) feedGap=false;
        }
        // A renderer change consumes the old device's private scene, not a
        // material retry. Reuse the same retirement and recalibration path
        // as a world change, including the explicit Depth Mode preference.
        if(rendererChanged && !closed && !failed && (captures || request || parked)) {
            if(api->Log) api->Log(LOGL_INFO,"GW2 VR","Renderer changed. Retiring the previous device's scene.");
            leaveWorld("Restarting True VR Mode on the main renderer.");
        }
        drawsurvey::graphics().batch.setAutoLearn(autoLearn && walking() && !mapPaused && running && sourceReady);
        if(mountChanged) {
            mountChanged=false;
            if(autoLearn && walking()) drawsurvey::graphics().batch.prioritizeAutoLearn();
        }
        auto* swap=static_cast<IDXGISwapChain*>(api->SwapChain);
        if(!initialized && swap) {
            initialized=true;
            drawsurvey::load(api);
        }
        const bool fresh=std::exchange(completeWorld,false);
        if(pendingStart) {
            auto* state=api->DataLink_Get ? static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)) : nullptr;
            if(!arrival.ready(worldId,lastWorld,GetTickCount64(),fresh && running && sourceReady &&
                              state && state->IsGameplay && drawsurvey::installed,sceneryDelay,worldProjection)) return;
            if(closed && !retired) return;
            Microsoft::WRL::ComPtr<ID3D11Device> device;
            if(!swap || FAILED(swap->GetDevice(IID_PPV_ARGS(&device))) || !device ||
               device.Get()!=drawsurvey::watching.load() || (source && source!=device.Get())) {
                if(!closed) end("Game device changed. Restart GW2.");
                reason="Game device changed. Restart GW2.";pendingStart=false;return;
            }
            if(closed && !drawsurvey::graphics().batch.resetCapture()) return;
            captures=recorded=scanSequence=0;
            earliest=deadline=0;sweep={};yaw=-1.f;atStart=carryFailed=false;
            mapThrough=failed=0;mapPauseTime=0;
            mergeFull=false;walkAdvance=orbitMetres=closer=0.f;
            closed=pendingStart=false;reason=nullptr;
            startWalking();
            discard=false;
            if(api->Log) {
                char msg[200];
                snprintf(msg,sizeof msg,"Starting third-person capture on map %u. Shaders %lu, layout hook %u, source %u x %u.",
                         worldId.map,drawsurvey::inspected.load(),unsigned(drawsurvey::layoutAddress!=nullptr),
                         drawsurvey::sceneWidth,drawsurvey::sceneHeight);
                api->Log(LOGL_INFO,"GW2 VR",msg);
            }
        }
        if(closed) return;
        if(!request && !captures) return;
        const bool enable=preferShadows && followAvatar && rememberTurns && !merge && autoRefresh && show && continuous;
        if(shadowScenery.exchange(enable) && !enable) drawsurvey::graphics().batch.pauseShadows();
        auto* link=api->DataLink_Get ? static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)) : nullptr;
        auto now=GetTickCount64();
        if(!swap) {end("Game swap chain unavailable.");return;}
        if(!running) {end("VR capture stopped.");return;}
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        if(FAILED(swap->GetDevice(IID_PPV_ARGS(&device))) || !device ||
           (source && source!=device.Get())) {end("Game device changed.");return;}
        source=device.Get();
        using Feed=MapIdentity::Feed;
        bool gameplay=link && link->IsGameplay && fresh;
        const bool calibrating=walking() && waiting && captures==1 && drawsurvey::graphics().batch.calibrationInFlight();
#ifdef GW2VR_EYE_AUDIT
        // Exercise one lost gameplay signal in the simulator. Don't
        // modify the Nexus link or any other add-on's view of the game.
        static bool testedGap=GetFileAttributesA(GW2VR_AUDIT_DIR "no-gap")!=INVALID_FILE_ATTRIBUTES ||
                              GetFileAttributesA(GW2VR_AUDIT_DIR "motion-check")!=INVALID_FILE_ATTRIBUTES;
        static bool testedStart=testedGap;
        if(gameplay && established() && !mapPaused && worldId.valid() && auditTurnGap.exchange(false)) {
            gameplay=false;
            if(api->Log) api->Log(LOGL_INFO,"GW2 VR","Audit dropping one gameplay signal during the turn.");
        }
        if(!testedStart && gameplay && calibrating && !mapPaused && worldId.valid()) {
            testedStart=true;
            gameplay=false;
            if(api->Log) api->Log(LOGL_INFO,"GW2 VR","Audit injecting a lost gameplay signal during calibration.");
        }
        if(!testedGap && gameplay && established() && !mapPaused && captures>=120 && worldId.valid()) {
            testedGap=true;
            gameplay=false;
            if(api->Log) api->Log(LOGL_INFO,"GW2 VR","Audit injecting one lost gameplay signal.");
        }
#endif
        const bool continuousView=continuity.update(gameplay,link && fresh && !mapPaused && established() &&
            worldId.valid() && !worldId.mapOpen && !parked,now,lastWorld);
        const auto feed=worldId.feed(established(),mapPaused,mapReady,gameplay || continuousView,now,lastWorld,calibrating);
        if(feed==Feed::Retire) {
            leaveWorld(!link || !link->IsGameplay ? "Gameplay unavailable." : "World updates interrupted.");return;
        }
        if(feed==Feed::Pause) {
            pauseWorld(true);
            if(api->Log) {
                char line[160];
                snprintf(line,sizeof line,"Geometry paused at %u. In the world %u, world age %llu ms.",
                    captures,unsigned(gameplay),now>=lastWorld ? now-lastWorld : 0ULL);
                api->Log(LOGL_INFO,"GW2 VR",line);
            }
        }
        if(feed==Feed::Resume) {
            if(failed) {leaveWorld("Interrupted capture could not be imported.");return;}
            if(api->Log) api->Log(LOGL_INFO,"GW2 VR","Geometry resumed on a fresh view of the same instance.");
            mapPaused=mapReady=feedGap=false;
            deadline=now+timeout();
            earliest=0;
        }
        if(mapPaused) {
            // No world callbacks arrive under the fully open map. Retire a
            // sealed fence, but keep the shader registry alive and stay idle.
            drawsurvey::poll();
            return;
        }
        if(retryAfterMap) {
            if(!drawsurvey::refresh(false,false,true)) {leaveWorld("Map refresh could not resume.");return;}
            retryAfterMap=false;
            waiting=true;
            deadline=now+timeout();
        }
        if(frontStopped) {
            if(std::atomic_load(&queuedBatch)) clearBatches();
            return;
        }
        // The worker can acknowledge between two game posts. Let the
        // next ordinary live capture start on this post, even if a
        // shadow pass makes an early marker retry impossible.
        if(failed.load()) {recoverOrStop(api,"Could not prepare this frame. Returning to Depth Mode.");return;}
        if(walking() && sourceReady && !parked && !mapPaused && captures>=24 &&
           startup.restore(surfaceReport.load().id)) {
            basicGeometry=false;
            if(api->Log) api->Log(LOGL_INFO,"GW2 VR","Stable after retry. Restored sky and surface capture.");
        }
        if(sceneryDelay!=WorldArrival::settleMs && currentPair() && shown.load()>=2)
            sceneryDelay=WorldArrival::settleMs;
        if(waiting && captures<=4 && canRecapture(captures) && startup.reported!=captures) {
            startup.reported=captures;
            trace(api,"acknowledged");
        }
        if(waiting && walking() && sourceReady && !parked && captures>1 && captures!=scanSequence &&
           drawsurvey::graphics().batch.emptyResult()) {
            if(startup.retried!=captures) {
                startup.retried=captures;
                trace(api,"retrying empty frame");
                if(drawsurvey::retryEmpty(device.Get())) {
                    deadline=now+timeout();
                    drawsurvey::poll();
                    return;
                }
            }
            // A completed survey followed by two incompatible refreshes
            // means the old fit cannot serve the new view. Refit on fresh
            // world data even after an earlier retry. Never change the mode
            // or disable unrelated material passes for an empty draw list.
            if(drawsurvey::graphics().batch.needsNewView()) {waitForScenery(api);return;}
            recoverOrStop(api,"No usable geometry after retry. Returning to Depth Mode.");return;
        }
        if(autoLearn && walking() && sourceReady && !parked && !mapPaused && !learnNext) {
            const auto report=surfaceReport.load();
            if(report.id<=captures && layouts.observe(report.id,report.eligible,report.unknown)) {
                // Continue serving both eyes. Only a deliberate manual
                // scan may replace a normal refresh with full calibration.
                drawsurvey::graphics().batch.learnInBackground();
                if(api->Log) api->Log(LOGL_INFO,"GW2 VR","New bindings. Inspecting in the background.");
            }
        }
        if(waiting && autoRefresh && !merge && !walkPacket && canRecapture(captures)) waiting=false;
        // The button requests one fresh front. Never import a second packet
        // until the display worker accepts or rejects this one as a pair.
        if(walkPacket && !waiting && !atStart) {
            walkPacket=0;
            liveFront=false;
            request=false;
        }
        if(liveFront && !atStart) request=false;
        // With overlapping captures the next scene may start while the last
        // one is still on its way. Only in plain walking mode, never around
        // a map, a learning scan or shadow recovery.
        const bool due=sceneDue(now);
#if defined(GW2VR_TEST_COPY_TIME) && defined(GW2VR_MOTION_AUDIT)
        // Test only, before committing to a light intervening picture.
        // A post-Present delay cannot change this admission decision.
        auto& timing=audit::motion::intake;
        const auto offer=timing.offerMs.load(std::memory_order_relaxed);
        if(offer && waiting && due && captures>=24 && walking() && autoRefresh && show && shown &&
           sourceReady && !parked && !learnNext && !shadowScenery && !scanning() && !mapPaused &&
           !overlayThisPost && !merge && !walkPacket && !liveFront && !request && !retryAfterMap &&
           !drawsurvey::inDraw && GetCurrentThreadId()==drawsurvey::renderThread && !worldId.inCombat &&
           audit::copyTimeline.active()) {
            auto& ring=drawsurvey::graphics().batch;
            const double at=monotonicMs();
            const auto slices=audit::PictureDelay::offer(offer,[]{return monotonicMs();},
                [](unsigned ms){Sleep(ms);},[&] {
                    return !changes.load() && !failed && !canRecapture(captures) &&
                        ring.admission()==CaptureRing::Admission::Busy;
                });
            if(slices) {
                const double span=monotonicMs()-at;
                ++timing.offers;
                if(span>=0 && span<1000)timing.micros+=static_cast<unsigned long long>(span*1000+.5);
                if(!(span>=0 && span<=offer+2.)) {++timing.over;timing.offerMs=0;}
                if(canRecapture(captures))waiting=false;
                if(!waiting || ring.canOverlap())++timing.woken;
                now=GetTickCount64();
            }
        }
#endif
        const bool overlap=waiting && walking() && show && sourceReady && !parked && !learnNext && !shadowScenery &&
            !scanning() && due && drawsurvey::graphics().batch.canOverlap();
#ifdef GW2VR_MOTION_AUDIT
        if(walking() && sourceReady && !parked && !learnNext && !shadowScenery && !scanning()) {
            auto& in=audit::motion::intake;
            ++in.posts;
            if(due) {
                ++in.due;
                if(!waiting)++in.early;
                else if(overlap)++in.dual;
                else switch(drawsurvey::graphics().batch.admission()) {
                case CaptureRing::Admission::Spacing: ++in.limited;break;
                case CaptureRing::Admission::Busy: ++in.busy;break;
                case CaptureRing::Admission::Retired: ++in.released;break;
                default: ++in.other;break;
                }
            }
        }
#endif
        bool skip=false;
        if(pace!=scenery::SceneryCadence::Rate::Unrestricted) {
            const auto h=headSample.read();
            auto v=pacingView;
            v.world=v.now;v.now=now;
            v.epoch=h.epoch;v.pose=h.stamp;v.pitch=h.pitch;v.yaw=h.yaw;
            v.speed=turnSpeed(h);
            v.events=activitySerial();
            v.ready=v.ready && h.valid && worldThisPost && walking() && captures>=8 && shown && sourceReady &&
                worldId.gameInput && !worldId.inCombat && !parked && !mapPaused && !scanning() && !learnNext &&
                !walkPacket && !merge && !liveFront && !request && drawsurvey::graphics().batch.animation().available() &&
                !drawsurvey::graphics().batch.needsShadowFrame() && headInput.activity()==ConeOverlap::Activity::Still;
            static_assert(scenery::SceneryCadence::maxPosts<=BetweenFrame::maxIntervals);
            v.busy=!link || link->IsMoving || drawsurvey::graphics().batch.needsEffectFrame() ||
                (v.ready && manualTravel());
#ifdef GW2VR_MOTION_AUDIT
            pacing.observe(pace,v,audit::motion::intake.settleMs.load());
#else
            pacing.observe(pace,v);
#endif
            if((!waiting || overlap) && due && !request) skip=pacing.defer(now);
#ifdef GW2VR_MOTION_AUDIT
            if(skip)audit::motion::intake.deferred(monotonicMs(),false);
#endif
        } else pacing.clear();
#if defined(GW2VR_MOTION_AUDIT) && defined(GW2VR_TEST_COPY_TIME)
        // Snapshot only. No attempt to refresh, reap, re-read a packet or change a gate.
        if(const auto shadow=audit::copyTimeline.shadow.read();shadow) {
            using Mark=audit::AdmissionSample;
            const auto run=audit::copyTimeline.active();
            const unsigned imported=importedBatch.load(),consumed=consumedBatch.load();
            const bool ordinary=walking() && captures>=8 && autoRefresh && show && shown && sourceReady &&
                !parked && !learnNext && !scanning() && !mapPaused && !overlayThisPost &&
                !merge && !walkPacket && !liveFront && !retryAfterMap && !request && !changes.load() &&
                !failed && !discard && worldThisPost;
            const bool shadowWork=ordinary && (shadowScenery || drawsurvey::graphics().batch.needsShadowFrame());
            const bool effectWork=ordinary && drawsurvey::graphics().batch.needsEffectFrame();
            const bool busy=ordinary && due && waiting && !overlap &&
                drawsurvey::graphics().batch.admission()==CaptureRing::Admission::Busy;
            const auto instant=monotonicMs();
            unsigned bits=unsigned(ordinary)*Mark::Ordinary | unsigned(due)*Mark::Due |
                unsigned(waiting)*Mark::Waiting | unsigned(overlap)*Mark::Overlap |
                unsigned(skip)*Mark::Skipped | unsigned(request)*Mark::Requested |
                unsigned(busy)*Mark::OccupiedLane | unsigned(shadowWork)*Mark::ShadowWork |
                unsigned(effectWork)*Mark::EffectWork;
            if(imported!=importedBatch.load() || consumed!=consumedBatch.load())bits|=Mark::Raced;
            audit::copyFrame.admission=audit::copyTimeline.shadow.sample(
                run,shadow,instant,captures,imported,consumed,bits);
        }
#endif
        if(!skip && captures && (!waiting || overlap) && autoRefresh && show && sourceReady && due && (!merge || atStart)) request=true;
        if(captures && !waiting && merge && !liveFront && !mergeFull && sweepEnabled && show && sourceReady &&
           captures<5 && sweep.ready && now-sweep.last<180) request=true;
        if(request && (!waiting || overlap)) {
            sweep.clearCandidate();
            request=false;
            if(!captures) {
                startMarkers=drawsurvey::markers;
                startEligible=drawsurvey::eligible;
                if(!drawsurvey::start(device.Get(),swap,autoRefresh && !merge && continuous)) {
                    end("Could not start True VR. Restart GW2.");return;
                }
            } else if(overlap) {
                // Only an extra. The scene under way still arrives.
                if(!drawsurvey::refresh()) {drawsurvey::poll();return;}
            } else if(!drawsurvey::refresh(merge && !liveFront,learnNext && walking())) {
                captureFailed("Refresh unavailable. Returning to Depth Mode.");return;
            }
            if(learnNext && walking()) {
                scanSequence=captures+1;
                layouts.scanning(scanSequence);
            }
            learnNext=false;
            ++captures;
            pacing.started(now);
            drawsurvey::graphics().batch.allowEffects(startup.beginLayer(captures,surfaceReport.load().id));
            waiting=true;
            deadline=now+timeout();
            nextScene(now);
        }
        drawsurvey::poll();
        if(waiting && captures==1 && (drawsurvey::graphics().batch.missingCalibration() ||
           (drawsurvey::markers!=startMarkers && drawsurvey::eligible==startEligible))) {
            if(walking()) waitForScenery(api);
            else end("GW2 sent no usable geometry in the first frame.");
            return;
        }
        // If the XR worker imports during the next frame's early passes,
        // a ready capture need not lose a full game frame.
        if(captures && !learnNext && autoRefresh && (!merge || atStart) && show && sourceReady && now+18>=earliest &&
           !drawsurvey::graphics().batch.needsShadowFrame())
            drawsurvey::schedule([](void* owner) {
                auto& c=*static_cast<Control*>(owner);
                const auto at=GetTickCount64();
                if(!c.sceneDue(at) || c.request || !show || failed || !continuous || drawsurvey::graphics().batch.needsShadowFrame() ||
                   !c.autoRefresh || (c.merge && !c.atStart) || c.closed) return false;
#ifdef GW2VR_MOTION_AUDIT
                auto& in=audit::motion::intake;
                auto& ring=drawsurvey::graphics().batch;
                ++in.marker;
                const bool plain=canRecapture(c.captures);
                if(!plain) {
                    if(!c.waiting || !c.walking() || c.parked || c.mapPaused || c.learnNext || c.scanning() ||
                       c.retryAfterMap || shadowScenery || c.changes.load() || !ring.markerOverlap())return false;
                    ++in.candidate;
                    if(!in.retry)return false;
                }
                if(c.deferLate(at)) {in.deferred(monotonicMs(),true);return false;}
                if(!(plain ? drawsurvey::refresh() : drawsurvey::tryMarkerOverlap(owner,c.captures,c.changes))) {
                    ++in.refused;return false;
                }
                if(plain && in.credit)ring.startedAtMarker();
                if(plain)++in.late;
                else ++in.extra;
#else
                if(!canRecapture(c.captures) || c.deferLate(at) || !drawsurvey::refresh())return false;
#endif
                ++c.captures;
                c.pacing.started(at);
                drawsurvey::graphics().batch.allowEffects(c.startup.beginLayer(c.captures,surfaceReport.load().id));
                c.waiting=true;
                c.deadline=at+c.timeout();
                c.nextScene(at);
                return true;
            },this);
        // The runtime can ask us to stop submitting images temporarily.
        // The pair cannot be acknowledged until projection resumes.
        if(waiting && !sourceReady) deadline=now+timeout();
        if(failed.load()) {recoverOrStop(api,"Could not prepare this frame. Returning to Depth Mode.");return;}
        if(waiting && walkPacket && canRecapture(captures)) {
            carryFailed=panorama.load();
            if(!carryFailed) {
                merge=false;
                autoRefresh=true;
                earliest=0;
                refreshHz=walkingHz;
                staleAfterMs=maxAge(refreshHz);
            }
            walkPacket=0;
            liveFront=frontHeld=false;
            waiting=false;
        } else if(waiting && canRecapture(captures)) {
            waiting=false;
        } else if(waiting && now>=deadline) {
            // Resizing the swapchains can temporarily clear shown. The
            // last *completed* pair still identifies this world's queue.
            // Check the reader before publication to cover the handoff.
            const bool processing=walking() && drawsurvey::graphics().batch.processingCapture(captures);
            const auto last=surfaceReport.load().id;
            const bool queued=walking() && last>mapThrough.load() && GeometryStart::queued(captures,
                drawsurvey::graphics().batch.readyForImport(),last,consumedBatch.load(),importedBatch.load());
            const bool pending=drawsurvey::graphics().batch.waitingForGpu() || processing || queued || drawsurvey::graphics().batch.backlog();
            deadline+=startup.queueGrace(captures,timeout(),pending);
            if(now>=deadline) {
                // A queued packet behind a slow initial compilation is not
                // proof that effects failed. Permit the one bounded retry
                // to restore full rendering after a run of accepted pairs.
                const bool pendingBuild=startup.warmingLayers(captures) &&
                    importedBatch.load()>consumedBatch.load();
                recoverOrStop(api,"Could not validate this frame. Returning to Depth Mode.",pending || pendingBuild);
            }
        }
    }
    void observe(const good_render::Moment& m,const DrawCamera::Ticket& view={}) {
        const bool finished=m.moment==good_render::MOMENT_WORLD_FINISHED;
        if(finished || m.map) currentOrbit={};
        const auto id=finished ? MapIdentity::read(m) : MapIdentity{};
        // Map animations can start at any callback. While fully open there
        // are no world callbacks at all. Never count a partial interval as
        // a valid arrival, even if the previous camera is still available.
        const bool overlay=m.map || id.mapOpen;
        if(overlay || (finished && (!id.valid() || !m.camera || !m.linear_depth || !m.context ||
            !m.width || !m.height || m.width>16384 || m.height>16384 ||
            !std::isfinite(m.z_far) || m.z_far<=0 || !Lens::perspective(m.camera->fov,m.camera->aspect).valid()))) {
            if(ledger::observer && !drawsurvey::inDraw) ledger::observer->end(false);
            changes.fetch_or(overlay?overlayOpen:incomplete);
            return;
        }
        if(changes.load()) return;
        if(finished) {
            if(!closed && (captures || request) && !worldId.same(id)) {
                changes.fetch_or(changedWorld);
                return;
            }
            // Match the actual world target. The swap chain can have a
            // different size (render scaling), and a map can hide a resize.
            // Old dimensions would reject the new linear-depth pass before
            // any world draws reach the calibration logic. Retire the whole
            // interval at PostRender, when no in-flight callback is using it.
            if(!closed && captures && m.context==drawsurvey::arming.load() &&
               (m.width!=drawsurvey::width || m.height!=drawsurvey::height)) {
                if(ledger::observer && !drawsurvey::inDraw) ledger::observer->end(false);
                changes.fetch_or(changedSurface);
                return;
            }
            if(!closed && worldId.same(id) && id.mount!=worldId.mount) mountChanged=true;
            worldId=id;
            pacingView.ready=false;
            if(walking() && !mapPaused && id.gameInput) {
                const auto a=WalkAvatar::read(m);
                if(a.valid) currentOrbit=OrbitSample::read(m.camera->position,m.camera->front,a.position);
                if(a.valid && pace!=scenery::SceneryCadence::Rate::Unrestricted) {
                    pacingView.now=GetTickCount64();pacingView.map=id.map;
                    pacingView.fov=m.camera->fov;pacingView.aspect=m.camera->aspect;
                    std::copy_n(a.position,3,pacingView.player.begin());
                    std::copy_n(m.camera->position,3,pacingView.camera.begin());
                    std::copy_n(m.camera->front,3,pacingView.forward.begin());
                    pacingView.ready=true;
                }
            }
            worldProjection={m.width,m.height,Lens::perspective(m.camera->fov,m.camera->aspect),m.z_far};
            completeWorld=true;
            lastWorld=GetTickCount64();
            // Start on the following complete interval. No depth or
            // geometry from the closing animation belongs to the new pair.
            if(mapPaused) mapReady=true;
            if(closed || (!waiting && !captures)) drawsurvey::advance(m);
        }
        if(ledger::observer)
            ledger::observer->moment(m,!changes.load(),walking() && !mapPaused && !parked);
        if(m.context && m.context==drawsurvey::arming.load() && GetCurrentThreadId()==drawsurvey::renderThread) {
            const bool eligible=walking() && !closed && !mapPaused && !parked && !mountChanged && !changes.load();
            drawsurvey::graphics().batch.betweenMoment(m,eligible,view);
        }
        if(closed || mapPaused) return;
        if(merge && m.moment==good_render::MOMENT_WORLD_FINISHED && m.camera && !m.map) {
            sweep.maxDistance=42.f;
            yaw=sweep.count ? orbitYaw(sweep.saved[0],*m.camera) : -1.f;
            atStart=sweep.count && nearStart(sweep.saved[0],*m.camera);
            if(liveFront) sweep.clearCandidate();
            else if(waiting && recorded<captures) {
                if(sweep.remember(*m.camera)) recorded=captures;
            } else if(!waiting && show && sweepEnabled) sweep.observe(*m.camera,lastWorld);
            else sweep.clearCandidate();
        }
        if(!waiting) return;
        if(!drawsurvey::inDraw && m.moment!=good_render::MOMENT_WORLD_FINISHED) drawsurvey::advance(m);
        if(m.moment==good_render::MOMENT_AFTER_OPAQUE) {
            drawsurvey::graphics().batch.opaque(m);
            drawsurvey::afterOpaque=true;
        } else if(m.moment==good_render::MOMENT_AFTER_DECALS) {
            if(drawsurvey::graphics().batch.effectsAllowed()) drawsurvey::graphics().batch.startEffects(m);
        } else if(m.moment==good_render::MOMENT_SURFACE_END) {
            drawsurvey::graphics().batch.surfaceColor(m);
            drawsurvey::surfaceEnd();
        }
        else if(m.moment==good_render::MOMENT_WORLD_FINISHED) {
            drawsurvey::graphics().batch.world(m,view);
            drawsurvey::advance(m,walking() && !parked);
        }
    }
    void afterBridge() {
        if(walking() && waiting && !parked && !mapPaused && !changes) drawsurvey::afterBridge();
    }
    void captureControls() {
        if(!captures || parked || walking()) return;
        if(walkPacket && !frontStopped) {
            ImGui::TextDisabled("Preparing the first walking view...");
            if(ImGui::Button("End material test")) end("Capture ended.");
            return;
        }
        if(ImGui::Button(show ? "Return to Depth Mode" : "View capture")) {
            if(show) {show=false;continuous=false;}
            else {continuous=autoRefresh;earliest=0;show=true;}
        }
        if(ImGui::Button("End material test")) end("Capture ended.");
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("Use Restart True VR Mode to begin a fresh walking capture.");
    }
    bool characterControls() {
        bool chase=followAvatar.load();
        if(ImGui::Checkbox("Follow my character",&chase)) {
            followAvatar=chase;
            if(!chase) preferShadows=false;
        }
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("Use a level horizon around your character. Enable heading lock to keep the same world direction when the game camera turns.");
        if(!chase) return false;
        ImGui::TextWrapped("Zoom out in GW2 to include more nearby scenery. This view has no collision check.");
        if(avatarActive) {
            ImGui::TextDisabled("Camera field margin   %.1f m",avatarMargin.load());
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Distance to the nearest edge of the game camera's viewing cone. Objects inside can still be missing.");
            const auto cone=coneReading.load();
            if(cone.valid()) {
                ImGui::Text("View inside GW2 cone    5 m  %.0f%%    100 m  %.0f%%",100.f*cone.close,100.f*cone.distant);
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("Area inside the captured camera field at each distance. Shows the eye with less overlap. Objects can still be hidden.");
            }
        } else if(shown) ImGui::TextColored({1,.65f,.3f,1},"Character pose unavailable. Using game camera.");
        ImGui::Checkbox("Shadow scenery (experimental)",&preferShadows);
        if(!preferShadows && ImGui::IsItemHovered()) ImGui::SetTooltip("Set Shadows to High or Ultra in GW2 before starting the test.");
        if(preferShadows && !captures && !request) {
            bool wide=wideCapture.load();
            if(ImGui::Checkbox("Capture more distant geometry",&wide)) wideCapture=wide;
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Allow more meshes from each shadow map. Uses more memory and can slow scene updates. Choose before capture.");
        }
        if(preferShadows && shading!=solidSurfaces) {
            float brightness=offCameraLight.load();
            if(ImGui::SliderFloat("Off-camera light",&brightness,.03f,.50f,"%.2f",ImGuiSliderFlags_AlwaysClamp))
                offCameraLight=brightness;
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Adjust estimated light on textured scenery where the game camera has no matching color. Start at 0.15.");
        }
        if(preferShadows)
            ImGui::TextWrapped("Use High or Ultra shadows in GW2. Extra surfaces use a neutral material without game textures or lighting. Some may be missing or stale.");
        if(preferShadows && shown) {
            if(shadowLayers) ImGui::TextDisabled("Saved shadow views   %u",shadowLayers.load());
            else ImGui::TextDisabled("No usable shadow view yet");
        }
        return true;
    }
    bool canSteer(bool locked) const {
        return locked && !continuity.holding && currentPair() && followAvatar && rememberTurns && !merge && autoRefresh && continuous &&
            avatarActive && std::isfinite(observerYaw.load()) && !failed;
    }
    void steer(AddonAPI_t* api,bool worldReady,bool locked,bool exclusiveMenu) {
        const auto now=GetTickCount64();
        if(!headInput.on()) return;
        const auto age=steeringAge();
        const auto report=surfaceReport.load();
        const auto progress=headInput.autoAim()?CameraDrive::progressAge(now,report.progressedAt,age):age;
        const char* blocked=mapPaused ? (feedGap ? "Waiting for the world." : "Map open.") :
            exclusiveMenu ? "VR panel open." :
            !worldReady || !canSteer(locked) ? "Waiting for live character follow." :
            progress>250 ? "Waiting for a fresh geometry pair." :
            now<lastWorld || now-lastWorld>=150 ? "World updates interrupted." : nullptr;
        // Feedback freshness controls permission to turn. The prediction
        // still needs the full capture latency, including GPU preparation.
        headInput.frameStereo(report.aim);
        headInput.tick(api,blocked,coneReading.load(),headInput.autoAim()?std::min<unsigned>(age,250):age,report.sceneClock);
        if(ledger::observer) ledger::observer->pairs.activity(now,
            exclusiveMenu && !mapPaused ? ConeOverlap::Activity::Panel : headInput.activity());
    }
    void panel(bool ready,bool locked) {
        ImGui::Separator();
        ImGui::TextColored({1.f,.71f,.39f,1.f},"Material Lab");
        if(mapPaused) {
            ImGui::TextWrapped("True VR Mode will resume automatically when the world is ready.");
            return;
        }
        if(ready && (captures || closed)) {
            if(pendingStart) ImGui::TextWrapped("Restarting True VR Mode. Keep the camera steady.");
            else {
                if(ImGui::Button("Restart True VR Mode",{-1,ImGui::GetFrameHeight()*1.25f})) {
                    fullGeometry();
                    if(!closed) end("Rebuilding the view.");
                    queueStart();
                }
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("Drop old views and calibrate again. The full game image stays visible while you wait.");
            }
        }
        if(closed) {
            if(!pendingStart && reason) ImGui::TextWrapped("%s Select True VR Mode to retry.",reason);
            return;
        }
        if(!drawsurvey::installed) {ImGui::TextDisabled("Waiting for the draw hooks");return;}
        if(!ready) {
            if(headInput.on()) headInput.panel(false);
            ImGui::TextWrapped("%s",captures ? "Waiting for the headset and world view." :
                               "Choose True VR Mode above after entering the world.");
            captureControls();
            return;
        }
        if(!captures && ImGui::TreeNode("GPU transfers")) {
            bool vertex=streamTransferEnabled,blocks=blockTransferEnabled;
            if(ImGui::Checkbox("Share vertex data",&vertex)) streamTransferEnabled=vertex;
            if(ImGui::Checkbox("Share compressed textures",&blocks)) blockTransferEnabled=blocks;
            ImGui::TextWrapped("Uses extra video memory. Turn these off before capture if your driver has trouble.");
            ImGui::TreePop();
        }
        if(!captures && !request && !merge) characterControls();
        if(!captures && !request && ImGui::Button("Start walking test")) {
            walkingDefaults();
            startWalking();
        }
        if(!captures && ImGui::IsItemHovered()) ImGui::SetTooltip("Capture as you move. Up to %d updates per second.",walkingHz);
        if(!captures && !request && ImGui::Checkbox("Combine camera angles",&merge)) autoRefresh=continuous=false;
        {
            static const char* labels[]={"Inspect raw materials","Scene lighting","Lighting + depth fill","Solid surfaces"};
            int choice=int(shading.load());
            if(ImGui::Combo("Eye color",&choice,labels,4)) shading=unsigned(choice);
            if(choice==solidSurfaces) {
                ImGui::TextWrapped("Keeps stereo textures on solid objects. Uses game depth for gaps and sky. Some effects and lighting are missing.");
                bool recover=recoverSurfaces.load();
                if(ImGui::Checkbox("Recover missing surfaces",&recover)) recoverSurfaces=recover;
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("Use the current game view for missing foreground objects while following your character. Turn off if you see stray effects or rough edges.");
                if(recover && walking()) {
                    bool dense=scanAllPixels.load();
                    if(ImGui::Checkbox("Check every depth pixel",&dense)) scanAllPixels=dense;
                    if(ImGui::IsItemHovered()) ImGui::SetTooltip("Recover missing detail from visible opaque surfaces. Turn off for a lighter, sparse grid.");
                    const auto s=surfaceReport.load();
                    if(s.id && shown) {
                        if(!s.paired) ImGui::TextDisabled("No paired game image and depth");
                        else if(dense && !s.dense) ImGui::TextDisabled("Full scan unavailable");
                        else if(s.dense && s.left>=0 && s.right>=0)
                            ImGui::TextDisabled("Depth supplied   L %.1f%%   R %.1f%% of eye area",s.left*.1,s.right*.1);
                    }
                }
                float brightness=offCameraLight.load();
                if(ImGui::SliderFloat("Material light",&brightness,.03f,.50f,"%.2f",ImGuiSliderFlags_AlwaysClamp))
                    offCameraLight=brightness;
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("Adjust the estimate used in place of monitor-space lighting on supported materials.");
            }
            {
                static const char* covers[]={"As on the monitor","Both cameras","Each eye, all submitted names","Each eye, visible names"};
                int cover=int(std::min(nameCover.load(),unsigned(eyeVisibleWords)));
                if(ImGui::Combo("Names behind scenery",&cover,covers,IM_ARRAYSIZE(covers))) nameCover=unsigned(cover);
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("Visible names use eye depth to trim each word. All submitted names can also restore entirely covered labels.");
            }
            if(choice==2 || choice==solidSurfaces) {
                bool soften=extendSky.load();
                if(ImGui::Checkbox("Soften view edges",&soften)) extendSky=soften;
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("Blend lighting at camera edges and extend measured sky color beyond them. Adds no geometry.");
            }
            if(choice && choice!=solidSurfaces) {
                bool haze=atmosphere.load();
                if(ImGui::Checkbox("Distant haze",&haze)) atmosphere=haze;
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("Blend measured sky color into distant surfaces outside the game camera.");
            }
            if(!shading) ImGui::TextWrapped("Diagnostic view. Raw colors can differ from the finished game image.");
        }
        if(merge) {
            bool level=levelHorizon.load();
            if(ImGui::Checkbox("Level horizon",&level)) levelHorizon=level;
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Look straight ahead even when the game camera points down. You can still look up and down with your head.");
            if(!liveFront) ImGui::Checkbox("Capture as I pan",&sweepEnabled);
            if(yaw>=0.f && captures) {
                ImGui::Text("Camera   %03u deg     Views   %u / 5",unsigned(yaw+.5f)%360,sweep.count);
                if(!liveFront && captures<4 && !mergeFull)
                    ImGui::TextDisabled("Right-drag and pause near 90, 180 and 270 deg");
            }
            if(orbitMetres>0.f) {
                float pct=closer;
                if(ImGui::SliderFloat("Move closer",&pct,0.f,75.f,"%.0f%%",ImGuiSliderFlags_AlwaysClamp)) closer=pct;
                ImGui::TextDisabled("Observer shift   %.1f m",std::min(18.f,.01f*pct*orbitMetres));
            }
            if(walkPacket && !frontStopped) {captureControls();return;}
            if(!liveFront && captures>=2 && !waiting && !request && show && shown) {
                if(!atStart) ImGui::TextDisabled("Return to the first direction for live updates");
                else if((shown==captures && consumedBatch==captures) || carryFailed) {
                    if(carryFailed) ImGui::TextWrapped("Previous view kept. Hold the camera steady and try again.");
                    if(ImGui::Button("Walk with saved scenery")) {
                        sweep.clearCandidate();
                        frontHeld=false;
                        continuous=autoRefresh=false;
                        walkPacket=captures+1;
                        liveFront=request=true;
                    }
                    if(ImGui::IsItemHovered()) ImGui::SetTooltip("Leaves the frozen view. Keep recent rigid scenery up to 12 seconds or 25 m. Older views may drop.");
                    if(!walkPacket && ImGui::Button("Refresh front and keep other angles")) {
                        frontStopped=frontHeld=false;
                        liveFront=true;autoRefresh=true;continuous=true;earliest=0;
                    }
                    if(walkPacket) {captureControls();return;}
                }
            }
            if(frontStopped) {
                ImGui::TextWrapped("Front updates stopped. The last complete view is still available.");
            } else if(liveFront) {
                ImGui::TextWrapped("Only the front updates. Other angles stay frozen. Keep the game camera steady.");
                if(!atStart) ImGui::TextColored({1,.65f,.3f,1},"Return to the first view to resume.");
                else if(frontHeld) ImGui::TextWrapped("Keeping the previous view until a complete update arrives.");
                ImGui::SliderInt("Updates per second",&refreshHz,1,walkingHz,"%d max",ImGuiSliderFlags_AlwaysClamp);
                staleAfterMs=maxAge(refreshHz);
            }
            if(!liveFront) ImGui::TextWrapped("Keep your character still. The first view stays centered. Moving objects can appear twice.");
            if(liveFront) ImGui::TextDisabled("Front age   %u ms",ageMs.load());
            else if(mergeFull || captures>=5) ImGui::TextDisabled("View set full");
            else if(captures && !waiting && sweepEnabled) {
                ImGui::Text("Nearest saved angle   %.0f / 35 degrees",sweep.nearest);
                ImGui::ProgressBar(std::clamp(sweep.nearest/35.f,0.f,1.f),ImVec2(-1.f,0.f),
                                   sweep.nearest<35.f?"Pan farther":"Hold still");
            }
        } else {
            if(ImGui::Checkbox("Refresh automatically",&autoRefresh)) {
                continuous=autoRefresh && show;
                earliest=0;
            }
            if(autoRefresh) {
                if(ImGui::SliderInt("Updates per second",&refreshHz,1,walkingHz,"%d max",ImGuiSliderFlags_AlwaysClamp))
                    earliest=0;
                staleAfterMs=maxAge(refreshHz);
                bool recent=rememberTurns.load();
                if(ImGui::Checkbox("Remember scenery as I move",&recent)) rememberTurns=recent;
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("Keep nearby geometry and lighting for up to 12 seconds. Moving objects may linger.");
                if(recent) {
                    const bool chase=captures ? characterControls() : followAvatar.load();
                    if(!chase) {
                        bool follow=followPosition.load();
                        if(ImGui::Checkbox("Follow position between updates",&follow)) followPosition=follow;
                        if(ImGui::IsItemHovered()) ImGui::SetTooltip("Experimental. Use newer camera positions while waiting for geometry. Turn off if the character jitters.");
                        bool level=levelHorizon.load();
                        if(ImGui::Checkbox("Level horizon",&level)) levelHorizon=level;
                        float shift=walkAdvance.load();
                        if(ImGui::SliderFloat("Move closer",&shift,0.f,12.f,"%.1f m",ImGuiSliderFlags_AlwaysClamp))
                            walkAdvance=shift;
                    }
                    if(!shadowLayers) ImGui::TextDisabled("Saved views   %u     Extra draws   %u",historyViews.load(),historyDraws.load());
                    if(surveyViews) ImGui::TextDisabled("Frozen views still in use   %u",surveyViews.load());
                    ImGui::TextWrapped("Walk normally. Saved geometry can fill some gaps. Keep the camera out of walls.");
                }
                ImGui::TextWrapped("Lower the rate if the game stutters.");
            } else ImGui::TextWrapped("Frozen scene. Turn and lean or update one frame at a time.");
        }
        if(headInput.on() || (captures && !merge && autoRefresh && rememberTurns && followAvatar))
            headInput.panel(canSteer(locked));
        if(shown) {
            ImGui::Text("Capture %u   |   %u textured draws",shown.load(),draws.load());
            if(!merge && autoRefresh) ImGui::TextDisabled("Current capture age %u ms",ageMs.load());
            if(shading && shading!=solidSurfaces && angles) ImGui::TextDisabled("Lighting from %u camera view%s",angles.load(),angles==1?"":"s");
            if(shading && !hasLighting) ImGui::TextDisabled("Scene pair unavailable. Using native materials.");
        }
        if(walking() && shown) {
            ImGui::Checkbox("Learn new objects automatically",&autoLearn);
            ImGui::TextDisabled("New layouts learned   %u%s",drawsurvey::graphics().batch.autoLearnedShapes(),
                                drawsurvey::graphics().batch.autoLearning() ? "   Checking new objects" : "");
            ImGui::TextDisabled("Draws skipped for unfamiliar shaders   %u",drawsurvey::graphics().batch.unknownDraws());
            if(learnNext || (scanSequence && scanSequence==captures && !canRecapture(captures)))
                ImGui::TextWrapped("Learning visible geometry. Keep the camera steady.");
            else {
                if(ImGui::Button("Learn visible scenery")) learnNext=true;
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("Stand still and face a missing building. Checks newly visible shaders against game depth. May pause True VR Mode for several seconds.");
                if(scanSequence) ImGui::TextDisabled("New shader layouts   %u",drawsurvey::graphics().batch.learnedShapes());
            }
        }
        if(!captures || (!waiting && (merge ? !liveFront && captures<5 && !mergeFull : !autoRefresh))) {
            if(ImGui::Button(captures ? (merge?"Add this angle":"Refresh snapshot") : "Capture textured geometry")) {
                panorama=merge;
                continuous=autoRefresh && !merge;
                request=true;
                show=true;
            }
        }
        if(waiting && show && !shown) ImGui::TextDisabled("Preparing both eyes...");
        captureControls();
        ImGui::Spacing();
    }
    void unload(AddonAPI_t* api) {
        headInput.stop();
        preferShadows=shadowScenery=false;
        drawsurvey::unload(api);
        clearBatches();
    }
};
} // namespace vr::lab
