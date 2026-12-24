// Nexus v6 entry points and ImGui setup adapted from Garret's TexRip.
#include "Session.h"
#include "Survey.h"
#include "ViewWatch.h"
#include "Nexus.h"
#include "imgui.h"
#include "EyeResolutionControl.h"
#include "HudPlacement.h"
#include "good_render.h"
#ifdef GW2VR_LAB
#include "LabControl.h"
#include "HudExtract.h"
#include "MenuCapture.h"
#include "DragAxis.h"
#include "PointerAim.h"
#include "PointerDepth.h"
#include "PresentBudget.h"
#include "SessionResources.h"
#include "GamePostTiming.h"
#include "CameraTrack.h"
#include "WalkAnchor.h"
#ifdef GW2VR_EYE_AUDIT
#include "AuditRun.h"
#ifdef GW2VR_FRAME_AUDIT
#include "PointerAudit.h"
#include "MotionSources.h"
#include "ViewTiming.h"
#endif
#endif
#endif
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <memory>
#include <system_error>

namespace {
using namespace vr;
constexpr char title[] = "GW2 VR";
constexpr char menuKey[] = "GW2 VR: Toggle menu";
constexpr char centerKey[] = "GW2 VR: Recenter screen";
constexpr char modeKey[] = "GW2 VR: Switch immersive and screen";
std::atomic<unsigned> commands{0};
constexpr unsigned toggle = 1, center = 2, mode = 4;

void key(const char* id, bool release) {
    if (!id || release) return;
    if (!std::strcmp(id, menuKey)) commands.fetch_xor(toggle);
    if (!std::strcmp(id, centerKey)) commands.fetch_or(center);
    if (!std::strcmp(id, modeKey)) commands.fetch_xor(mode);
}

struct Addon {
#ifdef GW2VR_LAB
    lab::Control labControl;
    PointerPick pick;
    HudExtract hud;
    bool loggedCombat{};
    // One early sample per active HUD. A short fight may begin and
    // end entirely between normal coverage reports.
    void reportFirstCombat() {
        if(!wantsHud()) { loggedCombat=false;return; }
        if(loggedCombat || !api->Log)return;
        const auto c=hud.counts();
        if(!c.digits)return;
        loggedCombat=true;
        char msg[208];
        snprintf(msg,sizeof msg,"First combat text. Ready %u, fills %u, attached %u, glyphs %u, hits %u, placed %u.",
                 c.ready,c.bars,c.attached,c.digits,c.numbers,c.placedDigits);
        api->Log(LOGL_INFO,title,msg);
    }
    bool wantsHud() const {
#if defined(GW2VR_EYE_AUDIT) && !defined(GW2VR_LOCAL_UI_CHECK)
        // Default audits must never record a chat panel or a name.
        return false;
#else
        return settings.immersive && !settings.demo && (settings.gameHud || settings.worldLabels) &&
               labControl.currentPair() && labControl.walking();
#endif
    }
    PresentBudget presentBudget;
    MenuCapture menuCapture;
    float mapOpen=1; // progress reported by the last map callback of this frame
    // Nexus has just drawn its windows on the desktop. Repeat them for the
    // headset, and mark the real mouse position while it belongs to them.
    // Outside True VR the full game picture already contains both.
    void showMenus(ID3D11Device* device,ID3D11Texture2D* back,IDXGISwapChain* swap,bool live) {
        if(!settings.menus || !settings.immersive || settings.demo || !live ||
           !labControl.walking() || !labControl.currentPair()) {
            menuCapture.stop(xr.menus);
            return;
        }
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        D3D11_TEXTURE2D_DESC size{};
        back->GetDesc(&size);
        {
            const drawsurvey::Drawing own; // never part of the game's scene
            menuCapture.update(device,context.Get(),ImGui::GetDrawData(),size.Width,size.Height,xr.menus,GetTickCount64());
        }
        const auto& io=ImGui::GetIO();
        float x=-1,y=-1;
        CURSORINFO cursor{sizeof(CURSORINFO)};
        DXGI_SWAP_CHAIN_DESC desc{};
        RECT client{};
        if((visible || io.WantCaptureMouse || io.WantTextInput) && GetCursorInfo(&cursor) &&
           (cursor.flags & CURSOR_SHOWING) && SUCCEEDED(swap->GetDesc(&desc)) &&
           desc.OutputWindow==GetForegroundWindow() && ScreenToClient(desc.OutputWindow,&cursor.ptScreenPos) &&
           GetClientRect(desc.OutputWindow,&client) && client.right>0 && client.bottom>0) {
            x=(float(cursor.ptScreenPos.x)+.5f)/client.right;
            y=(float(cursor.ptScreenPos.y)+.5f)/client.bottom;
        }
        xr.menus.pointer(x,y);
        if(menuCapture.updates() && !loggedMenus) {
            loggedMenus=true;
            if(api->Log) api->Log(LOGL_INFO,title,"Nexus windows are drawn in the headset.");
        }
    }
    // Without a live world the headset shows the map or a loading picture
    // on the pane. Report how long each of these lasted.
    void reportStage(bool shown,uint64_t now) {
        if(shown && !stageSince) stageSince=now;
        else if(!shown && stageSince) {
            char msg[128];
            snprintf(msg,sizeof msg,"Back in the live world after %.1f s of map, loading or waiting in VR.",
                     double(now-stageSince)*.001);
            if(api->Log) api->Log(LOGL_INFO,title,msg);
            stageSince=0;
        }
    }
    bool loggedMenus{};
    uint64_t stageSince{};
#ifdef GW2VR_FRAME_AUDIT
    audit::PointerAudit pointerAudit;
    audit::ViewTiming viewTiming;
#endif
    WalkAvatar aimAvatar{};
    HWND lastAimWindow{};
    void releasePointer() {
        lastAimWindow=nullptr;
        pick.clear();
        axis::clearField();
    }
    PointerRig currentRig(uint64_t now) {
        const auto pose=headSample.read();
        const auto rig=pointerRig.load();
        if(!pose.valid || !rig.current(now,settings.cameraOrigin==2,xr.bridge.generation(),pose.epoch))
            return {};
        return rig;
    }
    void preparePointer() {
        pick.depth.newWorld();
        const HWND window=lastAimWindow;
        if(!window || !axis::worldPointer || !axis::active(window) || axis::gameWindow!=window ||
           !aimAvatar.valid || axis::turning()) return;
        const auto now=GetTickCount64();
        if(!pick.aim.canFollow(now)) return;
        CURSORINFO cursor{sizeof(CURSORINFO)};
        POINT point{};
        if(!GetCursorInfo(&cursor) || !axis::pointing(window,cursor,point) || !ScreenToClient(window,&point)) return;
        const auto rig=currentRig(now);
        if(rig.time) pick.prepare(xr.bridge.pickSource(),now,aimAvatar.position,rig.arm,
                                  rig.view(aimAvatar.position),point.x,point.y);
    }
    bool aimPixel(ID3D11Device* dev,POINT& pt,RECT rc,HWND window,uint64_t travel) {
        const auto world=xr.bridge.pickSource();
        if(!world.depth || !axis::worldPointer || !axis::messages || !axis::active(window) ||
           axis::gameWindow!=window || !settings.lockHeading || !settings.desk ||
           !labControl.currentPair() || !labControl.walking() || axis::turning())
            return false;
        const auto now=GetTickCount64();
        const auto rig=currentRig(now);
        if(!aimAvatar.valid || !rig.time) return false;
        const auto view=rig.view(aimAvatar.position);
        // The input handoff briefly pauses the motor driving the game
        // camera. It does not move the observer. Keep mapping against
        // the actual pose right through a tap, even at zero motor speed.
        pick.update(dev,world,now,aimAvatar.position,pt.x,pt.y,
                    rc.right,rc.bottom,true,rig.arm,view.orbit,&view);
        const auto map=pick.aim.mapping();
        if(!map.projection || !pick.contact.z) return false;
        lastAimWindow=window;
        auto panels=settings.gameHud && wantsHud() ? hud.current(now,rig.generation).layout:nullptr;
        auto input=PointerInput::bind(map,world.camera,rig);
        input.travel=travel;
        axis::submitPointer(input,std::move(panels));
        axis::followTip(window);
        pt={pick.px,pick.py};
        return true;
    }
    bool reportedHead{},dragLeft{},closeOnReady{};
    const char* reportedHeadState{};
    bool reportedWalking{};
    unsigned reportedWidth{},reportedHeight{};
    bool reportedFallback{};
    unsigned learnedReport{};
    ULONGLONG lastCoverage{},lastResources{};
    unsigned lastStereoWindow{};
    std::shared_ptr<const std::string> reportedExtensions;
    unsigned reportedHeadThread{};
    GamePostTiming gamePostTiming;
    // Coalesce scroll activity and focus changes. The headset build logs
    // only distances and counts. Never log raw input or application names.
    struct {
        ULONGLONG next{},last{};
        unsigned accepted{},blocked{};
        bool active{};
    } zoomReport;
    DragPitch pitchCheck{};
    bool dragBoth{},dragShift{};
    float lastDrift{-1.f};
    ULONGLONG lastAxisLog{};
    bool watchingTurn{},walkedDuringTurn{},leftTurn{};
    float mouseYaw{},deskTurn{};
    unsigned movesAtPress{},turnsAtPress{},rawAtPress{};
    void watchTurn(bool moving,float before,float deskBefore) {
        const bool l=axis::held(VK_LBUTTON),r=axis::held(VK_RBUTTON);
        const bool down=l!=r && axis::active(axis::gameWindow) && (!watchingTurn || leftTurn==l);
        if(!watchingTurn && !down) return;
        if(!watchingTurn) {
            watchingTurn=true;walkedDuringTurn=false;leftTurn=l;
            mouseYaw=deskTurn=0;movesAtPress=axis::relativeMoves;
            turnsAtPress=axis::grip.turns;rawAtPress=axis::grip.rawMoves;
        }
        const float after=xr.bridge.sourceHeading(),deskAfter=xr.bridge.deskHeading();
        if(std::isfinite(before) && std::isfinite(after) && std::isfinite(deskBefore) && std::isfinite(deskAfter)) {
            mouseYaw+=std::remainder(after-before,6.28318530718f);
            deskTurn+=std::remainder(deskAfter-deskBefore,6.28318530718f);
        }
        walkedDuringTurn|=moving;
        if(down) return;
        watchingTurn=false;
        if(api->Log && (std::abs(mouseYaw)>.01f || (settings.arrowTurn && !leftTurn))) {
            if(settings.arrowTurn && !leftTurn) {
                char note[196];
                snprintf(note,sizeof note,"Right holds. Reserved %u, taps %u, unarmed %u, other button or modifier %u, busy %u, other cursor capture %u.",
                    axis::grip.starts.load(),axis::grip.taps.load(),axis::grip.refused.load(),axis::grip.other.load(),
                    axis::grip.busy.load(),axis::grip.foreign.load());
                api->Log(LOGL_INFO,title,note);
            }
            char msg[240];
            snprintf(msg,sizeof msg,"%s turn. Moving %u, game yaw %+.2f, desk yaw %+.2f deg, headset moves during hold %u. Physical movements %u, turn presses %u.",leftTurn?"Left":"Right",
                unsigned(walkedDuringTurn),mouseYaw*57.2957795f,deskTurn*57.2957795f,axis::relativeMoves.load()-movesAtPress,
                axis::grip.rawMoves.load()-rawAtPress,axis::grip.turns.load()-turnsAtPress);
            api->Log(LOGL_INFO,title,msg);
        }
    }
    void measureDrag(const good_render::Moment& m) {
        if(m.moment!=good_render::MOMENT_WORLD_FINISHED) return;
        const auto window=axis::gameWindow.load();
        const unsigned raw=axis::filtered.exchange(0),moves=axis::moves.exchange(0),missed=axis::missed.exchange(0);
        if(!m.camera || m.map || labControl.mapPaused || !axis::active(window) || axis::grip.owns(window)) {
            // Headset pitch is intentional during a split hold.
            pitchCheck={};return;
        }
        const auto& f=m.camera->front;
        const float pitch=57.2957795f*std::atan2(f[1],std::hypot(f[0],f[2]));
        const bool left=axis::held(VK_LBUTTON);
        const bool right=axis::held(VK_RBUTTON);
        const bool drag=(right || left) && axis::hidden();
        if(!pitchCheck.active) dragBoth=dragShift=false;
        if(drag) {
            dragLeft=left;
            dragBoth|=left && right;
            dragShift|=axis::held(VK_SHIFT);
        }
        if(!pitchCheck.observe(pitch,drag,raw,moves,missed)) return;
        if(!pitchCheck.raw && !pitchCheck.moves && !pitchCheck.missed && pitchCheck.frames<=3) return;
        lastDrift=pitchCheck.peak;
        const auto now=GetTickCount64();
        if(api->Log && (lastDrift>=4.f || dragBoth || !lastAxisLog || now-lastAxisLog>=2000)) {
            lastAxisLog=now;
            char msg[245];
            snprintf(msg,sizeof msg,"%s-drag camera pitch %.2f to %.2f deg, max drift %.2f deg over %u frames. Raw Y blocked %u, cursor Y centered %u, skipped raw %u. Shift %u.",dragBoth?"Both":dragLeft?"Left":"Right",
                pitchCheck.base,pitchCheck.previous,lastDrift,pitchCheck.frames,pitchCheck.raw,pitchCheck.moves,pitchCheck.missed,unsigned(dragShift));
            api->Log(LOGL_INFO,title,msg);
        }
    }
    DeskDrag steering() const {
        const auto& head=labControl.headInput;
        return DeskTurn::mode(settings.immersive && settings.desk && settings.lockHeading && labControl.walking(),
            axis::grip.holding(axis::gameWindow) || head.handlesLeft(),axis::turning(),head.holdsHeading());
    }
    void applyTurning() {
        auto& head=labControl.headInput;
        settings.lockHeading=settings.desk=true;
        head.automaticAim();
    }
#endif
    AddonAPI_t* api{};
    Session xr;
    Survey survey;
    ViewWatch watch;
    Settings settings;
    EyeResolutionControl resolution;
    // Frame rate decides how head motion, the mouse and names feel. Say it
    // in plain words where the player looks, with one button that fixes it.
    uint64_t rateFrom{},ratePairs{};
    float pairRate{};
    void smoothness(const Status& state,const ImVec4& good,const ImVec4& bad,bool& changed) {
        const auto now=GetTickCount64();
        if(!rateFrom || now-rateFrom>2600 || state.projectionPairs<ratePairs) {
            rateFrom=now;ratePairs=state.projectionPairs;pairRate=0;
        } else if(now-rateFrom>=1200) {
            pairRate=1000.f*float(state.projectionPairs-ratePairs)/float(now-rateFrom);
            rateFrom=now;ratePairs=state.projectionPairs;
        }
        if(pairRate<=0)return;
        const bool slow=pairRate<36;
        ImGui::TextColored(slow?bad:good,"Headset   %.0f images per second%s",pairRate,slow?"  |  choppy":"");
        const bool light=settings.adaptiveWorld && !settings.eyePixels && settings.renderScale<=.71f;
        if(!slow || light)return;
        if(ImGui::Button("Make it smooth",{-1,ImGui::GetFrameHeight()*1.4f})) {
            settings.adaptiveWorld=true;settings.eyePixels=0;
            settings.renderScale=std::min(settings.renderScale,.70f);
            resolution.cancel();
            rateFrom=0;
            changed=true;
        }
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("Sets eye resolution to 70%% and lets the world resolution follow the graphics card.\nUndo it under Settings at any time.");
    }
    std::filesystem::path file;
    good_render::Link link;
    good_render::Slot* slot = nullptr;
    bool visible = false, start = false, cleanup = false;
    bool saveError = false;
    ULONGLONG saveAfter = 0;
    std::string error;
    void recenter() {
#ifdef GW2VR_LAB
        releasePointer();
        // Rebuild the input reference as well as the renderer reference.
        // A deliberate recenter can release a stopped steering guard.
        if(labControl.headInput.autoAim()) labControl.headInput.automaticAim();
#endif
        xr.bridge.recenterDesk();
        xr.recenter();
    }
    LUID adapter{};
    ComPtr<ID3D11Device> device;
    // Only check our existing game device on failure or before release.
    // Device removal can otherwise disappear with the last reference.
    bool loggedLoss{};
    void reportGraphicsFailure() noexcept {
        if(!device || loggedLoss || !api || !api->Log)return;
        const HRESULT reason=device->GetDeviceRemovedReason();
        if(SUCCEEDED(reason))return;
        loggedLoss=true;
        char msg[96];
        snprintf(msg,sizeof msg,"Game Direct3D device removed. HRESULT 0x%08lX.",static_cast<unsigned long>(reason));
        api->Log(LOGL_WARNING,title,msg);
    }

    void configure() {
        settings.clamp();
#ifdef GW2VR_LAB
        textureQuality=settings.detail;
        captureOverlays=settings.effects;
        lab::smoothCharacters=settings.smoothMotion;
        xr.selectGeometry(labControl.wantsGeometry());
#endif
        xr.configure(settings);
        saveAfter = GetTickCount64() + 450;
    }

    void save() {
#ifdef GW2VR_EYE_AUDIT
        saveAfter=0;
#else
        if (!saveAfter) return;
        saveAfter = 0;
        try { saveError = !settings.write(file); }
        catch (...) { saveError = true; }
#endif
    }

    void fail(const char* what) {
        reportGraphicsFailure();
#ifdef GW2VR_LAB
        presentBudget.clear();
        labControl.pendingStart=false;
#endif
        error = what;
        start = false;
        xr.requestStop();
        visible = true;
        if (api->Log) api->Log(LOGL_WARNING, title, what);
    }

#ifdef GW2VR_EYE_AUDIT
    bool tested{},recorderStarted{};
#ifdef GW2VR_FRAME_AUDIT
    unsigned nextTake=2;
    ULONGLONG nextRoutePoll{};
#endif
    ULONGLONG loadedAt{},nextTheater{};
    bool theaterTested{};
#endif
#ifdef GW2VR_LAB
    void selectLiveDepth() {
        presentBudget.clear();
        closeOnReady=false;
        labControl.selectDepth();
        xr.selectGeometry(false);
    }
#endif
    void capture() {
#ifdef GW2VR_EYE_AUDIT
        // A manual start while the recorder winds down must not reset its
        // clock or reuse the consumed request, even in the same process.
        if(recorderStarted && start) {
            start=false;
            labControl.pendingStart=false;
        }
#ifdef GW2VR_FRAME_AUDIT
        // A new, time-limited request is required for every stop. Never
        // start an observer from a physical input, a map change or a timer.
        if(recorderStarted && !cleanup && !xr.active() && api->DataLink_Get &&
           nextTake<=16 && GetTickCount64()>=nextRoutePoll) {
            nextRoutePoll=GetTickCount64()+300;
            auto* gameplay=static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK));
            if(gameplay && gameplay->IsGameplay && audit::claimNext(GW2VR_AUDIT_DIR,nextTake,std::time(nullptr))) {
                ++nextTake;
                audit::motionCheck.ms=0;
                audit::motionCheck.pan={};
                labControl.selectGeometry();
                start=true;
                if(api->Log) api->Log(LOGL_INFO,title,"Starting another independently armed in-world test.");
            }
        }
#endif
        if(tested && !theaterTested && GetTickCount64()>=nextTheater) {
            nextTheater=GetTickCount64()+250;
            if(GetFileAttributesA(GW2VR_AUDIT_DIR "theater/go")!=INVALID_FILE_ATTRIBUTES &&
               GetFileAttributesA(GW2VR_AUDIT_DIR "theater/started")==INVALID_FILE_ATTRIBUTES &&
               labControl.walking() && !labControl.mapPaused && xr.status().projected) {
                FILE* flag=nullptr;
                if(!fopen_s(&flag,GW2VR_AUDIT_DIR "theater/started","wx") && flag) {
                    std::fclose(flag);
                    theaterTested=true;
                    settings.hud=settings.cursor=true;
                    selectLiveDepth();
                    configure();
                    lab::auditTheater=true;
                    if(api->Log) api->Log(LOGL_INFO,title,"Testing Depth Mode.");
                }
            }
        }
        if(!tested && api->DataLink_Get) {
            auto* linkData=static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK));
            if(linkData && linkData->IsGameplay && labControl.lastWorld) {
                if(!loadedAt) loadedAt=GetTickCount64();
                if(GetTickCount64()-loadedAt>=4500) {
                tested=true;
#ifdef GW2VR_BOUNDED_STUDY
                if(!audit::StudyGuard::live() ||
                    GetFileAttributesA(GW2VR_AUDIT_DIR "stop")!=INVALID_FILE_ATTRIBUTES ||
                    GetFileAttributesA(GW2VR_AUDIT_DIR "motion-check")==INVALID_FILE_ATTRIBUTES ||
                    GetFileAttributesA(GW2VR_AUDIT_DIR "series/01/ready")==INVALID_FILE_ATTRIBUTES) {
                    if(api->Log) api->Log(LOGL_INFO,title,"Study stopped before stereo. Check the sensor log.");
                    return;
                }
#endif
                labControl.selectGeometry();
                start=true;
                if(api->Log) api->Log(LOGL_INFO,title,"Testing both eyes in-world.");
                }
            }
        }
#endif
        // Nexus still runs PostRender when Ctrl+H suppresses normal UI callbacks.
        if ((commands.load() & center) && (commands.fetch_and(~center) & center)) recenter();
        if ((commands.load() & mode) && (commands.fetch_and(~mode) & mode)) {
            settings.immersive = !settings.immersive;
            configure();
        }
#ifdef GW2VR_LAB
        const bool inWorld=xr.capturing() && settings.immersive;
        const auto display=xr.status();
        const bool projected=inWorld && display.projected;
        if(projected || display.stage || !xr.capturing()) reportStage(display.stage,GetTickCount64());
        // Sample even during calibration and loading, when a stereo
        // coverage report is unavailable. Do no work while VR is off.
        if(!xr.capturing()) lastResources=0;
        else if(device && api->Log && (!lastResources || GetTickCount64()-lastResources>=10000)) {
            lastResources=GetTickCount64();
            char line[320];
            SessionResources::read(device.Get()).report(line,sizeof line);
            api->Log(LOGL_INFO,title,line);
            // Use the same clock and counters across runtimes. Screen
            // submissions during map travel do not add projection pixels.
            std::snprintf(line,sizeof line,"XR totals at %llu ms. Nonempty frames %llu, projection pairs %llu, both-eye pixels %llu. Camera blending %s.",
                lastResources,display.presented,display.projectionPairs,display.projectionPixels,display.passthrough?(settings.keyboard?"on":"available"):"not offered");
            api->Log(LOGL_INFO,title,line);
        }
        if(!display.extensions) reportedExtensions.reset();
        else if(api->Log && display.extensions!=reportedExtensions) {
            reportedExtensions=display.extensions;
            const auto& names=*reportedExtensions;
            for(size_t at=0;at<names.size();) {
                auto end=names.size()-at>600 ? names.rfind(' ',at+600) : names.size();
                if(end==std::string::npos || end<=at) end=names.size();
                api->Log(LOGL_INFO,title,("OpenXR extensions. "+names.substr(at,end-at)).c_str());
                at=end+1;
            }
        }
        const auto& apart=display.head;
        const unsigned headState=apart.failed?2u:apart.active?1u:0u;
        if(api->Log && headState!=reportedHeadThread) {
            reportedHeadThread=headState;
            if(headState==1) api->Log(LOGL_INFO,title,"Head thread on for this VR session.");
            if(headState==2) api->Log(LOGL_WARNING,title,("Head thread off for this VR session. "+
                (apart.reason?*apart.reason:std::string("Unknown reason"))).c_str());
        }
        const auto& windowStats=display.pacing;
        const auto posts=gamePostTiming.observe(projected?windowStats.serial:0,
                                                projected?CameraTrack::now():0.);
        if(!projected || !windowStats.serial) lastStereoWindow=0;
        else if(api->Log && windowStats.serial!=lastStereoWindow) {
            lastStereoWindow=windowStats.serial;
            char line[640];
            std::snprintf(line,sizeof line,"Stereo window %u. Intervals %u, fresh %u, period %.2f to %.2f ms, changes %u, elapsed %.2f ms, p95 %.0f ms, peak %.2f ms, over two periods %u, with fresh %u, prediction gaps %u. World age mean %.1f peak %.1f ms, longest refresh %.1f ms. Fixed step %.3f m back, %.3f m up including zoom. Shortened %u, light reuses %u.",
                windowStats.serial,windowStats.intervals,windowStats.fresh,windowStats.period,windowStats.maxPeriod,windowStats.periodChanges,windowStats.elapsedMs,windowStats.p95,windowStats.peak,windowStats.slow,windowStats.slowFresh,windowStats.predictionGaps,
                windowStats.averageAge,windowStats.maxAge,windowStats.maxSceneGap,windowStats.reachStep,windowStats.heightStep,windowStats.shortened,windowStats.reuses);
            api->Log(LOGL_INFO,title,line);
            const auto& a=windowStats.averageImport;
            const auto& h=windowStats.maxImport;
            std::snprintf(line,sizeof line,"Stereo work %u. Worker peak ms prepare %.2f eyes %.2f submission %.2f. Over period %u, with fresh %u. GPU eye spans %u, mean %.2f peak %.2f ms, over period %u. Imports %u, mean/peak ms fence to read %.2f/%.2f decode %.2f/%.2f queue %.2f/%.2f upload %.2f/%.2f.",
                windowStats.serial,windowStats.maxPrepare,windowStats.maxEyes,windowStats.maxSubmit,windowStats.workOver,windowStats.workOverFresh,
                windowStats.gpuSamples,windowStats.averageGpu,windowStats.maxGpu,windowStats.gpuOver,windowStats.imports,
                a.fence,h.fence,a.decode,h.decode,a.queue,h.queue,a.upload,h.upload);
            api->Log(LOGL_INFO,title,line);
            // "Submission" above is this xrEndFrame time. The OpenXR runtime
            // decides how long that call blocks, our drawing does not.
            const auto& w=windowStats;
            std::snprintf(line,sizeof line,"Frame steps %u. Mean/peak ms waiting for display %.2f/%.2f, begin %.2f/%.2f, prepare %.2f/%.2f, record eyes %.2f/%.2f (headset images %.2f/%.2f, flush %.2f/%.2f), blocked in xrEndFrame %.2f/%.2f. Held for a new scene %u times, longest %.2f ms.",
                w.serial,w.wait.mean,w.wait.peak,w.begin.mean,w.begin.peak,w.prepare.mean,w.prepare.peak,w.eyes.mean,w.eyes.peak,
                w.acquire.mean,w.acquire.peak,w.flush.mean,w.flush.peak,w.submit.mean,w.submit.peak,w.heldPairs,w.maxHeld);
            api->Log(LOGL_INFO,title,line);
            if(apart.active && apart.serial) {
                std::snprintf(line,sizeof line,"Head thread %u. Headset %.1f pairs/s, world %.1f pairs/s at %ux%u, age %.1f ms. GPU ms headset %.2f, world %.2f. Missed refreshes %u, extra room %u.",
                    apart.serial,apart.shown,apart.world,apart.size.eye[0].width,apart.size.eye[0].height,apart.ageMs,
                    apart.warpMs,apart.gpuMs,apart.missed,apart.ease);
                api->Log(LOGL_INFO,title,line);
            }
            if(const auto& parts=display.gpuParts;parts.pairs) {
                int n=std::snprintf(line,sizeof line,"GPU parts %u. Mean ms per pair over %u, priority %d.",windowStats.serial,parts.pairs,display.gpuPriority);
                for(unsigned i=0;i<GpuParts::limit && n>0 && n<int(sizeof line)-32;++i) if(parts.ms[i]>=.02f)
                    n+=std::snprintf(line+n,sizeof line-n," %s %.2f",GpuParts::names[i],parts.ms[i]);
                api->Log(LOGL_INFO,title,line);
                float mean=0,quiet=0;
                for(unsigned i=0;i<GpuParts::limit;++i) {mean+=parts.ms[i];quiet+=parts.quiet[i];}
                n=std::snprintf(line,sizeof line,"GPU parts quiet %u. Cheapest pair per stage, sum %.2f of mean %.2f ms.",windowStats.serial,quiet,mean);
                for(unsigned i=0;i<GpuParts::limit && n>0 && n<int(sizeof line)-32;++i) if(parts.quiet[i]>=.02f)
                    n+=std::snprintf(line+n,sizeof line-n," %s %.2f",GpuParts::names[i],parts.quiet[i]);
                api->Log(LOGL_INFO,title,line);
            }
            if(const auto& m=windowStats.evidence.motion;m.pairs) {
                const auto used=drawsurvey::batch.substitutes();
                std::snprintf(line,sizeof line,"Character motion %u. Moved between poses on %u pairs, parts per pair %.1f, with the seat %.1f, not paired %u. Largest carry %.2f m, mean blend %.0f ms. Polished parts kept / missed %u/%u, simplified %u.",
                    windowStats.serial,m.pairs,float(m.blended)/m.pairs,float(m.seated)/m.pairs,m.snapped,m.carry,m.span/m.pairs,
                    used.polished,used.missed,used.simple);
                api->Log(LOGL_INFO,title,line);
            }
            const auto& times=display.gpuQueries;
            std::snprintf(line,sizeof line,"GPU query totals %u. Submitted %u, delivered %u, pending frequency / stamp polls %u/%u, disjoint / old / invalid / failed %u/%u/%u/%u.",
                windowStats.serial,times.submitted,times.delivered,times.waitingClock,times.waitingStamp,
                times.disjoint,times.old,times.invalid,times.failed);
            api->Log(LOGL_INFO,title,line);
            std::snprintf(line,sizeof line,"Player cadence %u. Continuous intervals / changes %u/%u. Holds reaching 100 / 200 ms %u/%u. Longest %.2f ms. Early builds %u, peak launch %.2f ms. In longest hold, repeated pairs %u, peak pair gap %.2f ms.",
                windowStats.serial,windowStats.poseIntervals,windowStats.poseChanges,windowStats.held100,
                windowStats.held200,windowStats.maxHold,windowStats.launched,windowStats.maxLaunch,
                windowStats.repeatsInHold,windowStats.gapInHold);
            api->Log(LOGL_INFO,title,line);
            if(posts.intervals) {
                std::snprintf(line,sizeof line,"Game posts %u. Intervals %u in %.2f ms. Longest %.2f ms. Gaps reaching 100 / 200 ms %u/%u.",
                    windowStats.serial,posts.intervals,posts.elapsed,posts.longest,posts.gaps100,posts.gaps200);
                api->Log(LOGL_INFO,title,line);
            }
            const auto& e=windowStats.evidence;
            const auto& f=e.fit;
            std::snprintf(line,sizeof line,"Scene evidence %u. Rigid %u, matrices %u, global votes %u, local votes %u, agreed scenes %u, corrected %u, peak %.4f m %.4f deg. Scenery observations %u, confirmed %u, retired %u, missing outside view %u, retained %u, before angle threshold %u. Wide views stable %u, absent %u, replayed %u. Texture transfers %u, sharper %u, staged %u, pressure frames %u.",
                windowStats.serial,f.examined,f.matrices,f.absolute,f.relative,e.supported,f.corrected,f.displacement,f.degrees,
                e.candidates,e.confirmed,e.retired,e.missing,e.held,e.early,e.stationary,e.absent,e.replayed,e.blockViews,e.sharper,e.fallback,e.pressured);
            api->Log(LOGL_INFO,title,line);
            if(const auto& i=e.inputs;i.ordinary || i.vertexReads || i.layouts || i.unbound || i.varying || i.placed || i.split) {
                std::snprintf(line,sizeof line,"Geometry inputs %u. Missing layouts %u. Ordinary placement / missing stream / varying stream / placed %u/%u/%u/%u. Position textures requested / staged / ready / over budget %u/%u/%u/%u, %u KiB. Placement / position draws L %u/%u R %u/%u. Split vertex draws staged %u L %u R %u.",
                    windowStats.serial,i.layouts,i.ordinary,i.unbound,i.varying,i.placed,i.vertexReads,i.vertexStaged,
                    i.vertexReady,i.positionBudget,i.kiB,i.eye[0].placed,i.eye[0].mapped,i.eye[1].placed,i.eye[1].mapped,
                    i.split,i.eye[0].split,i.eye[1].split);
                api->Log(LOGL_INFO,title,line);
            }
            if(e.inputs.eye[0].history || e.inputs.eye[1].history) {
                const auto& l=e.inputs.eye[0];
                const auto& r=e.inputs.eye[1];
                std::snprintf(line,sizeof line,"Retained scenery %u. Candidate / bounded / skipped draws L %u/%u/%u R %u/%u/%u. Skipped / candidate indices L %llu/%llu R %llu/%llu.",
                    windowStats.serial,l.history,l.bounded,l.outside,r.history,r.bounded,r.outside,
                    l.outsideIndices,l.historyIndices,r.outsideIndices,r.historyIndices);
                api->Log(LOGL_INFO,title,line);
            }
            if(e.inputs.vertexReads) {
                const auto& v=e.inputs.position;
                std::snprintf(line,sizeof line,"Position inputs %u. Accepted / generated / probe %u/%u/%u. Missing / sampler / view / resource / format / allocation %u/%u/%u/%u/%u/%u. Shared %u fields, %u KiB.",
                    windowStats.serial,v.accepted,v.generated,v.probed,v.missing,v.sampler,v.view,v.resource,v.format,v.allocation,
                    v.shared,v.sharedKiB);
                api->Log(LOGL_INFO,title,line);
            }
            if(const auto& i=e.inputs;i.vertexWait || i.pixelWait || i.depthWait || i.pageWait || i.textureWait || e.poses.recovered) {
                std::snprintf(line,sizeof line,"GPU readback %u. Deferred vertex / pixel / depth / mesh / texture %u/%u/%u/%u/%u. Recovered poses shown %u.",
                    windowStats.serial,i.vertexWait,i.pixelWait,i.depthWait,i.pageWait,i.textureWait,e.poses.recovered);
                api->Log(LOGL_INFO,title,line);
            }
            if(display.projected && display.worldSize.eye[0].valid()) {
                std::snprintf(line,sizeof line,"Stereo targets %u. World %u x %u, display %u x %u, adaptive %u. Lighting coverage %.1f%%.",
                    windowStats.serial,display.worldSize.eye[0].width,display.worldSize.eye[0].height,
                    display.width,display.height,unsigned(settings.adaptiveWorld),100.f*display.lensCoverage);
                api->Log(LOGL_INFO,title,line);
            }
            if(e.poses.earlyFence || e.poses.rescued || e.poses.opaque || e.poses.bridged || e.poses.lastChance) {
                std::snprintf(line,sizeof line,"Pose delivery %u. Early copies %u, preserved player updates %u, opaque camera matches %u, joined updates on older meshes %u, single late polls %u.",
                    windowStats.serial,e.poses.earlyFence,e.poses.rescued,e.poses.opaque,e.poses.bridged,e.poses.lastChance);
                api->Log(LOGL_INFO,title,line);
            }
            if(e.poses.compact || e.poses.ownSpan || e.poses.afterRead) {
                std::snprintf(line,sizeof line,"Player recovery %u. Compact %u, same scene beyond 240 ms %u, first poll after readback %u.",
                    windowStats.serial,e.poses.compact,e.poses.ownSpan,e.poses.afterRead);
                api->Log(LOGL_INFO,title,line);
            }
            if(e.actor.pairs) {
                std::snprintf(line,sizeof line,"Player transfers %u. Boundary %u, early %u, live beyond ordinary table %u.",
                    windowStats.serial,e.poses.boundaryPose,e.poses.earlyPose,e.poses.livePose);
                api->Log(LOGL_INFO,title,line);
            }
            if(const auto& p=e.actor;p.pairs) {
                std::snprintf(line,sizeof line,"Actor %u. Pairs %u. Near draws / fresh %u/%u. Joined pairs %u. Parts / streamed / animated / retained %u/%u/%u/%u. Changes / backward / mixed / eye mismatch %u/%u/%u/%u. Oldest %u ms. Repair tags / updates L %u/%u R %u/%u.",
                    windowStats.serial,p.pairs,p.nearby,p.fresh,p.joined,p.parts,p.streamed,p.animated,p.retained,
                    p.changed,p.reversed,p.mixed,p.unequal,p.oldest,p.repair[0].tagged,p.repair[0].moved,
                    p.repair[1].tagged,p.repair[1].moved);
                api->Log(LOGL_INFO,title,line);
            }
            if(f.travel.moving || e.poses.moving || e.poses.freshOnOlderScene || e.poses.continued ||
               f.travel.previous || e.poses.previous || e.poses.withheld) {
                const auto& scenes=f.travel;
                const auto& poses=e.poses;
                std::snprintf(line,sizeof line,"Travel %u. Moving / measured / aligned / step corrections / declined. Scenes %u/%u/%u/%u/%u, poses %u/%u/%u/%u/%u. Fresh poses on older scenes %u. Partial updates kept %u bindings. Fractional steps / previous camera. Scenes %u/%u, poses %u/%u. Withheld %u.",
                    windowStats.serial,scenes.moving,scenes.measured,scenes.aligned,scenes.translated,scenes.rejected,
                    poses.moving,poses.measured,poses.aligned,poses.translated,poses.rejected,poses.freshOnOlderScene,poses.continued,
                    scenes.segment,scenes.previous,poses.segment,poses.previous,poses.withheld);
                api->Log(LOGL_INFO,title,line);
            }
        }
        if(api->Log && projected && (display.width!=reportedWidth || display.height!=reportedHeight)) {
            char msg[208];
            const auto rec=display.eyeLimits.recommended[0];
            const double scale=rec.width ? 100.*display.width/rec.width : 100.*settings.renderScale;
            snprintf(msg,sizeof msg,"OpenXR stereo active at %u x %u per eye. Scale %.0f%%, texture detail %u. Recommended %u x %u.%s",
                     display.width,display.height,scale,settings.detail,rec.width,rec.height,
                     display.resizeFailed ? " Resize failed." : (display.submitted.limited ? " Size capped." : ""));
            api->Log(LOGL_INFO,title,msg);
            // Lens calibration travels with a projected pair. The image
            // rectangle and refresh rate alone do not specify the FOV.
            const auto& l=display.headsetFov[0];
            const auto& r=display.headsetFov[1];
            char angles[256];
            std::snprintf(angles,sizeof angles,
                "OpenXR angles L %.7f %.7f %.7f %.7f R %.7f %.7f %.7f %.7f (left right up down, radians). Game %.3f x %.3f deg.",
                l.left,l.right,l.up,l.down,r.left,r.right,r.up,r.down,display.horizontalFov,display.verticalFov);
            api->Log(LOGL_INFO,title,angles);
            reportedWidth=display.width;
            reportedHeight=display.height;
        }
        if(!xr.active()) {
            reportedWidth=reportedHeight=0;
            if(!start) labControl.pendingStart=false;
        }
        if(labControl.mountChanged && projected && labControl.walking() && api->Log) {
            char msg[155];
            snprintf(msg,sizeof msg,"Mount changed to %u. Automatic learning %s, foreground recovery %s, texture detail %u.",
                unsigned(labControl.worldId.mount),labControl.autoLearn?"on":"off",
                lab::recoverSurfaces && lab::shading==lab::solidSurfaces?"on":"off",settings.detail);
            api->Log(LOGL_INFO,title,msg);
        }
        // The XR reader can have a valid depth source before it has a
        // native pair. Drive capture from readiness and input from display.
        axis::actions.frame(GetTickCount64());
        labControl.tick(api,inWorld || (xr.capturing() && labControl.walking()),inWorld && display.worldReady);
        xr.selectGeometry(labControl.wantsGeometry());
        auto& head=labControl.headInput;
        // Ending a capture must release the drag. On an automatic restart
        // restore the mode, never the old drag or its queued motion.
        if(!head.autoAim() && labControl.walking() && !labControl.closed) applyTurning();
        head.levelMouse(settings.horizontal);
        head.splitSteering(settings.arrowTurn,settings.turnSensitivity);
        axis::hand.pace.speed=settings.cursorSpeed*.01f;
        head.heading(xr.bridge.deskHeading());
        // A real camera drag over the world resumes play even if Settings
        // was left open. Do not close a panel while a widget owns the mouse.
        if(visible && projected && labControl.walking() && inWorld && !labControl.mapPaused &&
           !ImGui::GetIO().WantCaptureMouse && !ImGui::GetIO().WantTextInput &&
           !axis::orbitWindow.load() && axis::active(axis::gameWindow) && axis::hidden() &&
           axis::held(VK_RBUTTON) && !axis::held(VK_LBUTTON)) visible=false;
        labControl.steer(api,projected,settings.lockHeading && settings.desk,visible);
        if(api->Log && (head.on() || reportedHead) && (reportedHead!=head.on() || reportedHeadState!=head.message())) {
            reportedHeadState=head.message();
            reportedHead=head.on();
            api->Log(LOGL_INFO,title,reportedHeadState);
        }
        HWND axisWindow=nullptr;
        // Arm on the selected walking session. A single late XR pair or
        // temporarily missing avatar must not release the game pitch lock.
        if((settings.horizontal || head.handsFree()) && inWorld && labControl.walking() && lab::followAvatar &&
           !labControl.mapPaused && !ImGui::GetIO().WantTextInput &&
           api->SwapChain && GetTickCount64()-labControl.lastWorld<400) {
            DXGI_SWAP_CHAIN_DESC desc{};
            if(SUCCEEDED(static_cast<IDXGISwapChain*>(api->SwapChain)->GetDesc(&desc))) axisWindow=desc.OutputWindow;
        }
        const bool arming=axisWindow && !axis::gameWindow.load();
        axis::worldPointer=axisWindow && projected && labControl.currentPair() &&
            head.autoAim() && settings.worldCursor && !visible &&
            !ImGui::GetIO().WantCaptureMouse;
        axis::level=settings.horizontal;
        axis::enableFor(axisWindow);
        const bool canAim=axis::worldPointer && labControl.worldId.gameInput;
        if(axis::actions.gameplay.exchange(canAim) && !canAim)axis::actions.clear();
        axis::pickFrame(axisWindow,GetTickCount64());
        const bool zoomInput=projected && !ImGui::GetIO().WantCaptureMouse &&
            !ImGui::GetIO().WantTextInput && axis::active(axisWindow);
        const auto wheel=axis::wheelAt.exchange(0);
        const auto orbit=labControl.currentOrbit;
        const bool zoomReady=labControl.updateZoom(!settings.cameraOrigin,zoomInput,wheel);
        if(!labControl.walking() || settings.cameraOrigin) zoomReport={};
        else if(api->Log) {
            const auto now=GetTickCount64();
            auto& z=zoomReport;
            if(wheel) ++(zoomReady?z.accepted:z.blocked);
            if(wheel || (zoomReady && !z.active)) z.next=now+450;
            z.active=zoomReady;
            if((!z.last || now-z.last>=10000 || (z.next && now>=z.next && now-z.last>=1000)) &&
               (zoomReady || z.accepted || z.blocked)) {
                const auto target=lab::wheelOrbit.load();
                char msg[206];
                snprintf(msg,sizeof msg,"Fixed Mode. Game %.3f m, wheel target %.3f m, actual %.3f m back, %.3f m up. World scroll frames %u, blocked %u, ready %u. Negative range unavailable.",
                         orbit.valid?orbit.reach:-1.f,target.valid?target.reach:-1.f,
                         lab::fittedBack.load(),lab::fittedHeight.load(),z.accepted,z.blocked,unsigned(zoomReady));
                api->Log(LOGL_INFO,title,msg);
                z.last=now;
                z.accepted=z.blocked=0;
                if(now>=z.next) z.next=0;
            }
        }
#ifdef GW2VR_FRAME_AUDIT
        // Only the bounded simulated headset records this timeline.
        // No raw pointer coordinates, keystrokes or application names.
        if(labControl.walking() && audit::motionCheck.ms.load()) {
            FILE* trace=nullptr;
            if(!fopen_s(&trace,GW2VR_AUDIT_DIR "zoom.tsv","a") && trace) {
                std::fprintf(trace,"%llu %u %u %u %u %u %u %u %.5f %.5f %.5f %.5f %.5f %.5f\n",
                    GetTickCount64(),audit::motionCheck.ms.load(),unsigned(zoomInput),unsigned(labControl.currentPair()),
                    unsigned(labControl.worldId.gameInput),unsigned(axis::active(axisWindow)),unsigned(wheel!=0),
                    unsigned(orbit.valid),orbit.reach,orbit.rise,orbit.side,lab::wheelOrbit.load().reach,
                    lab::fittedBack.load(),lab::fittedHeight.load());
                std::fclose(trace);
            }
        }
#endif
        if(arming && api->Log) {
            char msg[130];
            snprintf(msg,sizeof msg,"Horizontal mouse drags armed. Raw input %u, cursor messages %u, pointer retention %u.",
                     unsigned(axis::target!=nullptr),unsigned(axis::messages!=nullptr),unsigned(axis::positionTarget!=nullptr));
            api->Log(LOGL_INFO,title,msg);
        }
        reportFirstCombat();
        const unsigned learned=drawsurvey::batch.autoLearnedShapes();
        if(api->Log && projected && labControl.walking() && lab::shown &&
           GetTickCount64()-lastCoverage>10000) {
            const auto s=lab::surfaceReport.load();
            if(s.id && s.id==lab::shown.load()) {
                lastCoverage=GetTickCount64();
                char msg[560];
                if(wantsHud()) {
                    const auto c=hud.counts();
                    snprintf(msg,sizeof msg,"True VR interface. HUD %u, UI %u, submitted %u, masks %u, ready %u, rejected %u, frames with labels %u, maximum simultaneous labels %u. Native range quads %u, placed %u. Compass frames %u, dark source %u. Modals %u, max decode age %u ms. Newer packets queued %u, advanced %u, fallback %u, busy writer %u.",
                        c.hud,c.ui,c.submitted,c.masks,c.ready,c.rejected,c.withLabels,c.mostLabels,c.quads,c.nativeLabels,c.compasses,c.darkCompasses,
                        c.modals,c.maxDecode,xr.bridge.hudQueued.load(),xr.bridge.hudAdvanced.load(),xr.bridge.hudFallback.load(),xr.bridge.busyWriter.load());
                    api->Log(LOGL_INFO,title,msg);
                    snprintf(msg,sizeof msg,"Nameplates. Early passes %u, isolated %u, stabilized %u, grouped %u, tall %u, thin %u, later rows below %u, covered %u, largest width %u and height %u. Individual text runs %u/%u.",
                        c.namePasses,c.isolated,c.tracked,c.groups,c.tall,c.strips,c.neighbours,c.underlays,c.maxWidth,c.maxHeight,c.lettering,c.textRuns);
                    api->Log(LOGL_INFO,title,msg);
                    snprintf(msg,sizeof msg,"Label detail. Health fills %u, attached to text %u. Combat glyphs %u, grouped into %u hits with %u glyphs placed. Resumed passes %u. Matched views %u, corrected %u, steadied by names %u. Text trails picture by %u%% of a frame.",
                        c.bars,c.attached,c.digits,c.numbers,c.placedDigits,c.resumed,c.matchedViews,c.correctedViews,c.registeredViews,c.textLagPercent);
                    api->Log(LOGL_INFO,title,msg);
                }
                const auto cone=lab::coneReading.load();
                snprintf(msg,sizeof msg,"Geometry %u. Eligible %u, unfamiliar %u, staged %u, inputs %u, calibrated %u, replay %u, prepare failures %u. Paired %u, full scan %u, recovered eye area per thousand L %d R %d (-1 unavailable). Effects tested %u, staged %u, submitted %u. Head steering %u, overlap %.2f/%.2f.",
                    s.id,s.eligible,s.unknown,s.staged,s.inputs,s.fitted,s.prepared,s.failed,
                    unsigned(s.paired),unsigned(s.dense),s.left,s.right,s.effectsTested,s.effectsStaged,s.effectsRendered,
                    unsigned(head.tracking()),cone.close,cone.distant);
                api->Log(LOGL_INFO,title,msg);
                snprintf(msg,sizeof msg,"Surface effects %u. Examined %u, copied %u, additive %u, overwrite %u, imported %u, dispatched L %u R %u, sampled pixels L %d R %d. Mode %u, neutral light bindings %u, capture path %u, single-threaded %u, result %08lX. Read-only %u, blended %u, eligible %u, exported %u, read %u.",
                    s.id,s.fxSeen,s.fxDraws,s.fxAdd,s.fxSolid,unsigned(s.fxLoaded),unsigned(s.fxLeft),unsigned(s.fxRight),s.fxPixels[0],s.fxPixels[1],
                    s.eyeMode,s.neutralBinds,s.fxStart,unsigned(s.fxSingle),static_cast<unsigned long>(s.fxResult),
                    s.fxReadOnly,s.fxBlendable,s.fxEligible,unsigned(s.fxSent),unsigned(s.fxRead));
                api->Log(LOGL_INFO,title,msg);
                snprintf(msg,sizeof msg,"Sky %u. Cube %u, source rays %u, confirmed sky %u, local contrast %u, previous sky directions %u.",
                    s.id,unsigned(s.dome),s.sky.sampled,s.sky.clear,s.sky.varied,s.sky.remembered);
                api->Log(LOGL_INFO,title,msg);
                if(head.on()) {
                    head.report(msg,sizeof msg);
                    api->Log(LOGL_INFO,title,msg);
                    snprintf(msg,sizeof msg,"Camera queue. Began %u, motion %u, hidden %u, released %u, relative moves %u, right presses %u, handoffs %u, stale motion discarded %u, alternate starts %u, shared pointer moves %u, motion retries %u.",
                        axis::orbitStarts.load(),axis::orbitSteps.load(),axis::orbitHidden.load(),axis::orbitEnds.load(),
                        axis::relativeMoves.load(),axis::rightPresses.load(),axis::handoffs.load(),axis::staleMoves.load(),axis::alternateStarts.load(),axis::sharedMoves.load(),axis::orbitRepeats.load());
                    api->Log(LOGL_INFO,title,msg);
                    snprintf(msg,sizeof msg,"3D pointer. Left presses %u, waiting for hover %u, interrupted waits %u, stale cursor restores prevented %u.",
                        axis::worldClicks.load(),axis::deferredClicks.load(),axis::interruptedClicks.load(),axis::keptPoints.load());
                    api->Log(LOGL_INFO,title,msg);
                    snprintf(msg,sizeof msg,"Pointer hand. Guarded presses %u, right taps %u, camera restores blocked %u, queued position corrections %u, physical motion recoveries %u.",
                        axis::hand.presses.load(),axis::hand.rightTaps.load(),axis::hand.restores.load(),axis::hand.corrections.load(),axis::hand.recoveries.load());
                    api->Log(LOGL_INFO,title,msg);
                    const auto& a=axis::actions;
                    if(a.starts || a.unavailable) {
                        snprintf(msg,sizeof msg,"Pointer actions. Starts %u, camera releases %u, hover updates %u, panel %u, unavailable %u, hand guards %u, delivered edges %u, hover mismatch %u, query hook %u, game polls %u, adjusted %u, submitted ring %u.",
                            a.starts.load(),a.releases.load(),a.refreshes.load(),a.panels.load(),a.unavailable.load(),
                            a.handGuards.load(),a.arrived.load(),a.mismatch.load(),unsigned(axis::readTarget!=nullptr),
                            a.polls.load(),a.corrected.load(),a.presented.load());
                        api->Log(LOGL_INFO,title,msg);
                    }
                    if(a.unavailable) {
                        snprintf(msg,sizeof msg,"Pointer gaps. Invalid field %u (empty %u), missing hand %u, projection %u, queue %u.",
                            a.noField.load(),a.emptyField.load(),a.noHand.load(),a.noProjection.load(),a.noQueue.load());
                        api->Log(LOGL_INFO,title,msg);
                    }
                    const auto press=lab::pointerPresses.load();
                    if(pick.depth.prefetched) {
                        snprintf(msg,sizeof msg,"3D pointer depth. Started early %u, available this frame %u, reused for next frame %u. Matched %u, corrected %u, fallback %u.",
                                 pick.depth.prefetched,pick.depth.early,pick.depth.retargeted,
                                 pick.depth.matched,pick.depth.corrected,pick.depth.fallback);
                        api->Log(LOGL_INFO,title,msg);
                    }
                    if(press.turnPairs || press.turnEdges || press.freeShifts) {
                        snprintf(msg,sizeof msg,"Pointer steering. Observed edges %u, stationary pairs %u, over 3 px %u, at release %u, peak %.2f px, free shifts %u, free peak %.2f px.",
                            press.turnEdges,press.turnPairs,press.turnShifts,press.turnReleaseShifts,press.turnPeak,press.freeShifts,press.freePeak);
                        api->Log(LOGL_INFO,title,msg);
                    }
                    if(press.still || press.moved || press.changedSurface) {
                        snprintf(msg,sizeof msg,"3D pointer pairs across press. Stationary %u, over 2 degrees %u, peak %.3f degrees, moved %u, over quarter window %u.",
                                 press.still,press.overTwo,press.peak,press.moved,press.largeMove);
                        api->Log(LOGL_INFO,title,msg);
                        snprintf(msg,sizeof msg,"Pointer checks. HUD presses %u, surface changes %u, after press over 2 degrees %u, quarter window %u, resumed %u.",
                                 press.panels,press.changedSurface,press.afterJump,press.afterMove,press.resumed);
                        api->Log(LOGL_INFO,title,msg);
                        snprintf(msg,sizeof msg,"Pointer through release. Grid shifts without mouse travel %u, large first movement %u, after 150 ms %u.",
                                 press.withoutMotion,press.firstMotionJump,press.delayed);
                        api->Log(LOGL_INFO,title,msg);
                    }
                }
            }
        }
        if(learned!=learnedReport && api->Log) {
            learnedReport=learned;
            if(learned) {
                char msg[135];
                snprintf(msg,sizeof msg,"Automatically validated %u new shader layouts. Mounted %u.",learned,
                         unsigned(labControl.worldId.mount!=0));
                api->Log(LOGL_INFO,title,msg);
            }
        }
        if(labControl.closed || labControl.parked || labControl.mapPaused || !projected) reportedWalking=false;
        if(!labControl.closed) reportedFallback=false;
        if(labControl.closed && labControl.reason && !labControl.pendingStart && !reportedFallback && api->Log) {
            reportedFallback=true;
            char msg[300];
            const bool stopped=!xr.capturing();
            snprintf(msg,sizeof msg,"%s %s Shaders %lu, markers %u, eligible %u, errors %u, captures %u, failed %u.",
                stopped?"VR capture stopped.":"Depth fallback.",labControl.reason ? labControl.reason : "Capture ended.",drawsurvey::inspected.load(),
                drawsurvey::markers,drawsurvey::eligible,drawsurvey::captureErrors.load(),labControl.captures,lab::failed.load());
            api->Log(stopped?LOGL_INFO:LOGL_WARNING,title,msg);
        }
        if(!reportedWalking && projected && labControl.walking() && labControl.currentPair() && lab::avatarActive) {
            reportedWalking=true;
            if(closeOnReady) {visible=false;closeOnReady=false;}
            if(api->Log) {
                char msg[180];
                snprintf(msg,sizeof msg,"Third-person view ready. Both eyes rendered with a character anchor. New eligible draws %u, textured draws %u.",
                    drawsurvey::eligible-labControl.startEligible,lab::draws.load());
                api->Log(LOGL_INFO,title,msg);
            }
        }
#endif
        if (survey.armed()) survey.finish(static_cast<IDXGISwapChain*>(api->SwapChain));
        if (watch.active()) watch.post(GetTickCount64());
        if (saveAfter && GetTickCount64() >= saveAfter) save();
        if (cleanup && !xr.active()) {
            xr.join();
            xr.bridge.reset();
            cleanup = false;
            reportGraphicsFailure();
            device.Reset();
            auto status = xr.status();
            if (status.error && api->Log) api->Log(LOGL_WARNING, title, status.message.c_str());
        }
        if (!start && !xr.capturing()) {
#ifdef GW2VR_LAB
            presentBudget.clear();
            hud.reset();
            menuCapture.stop(xr.menus);
#endif
            xr.bridge.discardWorld();
            return;
        }
        auto swap = static_cast<IDXGISwapChain*>(api->SwapChain); // borrowed from Nexus
        if (!swap) { fail("Waiting for the game window. Try again once loaded."); return; }
        ComPtr<ID3D11Texture2D> back;
        check(swap->GetBuffer(0, IID_PPV_ARGS(&back)), "Get current game frame");
        ComPtr<ID3D11Device> current;
        back->GetDevice(&current);
        if (current != device) {
            auto id = adapterId(current.Get());
            if (!start && !sameAdapter(adapter, id)) { fail("Game GPU changed. Restart VR."); return; }
            reportGraphicsFailure();
            adapter = id;
            device = current;
            loggedLoss=false;
        }
        if (start) {
            start = false;
#ifdef GW2VR_EYE_AUDIT
            tested=recorderStarted=true;
            fake::reset(adapter);
#endif
            xr.start(adapter, settings);
            cleanup = true;
            return;
        }
        auto* info=api->DataLink_Get ?
            static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)) : nullptr;
#ifdef GW2VR_LAB
        const bool hideWorld=labControl.withholdWorld(!info || info->IsGameplay);
#ifdef GW2VR_FRAME_AUDIT
        static const bool reduceQueue=GetFileAttributesA(GW2VR_AUDIT_DIR "queue-one")!=INVALID_FILE_ATTRIBUTES;
        const auto was=presentBudget.limit();
        static bool inspectedQueue=false;
        presentBudget.update(device.Get(),swap,reduceQueue && labControl.walking() && !hideWorld);
        if((was!=presentBudget.limit() || (!inspectedQueue && reduceQueue && labControl.walking() && !hideWorld)) && api->Log) {
            inspectedQueue=true;
            DXGI_SWAP_CHAIN_DESC s{};
            swap->GetDesc(&s);
            char line[128];
            ComPtr<IDXGIDevice1> sample;
            UINT measured=99;
            if(SUCCEEDED(device.As(&sample))) sample->GetMaximumFrameLatency(&measured);
            std::snprintf(line,sizeof line,"VR queue test. Previous %u, applied %u, flags %u, read %u.",
                          presentBudget.initial(),presentBudget.limit(),s.Flags,measured);
            api->Log(LOGL_INFO,title,line);
        }
#elif !defined(GW2VR_EYE_AUDIT)
        presentBudget.update(current.Get(),swap,labControl.walking() && !hideWorld &&
                             settings.immersive && !settings.demo);
#endif
#else
        const bool hideWorld=info && !info->IsGameplay;
#endif
        if (!settings.wantsDepth() || hideWorld) xr.bridge.discardWorld();
        float x = -1, y = -1;
        bool pointer=settings.cursor, registered=false;
        PointerContact contact{};
        ViewMotion motion{};
        GamePanel panel=GamePanel::Ordinary;
#ifdef GW2VR_LAB
        const bool worldPointer=labControl.walking() && labControl.currentPair() && projected;
        if(worldPointer) pointer=settings.worldCursor && !visible &&
            !ImGui::GetIO().WantCaptureMouse &&
            !ImGui::GetIO().WantTextInput;
#endif
#ifdef GW2VR_FRAME_AUDIT
        if(worldPointer && aimAvatar.valid && axisWindow && axis::active(axisWindow)) {
            RECT client{};
            const auto rig=currentRig(GetTickCount64());
            const auto view=rig.view(aimAvatar.position);
            if(GetClientRect(axisWindow,&client))
                pointerAudit.sample(audit::motionCheck.ms.load(),current.Get(),xr.bridge.pickSource(),
                                    aimAvatar.position,axis::worldPointer && !axis::turning(),
                                    client.right,client.bottom,rig.time?rig.arm:nullptr,view.orbit,&view);
        }
#endif
        if (pointer) {
            CURSORINFO cursor{sizeof(CURSORINFO)};
            DXGI_SWAP_CHAIN_DESC desc{};
            POINT pt{};
#ifdef GW2VR_LAB
            const auto travel=axis::hand.travel.load();
#endif
            bool hasPoint = GetCursorInfo(&cursor) && SUCCEEDED(swap->GetDesc(&desc)) &&
                            desc.OutputWindow == GetForegroundWindow();
            if (hasPoint) {
                pt=cursor.ptScreenPos;
                hasPoint=(cursor.flags & CURSOR_SHOWING)!=0;
#ifdef GW2VR_LAB
                if (worldPointer) hasPoint=axis::pointing(desc.OutputWindow,cursor,pt);
#endif
            }
            if (hasPoint) {
                RECT rc{};
                if (ScreenToClient(desc.OutputWindow, &pt) && GetClientRect(desc.OutputWindow, &rc) &&
                    PtInRect(&rc, pt) && rc.right && rc.bottom) {
#ifdef GW2VR_LAB
                    if(worldPointer) registered=aimPixel(current.Get(),pt,rc,desc.OutputWindow,travel);
                    if(registered) {
                        contact=pick.contact;
                        const auto map=pick.aim.mapping();
                        motion.grid=map.projection.grid(contact,map.field.sourceX,map.field.sourceY,
                                                       rc.right,rc.bottom);
                        // Examine the rendered pair across keyboard targeting as
                        // well as left clicks. Never store an actual key or label.
                        motion.grid.presses=axis::worldClicks.load()+axis::actions.starts.load();
                        motion.grid.travel=travel;
                        motion.grid.steering=axis::steeringStamp();
                        motion.grid.epoch=pick.aim.epoch();
                        motion.grid.inverseMetres=map.projection.inverseMetres;
                        motion.grid.orbit=settings.cameraOrigin==2;
                        if(settings.gameHud)
                            motion.grid.route=axis::pointerRoute(axis::pointerField.load(),
                                motion.grid.x,motion.grid.y,rc.right,rc.bottom,GetTickCount64(),
                                axis::clickAnchor.load());
                    }
                    // A free pick belongs to one camera, one compensated
                    // pixel and its depth. During a handoff an uncorrected
                    // OS pixel can be on the opposite side of the scene.
                    const bool waiting=worldPointer && !registered;
                    if(!waiting)
#endif
                    {
                        x = (float(pt.x)+.5f) / float(rc.right);
                        y = (float(pt.y)+.5f) / float(rc.bottom);
                    }
                }
            }
        }
        DeskDrag drag=DeskDrag::Disabled;
#ifdef GW2VR_LAB
        // Let a brief capture keep its desk ray even if there was enough
        // hand motion to start a drag. Disable the pick while steering.
        // PointerAim checks time, pose, avatar and arm again on return.
        if(!registered) {
            const bool briefGap=lastAimWindow && lastAimWindow==GetForegroundWindow() &&
                labControl.walking() && !labControl.mapPaused && settings.worldCursor &&
                !visible && !ImGui::GetIO().WantCaptureMouse && !ImGui::GetIO().WantTextInput &&
                axis::active(lastAimWindow) && (axis::worldPointer || !lab::shown);
            if(briefGap) {
                // Let a queued tap finish on its original pixel. Never
                // extend or renew an invisible pointer's input deadline.
                const auto now=GetTickCount64();
                if(!axis::worldPointer || axis::turning())axis::clearField(axis::hand.relative());
                else if(now>axis::fieldThrough)axis::clearField(true);
                const auto rig=currentRig(now);
                pick.hidden(current.Get(),xr.bridge.pickSource(),now,aimAvatar.valid?aimAvatar.position:nullptr,
                            rig.time?rig.arm:nullptr,settings.cameraOrigin==2,rig.view(aimAvatar.position));
            } else releasePointer();
        }
        if(head.needsPatch()) {
            POINT offset{};
            const bool clear=xr.bridge.clearOrbitStart(back.Get(),&offset,&head.orbitSites());
#ifdef GW2VR_EYE_AUDIT
            static ULONGLONG nextProbe{};
            if(api->Log && GetTickCount64()>=nextProbe) {
                D3D11_TEXTURE2D_DESC d{};
                back->GetDesc(&d);
                DXGI_SWAP_CHAIN_DESC swapInfo{};
                RECT client{};
                if(SUCCEEDED(swap->GetDesc(&swapInfo))) GetClientRect(swapInfo.OutputWindow,&client);
                char msg[144];
                snprintf(msg,sizeof msg,"Orbit check. Back %u x %u, client %ld x %ld, clear %u, cursor %u.",
                         d.Width,d.Height,client.right,client.bottom,unsigned(clear),unsigned(x>=0));
                api->Log(LOGL_INFO,title,msg);
                nextProbe=GetTickCount64()+3000;
            }
#endif
            axis::startOffset.store(offset);
            if(head.patch(clear)) labControl.steer(api,projected,settings.lockHeading && settings.desk,visible);
        }
        drag=steering();
        panel=labControl.gamePanel(!info || info->IsGameplay);
        // No callback arrives while the map covers the whole window.
        motion.panelOpen=std::exchange(mapOpen,1.f);
        // A missing gameplay heartbeat can be shorter than one capture.
        // Control validates map identity before allowing a paused run to
        // resume. Keep desk yaw until a real stop or an explicit recenter.
        if(hideWorld) {
            if(labControl.walking()) xr.bridge.suspendDesk();
            else xr.bridge.recenterDesk();
        }
        if(labControl.pendingStart) xr.bridge.recenterDesk();
        const float before=xr.bridge.sourceHeading(),deskBefore=xr.bridge.deskHeading();
        motion.confirmed=head.takeDeskMotion();
        if(!hideWorld && labControl.walking()) {
            motion.nativePair=settings.immersive && !settings.demo && labControl.currentPair() && projected;
            if(motion.nativePair && wantsHud())
                motion.hud=hud.current(GetTickCount64(),xr.bridge.generation());
            motion.mousePan=head.mousePan();
            if(aimAvatar.valid) motion.feet=aimAvatar.position;
        }
        if(hideWorld || !settings.immersive || (!settings.gameHud && !settings.worldLabels)) hud.reset();
#endif
#ifdef GW2VR_FRAME_AUDIT
        const double sourceMs=CameraTrack::now();
        const auto sourceTick=GetTickCount64();
        const auto packet=xr.bridge.pickSource();
#endif
#ifdef GW2VR_LAB
        showMenus(current.Get(),back.Get(),swap,projected);
#endif
        xr.bridge.publish(back.Get(), x, y,drag,registered,contact,motion,panel);
#ifdef GW2VR_FRAME_AUDIT
        if(packet.depth && motion.nativePair)
            audit::MotionSources::source(sourceMs,sourceTick,xr.bridge.generation(),packet.camera,
                motion.feet,xr.bridge.deskHeading(),motion.turn,motion.mousePan);
#endif
#ifdef GW2VR_LAB
        if(!hideWorld) labControl.afterBridge();
#ifdef GW2VR_EYE_AUDIT
        if(axisWindow && axis::active(axisWindow)) {
            // Record only the relevant in-game controls, while the view
            // test owns the foreground world. Omit any character details.
            if(audit::motionCheck.ms && !ImGui::GetIO().WantTextInput && !visible) {
                FILE* trace=nullptr;
                if(!fopen_s(&trace,GW2VR_AUDIT_DIR "pan.tsv","a") && trace) {
                    const auto& rig=audit::motionCheck.pan;
                    std::fprintf(trace,"%llu %u %u %u %u %u %u %u %d %u %d %.6f %.6f %.6f %u\n",
                        GetTickCount64(),audit::motionCheck.ms.load(),unsigned(audit::motionCheck.observerOnly.load()),
                        unsigned(axis::held(VK_RBUTTON)),unsigned(axis::held('A')),unsigned(axis::held('D')),
                        unsigned(axis::grip.confirmed(axisWindow)),axis::grip.rawMoves.load(),axis::grip.pressed.load(),
                        axis::grip.turns.load(),rig.requested,rig.body,xr.bridge.sourceHeading(),xr.bridge.deskHeading(),unsigned(head.tracking()));
                    std::fclose(trace);
                }
            }
            static unsigned count=0;
            if(count<110000 && (count%5==0 || !registered || audit::motionCheck.ms)) {
                FILE* picks=nullptr;
                if(!fopen_s(&picks,GW2VR_AUDIT_DIR "aim.tsv","a") && picks) {
                    const auto field=axis::pointerField.load().original.field;
                    const auto hover=axis::lastHover.load();
                    std::fprintf(picks,"%llu %.6f %.6f %.6f %.6f %u %ld %ld %u %u %u %u %u %u %u %.8g %.8g %.8g %llu\n",
                        GetTickCount64(),x,y,field.x,field.y,axis::mappedMoves.load(),hover.x,hover.y,
                        axis::hoverPresses.load(),unsigned(registered),unsigned(axis::worldPointer.load()),
                        unsigned(axis::hidden()),unsigned(lab::shown.load()),unsigned(axis::turning()),unsigned(steering()),
                        contact.x,contact.y,contact.z,pick.depth.received);
                    std::fclose(picks);
                }
            }
            CURSORINFO ci{sizeof(ci)};
            if(++count<110000 && GetCursorInfo(&ci) && ScreenToClient(axisWindow,&ci.ptScreenPos)) {
                const auto p=ci.ptScreenPos,m=axis::lastMove.load(),bt=axis::lastPress.load();
                FILE* stream=nullptr;
                if(!fopen_s(&stream,GW2VR_AUDIT_DIR "axis.tsv","a") && stream) {
                    std::fprintf(stream,"%llu %ld %ld %u %.6f %.6f %u %u %u %u %u %u %u %u %u %u %u %u %u %ld %ld %ld %ld %.6f %.6f %u %u %u %u\n",
                        GetTickCount64(),p.x,p.y,ci.flags,x,y,unsigned(axis::orbitWindow.load()!=nullptr),
                        axis::orbitStarts.load(),axis::orbitEnds.load(),axis::rawOwn.load(),axis::rawReal.load(),
                        axis::tagged.load(),axis::centered.load(),axis::untagged.load(),axis::leftPresses.load(),
                        axis::rightPresses.load(),axis::ups.load(),axis::handoffs.load(),axis::relativeMoves.load(),
                        m.x,m.y,bt.x,bt.y,xr.bridge.sourceHeading(),xr.bridge.deskHeading(),unsigned(drag),
                        unsigned(axis::held(VK_LBUTTON)),unsigned(axis::held(VK_RBUTTON)),unsigned(head.tracking()));
                    std::fclose(stream);
                }
            }
        }
#endif
        if(drag!=DeskDrag::Disabled) watchTurn(info && info->IsMoving,before,deskBefore);
        else watchingTurn=false;
#endif
    }

    void show() {
        const auto state = xr.status();
        const bool busy = xr.active() || start;
        const bool bad = !error.empty() || state.error;
        const bool served = slot && good_render::served(*link.block);
        const ImVec4 mint{.40f, .88f, .78f, 1.f}, amber{1.f, .71f, .39f, 1.f};
        bool changed=false;
        const float half=(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*.5f;
#ifdef GW2VR_LAB
        const bool wanted=labControl.wantsGeometry();
        const bool active=busy && settings.immersive;
        const bool geometry=active && state.projected && labControl.currentPair();
        const auto modeButton=[&](const char* label,bool selected) {
            ImGui::PushStyleColor(ImGuiCol_Button,selected ? ImVec4(.025f,.39f,.33f,1.f) : ImVec4(.13f,.17f,.23f,1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(.07f,.44f,.39f,1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(.04f,.32f,.28f,1.f));
            const bool clicked=ImGui::Button(label,{half,ImGui::GetFrameHeight()*1.9f});
            ImGui::PopStyleColor(3);
            return clicked;
        };
        const bool depthClick=modeButton("Depth Mode",active && !wanted);
        ImGui::SameLine();
        const bool geometryClick=modeButton("True VR Mode",active && wanted);
        if(depthClick || geometryClick) {
            error.clear();
            settings.immersive=true;
            if(depthClick) {
                selectLiveDepth();
            } else if(!wanted) {
                closeOnReady=true;
                applyTurning();
                if(!busy || !labControl.captures) {
                    settings.surround=false;
                    xr.bridge.recenterDesk();
                }
                lab::followAvatar=true;
                labControl.selectGeometry();
                reportedWalking=reportedFallback=false;
            }
            if(!busy) start=true;
            configure();
        }
        ImGui::Spacing();
        if(bad && !busy) {
            ImGui::TextColored(amber,"VR stopped");
            ImGui::TextWrapped("%s",error.empty()?state.message.c_str():error.c_str());
        } else if(!busy) {
            ImGui::TextColored(mint,"Choose a mode to start VR");
            ImGui::TextWrapped("Depth Mode keeps the game and HUD on a screen at your desk. True VR Mode lets you look around the world in 3D.");
        } else if(!settings.immersive) {
            ImGui::TextColored(amber,"Menu screen");
            ImGui::TextWrapped("Press Ctrl+Alt+B to return or choose a mode above.");
        } else if(wanted && labControl.mapPaused && !labControl.feedGap) {
            ImGui::TextColored(mint,"True VR Mode  |  World map");
        } else if(!served) {
            ImGui::TextColored(amber,"Waiting for Good Render");
            ImGui::TextWrapped("Enable Good Render in Nexus and restart GW2.");
        } else if(wanted && !state.worldReady) {
            ImGui::TextColored(mint,"True VR Mode  |  Waiting for the world");
            ImGui::TextWrapped("Your view will resume automatically.");
        } else if(!state.worldReady) {
            ImGui::TextColored(amber,"Waiting for headset and game world");
            ImGui::TextWrapped("%s",state.message.c_str());
        } else if(geometry) {
            ImGui::TextColored(mint,"True VR Mode  |  %s",!lab::avatarActive ? "Game camera" :
                                   settings.cameraOrigin==2 ? "Orbit mode" : "Fixed Mode");
            if(labControl.startup.basic) ImGui::TextColored(amber,"Recovery mode  |  Extra effects and sky extension paused");
            ImGui::TextWrapped("Right-drag to turn. Press Ctrl+Alt+B for the full menu screen.");
            smoothness(state,mint,amber,changed);
        } else if(wanted) {
            if(labControl.sceneryDelay>lab::WorldArrival::settleMs) {
                ImGui::TextColored(mint,"True VR Mode  |  Waiting for scenery");
                ImGui::TextWrapped("If this persists in a populated area, check that GW2 VR and Good Render loaded with GW2.");
            } else {
                ImGui::TextColored(mint,"True VR Mode  |  Preparing both eyes");
                ImGui::TextWrapped(labControl.startup.basic ? "Retrying with extra effects and sky extension paused." :
                    "Keep still for a few seconds. Select Depth Mode to cancel.");
            }
        } else {
            ImGui::TextColored(mint,"Depth Mode active");
            if(labControl.closed && labControl.reason) {
                ImGui::TextWrapped("%s",labControl.reason);
                ImGui::TextColored(amber,"Choose True VR Mode to try again.");
            } else ImGui::TextWrapped("The screen stays at your desk. Face forward and press Ctrl+Alt+C to reposition it.");
        }
        if(busy) {
            ImGui::Spacing();
            if(ImGui::Button("Recenter",{half,0})) recenter();
            ImGui::SameLine();
            if(ImGui::Button("Stop VR",{-1,0})) {
                start=closeOnReady=labControl.pendingStart=false;
                xr.requestStop();
            }
        }
        // The top row selects the renderer. Only True VR Mode uses a
        // character camera. Allow choosing it before launch as well.
        const bool cameraChoices=!busy || (active && labControl.wantsGeometry());
        if(cameraChoices) {
            ImGui::Spacing();
            ImGui::TextColored(mint,"True VR Mode camera");
            const bool orbit=settings.cameraOrigin==2;
            if(ImGui::RadioButton("Fixed Mode",!orbit) && orbit) {
                settings.cameraOrigin=0;
                configure();
            }
            ImGui::SameLine(0.f,ImGui::GetFontSize()*1.5f);
            if(ImGui::RadioButton("Orbit mode",orbit) && !orbit) {
                settings.cameraOrigin=2;
                configure();
            }
            if(settings.cameraOrigin==2)
                ImGui::TextWrapped("Use GW2's camera position and zoom. Looking around moves you around your character.");
            else
                ImGui::TextWrapped("Stay behind your character as you look around. Scroll to zoom. Height adjusts automatically.");
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        if(!ImGui::CollapsingHeader("Settings")) return;
        changed|=resolution.draw(settings,state.eyeLimits,state.submitted,busy && state.projected,state.resizeFailed);
        changed|=ImGui::Checkbox("Adapt world resolution to GPU load",&settings.adaptiveWorld);
        if(ImGui::IsItemHovered())
            ImGui::SetTooltip("When rendering falls behind, lower the world resolution in both eyes.\nMenus, names and the pointer keep the selected resolution.");
        changed|=ImGui::Checkbox("Smooth character motion",&settings.smoothMotion);
        if(ImGui::IsItemHovered())
            ImGui::SetTooltip("The game animates more slowly than the headset draws. Fills the time in between\nand keeps your character with the view while he runs.");
        if(settings.adaptiveWorld && active && state.projected && state.worldSize.eye[0].valid()) {
            const auto& world=state.worldSize.eye[0];
            ImGui::TextDisabled("World   %u x %u     Interface   %u x %u",world.width,world.height,state.width,state.height);
        }
        if(active && state.projected && cameraChoices && !settings.cameraOrigin && lab::fittedBack.load()>0)
            ImGui::TextDisabled("Camera   %.1f m back, %.1f m up",lab::fittedBack.load(),lab::fittedHeight.load());
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextColored(mint,"True VR interface");
        changed|=ImGui::Checkbox("Show Nexus and add-on windows",&settings.menus);
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("Shows this menu, the Nexus bar and other add-on windows in the headset.\nThey share the size, curvature and angle of the game HUD.");
        {
            changed|=ImGui::Checkbox("Show my keyboard (experimental)",&settings.keyboard);
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Opens a window below the skill bar to the headset's own cameras.\nYour keyboard and hands appear where they really are. Recenter with Ctrl+Alt+C while facing your desk.");
            if(settings.keyboard && active && !state.passthrough)
                ImGui::TextWrapped("The headset software does not offer its camera view to games right now. On Steam Frame this needs SteamOS 0.5.8 and a matching SteamVR, both from the beta channel.");
            else if(settings.keyboard) {
                auto& k=settings.keyboardPlace;
                changed|=ImGui::SliderFloat("Keyboard distance",&k.forward,.1f,1.f,"%.2f m in front",ImGuiSliderFlags_AlwaysClamp);
                changed|=ImGui::SliderFloat("Keyboard height",&k.down,.15f,1.f,"%.2f m below eyes",ImGuiSliderFlags_AlwaysClamp);
                changed|=ImGui::SliderFloat("Keyboard sideways",&k.right,-.6f,.6f,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
                changed|=ImGui::SliderFloat("Keyboard window",&k.width,.25f,1.2f,"%.2f m wide",ImGuiSliderFlags_AlwaysClamp);
                if(ImGui::SmallButton("Reset keyboard window")) {k={};changed=true;}
            }
        }
        changed|=ImGui::Checkbox("Show game HUD",&settings.gameHud);
        if(settings.gameHud) {
            changed|=ImGui::SliderFloat("HUD size",&settings.hudSize,HudPlacement::minSize,HudPlacement::maxSize,"%.0f%%",ImGuiSliderFlags_AlwaysClamp);
            changed|=ImGui::SliderFloat("HUD curvature",&settings.hudCurve,0.f,100.f,"%.0f%%",ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("At 100%% the whole HUD curves toward your seat on both axes. Set to 0%% for a flat HUD.");
            changed|=ImGui::SliderFloat("Skill bar angle",&settings.skillDrop,HudPlacement::minDrop,HudPlacement::maxDrop,"%.1f deg down",ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Moves the whole HUD with the skill bar. Higher angles lower it. Recenter with Ctrl+Alt+C while facing your desk.");
            if(ImGui::SmallButton("Reset HUD position")) {
                settings.hudSize=Settings{}.hudSize;
                settings.skillDrop=HudPlacement::defaultDrop;
                settings.hudCurve=HudPlacement::defaultCurve;
                changed=true;
            }
        }
        changed|=ImGui::Checkbox("Names and combat text in 3D",&settings.worldLabels);
        if(settings.worldLabels) {
            changed|=ImGui::SliderFloat("Nameplate size",&settings.nameSize,75.f,200.f,"%.0f%%",ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Resize supported names and their attached details together. 100%% matches the desktop camera's angular scale.");
        }
        ImGui::Separator();
        changed|=ImGui::Checkbox("3D mouse pointer and gold beam",&settings.worldCursor);
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("Move the mouse to aim the ring at the end of the beam. A silver back edge means uncertain depth. Check the game highlight before clicking.");
        if(settings.worldCursor) {
            changed|=ImGui::SliderFloat("Pointer speed",&settings.cursorSpeed,50.f,300.f,"%.0f%%",ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("How far the headset pointer travels. Fast strokes reach further, slow aim stays precise.");
        }
        changed|=ImGui::Checkbox("Strafe with independent head look",&settings.arrowTurn);
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("Requires Left/Right arrows bound to Turn Left/Right and A/D bound to Strafe.\nHold right and move the mouse to turn. Look around freely with the headset.");
        if(settings.arrowTurn) {
            changed|=ImGui::SliderFloat("Right-drag sensitivity",&settings.turnSensitivity,25.f,200.f,"%.0f%%",ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Changes how far a horizontal mouse stroke turns your character.\n100%% is the default. Headset tracking is independent.");
        }
        changed|=ImGui::Checkbox("Keep left and right drags level",&settings.horizontal);
        if(settings.horizontal) {
            if(!axis::target) ImGui::TextColored(amber,"Raw mouse filter unavailable");
            if(axis::gameWindow.load() && !axis::messages) ImGui::TextColored(amber,"Cursor filter unavailable");
            ImGui::TextWrapped("Both buttons can overlap. Shift keeps drags level. Look up or down with your headset.");
            if(lastDrift>=0) ImGui::TextColored(lastDrift>.5f?amber:mint,"Last drag tilt change   %.2f deg",lastDrift);
        }
        const char* qualities[]={"Low","Adaptive","High"};
        int quality=int(settings.detail);
        if(ImGui::Combo("Texture detail",&quality,qualities,3)) {
            settings.detail=unsigned(quality);
            changed=true;
        }
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("Prioritize sharper color textures when GPU space allows. Low restores the previous limit.");
        changed|=ImGui::Checkbox("Transparent surfaces and effects",&settings.effects);
        if(!state.headset.empty()) ImGui::TextDisabled("%s",state.headset.c_str());
#else
        ImGui::PushStyleColor(ImGuiCol_Text,bad?amber:mint);
        ImGui::TextWrapped("%s",error.empty()?state.message.c_str():error.c_str());
        ImGui::PopStyleColor();
        if(busy && !state.headset.empty()) ImGui::TextWrapped("%s",state.headset.c_str());
        else if(!busy && !bad) ImGui::TextWrapped("%s",settings.immersive ?
            "Look and lean from the game camera. Use the mouse for wider turns." :
            "Play on a virtual screen with your usual camera and controls.");
        ImGui::Spacing();
        if(!busy) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.07f,.39f,.35f,1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(.08f,.49f,.43f,1.f));
            if(ImGui::Button(bad ? "Try again" : "Start VR", {-1,ImGui::GetFrameHeight()*1.5f})) {
                start=true;
                error.clear();
            }
            ImGui::PopStyleColor(2);
        } else {
            if(ImGui::Button("Recenter",{half,ImGui::GetFrameHeight()*1.5f})) recenter();
            ImGui::SameLine();
            if(ImGui::Button("Stop VR",{-1,ImGui::GetFrameHeight()*1.5f})) {start=false;xr.requestStop();}
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        if(ImGui::RadioButton("Immersive",settings.immersive)) {settings.immersive=true;changed=true;}
        ImGui::SameLine();
        if(ImGui::RadioButton("Screen",!settings.immersive)) {settings.immersive=false;changed=true;}
        ImGui::SameLine();
        ImGui::TextDisabled(" Ctrl+Alt+B");
#endif
        ImGui::Spacing();
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .61f);
        constexpr auto clamp = ImGuiSliderFlags_AlwaysClamp;
        if (settings.immersive) {
#ifdef GW2VR_LAB
            if(!labControl.pendingStart && ImGui::TreeNode("Advanced True VR Mode controls")) {
                labControl.panel(served && busy && state.worldReady,settings.lockHeading);
                ImGui::TreePop();
            }
#endif
            ImGui::TextColored(mint, "Head tracking");
            if (!served) {
                ImGui::TextColored(amber, "Waiting for GW2 Good Render");
                ImGui::TextWrapped("Enable Good Render in Nexus for world depth. Until then, VR uses the screen.");
            } else if (busy && state.projected
#ifdef GW2VR_LAB
                       && !lab::shown.load()
#endif
            ) {
                char percent[64];
                snprintf(percent, sizeof(percent), "%.0f%% live coverage", 100.f * state.coverage);
                ImGui::ProgressBar(state.coverage, {-1,0}, percent);
                ImGui::TextDisabled("Game field of view   %.0f x %.0f deg", state.horizontalFov, state.verticalFov);
            }
            changed |= ImGui::SliderFloat("World scale", &settings.worldScale, .5f, 2.f, "%.2fx", clamp);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("1.00x maps one metre of head movement to one metre in the world.");
#ifndef GW2VR_LAB
            changed|=resolution.draw(settings,state.eyeLimits,state.submitted,busy && state.projected,state.resizeFailed);
#endif
#ifdef GW2VR_LAB
            if(labControl.walking()) ImGui::TextWrapped("Press Ctrl+Alt+B for the full menu screen.");
            else {
#endif
            changed |= ImGui::Checkbox("Include HUD and menus", &settings.hud);
            if (settings.hud) changed |= ImGui::Checkbox("Show mouse pointer", &settings.cursor);
#ifdef GW2VR_LAB
            }
#endif
#ifndef GW2VR_LAB
            changed |= ImGui::Checkbox("Keep heading when the camera turns", &settings.lockHeading);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Your head controls direction. Ctrl+Alt+C lines you up with the game camera.");
#endif
            changed |= ImGui::Checkbox("Remember scenery for 12 seconds", &settings.surround);
            if (settings.surround) {
                ImGui::TextWrapped("Pan the camera to fill the sides. Tilt up and down to capture more sky and ground. Moving objects may leave trails.");
                if (state.projected && state.remembered==1) ImGui::TextDisabled("1 view saved. Turn the game camera about 40 degrees.");
                else if (state.projected) ImGui::TextDisabled("%u recent views",state.remembered);
            }
            if (settings.lockHeading && state.projected && !state.headingActive)
                ImGui::TextColored(amber,"Waiting for a valid camera direction");
            ImGui::Spacing();
            ImGui::TextWrapped("Unseen areas fade to black. Ctrl+Alt+C recenters the view.");
        } else {
            ImGui::TextColored(mint, "Screen placement");
            ImGui::SameLine();
            ImGui::TextDisabled("  %.0f deg wide", std::atan(.5f * settings.width / settings.distance) * 114.59156f);
            changed |= ImGui::SliderFloat("Width", &settings.width, 1.2f, 5.f, "%.2f m", clamp);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Widen the screen to fill more of your view.");
            changed |= ImGui::SliderFloat("Distance", &settings.distance, 1.f, 4.f, "%.2f m", clamp);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move the screen back to see the corners more easily.");
            changed |= ImGui::SliderFloat("Height", &settings.height, -1.f, 1.f, "%+.2f m", clamp);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Zero places the center of the screen at eye level.");
            changed |= ImGui::Checkbox("Show a ring around the mouse pointer", &settings.cursor);
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextColored(mint, "Third-person depth");
            changed |= ImGui::Checkbox("Use experimental stereo", &settings.stereo);
            if (settings.stereo) {
                if (!served) {
                    ImGui::TextColored(amber, "Virtual screen only");
                    ImGui::TextWrapped("No depth signal. Enable GW2 Good Render in Nexus or stay in flat mode.");
                } else {
                    ImGui::TextWrapped("Start low. Set focus near your character. Maps may switch to flat.");
                }
                changed |= ImGui::SliderFloat("Strength", &settings.strength, 0.f, 1.f, "%.2f", clamp);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lower this if you see doubled edges. Zero turns off depth.");
                changed |= ImGui::SliderFloat("Focus", &settings.focus, 1.f, 20.f, "%.1f m", clamp);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Objects at this in-game distance line up with the HUD.");
            } else {
                ImGui::TextDisabled("Optional. Requires GW2 Good Render.");
            }
        }
        ImGui::PopItemWidth();
        ImGui::Spacing();
        if (ImGui::Button("Restore defaults")) {
#ifdef GW2VR_LAB
            labControl.headInput.stop();
#endif
            resolution.cancel();
            settings = {}; settings.immersive = true; changed = true;
#ifdef GW2VR_LAB
            settings.renderScale=.65f;
            applyTurning();
#endif
        }
        if (changed) configure();
        if (saveError) ImGui::TextColored(amber, "Could not save preferences.");
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Setup and diagnostics")) {
            ImGui::TextWrapped("Connect your PC headset and start your OpenXR runtime. Sit facing forward, then start VR. Use a native-resolution SDR window.");
            ImGui::TextWrapped("Default shortcuts: Ctrl+Alt+V for this window, Ctrl+Alt+C to recenter. Change them in Nexus.");
            ImGui::TextWrapped("Ctrl+Alt+B switches views. Keep heading lets you face the same direction while the game camera turns.");
            ImGui::Separator();
            ImGui::Text("Good Render: %s", served ? "available" : "no depth service");
            if (watch.active()) ImGui::TextWrapped("Watching for extra world views. Try a manual camera turn.");
            else if (ImGui::Button("Watch camera for 15 seconds")) watch.start(GetTickCount64());
            if (!watch.report().empty()) {
                ImGui::TextWrapped("%s",watch.report().c_str());
                if(ImGui::Button("Copy camera report")) ImGui::SetClipboardText(watch.report().c_str());
            }
            if (survey.armed()) ImGui::TextDisabled("Waiting for a game frame...");
            else if (ImGui::Button("Survey one frame")) survey.arm();
            if (!survey.armed() && !survey.report().empty()) {
                ImGui::SameLine();
                if (ImGui::Button("Copy report")) ImGui::SetClipboardText(survey.report().c_str());
                ImGui::TextWrapped("%s", survey.report().c_str());
            }
            if (busy) {
                ImGui::Text("XR image: %u x %u", state.width, state.height);
                ImGui::Text("Game copies: %llu   Skipped: %llu",
                    static_cast<unsigned long long>(xr.bridge.copied.load()),
                    static_cast<unsigned long long>(xr.bridge.skipped.load()));
                ImGui::Text("XR submissions: %llu", static_cast<unsigned long long>(state.presented));
            }
        }
    }
};

Addon* addon = nullptr; // lifetime is explicitly bounded by Nexus Load and Unload
void world(const good_render::Moment* moment) {
    auto& a = *addon;
    if (!moment) return;
#ifdef GW2VR_LAB
    if(!a.labControl.acceptsWorld(*moment)) return;
    if(moment->map)
        a.mapOpen=moment->map->transition==good_render::MAP_OPEN ? 1.f : moment->map->progress;
#endif
    try {
        if (a.survey.armed()) a.survey.observe(*moment);
#ifdef GW2VR_LAB
        if(moment->moment==good_render::MOMENT_AFTER_OPAQUE && a.xr.capturing()) {
            const auto actor=a.labControl.earlyAvatar(*moment);
            if(actor.valid) {
                const auto now=CameraTrack::now();
                [[maybe_unused]] const bool accepted=a.xr.bridge.earlyStep(moment->camera->position,actor.position,now);
#ifdef GW2VR_FRAME_AUDIT
                if(accepted)audit::MotionSources::early(now,a.xr.bridge.generation(),actor.position);
#endif
            }
        }
        const auto view=moment->moment==good_render::MOMENT_WORLD_FINISHED && !moment->map &&
            moment->camera && a.labControl.walking() ? DrawCamera::begin():DrawCamera::Ticket{};
#ifdef GW2VR_FRAME_AUDIT
        if(audit::MotionSources::enabled())a.viewTiming.sample(*moment,a.xr.bridge.generation(),view);
#endif
        a.labControl.observe(*moment,view);
        a.measureDrag(*moment);
        if(moment->moment==good_render::MOMENT_WORLD_FINISHED) a.aimAvatar=WalkAvatar::read(*moment);
#endif
        if (a.watch.active()) a.watch.observe(*moment);
        if (moment->moment == good_render::MOMENT_WORLD_FINISHED &&
            a.settings.wantsDepth() && a.xr.capturing()) {
#ifdef GW2VR_LAB
            a.xr.bridge.onWorld(*moment,view);
            a.preparePointer();
#else
            a.xr.bridge.onWorld(*moment);
#endif
        }
#ifdef GW2VR_LAB
        if(a.wantsHud() && a.xr.capturing())
            a.hud.observe(*moment,a.xr.bridge,GetTickCount64(),view);
#endif
    }
    catch (const std::exception& e) { a.xr.bridge.discardWorld(); a.fail(e.what()); }
}
void post() {
#ifdef GW2VR_LAB
    if(drawsurvey::inDraw) return;
    addon->hud.finish();
#endif
    try { addon->capture(); }
    catch (const std::exception& e) { addon->fail(e.what()); }
#ifdef GW2VR_LAB
    if(ledger::observer) {
        auto& c=addon->labControl;
        const bool idleXR=!addon->xr.active() && !addon->xr.capturing() && !addon->start;
        ledger::observer->post(c.walking() && !c.mapPaused && !c.parked && !c.changes,
                               idleXR && !c.changes && !drawsurvey::arming.load());
        ledger::observer->pace(idleXR);
    }
#ifdef GW2VR_BOUNDED_STUDY
    audit::StudyGuard::pace();
#endif
#endif
}
void options() {
    ImGui::Checkbox("Show GW2 VR", &addon->visible);
    ImGui::TextWrapped("Open the panel to start or stop your headset and adjust the screen.");
    ImGui::TextDisabled("Default menu key: Ctrl+Alt+V");
}
#ifdef GW2VR_FRAME_AUDIT
// Direct controls for a seated, mouse-only inspection of the live scene.
// One click, one existing Nexus game bind. Never chain or repeat commands.
// The shipping DLL has neither the controls nor the code that invokes them.
void inspectionControls(Addon& a) {
    static const bool show=GetFileAttributesA(GW2VR_AUDIT_DIR "inspection")!=INVALID_FILE_ATTRIBUTES;
    auto* api=a.api;
    if(!show || !api->DataLink_Get || !api->GameBinds_IsBound || !api->GameBinds_InvokeAsync ||
       !api->SwapChain || ImGui::GetIO().WantTextInput || !a.recorderStarted) return;
    const auto* link=static_cast<const NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK));
    if(!link || !link->IsGameplay) return;
    DXGI_SWAP_CHAIN_DESC d{};
    if(FAILED(static_cast<IDXGISwapChain*>(api->SwapChain)->GetDesc(&d)) ||
       !d.OutputWindow || d.OutputWindow!=GetForegroundWindow()) return;
    static ULONGLONG busy{};
    const auto now=GetTickCount64();
    const bool testing=a.xr.active() || a.start || a.cleanup;
    const bool steps=GetFileAttributesA(GW2VR_AUDIT_DIR "steps")!=INVALID_FILE_ATTRIBUTES;
    if(testing && !steps) return;
    // Give the real camera its normal input path during a manually
    // requested step. A hovered ImGui control suspends head following.
    // Background recording and a stopped run cannot initiate a step.
    if(testing && steps && busy && now<busy+1800) return;
    ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x*.5f,60.f},ImGuiCond_Always,{.5f,0.f});
    if(ImGui::Begin("VR inspection",nullptr,ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoCollapse|
            ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoFocusOnAppearing|
            ImGuiWindowFlags_NoNav)) {
        auto action=[&](const char* label,EGameBinds bind,int ms) {
            if(!api->GameBinds_IsBound(bind)) ImGui::TextDisabled("%s unbound",label);
            else if(ImGui::Button(label,{113,38}) && now>=busy) {
                busy=now+ms+250;
                api->GameBinds_InvokeAsync(bind,ms);
                if(api->Log) api->Log(LOGL_INFO,title,label);
            }
        };
        if(!testing && !steps) action("Map [M]",GB_MapToggle,95);
        if(steps) {
            action("Forward",GB_MoveForward,750);ImGui::SameLine();
            action("Right",GB_MoveRight,950);ImGui::SameLine();
            action("Back",GB_MoveBackward,1250);ImGui::SameLine();
            action("Left",GB_MoveLeft,950);
        }
    }
    ImGui::End();
}
#endif
void draw() {
    auto& a = *addon;
#ifdef GW2VR_FRAME_AUDIT
    inspectionControls(a);
#endif
    if ((commands.load() & toggle) && (commands.fetch_and(~toggle) & toggle)) a.visible = !a.visible;
    if (!a.visible) return;
    // Preserve TexRip's once-per-session window placement and user resizing.
    const float em = ImGui::GetFontSize();
    ImGui::SetNextWindowPos({60.f, 60.f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({em * 32.f, em * 37.f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({em * 26.f, em * 20.f}, {FLT_MAX, FLT_MAX});
    if (ImGui::Begin(title, &a.visible)) a.show();
    ImGui::End();
}

void load(AddonAPI_t* api) {
    if (addon || !api || !api->ImguiContext || !api->ImguiMalloc || !api->ImguiFree ||
        !api->GUI_Register || !api->GUI_Deregister) return;
#ifdef GW2VR_EYE_AUDIT
    if(!audit::claim(GW2VR_AUDIT_DIR,std::time(nullptr))) {
        if(api->Log) api->Log(LOGL_INFO,title,"Eye recorder inactive. No fresh one-use request.");
        return;
    }
#endif
    commands = 0;
    auto& a = *(addon = new Addon);
    a.api = api;
    a.settings.immersive = true;
#ifdef GW2VR_LAB
    a.settings.lockHeading=a.settings.desk=false;
    a.settings.renderScale=.65f;
#endif
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(api->ImguiContext));
    ImGui::SetAllocatorFunctions(reinterpret_cast<void*(*)(size_t,void*)>(api->ImguiMalloc),
                                 reinterpret_cast<void(*)(void*,void*)>(api->ImguiFree));
    try {
        if (api->Paths_GetAddonDirectory) {
            const char* root = api->Paths_GetAddonDirectory("GW2VR");
            if (root && *root) {
                auto dir = std::filesystem::u8path(root);
                a.file = dir / "settings.ini";
                if (Settings::stored(dir)) a.settings = Settings::load(dir);
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                a.saveError = bool(ec);
            }
        }
    } catch (...) { a.saveError = true; }
    a.link = good_render::open();
#ifdef GW2VR_LAB
    if(ledger::configure(a.file.parent_path()) && api->Log)
        api->Log(LOGL_INFO,title,ledger::observer->recording ?
            "Local measurements and requested Geometry pairs enabled. No desktop or HUD capture." :
            ledger::observer->desktopEnabled() ?
            "Desktop and Geometry draw measurements enabled. Local counters only." :
            "Geometry draw measurements enabled. Local counters only.");
    // Migrate the legacy flat-screen preset only once. Neither selecting
    // True VR Mode nor reconnecting the headset may lower a chosen scale.
    if(!a.settings.immersive) a.settings.renderScale=std::min(.65f,a.settings.renderScale);
    textureQuality=a.settings.detail;
    lab::wheelOrbit=OrbitSample{};
    captureOverlays=a.settings.effects;
    lab::smoothCharacters=a.settings.smoothMotion;
#ifdef GW2VR_EYE_AUDIT
    a.settings.immersive=a.settings.lockHeading=a.settings.desk=true;
#ifdef GW2VR_FRAME_AUDIT
    if(GetFileAttributesA(GW2VR_AUDIT_DIR "series/01/exact")!=INVALID_FILE_ATTRIBUTES) a.settings.cameraOrigin=2;
    else if(GetFileAttributesA(GW2VR_AUDIT_DIR "series/01/fixed")!=INVALID_FILE_ATTRIBUTES) a.settings.cameraOrigin=0;
#endif
    a.settings.renderScale=1.f;
#ifdef GW2VR_FRAME_AUDIT
    // Explicit lab scale, never written to the user's headset configuration.
    if(GetFileAttributesA(GW2VR_AUDIT_DIR "scale-60")!=INVALID_FILE_ATTRIBUTES) a.settings.renderScale=.60f;
#endif
    a.settings.eyePixels=0;
    a.settings.hud=a.settings.cursor=false;
    a.settings.effects=true;
    captureOverlays=true;
    a.visible=false;
#endif
    axis::attach(api);
    livePointer=&axis::livePointerNow;
#endif
    if (a.link.block) a.slot = good_render::subscribe(*a.link.block, world, 0);
    api->GUI_Register(RT_Render, draw);
    api->GUI_Register(RT_OptionsRender, options);
    api->GUI_Register(RT_PostRender, post);
    if (api->GUI_RegisterCloseOnEscape && api->GUI_DeregisterCloseOnEscape)
        api->GUI_RegisterCloseOnEscape(title, &a.visible);
    if (api->InputBinds_RegisterWithString && api->InputBinds_Deregister) {
        api->InputBinds_RegisterWithString(menuKey, key, "CTRL+ALT+V");
        api->InputBinds_RegisterWithString(centerKey, key, "CTRL+ALT+C");
        api->InputBinds_RegisterWithString(modeKey, key, "CTRL+ALT+B");
    }
}
void unload() {
    if (!addon) return;
    auto& a = *addon;
    auto* api = a.api;
    a.xr.requestStop();
#ifdef GW2VR_LAB
    livePointer=nullptr;
    axis::detach(api);
#endif
    if (api->InputBinds_Deregister) {
        api->InputBinds_Deregister(menuKey);
        api->InputBinds_Deregister(centerKey);
        api->InputBinds_Deregister(modeKey);
    }
    api->GUI_Deregister(draw);
    api->GUI_Deregister(options);
    api->GUI_Deregister(post);
    if (api->GUI_DeregisterCloseOnEscape) api->GUI_DeregisterCloseOnEscape(title);
    if (a.slot) good_render::unsubscribe(*a.slot);
    good_render::close(a.link);
    a.xr.requestStop();
    a.xr.join();
    a.reportGraphicsFailure();
#ifdef GW2VR_LAB
    a.labControl.unload(api);
    ledger::close();
#endif
    a.save();
    delete addon;
    addon = nullptr;
    ImGui::SetCurrentContext(nullptr);
}
} // namespace

extern "C" __declspec(dllexport) AddonDefinition_t* GetAddonDef() {
    static AddonDefinition_t def{
#ifdef GW2VR_LAB
        0x47575652, NEXUS_API_VERSION, "GW2 VR Material Lab", {0, 9, 50, 26}, "Garret",
        "Experimental OpenXR support. Press Ctrl+Alt+V to choose Depth Mode or True VR Mode.",
        load, unload, AF_DisableHotloading, UP_None, ""
#else
        0x47575652, NEXUS_API_VERSION, title, {0, 9, 50, 26}, "Garret",
        "Head-tracked OpenXR projection with optional GW2 Good Render. Ctrl+Alt+V opens settings.",
        load, unload, AF_None, UP_None, ""
#endif
    };
    return &def;
}
