#pragma once
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_CAPTURE_ROOT)
#error "Only in the storage-guarded motion host"
#endif
#include "MotionPose.h"
#include "AuditName.h"
#ifdef GW2VR_TEST_TRUE_DEPTH_PROOF
#include "CenterProof.h"
#endif
#ifdef GW2VR_TEST_WINDOW_SHAPES
#include "WindowShapes.h"
#endif
#ifdef GW2VR_TEST_CONSTANT_STORAGE
#include "ConstantStorageTrial.h"
#endif
#ifdef GW2VR_TEST_POSE_STORAGE
#include "PoseStorageTrial.h"
#endif
#ifdef GW2VR_TEST_COPY_TIME
#include "CopyTimeline.h"
#include "StageTimeline.h"
#ifdef GW2VR_TEST_ORBIT_CLOCK
#include "OrbitClock.h"
#endif
#endif
#include "PageTraffic.h"
#include "PrepareAhead.h"
#ifdef GW2VR_TEST_MAT_CACHE
#include "MatCache.h"
#endif
#ifdef GW2VR_TEST_PAIR_TIMELINE
#include "PairLead.h"
#endif
#ifdef GW2VR_TEST_LAYOUT_SHARE
#include "LayoutShare.h"
#endif
#ifdef GW2VR_TEST_WORLD_SPLIT
#include "WorldSplit.h"
#endif
#ifdef GW2VR_TEST_SCENE_JOB
#include "ReferenceCounts.h"
#endif
#ifdef GW2VR_TEST_INPUT_BATCH
#include "InputBatch.h"
#endif
#ifdef GW2VR_TEST_MATERIAL_TIMING
#include "MaterialTiming.h"
#endif
#ifdef GW2VR_TEST_HUD_SCAN
#include "HudScanTrial.h"
#include "HudAhead.h"
#ifdef GW2VR_TEST_HUD_BLANK
#include "HudBlankTrial.h"
#endif
#endif
#ifdef GW2VR_TEST_CB_FACTS
#include "ConstantFacts.h"
#endif
#ifdef GW2VR_TEST_POST_COST
#include "PostCost.h"
#endif
#include "CameraObservation.h"
#include "MotionLayers.h"
#include "MotionCoverage.h"
#ifdef GW2VR_TEST_SHADE_POOL
#include "ShadePool.h"
#endif
#ifdef GW2VR_TEST_SIBLING_AUDIT
#include "SiblingAudit.h"
#endif
#include "CaptureStorage.h"
#include "LiveSwitch.h"
#include "BlockCounts.h"
#include "UpdateCost.h"
#include "CollectionCost.h"
#include "RecipeAudit.h"
#include "PairRoom.h"
#include "ActorDelta.h"
#include "SurfaceLight.h"
#include "GainColumns.h"
#include "TimingRig.h"
#ifdef GW2VR_TEST_LOCAL_BASE
#include "AnimationFrame.h"
#endif
#include "BoundRuns.h"
#ifdef GW2VR_TEST_DRAW_BINDINGS
#include "DrawBindings.h"
#endif
#ifdef GW2VR_TEST_PIXEL_DELTA
#include "PixelDelta.h"
#endif
#ifdef GW2VR_TEST_WRITES
#include "TextureWrites.h"
#endif
#include <cstdio>
#include <cstdint>
#include <chrono>
#include <memory>
#include <new>

namespace vr::audit::motion {
// Only the XR worker writes. Start a second, explicitly claimed session
// only after the preceding worker has joined. Never read a display image.
inline double first{},seconds{};
inline unsigned take{},hertz=90;
inline TimingRig rig;
inline unsigned testStalls{};
inline bool referenceRecovery{};
inline bool fenceClock{};
inline unsigned deferredRefreshes{};
inline bool depthTest{};
inline FILE* stream{};
// Formatting is on the display thread. Keep the bounded trace in memory
// and pay for the file write only after the last measured frame.
inline std::unique_ptr<char[]> traceBuffer;
inline bool timedOut() noexcept {
    return seconds>=duration || (cameraTest && cameraObservation.failed());
}
inline void close() noexcept {
#ifdef GW2VR_TEST_TRUE_DEPTH_PROOF
    centerProof={};
#endif
#ifdef GW2VR_TEST_WINDOW_SHAPES
    // Shut the game callback gate before serializing timing data, including
    // error exits which never saw xrEndSession. No graphics calls here.
    windowShapes.close();
#endif
    skinSurvey=false;
    checkJoints=false;
    checkPalette=false;
    checkTail=false;
    checkAffine=false;
    demandPose=false;
    jointSamples=0;
    residentJoints=false;restoredJoints=0;
    surface_light::arm(false);
    columns::arm(false);
    shorterFloor=false;
    twinMode=Twin::Off;
    intake.arm(false,false);
#ifdef GW2VR_TEST_LOCAL_BASE
    AnimationFeed::supplyLocal=false;
    AnimationFeed::supplySource=false;
#endif
#ifdef GW2VR_TEST_COPY_TIME
#ifdef GW2VR_TEST_ORBIT_CLOCK
    orbitClock.close();
#endif
    copyTimeline.close();
    stageTimeline.close();
#endif
    pageTraffic.arm(false);
#ifdef GW2VR_TEST_MAT_CACHE
    matCache.arm(false);
#endif
#ifdef GW2VR_TEST_PAIR_TIMELINE
    pairLead.arm(false);
#endif
#ifdef GW2VR_TEST_LAYOUT_SHARE
    layoutShare.arm(false);
#endif
#ifdef GW2VR_TEST_WORLD_SPLIT
    worldSplit.arm(false);
#endif
#ifdef GW2VR_TEST_SCENE_JOB
    earlyReference.arm(0);
#endif
#ifdef GW2VR_TEST_INPUT_BATCH
    inputBatch.arm(false);
#endif
#ifdef GW2VR_TEST_POSE_STORAGE
    poseStorage.arm();
#endif
#ifdef GW2VR_TEST_CONSTANT_STORAGE
    constantPool.arm();
#endif
#ifdef GW2VR_TEST_MATERIAL_TIMING
    materialTiming.arm(false);
#endif
#ifdef GW2VR_TEST_HUD_SCAN
    hudScan.arm(false);
    hud::aheadTrial.arm();
#ifdef GW2VR_TEST_HUD_BLANK
    hudBlank.stop();
#endif
#endif
#ifdef GW2VR_TEST_CB_FACTS
    cbFacts.arm(false);
#endif
#ifdef GW2VR_TEST_SIBLING_AUDIT
    siblingLog.close();
#endif
    cameraObservation.close();
    if(stream) {std::fclose(stream);stream=nullptr;}
    traceBuffer.reset();
}
inline bool begin() noexcept {
    close();
    first=seconds=0;
    if(!storage::reserve(TimingRig::paceBytes)) return false;
    const auto report=AuditName::table(GW2VR_AUDIT_DIR,"pace",++take);
    if(!report || fopen_s(&stream,report.path(),"wx") || !stream)return false;
    traceBuffer.reset(new(std::nothrow) char[TimingRig::paceBytes]());
    if(!traceBuffer || std::setvbuf(stream,traceBuffer.get(),_IOFBF,TimingRig::paceBytes)) {
        close();
        return false;
    }
    Layers::requested=0;
    const auto marker=[](const char* what) {
        const auto probe=AuditName::control(GW2VR_AUDIT_DIR,what,take);
        return probe && GetFileAttributesA(probe.path())!=INVALID_FILE_ATTRIBUTES;
    };
    if(!rig.select(marker)){close();return false;}
#ifdef GW2VR_TEST_TRUE_DEPTH_PROOF
    if(marker("tdpixels") && (!marker("truedepth") || !marker("scale60") || !marker("glance") ||
       !centerProof.arm(GW2VR_AUDIT_DIR,take))) {close();return false;}
#endif
    hertz=rig.hz;
#ifdef GW2VR_TEST_SIBLING_AUDIT
    if(marker("sibling")) {
        const bool fixed=marker("freeze");
        const auto file=AuditName::table(GW2VR_AUDIT_DIR,"sibling",take);
        if(GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES ||
           marker("camera") || marker("reference") || marker("sight") || marker("depth") ||
           !storage::reserve(TimingRig::paceBytes+SiblingLog::budget) ||
           !file || !siblingLog.begin(file.path(),take,fixed)) {close();return false;}
    }
#endif
    if(marker("camera")) {
        // Numeric only. The eye placement being measured runs on the
        // threaded True VR path. Reject conflicting motion experiments.
        if(GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "depth")!=INVALID_FILE_ATTRIBUTES ||
           marker("sight") || marker("depth") || marker("pan") || marker("fast") || marker("glance") ||
           !cameraObservation.open(take)) {close();return false;}
    }
    reference=marker("reference") && marker("sight")?0:-1;
    wide=marker("wide");
    swivel=marker("swivel");
    deskTrial.start(marker("pan"),marker("plain"));
    contactTurn=marker("contactturn");
    spaced=marker("spaced");
    singleLead=marker("singlelead");
    onDemand=marker("ondemand");
    capturePlan.publish({});
    delayedStarts=0;
    slotBudget=marker("slotbudget");
    fenceClock=marker("fenceclock");
    deferredRefreshes=0;
    pollPairs=marker("poll");
    testStalls=marker("stall")?2:0;
    referenceRecovery=testStalls && marker("slow");
    pairTotals.head=marker("eager");
    freshPace=marker("ready") || pairTotals.head;
    surplus=marker("surplus");
    highSupply=surplus && marker("highsupply");
    sustainedSupply=surplus && !highSupply && marker("sustained");
    displaySupply=sustainedSupply && marker("displayrate");
    if(marker("displayrate") && !displaySupply){close();return false;}
    shorterFloor=surplus && marker("shortfloor");
    phaseCapture=marker("phasecapture");
    supplyOpen=0;supplyEarly=0;phaseStarts=0;
    actorProbe=marker("actors");
    skinSurvey=actorProbe.load() && marker("skinaudit");
    checkTail=actorProbe.load() && !skinSurvey.load() && marker("tailmask");
    checkAffine=checkTail.load() && marker("affinepose");
    demandPose=checkTail.load() && marker("demandpose");
    jointSamples=demandPose.load() && marker("samplejoint")?4u:0u;
    residentJoints=demandPose.load() && marker("residentjoints");
    restoredJoints=0;
    twinMode=!checkTail.load()?Twin::Off:marker("sametwin")?Twin::Control:
             marker("prooftwin")?Twin::Compare:marker("reversetwin")?Twin::Reverse:Twin::Off;
    checkPalette=checkTail.load() || (actorProbe.load() && !skinSurvey.load() && marker("palette"));
    checkJoints=checkPalette.load() || (actorProbe.load() && !skinSurvey.load() && marker("checkjoints"));
#ifdef GW2VR_TEST_COPY_TIME
    const bool admission=marker("admittrace");
    const bool paced22=marker("pace22"),observe=marker("orbitclock");
    if(paced22 && !observe){close();return false;}
    if(observe){
#ifdef GW2VR_TEST_ORBIT_CLOCK
        const auto out=AuditName::table(GW2VR_AUDIT_DIR,"orbitclock",take);
        if(!out || !marker("copytime") || rig.id || hertz!=90 || !marker("scale100") ||
           !marker("glance") || !marker("fenceclock") || !marker("fixedpx") || !marker("actors") ||
           marker("doublecb") || marker("pacepick") || marker("slotflush") || marker("windowstudy") ||
           marker("hudproof") || marker("lightmarks") || marker("stagetime") || admission ||
           marker("captureonly") || marker("halfpx") || marker("fast") ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "orbit")!=INVALID_FILE_ATTRIBUTES ||
           !storage::reserve(TimingRig::paceBytes+CopyTimeline::budget+OrbitClock::budget) ||
           !orbitClock.begin(out.path(),take)){close();return false;}
#else
        close();return false;
#endif
    }
#ifdef GW2VR_TEST_WINDOW_SHAPES
    if(marker("windowstudy")){
        const auto out=AuditName::table(GW2VR_AUDIT_DIR,"shapes",take);
        if(!out || !marker("copytime") || admission || marker("lightmarks") || marker("stagetime") ||
           !marker("scale60") || !marker("fixedpx") || !marker("actors") || marker("hudproof") ||
           !storage::reserve(WindowShapes::budget) ||
           !windowShapes.begin(out.path())) {close();return false;}
    }
#endif
    if(admission && (!marker("copytime") || marker("doublecb") || !marker("fixedpx") ||
       !actorProbe.load() || marker("captureonly") || marker("halfpx") || marker("newonly") ||
       marker("ondemand") || marker("slotbudget") || marker("singlelead") ||
       GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES)) {close();return false;}
    if(marker("copytime") || marker("doublecb")) {
        const auto file=AuditName::table(GW2VR_AUDIT_DIR,"copytime",take);
        const bool twice=marker("doublecb"),service=marker("pacepick");
        const bool phase=marker("slotflush");
        if(admission)copyTimeline.shadow.arm(take);
        if(phase && (!marker("fixedpx") || marker("captureonly") || marker("halfpx") ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES)) {close();return false;}
        const bool low=marker("pace81"),mid=marker("pace53"),fast28=marker("pace28"),
                   fast30=marker("pace30"),flush=marker("paceflush"),capture=marker("pace60hz");
        if(observe && (low || mid || fast28 || fast30 || flush || capture)){close();return false;}
        const auto rate=paced22?22u:low?81u:mid?53u:fast28?28u:fast30?30u:flush?PictureDelay::flushOnly:
                        capture?PictureDelay::captureRate:0u;
        if(rate && ((paced22+low+mid+fast28+fast30+flush+capture!=1) || twice || !marker("fixedpx") || marker("captureonly") ||
           marker("halfpx") || marker("newonly") || marker("tail") || marker("tailready") || marker("tailprep") ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES)) {close();return false;}
        if(marker("sight") || marker("sibling") || marker("depth") || marker("camera") ||
           !storage::reserve(TimingRig::paceBytes+CopyTimeline::budget) ||
           !file || !copyTimeline.begin(file.path(),take,twice,rate,service,phase)) {close();return false;}
        // stagetime: the ordinary marks only. lightmarks: with the children.
        const bool steps=marker("lightmarks");
        const bool parents=marker("stagetime");
        if(steps && parents) {close();return false;}
        if(steps || parents) {
            const auto stages=AuditName::table(GW2VR_AUDIT_DIR,"stagetime",take);
            if(!storage::reserve(TimingRig::paceBytes+CopyTimeline::budget+StageTimeline::budget) ||
               !stages || !stageTimeline.begin(stages.path(),take,steps)) {close();return false;}
        }
    }
#endif
    legacyGroups=marker("oldgroups");
    legacyView=marker("oldview");
    legacyMix=marker("oldmix");
    legacyUpload=marker("oldupload");
    surface_light::arm(marker("surfacelight"));
    columns::arm(marker("columns"));
#ifdef GW2VR_TEST_LOCAL_BASE
    const bool local=marker("localbase"),source=marker("sourcebase");
    if(local && source) {close();return false;}
    AnimationFeed::supplyLocal=local;
    AnimationFeed::supplySource=source;
#endif
#ifdef GW2VR_TEST_MAT_CACHE
    matCache.arm(marker("matcache"),marker("matsplit"),marker("matverify"));
#endif
#ifdef GW2VR_TEST_PAIR_TIMELINE
    pairLead.arm(marker("tailready") ? 3u : (marker("tail") || marker("tailprep")) ? 2u : marker("timeline") ? 1u : 0u,
                 marker("world0") ? 0 : marker("world4") ? 4 : 2,marker("tailprep"));
#endif
#ifdef GW2VR_TEST_LAYOUT_SHARE
    layoutShare.arm(marker("layoutshare"));
#endif
#ifdef GW2VR_TEST_WORLD_SPLIT
    worldSplit.arm(marker("splitguard") ? 6u : marker("splitlarge") ? 5u : marker("slotstage") ? 4u : marker("slotpair") ? 3u :
                   marker("spliteye") ? 2u : marker("splitstage") ? 1u : 0u,
                   marker("crossa") ? 1u : marker("crossb") ? 2u : 0u);
#endif
#ifdef GW2VR_TEST_SCENE_JOB
    earlyReference.arm(marker("provenow") ? 4u : marker("provesurface") ? 3u :
                       marker("provefirst") ? 1u : marker("scenefirst") ? 2u : 0u);
#endif
#ifdef GW2VR_TEST_INPUT_BATCH
    inputBatch.arm(marker("inputbatch"));
#endif
#ifdef GW2VR_TEST_POSE_STORAGE
    poseStorage.arm(marker("writeonce"),marker("posepool"));
#endif
#ifdef GW2VR_TEST_CONSTANT_STORAGE
    constantPool.arm(marker("rowpool"));
#endif
#ifdef GW2VR_TEST_MATERIAL_TIMING
    materialTiming.arm(marker("mattime"));
#endif
#ifdef GW2VR_TEST_HUD_SCAN
    hudScan.arm(marker("hudscan"),marker("hudsplit"),marker("hudverify"));
    hud::aheadTrial.arm(marker("hudahead"),marker("hudpair"));
#ifdef GW2VR_TEST_HUD_BLANK
    const bool hudProof=marker("hudproof");
    if(hudProof && (!marker("pan") || !marker("fixedpx") ||
       GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES ||
       marker("hudscan") || marker("hudpair") || marker("hudsplit") || marker("hudverify") ||
       marker("hudahead") || marker("depth") || marker("camera") || marker("sight") ||
       marker("reference") || marker("sibling") || marker("captureonly") || marker("halfpx"))) {
        close();return false;
    }
    if(!hudBlank.arm(marker("hudblank"),hudProof)) {close();return false;}
#endif
#endif
#ifdef GW2VR_TEST_CB_FACTS
    cbFacts.arm(marker("cbfacts"),marker("cbsplit"),marker("cbverify"));
#endif
#ifdef GW2VR_TEST_DRAW_BINDINGS
    drawBindings.enabled=marker("bindings");
    drawBindings.split=marker("bindsplit");
#endif
    recipeAudit.enabled=marker("recipe");
#ifdef GW2VR_TEST_SHADE_POOL
    shadeStats.enabled=marker("shade");
    LiveSwitch::set("plain-reference",marker("witnessplain"));
    shadeStats.clock=shadeStats.enabled || marker("shadeclock");
#endif
#ifdef GW2VR_TEST_BOUND_RUNS
    boundRuns.enabled=marker("bound");
    boundRuns.split=marker("split");
#endif
#ifdef GW2VR_TEST_PIXEL_DELTA
    pixelDelta.enabled=marker("uniform");
#endif
    LiveSwitch::set("resident-indices",marker("resident"));
    LiveSwitch::set("classify-layout",marker("layout"));
    LiveSwitch::set("batched-gain",marker("gain4"));
    pageTraffic.arm(marker("pages"));
    LiveSwitch::set("compare-blocks",marker("delta"));
    bcDelta.pair=marker("pair");
    prebuildStreams=marker("prebuild");
    fineClock=marker("clock");
    importFirst=marker("intake");
    widerSupply=marker("supply");
    prepareLate=marker("prep");
    prepareAhead=prepareLate.load() || marker("preplite");
    const bool hold=marker("offer");
#ifdef GW2VR_TEST_COPY_TIME
    if(hold && (!copyTimeline.active() || copyTimeline.configured() || !marker("fixedpx") || marker("second") ||
        marker("skinaudit") || marker("captureonly") || marker("halfpx") ||
        GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES)) {close();return false;}
#endif
    intake.arm(marker("credit"),marker("second"),hold?5u:0u);
    halfPixels=marker("halfpx");
    onArrival=marker("newonly");
    independentPace=marker("freepair");
    quietWait=marker("quietwait");
    intake.settleMs=marker("turnrest")?500u:250u;
    const bool wide=marker("widebuild"),nearby=marker("nearbuild"),brief=marker("closebuild");
    fitBuild=marker("fitbuild");
    if(wide+nearby+brief>1 || (wide && !fitBuild) || (fitBuild && !(wide || nearby))) {close();return false;}
    marginMs=wide?7u:nearby?5u:brief?3u:0u;
    fitRefused=0;
    marginTried=0;marginNew=0;marginOld=0;
    captureAlone=marker("captureonly");
    fixedPixels=marker("fixedpx") || halfPixels || onArrival || captureAlone;
    if((onArrival || halfPixels || captureAlone) && (marker("sight") || marker("camera") ||
       marker("sibling") || marker("depth") || GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES ||
       (captureAlone && (onArrival || halfPixels)))) {close();return false;}
    sampledSize=0;suppressed=0;fallbackRedraws=0;emptyEyes=0;
#ifdef GW2VR_TEST_LIGHT_CARRY
    carryLightPilot=marker("carry");
    matchedLight=marker("matchedlight") && marker("sight") && reference.load()<0;
#endif
    bcDelta.immutable=bcDelta.unpredicate=marker("keep");
#ifdef GW2VR_TEST_WRITES
    bcDelta.checkReceipt=marker("receipt") && !switches::compareBlocks.on();
    bcDelta.references=(marker("revision") || bcDelta.checkReceipt) && !switches::compareBlocks.on();
    if(bcDelta.references)bcDelta.unpredicate=true;
    texture::counts.requested=bcDelta.references || (marker("witness") && switches::compareBlocks.on());
#endif
    eventPairs=0;eventWakes=0;freshStarts=0;
    fast=marker("fast");
    glance=marker("glance");
    if(fast && glance) {close();return false;}
    depthTest=marker("depth") && storage::reserve(Layers::budget);
    std::fprintf(stream,"s submit predict projected stage geometry thread scene source pair pairAge "
                        "sceneAge fresh gpu warp wait begin prepare eyes flush acquire end ease failed w h turnDeg moveMM outside interior lead dwell pose joints reversals mixed "
                        "draw fence gpuDone pickup decode queue upload build adopt programs buffers images blocks calls creates eligible reused saved waiting joining adjacent panTarget panNative panShown requestedHz "
                        "tiles recycled failedTiles tileBytes eventPairs eventWakes freshStarts "
                        "ixEligible ixHits ixPacked ixUploads ixFallback ixPages ixBytes ixKept "
                        "compared unchanged cachedBC skippedBC checkedBytes cachedBytes lateDiff "
                        "predicated rejected submitFailed seeds cancelled paired recorded submittedBC "
                        "streamRequests streamHits streamCreateUs immutableTiles immutableHits immutableBytes immutableSaved "
                        "timeGain timeHold"
#ifdef GW2VR_TEST_WRITES
                        " texArms texProbes texTracked texInvalidated texLists texForeign texBudget texExpires "
                        "texPredicted texWrong texChanged texMatchBytes texUnknown texPeak"
                        " txSent txBytes txRefs txReused txKept txFailed txImported"
                        " proofIssued proofChecked proofWrong proofLate proofFailed proofBytes"
#endif
                        );
    UpdateCost::header(stream);
    CollectionCost::header(stream);
    recipeAudit.header(stream);
#ifdef GW2VR_TEST_SHADE_POOL
    shadeStats.header(stream);
#endif
    pairTotals.header(stream);
    std::fputs(" panGate",stream);
    pageTraffic.header(stream);
    intake.header(stream);
#ifdef GW2VR_TEST_MAT_CACHE
    matCache.header(stream);
#endif
#ifdef GW2VR_TEST_PAIR_TIMELINE
    pairLead.header(stream);
#endif
#ifdef GW2VR_TEST_LAYOUT_SHARE
    layoutShare.header(stream);
#endif
#ifdef GW2VR_TEST_WORLD_SPLIT
    worldSplit.header(stream);
#endif
#ifdef GW2VR_TEST_SCENE_JOB
    earlyReference.header(stream);
#endif
#ifdef GW2VR_TEST_INPUT_BATCH
    inputBatch.header(stream);
#endif
#ifdef GW2VR_TEST_POSE_STORAGE
    poseStorage.header(stream);
#endif
#ifdef GW2VR_TEST_CONSTANT_STORAGE
    constantPool.header(stream);
#endif
#ifdef GW2VR_TEST_MATERIAL_TIMING
    materialTiming.header(stream);
#endif
#ifdef GW2VR_TEST_HUD_SCAN
    hudScan.header(stream);
    hud::aheadTrial.header(stream);
#ifdef GW2VR_TEST_HUD_BLANK
    hudBlank.header(stream);
#endif
#endif
#ifdef GW2VR_TEST_CB_FACTS
    cbFacts.header(stream);
#endif
#ifdef GW2VR_TEST_POST_COST
    postCost.header(stream);
#endif
    std::fputs(" prepStarted prepCompleted prepAborted prepUs prepHiddenUs",stream);
    std::fputs(" workerWidth heldStarts redraws emptyEyes sameView fixedPixels halfPixels newOnly captureOnly freePair quietWait",stream);
    std::fputs(" marginMs marginTried marginNew marginOld fitBuild fitRefused",stream);
#ifdef GW2VR_TEST_LIGHT_CARRY
    std::fputs(" clEligible clGeneral clOpaque clFallback clFailed clBytes",stream);
#endif
    ActorDelta::header(stream);
#ifdef GW2VR_TEST_DRAW_BINDINGS
    drawBindings.header(stream);
#endif
#ifdef GW2VR_TEST_BOUND_RUNS
    std::fputs(" boundDraws boundRequests boundCalls boundSlots"
               " plainDraws plainNs plainGood plainSurface groupDraws groupNs groupGood groupSurface",stream);
#endif
#ifdef GW2VR_TEST_PIXEL_DELTA
    std::fputs(" psOffered psRepeated psSaved psSkipped psPacked",stream);
#endif
    std::fputs(" dlGeneral dlOpaque dlStockGeneral dlStockOpaque",stream);
    std::fputs(" colEnabled colRequested colIssued",stream);
    std::fputs(" srSurplus srPhase srOpen srOffered srStarts srHigh srSustained srDisplay srSingleLead"
               " srSlotBudget srFenceClock srDeferred srRig srDemand srDelayed srGlance srHeadYaw srOwnLoad srTraceUs"
               " tdMode tdEyes tdAge\n",stream);
    return true;
}
template<class W>
inline void record(double submitted,const W& work,bool projected,bool staged,bool geometry,bool threaded,
                   unsigned scene,uint64_t source,uint64_t pair,double age,bool fresh,float warp,unsigned ease,
                   bool failed,unsigned w,unsigned h,double turn,double move,unsigned outside,unsigned interior,float lead,double dwell,
                   bool ownLoad,const ActorDelta& actorDelta={},bool trueDepth=false,unsigned centerEyes=0,
                   uint64_t centerAge=0) noexcept {
    if(!stream) return;
    const auto rowStart=std::chrono::steady_clock::now();
#ifdef GW2VR_TEST_TRUE_DEPTH_PROOF
    centerProof.seconds=seconds;
#endif
#ifdef GW2VR_TEST_WORLD_SPLIT
    worldSplit.update(seconds);
#endif
    if(depthTest && seconds>=6.) {
        depthTest=false;Layers::requested=take;
        if(storage::reserve(1024*1024))Coverage::request=take;
    }
    if(!first && projected && (!geometry || scene)) {
        first=work.prediction;
        deskTrial.startClock();
    }
#ifdef GW2VR_TEST_COPY_TIME
    copyTimeline.pace(projected && geometry && threaded && !failed && seconds>=6. && seconds<27.);
#endif
    std::fprintf(stream,"%.5f %.4f %.4f %d %d %d %d %u %llu %llu %.3f %u %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %u %d %u %u %.4f %.4f %u %u %.4f %.4f "
                 "%llu %u %u %u %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %u %u %u %u %u %.4f %.4f %u %.7f %.7f %.7f %u %u %u %u %u %u %u "
                 "%u %u %u %u %u %u %u %u %u %llu %llu %llu %llu %llu %llu %llu "
                 "%llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu"
#ifdef GW2VR_TEST_WRITES
                 " %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu"
                 " %llu %llu %llu %llu %llu %llu %llu"
                 " %llu %llu %llu %llu %llu %llu"
#endif
                 ,
                 first?seconds:-1.,submitted,work.prediction,int(projected),int(staged),int(geometry),int(threaded),
                 scene,(unsigned long long)source,(unsigned long long)pair,age,work.age,int(fresh),
                 work.gpu,warp,work.wait,work.begin,work.prepare,work.eyes,work.flush,work.acquire,
                 work.submit,ease,int(failed),w,h,turn,move,outside,interior,lead,dwell,
                 (unsigned long long)work.packet.evidence.actor.presented,work.packet.evidence.actor.parts,
                 work.packet.evidence.actor.reversed,work.packet.evidence.actor.mixed,work.packet.draw,
                 work.packet.fence,work.packet.gpu,work.packet.pickup,work.packet.decode,work.packet.queue,
                 work.packet.upload,work.packet.build,work.packet.adopt,
                 costs.programs.load(),costs.buffers.load(),costs.images.load(),costs.blocks.load(),
                 costs.draws.load(),costs.creates.load(),Coverage::eligible.load(),Coverage::reused.load(),Coverage::saved.load(),
                 costs.waiting.load(),costs.joining.load(),unsigned(overlap.load()),deskTrial.wanted,deskTrial.drawn,deskTrial.shown,hertz,
                 costs.tiles.load(),costs.recycled.load(),costs.failedTiles.load(),costs.tileBytes.load(),
                 eventPairs.load(),eventWakes.load(),freshStarts.load(),costs.ixEligible.load(),costs.ixHits.load(),
                 costs.ixPacked.load(),costs.ixUploads.load(),costs.ixFallback.load(),costs.ixPages.load(),
                 costs.ixBytes.load(),costs.ixKept.load(),bcDelta.compared.load(),bcDelta.unchanged.load(),
                 bcDelta.hits.load(),bcDelta.copies.load(),bcDelta.checkedBytes.load(),bcDelta.saved.load(),bcDelta.late.load(),
                 bcDelta.predicated.load(),bcDelta.rejected.load(),bcDelta.submitFailed.load(),bcDelta.seeds.load(),
                 bcDelta.cancelled.load(),bcDelta.paired.load(),bcDelta.recorded.load(),bcDelta.submitted.load(),
                 streamRequests.load(),streamHits.load(),streamCreateUs.load(),bcDelta.immutableTiles.load(),
                 bcDelta.immutableHits.load(),bcDelta.immutableBytes.load(),bcDelta.immutableSaved.load(),
                 timeGain.load(),timeHold.load()
#ifdef GW2VR_TEST_WRITES
                 ,texture::counts.armed.load(),texture::counts.probes.load(),texture::counts.tracked.load(),
                 texture::counts.invalidated.load(),texture::counts.lists.load(),texture::counts.foreign.load(),
                 texture::counts.budget.load(),texture::counts.expired.load(),texture::counts.predicted.load(),
                 texture::counts.wrong.load(),texture::counts.changed.load(),texture::counts.confirmedBytes.load(),
                 texture::counts.unknown.load(),texture::counts.peak.load()
                 ,bcDelta.sent.load(),bcDelta.sentBytes.load(),bcDelta.referenced.load(),
                 bcDelta.referencedBytes.load(),bcDelta.acknowledged.load(),bcDelta.notAcknowledged.load(),
                 bcDelta.imported.load()
                 ,bcDelta.proofIssued.load(),bcDelta.proofChecked.load(),bcDelta.proofWrong.load(),
                 bcDelta.proofLate.load(),bcDelta.proofFailed.load(),bcDelta.proofBytes.load()
#endif
                 );
    updateCost.record(stream);
    collectionCost.record(stream);
    recipeAudit.record(stream);
#ifdef GW2VR_TEST_SHADE_POOL
    shadeStats.record(stream);
#endif
    pairTotals.record(stream);
    std::fprintf(stream," %u",deskTrial.gate);
    pageTraffic.record(stream);
    intake.record(stream);
#ifdef GW2VR_TEST_MAT_CACHE
    matCache.record(stream);
#endif
#ifdef GW2VR_TEST_PAIR_TIMELINE
    pairLead.record(stream);
#endif
#ifdef GW2VR_TEST_LAYOUT_SHARE
    layoutShare.record(stream);
#endif
#ifdef GW2VR_TEST_WORLD_SPLIT
    worldSplit.record(stream);
#endif
#ifdef GW2VR_TEST_SCENE_JOB
    earlyReference.record(stream);
#endif
#ifdef GW2VR_TEST_INPUT_BATCH
    inputBatch.record(stream);
#endif
#ifdef GW2VR_TEST_POSE_STORAGE
    poseStorage.record(stream);
#endif
#ifdef GW2VR_TEST_CONSTANT_STORAGE
    constantPool.record(stream);
#endif
#ifdef GW2VR_TEST_MATERIAL_TIMING
    materialTiming.record(stream);
#endif
#ifdef GW2VR_TEST_HUD_SCAN
    hudScan.record(stream);
    hud::aheadTrial.record(stream);
#ifdef GW2VR_TEST_HUD_BLANK
    hudBlank.record(stream,first?seconds:-1.,projected && geometry && threaded && ownLoad && !failed);
#endif
#endif
#ifdef GW2VR_TEST_CB_FACTS
    cbFacts.record(stream);
#endif
#ifdef GW2VR_TEST_POST_COST
    postCost.record(stream);
#endif
    std::fprintf(stream," %llu %llu %llu %llu %llu",packetPrep.started.load(),
                 packetPrep.completed.load(),packetPrep.aborted.load(),packetPrep.earlyUs.load(),packetPrep.hiddenUs.load());
    std::fprintf(stream," %u %u %u %u %u %u %u %u %u",sampledSize.load(),suppressed.load(),
                 fallbackRedraws.load(),emptyEyes.load(),unsigned(matchedLight.load()),unsigned(fixedPixels.load()),
                 unsigned(halfPixels.load()),unsigned(onArrival.load()),unsigned(captureAlone.load()));
    std::fprintf(stream," %u %u",unsigned(independentPace.load()),unsigned(quietWait.load()));
    std::fprintf(stream," %u %u %u %u",marginMs.load(),marginTried.load(),marginNew.load(),marginOld.load());
    std::fprintf(stream," %u %u",unsigned(fitBuild.load()),fitRefused.load());
#ifdef GW2VR_TEST_LIGHT_CARRY
    std::fprintf(stream," %u %u %u %u %u %u",carryEligible.load(),carryGeneral.load(),carryOpaque.load(),
                 carryFallback.load(),carryFailed.load(),carryBytes.load());
#endif
    actorDelta.record(stream);
#ifdef GW2VR_TEST_DRAW_BINDINGS
    drawBindings.record(stream);
#endif
#ifdef GW2VR_TEST_BOUND_RUNS
    std::fprintf(stream," %llu %llu %llu %llu",boundRuns.draws.load(),boundRuns.requests.load(),
                 boundRuns.calls.load(),boundRuns.slots.load());
    for(const auto* arm:{&boundRuns.control,&boundRuns.pilot})
        std::fprintf(stream," %llu %llu %llu %llu",arm->draws.load(),arm->ns.load(),arm->good.load(),arm->surface.load());
#endif
#ifdef GW2VR_TEST_PIXEL_DELTA
    std::fprintf(stream," %llu %llu %llu %llu %llu",pixelDelta.offered.load(),pixelDelta.repeated.load(),
                 pixelDelta.savedBytes.load(),pixelDelta.skipped.load(),pixelDelta.packedHits.load());
#endif
    std::fprintf(stream," %u %u %u %u",surface_light::hits[0].load(),surface_light::hits[1].load(),
                 surface_light::ordinary[0].load(),surface_light::ordinary[1].load());
    // Read completions before offers. An in-progress dispatch may span
    // a display sample, but a completed job always had an offer.
    const auto sentColumns=columns::issued.load();
    std::fprintf(stream," %u %u %u",unsigned(columns::selected()),columns::requested.load(),sentColumns);
    std::fprintf(stream," %u %u %u %u %u %u %u %u %u %u %u %u %u",unsigned(surplus.load()),unsigned(phaseCapture.load()),
                 supplyOpen.load(),supplyEarly.load(),phaseStarts.load(),unsigned(highSupply.load()),
                 unsigned(sustainedSupply.load()),unsigned(displaySupply.load()),unsigned(singleLead.load()),
                 unsigned(slotBudget.load()),unsigned(fenceClock),deferredRefreshes,rig.id);
    std::fprintf(stream," %u %u",unsigned(onDemand.load()),delayedStarts.load());
    const double us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-rowStart).count();
    std::fprintf(stream," %u %.7f %u %.2f %u %u %llu\n",unsigned(glance),fake::currentYaw(),unsigned(ownLoad),us,
                 unsigned(trueDepth),centerEyes,centerAge);
}
} // namespace vr::audit::motion
