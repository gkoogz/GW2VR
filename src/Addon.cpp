// Nexus v6 entry points and ImGui setup adapted from Garret's TexRip.
#include "EstimateUse.h"
#include "HudDraw.h"
#ifdef GW2VR_TEST_MAP_CHECK
#include "FakeXR.h"
#include "MapStudy.h"
#endif
#include "Session.h"
#include "Survey.h"
#include "ViewWatch.h"
#include "host/Abi.h"
#include "host/HostLink.h"
#include "host/Instance.h"
#include "imgui.h"
#include "VrMenu.h"
#include "AutoStart.h"
#include "GamePhase.h"
#include "HeadsetWatch.h"
#include "Hotkeys.h"
#include "KeyPresses.h"
#include "IconPlace.h"
#include "PerfMonitor.h"
#include "HudPlacement.h"
#include "AspectWindow.h"
#ifdef GW2VR_LAB
#include "panes/BrowserCover.h"
#endif
#include "good_render.h"
#ifdef GW2VR_LAB
#include "LabControl.h"
#include "OrderTrial.h"
#include "HudExtract.h"
#ifdef GW2VR_TEST_PANEL_MAPS
#include "PanelMap.h"
#endif
#include "MenuCapture.h"
#include "FlatNotice.h"
#include "DragAxis.h"
#include "PointerAim.h"
#include "PointerDepth.h"
#include "PresentBudget.h"
#include "SessionResources.h"
#include "TransferBudget.h"
#include "GamePostTiming.h"
#include "WorldHandoff.h"
#ifdef GW2VR_TEST_POST_COST
#include "PostCost.h"
#endif
#include "FocusReport.h"
#include "CameraTrack.h"
#include "WalkAnchor.h"
#include "panes/InputThread.h"
#ifdef GW2VR_MOTION_AUDIT
#include "FakeXR.h"
#include "TimingMap.h"
#include "TimingScale.h"
#endif
#if defined(GW2VR_EYE_AUDIT) || defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_MAP_CHECK)
#include "AuditRun.h"
#include "CaptureStorage.h"
#ifdef GW2VR_FRAME_AUDIT
#include "PointerAudit.h"
#include "MotionSources.h"
#include "ViewTiming.h"
#endif
#endif
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <exception>
#include <memory>
#include <system_error>
#ifdef GW2VR_DISTRIBUTION
#include "distribution/Service.h"
#endif
#ifdef GW2VR_FRAME_AUDIT
#include "MenuTurnAudit.h"
#endif

namespace {
using namespace vr;
constexpr char title[] = "GW2 VR";
// Fed on the thread of the game window, so it outlives the add-on object.
Hotkeys hotkeys;
AspectWindow aspectWindow;
#ifdef GW2VR_LAB
pane::BrowserCover browserCover;
FlatNotice flatNotice;
#endif
UINT message(HWND window,UINT msg,WPARAM w,LPARAM l) {
    if(aspectWindow.message(window,msg,w,l))return 0;
#ifdef GW2VR_LAB
    if(browserCover.message(window,msg))return 0;
    if(pane::withhold(window,msg,w,l)) return 0; // keys of the row of windows
    flatNotice.message(msg,l);
    axis::windowMessage(window,msg);
#else
    (void)window;
#endif
    keyPresses.message(msg,l);
    return hotkeys.message(msg,w,l) ? 0 : msg;
}

#if defined(GW2VR_LAB) && defined(GW2VR_RIG)
// A picture of the game as the card reported it, for the share of the card.
void measured(const PictureClock::Result& r) {
    using Clock=PictureClock;
    const auto came=[&](Clock::Mark m){return (r.came>>m)&1;};
    // Without its first shadow map nobody knows when it began.
    if(!came(Clock::Start) || !came(Clock::End)) {cardLedger.miss();return;}
    static const double scale=[]{LARGE_INTEGER f;QueryPerformanceFrequency(&f);return 1000./double(f.QuadPart);}();
    CardLedger::Span s;
    s.from=CardLedger::ms(r.ticks[Clock::Start],r.frequency);s.to=CardLedger::ms(r.ticks[Clock::End],r.frequency);
    s.issued=double(r.issued)*scale;
    s.kind=r.kind==0?CardShare::World:r.kind==1?CardShare::Full:CardShare::Spare;
    const Clock::Mark ends[CardShare::parts]{Clock::Depth,Clock::Surface,Clock::World,Clock::End};
    for(unsigned i=0;i<CardShare::parts;++i) if(came(ends[i])) {
        s.mark[i]=CardLedger::ms(r.ticks[ends[i]],r.frequency);s.marks|=1u<<i;
    }
    cardLedger.add(false,s);
}
#endif
struct Addon {
#ifdef GW2VR_LAB
    drawsurvey::Graphics graphicsOwner;
    lab::Control labControl;
    TheaterHand theaterMouse;
    PointerPick pick;
    HudExtract hud;
    uint64_t nextHudCheck{};
    void reportHudPath(){
        // The desktop HUD can disappear even while the geometry worker
        // is paused. Observe delivery independently in every game mode.
        const auto now=GetTickCount64();
        if(!api->Log || now<nextHudCheck || !wantsHud() || !xr.capturing())return;
        const auto c=hud.counts();
        if(!c.ui)return;
        nextHudCheck=now+10000;
        char msg[512];
        snprintf(msg,sizeof msg,"HUD delivery. UI %u, submitted %u, ready %u, rejected %u. Direct %u, compared %u, original %u, missed %u. Missing %u, device %u, size %u, format %u, copy %u, expired %u. Separate %u, reordered %u, last formats %u/%u.",
                c.ui,c.submitted,c.ready,c.rejected,c.directHud,c.lateWindows,c.savedHud,c.lostWindows,
                c.tailAbsent,c.tailDevice,c.tailShape,c.tailFormat,c.tailCopy,c.tailExpired,
                c.tailSeparate,c.tailReordered,c.gameFormat,c.displayFormat);
        api->Log(LOGL_INFO,title,msg);
    }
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
#if defined(GW2VR_LAB) && defined(GW2VR_RIG)
    // The last thing in a picture of the game: is the next one needed in full
    // (tests/SparePicture.h), and is it this one's turn yet?
    void nextPicture() {
        auto* ctx=drawsurvey::arming.load();
        if(ctx && GetCurrentThreadId()!=drawsurvey::renderThread) return;
        auto& c=labControl;
        const auto* nexus=static_cast<const NexusLinkData_t*>(api->DataLink_Get ? api->DataLink_Get(DL_NEXUS_LINK):nullptr);
        SparePicture::Now now;
        now.world=ctx && xr.capturing() && settings.immersive && c.walking() && c.currentPair() && xr.status().projected &&
            nexus && nexus->IsGameplay && GetTickCount64()-c.lastWorld<400;
        now.paused=c.mapPaused || c.parked || c.pendingStart || c.changes.load() || c.mountChanged || lab::failed.load() || c.overlayThisPost;
        now.learning=c.captures<=4 || c.learnNext || c.scanning() || c.request || drawsurvey::graphics().batch.missingCalibration();
        now.menu=visible;
        HWND game=nullptr;
        DXGI_SWAP_CHAIN_DESC d{};
        if(api->SwapChain && SUCCEEDED(static_cast<IDXGISwapChain*>(api->SwapChain)->GetDesc(&d))) game=d.OutputWindow;
        now.focus=game && game==GetForegroundWindow();
        now.armed=drawsurvey::phase!=drawsurvey::Phase::Off || drawsurvey::afterOpaque;
        now.waiting=c.waiting;
        now.ms=GetTickCount64();now.earliest=c.earliest;
        // A late start would capture a picture whose shadows were left out.
        drawsurvey::graphics().spare.clock().read=&measured;
        if(drawsurvey::graphics().spare.begin(ctx,now,drawsurvey::width,drawsurvey::height)) drawsurvey::retry=nullptr;
        const bool play=now.world && !now.paused && !now.menu && now.focus;
        drawsurvey::graphics().spare.held(drawsurvey::graphics().gameCap.hold(play?GameCap::period():0));
    }
#endif
    bool wantsHud() const {
#if defined(GW2VR_EYE_AUDIT) && !defined(GW2VR_LOCAL_UI_CHECK)
        // Default audits must never record a chat panel or a name.
        return false;
#else
        if(!settings.immersive || settings.demo)return false;
        if(!labControl.wantsGeometry())return settings.hud || settings.depthLayout.worldLabels ||
            (settings.mode==unsigned(Mode::DepthOrbit) && settings.menuGuard);
        return (settings.gameHud || settings.worldLabels) && labControl.currentPair() && labControl.walking();
#endif
    }
    PresentBudget presentBudget;
    MenuCapture menuCapture;
    float mapOpen=1; // progress reported by the last map callback of this frame
    // Nexus has just drawn its windows on the desktop. Repeat them for the
    // headset, and mark the real mouse position while it belongs to them.
    // An unsplit desktop already contains the menus. The isolated game
    // interface in either mode finishes before these windows are painted.
    void showMenus(ID3D11Device* device,ID3D11Texture2D* back,IDXGISwapChain* swap,bool live) {
        const bool shown=settings.immersive && !settings.demo && live &&
            (!labControl.wantsGeometry() || (labControl.walking() && labControl.currentPair()));
        const bool theater=shown && !labControl.wantsGeometry();
        pane::Menus boxes;
        const bool rayMenus=settings.controllerRay && settings.worldCursor && xr.capturing();
        if(((windowsEnabled() || rayMenus) && !settings.demo) || theater)VrMenu::boxes(boxes);
        if(windowsEnabled() || rayMenus) {
            // Exposed menu pixels own their clicks. A desktop window over
            // the menu takes precedence in both the picture and hit test.
            boxes.time=GetTickCount64();
            pane::hub.menus.store(boxes);
        }
        if(!shown) {
            menuCapture.stop(xr.menus);
#ifdef GW2VR_TEST_ADDON_WINDOWS
            mapstudy::extraRevision=0;
#endif
            return;
        }
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        D3D11_TEXTURE2D_DESC size{};
        back->GetDesc(&size);
        {
            const drawsurvey::Drawing own; // never part of the game's scene
            menuCapture.update(device,context.Get(),ImGui::GetDrawData(),size.Width,size.Height,xr.menus,GetTickCount64());
#ifdef GW2VR_TEST_ADDON_WINDOWS
            // One MenuCapture publishes to one feed for this session.
            mapstudy::extraRevision=menuCapture.extraRevision();
#endif
        }
        const auto& io=ImGui::GetIO();
        float x=-1,y=-1;
        CURSORINFO cursor{sizeof(CURSORINFO)};
        DXGI_SWAP_CHAIN_DESC desc{};
        RECT client{};
        if(visible && (axis::panelCamera(axis::gameWindow.load()) || axis::trackedHand(axis::gameWindow.load())) && io.DisplaySize.x>0 && io.DisplaySize.y>0 &&
           io.MousePos.x>=0 && io.MousePos.y>=0 && io.MousePos.x<io.DisplaySize.x && io.MousePos.y<io.DisplaySize.y) {
            x=(std::floor(io.MousePos.x)+.5f)/io.DisplaySize.x;
            y=(std::floor(io.MousePos.y)+.5f)/io.DisplaySize.y;
        } else if((visible || io.WantCaptureMouse || io.WantTextInput) && GetCursorInfo(&cursor) &&
           (cursor.flags & CURSOR_SHOWING) && SUCCEEDED(swap->GetDesc(&desc)) &&
           desc.OutputWindow==GetForegroundWindow() && ScreenToClient(desc.OutputWindow,&cursor.ptScreenPos) &&
           GetClientRect(desc.OutputWindow,&client) && client.right>0 && client.bottom>0) {
            x=(float(cursor.ptScreenPos.x)+.5f)/client.right;
            y=(float(cursor.ptScreenPos.y)+.5f)/client.bottom;
            // Opening Settings should not pin every visible world pixel
            // to the screen. Keep an active menu drag across its border.
            if(theater && !boxes.holds(x,y) &&
               !(io.WantCaptureMouse && (io.MouseDown[0] || io.MouseDown[1]))) x=y=-1;
        }
        xr.menus.pointer(x,y);
        if(menuCapture.updates() && !loggedMenus) {
            loggedMenus=true;
            if(api->Log) api->Log(LOGL_INFO,title,"Menus and add-on windows are drawn in the headset.");
        }
    }
    // The card on the monitor. Only after capture(), when the headset has its
    // copy of this picture. The game paints the next one from scratch.
    MenuCapture cardPainter;
    void showCard() {
#ifndef GW2VR_EYE_AUDIT
        const auto& io=ImGui::GetIO();
        FlatNotice::Input in;
        in.shown=settings.flatNotice && xr.running() && !stopping && current.presented;
        auto* swap=static_cast<IDXGISwapChain*>(api->SwapChain);
        DXGI_SWAP_CHAIN_DESC desc{};
        if(in.shown && (!swap || FAILED(swap->GetDesc(&desc)))) in.shown=false;
        if(in.shown && visible) {
            // Never on top of our own menu. That one has its own button.
            const auto& c=flatNotice.card();
            in.shown=!VrMenu::over(c.l,c.t,c.r,c.b);
        }
        if(in.shown) {
            CURSORINFO cursor{sizeof(CURSORINFO)};
            if(GetCursorInfo(&cursor) && ScreenToClient(desc.OutputWindow,&cursor.ptScreenPos)) {
                in.cursor=(cursor.flags&CURSOR_SHOWING)!=0;
                in.x=float(cursor.ptScreenPos.x);in.y=float(cursor.ptScreenPos.y);
                in.ready=GetForegroundWindow()==desc.OutputWindow && !io.WantCaptureMouse;
            }
            const auto down=[](int key) {return (GetAsyncKeyState(key)&0x8000)!=0;};
            const bool swapped=GetSystemMetrics(SM_SWAPBUTTON)!=0;
            in.down=down(swapped?VK_RBUTTON:VK_LBUTTON);
            in.other=down(swapped?VK_LBUTTON:VK_RBUTTON) || down(VK_MBUTTON);
            in.now=GetTickCount64();
        }
        if(flatNotice.step(in)) {
            if(api->Log) api->Log(LOGL_INFO,title,"VR was stopped with the button on the monitor.");
            stopVr();
            return;
        }
        if(!in.shown) return;
        ComPtr<ID3D11Texture2D> back;
        ComPtr<ID3D11Device> owner;
        if(FAILED(swap->GetBuffer(0,IID_PPV_ARGS(&back)))) return;
        back->GetDevice(&owner);
        struct Target {
            MenuCapture& painter;
            ID3D11Device* device;
            ID3D11Texture2D* picture;
        } to{cardPainter,owner.Get(),back.Get()};
        flatNotice.draw(io.DisplaySize.x,io.DisplaySize.y,[](void* with,const ImDrawData& data) {
            auto& t=*static_cast<Target*>(with);
            ComPtr<ID3D11RenderTargetView> view;
            ComPtr<ID3D11DeviceContext> context;
            if(FAILED(t.device->CreateRenderTargetView(t.picture,nullptr,&view))) return;
            t.device->GetImmediateContext(&context);
            D3D11_TEXTURE2D_DESC size{};
            t.picture->GetDesc(&size);
            const drawsurvey::Drawing own; // never part of the game's scene
            t.painter.onto(t.device,context.Get(),view.Get(),data,size.Width,size.Height);
        },&to);
#endif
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
    AimLead aimAhead;
    CastDrift castDrift;
    bool castAhead{true};
    void releasePointer(bool keepHand=false) {
        lastAimWindow=nullptr;
        pick.clear();
        axis::clearField(keepHand);
    }
    PointerRig currentRig(uint64_t now) {
        const auto pose=headSample.read();
        const auto rig=currentPointerRig(now);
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
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if(const bool ahead=switches::aimAhead.on();ahead!=castAhead) {castAhead=ahead;castDrift.restart();}
        aimAhead.sample(ms,world.camera,rig.generation);
        axis::cameraRests=aimAhead.rests();
        const double lead=aimAhead.lead(AimLead::share(settings.aimLead,switches::aimAhead.on(),castDrift.learned.value()));
        castDrift.sample(axis::castView.load(),world.camera,ms,aimAhead.applied(lead),aimAhead.age(),aimAhead.frameMs());
        auto input=PointerInput::bind(map,lead>0?aimAhead.at(lead):world.camera,rig);
        input.travel=travel;
        if(switches::castToFeet.on())input.drop=pick.depth.drop(rig.generation);
        axis::submitPointer(input,std::move(panels));
        axis::followTip(window);
        pt={pick.px,pick.py};
        return true;
    }
    bool reportedHead{},dragLeft{},closeOnReady{};
    const char* reportedHeadState{};
    Status::Panes reportedPanes{};
    std::array<unsigned,5> reportedPaneInput{};
    ULONGLONG nextPaneReport{};
    // Counts and times only, never a title or the name of a program.
    void reportPanes(const Status::Panes& now) {
        if(!api->Log) return;
        if(now.failed && !reportedPanes.failed)
            api->Log(LOGL_WARNING,title,(std::string("Windows in VR are off for this VR session. ")+(now.reason?now.reason:"")).c_str());
        if((now.opened || reportedPanes.opened) && (!xr.active() || GetTickCount64()>=nextPaneReport)) {
            nextPaneReport=GetTickCount64()+10000;
            const auto& h=pane::hub;
            const std::array<unsigned,5> counts{h.contentPresses.load(),h.useRequests.load(),
                h.useAccepted.load(),h.useRefused.load(),h.sheetStalls.load()};
            if(counts!=reportedPaneInput) {
                char line[192];
                std::snprintf(line,sizeof line,"Windows in VR. Content presses %u, activation requests %u, sent %u, refused %u, sheet stalls %u.",
                    counts[0],counts[1],counts[2],counts[3],counts[4]);
                api->Log(LOGL_INFO,title,line);
                reportedPaneInput=counts;
            }
        }
        if(xr.active()) {reportedPanes=now;return;}
        if(now.opened && reportedPanes.on) {
            char line[160];
            snprintf(line,sizeof line,"Windows in VR. Opened %u, most at once %u, longest keyboard hook call %.2f ms.",
                     now.opened,now.peak,pane::hub.longestHookUs.load()*.001);
            api->Log(LOGL_INFO,title,line);
        }
        reportedPanes={};
        reportedPaneInput={};nextPaneReport=0;
        reportedPanes.failed=now.failed;
    }
    bool reportedWalking{};
    unsigned reportedWidth{},reportedHeight{};
    bool reportedFallback{};
    unsigned learnedReport{};
    ULONGLONG lastCoverage{},lastResources{};
    unsigned scenerySupply=scenery::SceneryBudget::base;
    SceneryFeedback sceneryFeedback;
    unsigned lastStereoWindow{};
    bool lensReported{};
    std::shared_ptr<const std::string> reportedExtensions;
    KeyFinder::Report reportedKeys{};
    unsigned laidKeyboards{};
    ULONGLONG reportedKeysAt{};
    unsigned reportedHeadThread{};
    std::array<unsigned,16> reportedRenderState{};
    GamePostTiming gamePostTiming;
    SceneOpportunity sceneOpportunity;
    FocusReport focusReport;
    unsigned reportedClicks{},reportedXrLosses{};
    pane::BrowserCover::Status reportedCover{};
    bool reportedMouse{};
    // Coalesce scroll activity and focus changes. The headset build logs
    // only distances and counts. Never log raw input or application names.
    struct {
        ULONGLONG next{},last{};
        unsigned accepted{},blocked{};
        bool active{};
    } zoomReport;
    DragPitch pitchCheck{};
    MousePitch mousePitch{};
    LockedPitch lockedPitch{};
    void recoverPitch(Mode mode,bool locked,bool ready) {
        auto& pipe=axis::pitchStep;
        const auto& id=labControl.worldId;
        const bool fresh=ready && labControl.worldThisPost && !labControl.overlayThisPost &&
            id.valid() && !id.mapOpen && !labControl.parked && xr.bridge.pickSource().depth;
        if(!lockedPitch.scope(pipe,mode,locked,fresh ?
            LockedPitch::World{id.map,id.shard,id.instance,id.mount}:LockedPitch::World{}))return;
        const auto now=GetTickCount64();
        const auto& f=xr.bridge.liveCamera().front;
        const float span=std::hypot(f[0],f[2]);
        if(!(span>.01f && std::abs(span*span+f[1]*f[1]-1.f)<.05f) ||
            now-labControl.lastWorld>100) {
            lockedPitch.suspend(pipe);
            return;
        }
        const float pitch=57.295779513f*std::atan2(f[1],span);
        const bool drag=lockedPitch.returning() && axis::manualDrag && !axis::orbitWindow &&
            !axis::grip.owns(axis::gameWindow) && !axis::held(VK_MBUTTON) &&
            (axis::held(VK_RBUTTON)!=axis::held(VK_LBUTTON)) && axis::hidden();
        const auto event=lockedPitch.observe(pipe,now,pitch,drag,labControl.headInput.nativePitchGain());
        if(event!=LockedPitch::Event::None && api->Log) {
            char message[144];
            const char* action=event==LockedPitch::Event::Armed ? "waiting for camera drag" :
                event==LockedPitch::Event::Restored ? "restored" : "paused until next drag";
            snprintf(message,sizeof message,"Horizontal lock %s. Camera %.2f deg, anchor %.2f deg.",
                action,pitch,lockedPitch.anchor());
            api->Log(LOGL_INFO,title,message);
        }
    }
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
                const auto& g=axis::grip;
                char note[480];
                snprintf(note,sizeof note,"Right holds. Reserved %u, taps %u, unarmed %u, other button or modifier %u, busy %u, other cursor capture %u. "
                    "Began on interface %u (of these beside its text %u), world %u (of these with no picture to ask %u). Not a click: moved %u, cursor moved %u, too long %u (longest %u ms), not isolated %u, queue %u. Turn inside click tolerance %u.",
                    g.starts.load(),g.taps.load(),g.refused.load(),g.other.load(),g.busy.load(),g.foreign.load(),
                    g.panels.load(),g.beside.load(),g.worlds.load(),g.unseen.load(),g.movedRaw.load(),g.movedCursor.load(),g.slow.load(),g.longest.load(),
                    g.blocked.load(),g.crowded.load(),g.steered.load());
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
        if(!settings.horizontal || !m.camera || m.map || labControl.mapPaused || !axis::active(window) || axis::grip.owns(window)) {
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
        const bool enabled=settings.immersive && settings.desk && settings.lockHeading && labControl.walking();
        if(enabled && settings.depthCamera()==DepthDrive::Mouse)return DeskDrag::Follow;
        return DeskTurn::mode(enabled,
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
#ifndef GW2VR_PLAYER_RELEASE
    Survey survey;
    ViewWatch watch;
#endif
    Settings settings;
#ifdef GW2VR_DISTRIBUTION
    dist::Service distribution;
    std::atomic<bool> windowAccess{true};
#endif
    bool windowsEnabled() const noexcept {
#ifdef GW2VR_DISTRIBUTION
        return settings.panes && windowAccess.load(std::memory_order_relaxed);
#else
        return settings.panes;
#endif
    }
    // Keep the player's saved window preferences across license changes.
    // Both the XR session and the shortcut handler see the same permissions.
    Settings effectiveSettings() const {
        Settings use=settings;
        use.panes=windowsEnabled();
        return use;
    }
    std::filesystem::path file;
#if defined(GW2VR_LAB) && !defined(GW2VR_RIG) && !defined(GW2VR_PLAYER_RELEASE)
    OrderTrial orderTrial;
#endif
    good_render::Link link;
    good_render::Slot* slot = nullptr;
    bool visible = false, start = false, cleanup = false;
    bool saveError = false;
    ULONGLONG saveAfter = 0;
    std::string error;
    void recenter() {
#ifdef GW2VR_LAB
        mousePitch.reset(axis::pitchCounts);
        axis::tiltRoute.invalidate();
        lockedPitch.reset(axis::pitchStep);
        releasePointer();
        // Rebuild the input reference as well as the renderer reference.
        // A deliberate recenter can release a stopped steering guard.
        if(labControl.headInput.autoAim()) labControl.headInput.automaticAim(labControl.headInput.theater());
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
        streamTransferEnabled=blockTransferEnabled=settings.shareGpu;
        lab::smoothCharacters=settings.smoothMotion;
        lab::keepScenery=settings.keepScenery;
        sceneryFeedback.select(settings.sceneryPace,settings.sceneryLighting);
        lab::sceneryLimitMiB=scenery::SceneryBudget::effective(settings.sceneryMiB,scenerySupply);
        lab::lightingRate=scenery::lightingRate(scenerySupply>=scenery::SceneryBudget::medium?settings.sceneryLighting:0);
        lab::sceneSlots=settings.sceneSlots;
        xr.selectGeometry(labControl.wantsGeometry());
#endif
        xr.configure(effectiveSettings());
        bindKeys();
        saveAfter = GetTickCount64() + 450;
    }

    void bindKeys() {
        // Without windows in VR their key stays with the game.
        bool windows=false;
#ifdef GW2VR_LAB
        windows=windowsEnabled();
        std::wstring name;
        if(const auto& key=settings.keys[size_t(KeyAction::Windows)]) {
            const auto text=Hotkeys::name(key);
            name.resize(text.size());
            name.resize(size_t(std::max(0,MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),name.data(),int(name.size())))));
        }
        xr.homeKey(std::move(name));
#endif
        hotkeys.bind(settings.keys,settings.arrowTurn,windows);
    }

    void save() {
#if defined(GW2VR_EYE_AUDIT) || defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_MAP_CHECK)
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
    bool switchClient{};
    ULONGLONG switchStart{},nextClientReport{};
    audit::PanelAudit panelAudit;
    audit::MenuTurnAudit menuTest;
    ULONGLONG nextRoutePoll{};
#endif
    ULONGLONG loadedAt{},nextTheater{};
    bool theaterTested{};
#endif
#ifdef GW2VR_LAB
    void selectLiveDepth() {
        presentBudget.clear();
        closeOnReady=false;
        labControl.headInput.stop();
        releasePointer();
        labControl.selectDepth();
        xr.selectGeometry(false);
    }
#endif
#ifdef GW2VR_MOTION_AUDIT
    unsigned samples{};
    audit::TimingMap destination;
    WalkAvatar stagingOrigin{};
    float stagedMeters{-1};
    uint64_t avatarSerial{},stagingSerial{};
    bool stagingStarted{};
    ULONGLONG nextCheck{},inGame{};
    // Count actual posts at the same place with and without stereo work.
    // No headset activity, draws, or simulated input in the idle arm.
    ULONGLONG rateStart{};
    unsigned ratePosts{},rateWorld{};
    bool rateActive{};
    void measureSupply(bool active,bool world,ULONGLONG now) {
        if(!phase.playing() || !api->Log || audit::storage::stopped()) {rateStart=0;return;}
        if(!rateStart || rateActive!=active || now-rateStart>6000) {
            rateActive=active;rateStart=now;ratePosts=rateWorld=0;return;
        }
        ++ratePosts;rateWorld+=unsigned(world);
        if(now-rateStart<5000)return;
        char line[176];
        snprintf(line,sizeof line,"Source supply %s. %u posts, %u world, %llu ms, %.2f world/s.",
                 active?"active":"idle",ratePosts,rateWorld,now-rateStart,1000.*rateWorld/double(now-rateStart));
        api->Log(LOGL_INFO,title,line);
        rateStart=now;ratePosts=rateWorld=0;
    }
    void motionTrial() {
        // This build never starts from a hotkey or the menu. A fresh claim is
        // needed for every new worker. Never switch a running worker's role.
        start=false;
        const auto now=GetTickCount64();
        if(xr.active() || cleanup || samples>=6 || now<nextCheck) return;
        nextCheck=now+250;
        const auto* data=api->DataLink_Get ? static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)) : nullptr;
        if(!data || !data->IsGameplay || !labControl.lastWorld) {
            inGame=0;stagingStarted=false;stagingOrigin={};stagedMeters=-1;return;
        }
        destination.read(GW2VR_AUDIT_DIR);
        const auto game=GameLink::read(api->DataLink_Get ? api->DataLink_Get(DL_MUMBLE_LINK) : nullptr);
        const bool current=game.pid==GetCurrentProcessId() && phase.playing() && phase.tickAge()<=300;
        if(!destination.allows(game.map,current)) {
            inGame=0;stagingStarted=false;stagingOrigin={};stagedMeters=-1;return;
        }
        // Permit manual positioning in a private instance before warming
        // up the timing host. Never record coordinates or issue input.
        if(!samples && destination.target &&
           (GetFileAttributesA(GW2VR_AUDIT_DIR "wait-position")!=INVALID_FILE_ATTRIBUTES)) {
            inGame=0;
            // A map signal can precede the first world-finished callback.
            // Never take the previous character sample as this map's origin.
            if(!stagingStarted) {stagingSerial=avatarSerial;stagingStarted=true;return;}
            if(stagingSerial==avatarSerial)return;
            stagingSerial=avatarSerial;
            if(aimAvatar.valid) {
                if(!stagingOrigin.valid) stagingOrigin=aimAvatar;
                const auto& p=aimAvatar.position;
                const auto& q=stagingOrigin.position;
                const float distance=std::hypot(p[0]-q[0],p[2]-q[2]);
                if(std::abs(distance-stagedMeters)>=.05f) {
                    stagedMeters=distance;
                    if(api->Log) {
                        char line[100];
                        snprintf(line,sizeof line,"Timing position. Map %u, moved %.2f m.",game.map,distance);
                        api->Log(LOGL_INFO,title,line);
                    }
                }
            }
            return;
        }
        if(!inGame) inGame=now;
        if(now-inGame<4500 || audit::storage::stopped() ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "stop")!=INVALID_FILE_ATTRIBUTES) return;
        if(samples && !audit::claim(GW2VR_AUDIT_DIR,std::time(nullptr))) return;
        const unsigned scale=audit::timingScale(GW2VR_AUDIT_DIR,samples+1);
        if(!scale) {
            samples=6;
            if(api->Log)api->Log(LOGL_WARNING,title,"Timing stopped. Invalid eye scale request.");
            return;
        }
        ++samples;
        const bool depth=GetFileAttributesA(GW2VR_AUDIT_DIR "depth")!=INVALID_FILE_ATTRIBUTES;
        const bool orbit=GetFileAttributesA(GW2VR_AUDIT_DIR "orbit")!=INVALID_FILE_ATTRIBUTES;
        settings.headThread=GetFileAttributesA(GW2VR_AUDIT_DIR "worker")!=INVALID_FILE_ATTRIBUTES;
        settings.renderScale=float(scale)/100.f;settings.eyePixels=0;settings.hudAspect=0;
        settings.autoStart=settings.panes=visible=false;
        const auto marker=audit::AuditName::control(GW2VR_AUDIT_DIR,"truedepth",samples);
        const bool hybrid=marker && GetFileAttributesA(marker.path())!=INVALID_FILE_ATTRIBUTES;
        if(GetFileAttributesA(GW2VR_AUDIT_DIR "tdcompare")!=INVALID_FILE_ATTRIBUTES) {
            // Match the primary camera and its gain in both timer arms.
            settings.playerHeight=settings.playerPitch=0;
            settings.orbitSensitivity=settings.trueDepthOrbitSensitivity=100;
        }
        choose(hybrid?hybridCamera(orbit):depth?Mode::Depth:orbit?Mode::Orbit:Mode::Fixed,true);
        if(api->Log) {
            char line[104];
            snprintf(line,sizeof line,"Timing %s. Take %u, map %u, target %u, current %u.",
                     depth?"Depth":settings.headThread?"worker":"direct",samples,game.map,destination.target,unsigned(current));
            api->Log(LOGL_INFO,title,line);
        }
    }
#endif
    void capture() {
#ifdef GW2VR_MOTION_AUDIT
        motionTrial();
#endif
#ifdef GW2VR_FRAME_AUDIT
        if(audit::PanelAudit::requested() && !tested) {
            tested=true;
            if(GetFileAttributesA(GW2VR_AUDIT_DIR "panel-eyes")!=INVALID_FILE_ATTRIBUTES) {
                settings.cursor=settings.worldCursor=true;
                labControl.selectGeometry();
                start=true;
            }
        }
#endif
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
            if(gameplay && gameplay->IsGameplay && !audit::storage::stopped() &&
               audit::claimNext(GW2VR_AUDIT_DIR,nextTake,std::time(nullptr))) {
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
#ifdef GW2VR_LAB
        const bool inWorld=xr.capturing() && settings.immersive;
        const auto display=xr.status();
        const bool projected=inWorld && display.projected;
        if(auto* graphics=drawsurvey::Graphics::active()) {
            const bool walking=projected && !display.stage && settings.sceneSlots && !display.asleep &&
                !lab::backgroundGame.load() && labControl.wantsGeometry() && !labControl.mapPaused;
            bool wider=false,independent=false;
#ifdef GW2VR_MOTION_AUDIT
            wider=audit::motion::widerSupply.load();
            independent=audit::motion::independentPace.load();
#endif
            bool allowed=sceneOpportunity.observe(walking?CameraTrack::now():0.,walking,display.displayMs,display.head,wider,independent);
#ifdef GW2VR_MOTION_AUDIT
            allowed=allowed && !audit::motion::spaced.load();
            graphics->batch.singleLead(walking && audit::motion::singleLead);
            audit::motion::overlap=allowed;
            const bool recover=audit::motion::phaseCapture;
#else
            constexpr bool recover=true;
#endif
            const auto& eyes=display.worldSize.eye;
            labControl.allowPhase(recover && allowed && sceneOpportunity.canRecover() &&
                WorldHandoff::fits(eyes[0].width,eyes[0].height) &&
                WorldHandoff::fits(eyes[1].width,eyes[1].height));
            graphics->batch.allowAdjacent(allowed);
        }
#if !defined(GW2VR_RIG) && !defined(GW2VR_PLAYER_RELEASE)
        if(orderTrial.claim(projected && !lab::backgroundGame.load() && !display.head.active && !LateImage::failed() && labControl.currentPair())) {
            LateImage::trial(true);
            if(api->Log)api->Log(LOGL_INFO,title,"Image order comparison started for this session only.");
        }
#endif
        if(static bool told=false;!told && LateImage::failed()) {
            told=true;
            if(api->Log)api->Log(LOGL_WARNING,title,"Image order. The new order failed and is off until the game is started again.");
        }
        if(projected || display.stage || !xr.capturing()) reportStage(display.stage,GetTickCount64());
        // Sample even during calibration and loading, when a stereo
        // coverage report is unavailable. Do no work while VR is off.
        if(!xr.capturing()) {
            if(lastResources) lab::sceneryLimitMiB=scenerySupply=scenery::SceneryBudget::base;
            if(lastResources) TransferBudget::extra=false;
            lab::lightingRate=scenery::LightingRate::EveryFrame;
            lastResources=0;
        } else if(!lastResources || GetTickCount64()-lastResources>=10000) {
            lastResources=GetTickCount64();
            const auto resources=SessionResources::read(device.Get());
            TransferBudget::extra=TransferBudget::allow(TransferBudget::extra.load(std::memory_order_relaxed),
                resources.budgetMiB,resources.localMiB,resources.limitMiB,resources.commitMiB,resources.availableMiB);
            scenerySupply=scenery::SceneryBudget::supply(scenerySupply,resources.budgetMiB,resources.localMiB,
                resources.limitMiB,resources.commitMiB,resources.availableMiB);
            lab::sceneryLimitMiB=scenery::SceneryBudget::effective(settings.sceneryMiB,scenerySupply);
            lab::lightingRate=scenery::lightingRate(scenerySupply>=scenery::SceneryBudget::medium?settings.sceneryLighting:0);
            char line[320];
            resources.report(line,sizeof line);
            if(api->Log) api->Log(LOGL_INFO,title,line);
            // Use the same clock and counters across runtimes. Screen
            // submissions during map travel do not add projection pixels.
            std::snprintf(line,sizeof line,"XR totals at %llu ms. Nonempty frames %llu, projection pairs %llu, both-eye pixels %llu. Camera blending %s. Menu and travel pairs %llu.",
                lastResources,display.presented,display.projectionPairs,display.projectionPixels,display.passthrough?(settings.keyboard?"on":"available"):"not offered",display.stagePairs);
            if(api->Log) api->Log(LOGL_INFO,title,line);
            // Report the same distinct-scene count the player sees. Serial
            // numbers can advance through captures that were never shown.
            if(api->Log && display.projected && display.worldViews) {
                const auto& h=display.head;
                const auto& size=display.worldSize.eye[0];
                std::snprintf(line,sizeof line,
                    "World totals at %llu ms. Views %llu, fresh %llu, scenes %llu, age sum %llu ms, eased %llu/%llu, missed %u. "
                    "Worker %u, eye %ux%u, period %.2f, span %.2f, cost fraction %.3f, interval %.2f, latency %.2f, warp %.2f ms.",
                    lastResources,display.worldViews,display.freshViews,display.scenes,display.worldAgeMs,
                    display.easedViews,display.fullEaseViews,h.missed,unsigned(h.active),size.width,size.height,
                    h.active?h.periodMs:display.displayMs,h.gpuMs,h.charge,h.intervalMs,h.latencyMs,h.warpMs);
                api->Log(LOGL_INFO,title,line);
                if(settings.isTrueDepth()) {
                    std::snprintf(line,sizeof line,
                        "True Depth totals at %llu ms. Views %llu, both eyes supplied %llu, distinct center sources %llu, source age sum %llu ms.",
                        lastResources,display.trueDepthViews,display.centerPairs,display.centerSources,display.centerAgeMs);
                    api->Log(LOGL_INFO,title,line);
                    std::snprintf(line,sizeof line,
                        "True Depth turns at %llu ms. Kept %llu, bounded %llu. Missing source %llu, seat %llu, placement %llu, binding %llu.",
                        lastResources,display.turnRescues,display.turnLimits,display.centerNoSource,
                        display.centerSeat,display.centerPlacement,display.centerBinding);
                    api->Log(LOGL_INFO,title,line);
                    const auto& ok=display.sweeps.kept;
                    const auto& fail=display.sweeps.lost;
                    char ranges[420];
                    std::snprintf(ranges,sizeof ranges,
                        "True Depth path at %llu ms. Kept clock %llu, gap %llu, arm %llu. "
                        "Lost geometry %llu, source %llu, clock %llu, gap %llu, pivot %llu, arm %llu, room %llu.",
                        lastResources,ok[unsigned(SweepGate::Clock)],ok[unsigned(SweepGate::Gap)],ok[unsigned(SweepGate::Arm)],
                        fail[unsigned(SweepGate::Geometry)],fail[unsigned(SweepGate::Source)],fail[unsigned(SweepGate::Clock)],
                        fail[unsigned(SweepGate::Gap)],fail[unsigned(SweepGate::Pivot)],fail[unsigned(SweepGate::Arm)],
                        fail[unsigned(SweepGate::Room)]);
                    api->Log(LOGL_INFO,title,ranges);
                }
            }
        }
        // The headset thread watches this window's place in Windows.
        HWND gameWindow=nullptr;
        if(DXGI_SWAP_CHAIN_DESC desc{};api->SwapChain &&
           SUCCEEDED(static_cast<IDXGISwapChain*>(api->SwapChain)->GetDesc(&desc)))gameWindow=desc.OutputWindow;
        xr.gameWindow(gameWindow);
#ifndef GW2VR_PLAYER_RELEASE
        axis::stepProbe(api,gameWindow,inWorld && labControl.walking() && !labControl.mapPaused,visible);
#endif
        if(char line[200];focusReport.step(xr.focus(),GetTickCount64(),lab::shown,line,sizeof line) && api->Log)
            api->Log(LOGL_INFO,title,line);
        // Report the game window hint only. A successful request does
        // not tell us what the other application is drawing or playing.
        if(const auto state=browserCover.status();state!=reportedCover) {
            reportedCover=state;
            if(api->Log)api->Log(LOGL_INFO,title,
                state==pane::BrowserCover::Status::Applied?"Pinned video. Game window hint active.":
                state==pane::BrowserCover::Status::Refused?"Pinned video. Game window hint unavailable.":
                                                        "Pinned video. Game window hint released.");
        }
        const unsigned returned=pane::hub.directReturns.load()+pane::hub.returnFailures.load();
        const unsigned lost=pane::hub.xrLosses.load();
        if(reportedClicks!=returned || reportedXrLosses!=lost){
            reportedClicks=returned;reportedXrLosses=lost;
            if(api->Log && returned){
                char line[200];
                std::snprintf(line,sizeof line,"Window return by click. Direct %u, denied %u, XR focus loss within 600 ms %u.",
                              pane::hub.directReturns.load(),pane::hub.returnFailures.load(),lost);
                api->Log(LOGL_INFO,title,line);
            }
        }
        if(!xr.capturing())reportedMouse=false;
        else if(char line[120];!reportedMouse && projected && api->Log && mouseRegistration(line,sizeof line)) {
            reportedMouse=true;
            api->Log(LOGL_INFO,title,line);
        }
        if(const auto& k=display.keys;k.laid>laidKeyboards) {
            laidKeyboards=k.laid;
            auto& p=settings.keyboardPlace;
            p.right=k.at[0];p.forward=k.at[1];p.down=k.at[2];p.turn=k.at[3];p.width=k.at[4];
            configure();
            if(api->Log) {
                char line[160];
                snprintf(line,sizeof line,"Keyboard found with the controllers. %.2f m in front, %.2f m below the eyes, %.0f degrees turned, %.2f m wide.",
                         p.forward,p.down,p.turn*57.29578f,p.width);
                api->Log(LOGL_INFO,title,line);
            }
        } else if(!k.laid)laidKeyboards=0;                    // a new session counts from the start
        if(const auto& k=display.keys;api->Log && (k.asking!=reportedKeys.asking || k.pair!=reportedKeys.pair || k.state!=reportedKeys.state || k.fits!=reportedKeys.fits ||
           (k.heard!=reportedKeys.heard && GetTickCount64()-reportedKeysAt>=10000))) {
            // Counts only, never a key.
            reportedKeys=k;reportedKeysAt=GetTickCount64();
            constexpr const char* states[]{"off","looking","found","no hands"};
            char line[260];
            snprintf(line,sizeof line,"Keyboard search %s. Presses heard %u, without a hand in sight %u, used %u, accepted fits %u, inliers %u, moved %.1f cm. With controllers: %s.",
                     states[unsigned(k.state)],k.heard,k.handless,k.used,k.fits,k.inliers,k.moved,
                     !k.asking?"not asked":k.pair?"both seen":"not both seen");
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
        // The saved preference can differ from the active worker until
        // the next VR start. Keep transitions, not a trace of user input.
        if(api->Log) {
            const unsigned lanes=drawsurvey::installed?drawsurvey::graphics().batch.slots():0;
            const unsigned view=!xr.capturing()?0:labControl.pendingStart?1:labControl.parked?2:
                !labControl.wantsGeometry()?3:settings.cameraOrigin?4:5;
            const std::array<unsigned,16> state{view,settings.mode,settings.headThread,headState,
                settings.sceneSlots,lanes,settings.shareGpu,settings.keepScenery,settings.smoothMotion,
                settings.smoothEdges,settings.sceneryPace,settings.sceneryLighting,settings.effects,
                settings.detail,settings.sceneryMiB,labControl.mapPaused};
            if(state!=reportedRenderState) {
                reportedRenderState=state;
                constexpr const char* views[]{"off","preparing","depth (parked)","depth","orbit","fixed"};
                char line[480]{};
                std::snprintf(line,sizeof line,
                    "Render state %s, selected %s, paused %u. Head requested %u, active %u, failed %u. Early %u, lanes %u. GPU %u, scenery %u (%u MiB), poses %u, edges %u, pace %u, light %u, effects %u, detail %u.",
                    views[view],modeName(Mode(settings.mode)),unsigned(labControl.mapPaused),
                    unsigned(settings.headThread),unsigned(apart.active),unsigned(apart.failed),
                    unsigned(settings.sceneSlots),lanes,unsigned(settings.shareGpu),unsigned(settings.keepScenery),
                    settings.sceneryMiB,unsigned(settings.smoothMotion),unsigned(settings.smoothEdges),
                    settings.sceneryPace,settings.sceneryLighting,unsigned(settings.effects),unsigned(settings.detail));
                api->Log(LOGL_INFO,title,line);
            }
        }
        if(api->Log && headState!=reportedHeadThread) {
            reportedHeadThread=headState;
            if(headState==1) api->Log(LOGL_INFO,title,"Head thread on for this VR session.");
            if(headState==2) api->Log(LOGL_WARNING,title,("Head thread off for this VR session. "+
                (apart.reason?*apart.reason:std::string("Unknown reason"))).c_str());
        }
        reportPanes(display.panes);
        const auto& windowStats=display.pacing;
#ifndef GW2VR_PLAYER_RELEASE
        const auto posts=gamePostTiming.observe(projected?windowStats.serial:0,
                                                projected?CameraTrack::now():0.);
#endif
        if(!projected || !windowStats.serial) {lastStereoWindow=0;cardLedger.clear();sceneryFeedback={};}
        else if(api->Log && windowStats.serial!=lastStereoWindow) {
            lastStereoWindow=windowStats.serial;
#ifdef GW2VR_PLAYER_RELEASE
            // Retire the fixed-size timing buckets. The player menu needs
            // scenery feedback, not the per-stage engineering reports.
            scenePipeline.take();
            drawsurvey::graphics().batch.animation().journal().take(CameraTrack::now());
            cardLedger.clear();
#else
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
#ifdef GW2VR_RIG
            api->Log(LOGL_INFO,title,drawsurvey::graphics().spare.report(queryobserver::report()).c_str());
#endif
            const auto flow=scenePipeline.take();
            std::snprintf(line,sizeof line,"Scene pipeline %u. Slots %u. Captures armed %u, sealed %u, published %u, replaced %u, picked up on signal %u. In flight mean %.2f peak %u. Mean/peak ms draw %.2f/%.2f, GPU %.2f/%.2f, pickup %.2f/%.2f over %u timed, decode %.2f/%.2f, queue %.2f/%.2f, upload %.2f/%.2f, adopt %.2f/%.2f over %u, of that the builder %.2f/%.2f.",
                windowStats.serial,drawsurvey::graphics().batch.slots(),flow.armed,flow.sealed,flow.published,flow.replaced,flow.exact,flow.flight,flow.peak,
                a.draw,h.draw,a.gpu,h.gpu,a.pickup,h.pickup,windowStats.timedImports,a.decode,h.decode,a.queue,h.queue,
                a.upload,h.upload,a.adopt,h.adopt,windowStats.adoptions,a.build,h.build);
            api->Log(LOGL_INFO,title,line);
            // "Submission" above is this xrEndFrame time. The OpenXR runtime
            // decides how long that call blocks, our drawing does not.
            const auto& w=windowStats;
            std::snprintf(line,sizeof line,"Frame steps %u. Mean/peak ms waiting for display %.2f/%.2f, begin %.2f/%.2f, prepare %.2f/%.2f, record eyes %.2f/%.2f (headset images %.2f/%.2f, flush %.2f/%.2f), blocked in xrEndFrame %.2f/%.2f. Held for a new scene %u times, longest %.2f ms. Pairs that drew new shader programs %u (%u programs), their flush %.2f/%.2f, peak flush of all other pairs %.2f.",
                w.serial,w.wait.mean,w.wait.peak,w.begin.mean,w.begin.peak,w.prepare.mean,w.prepare.peak,w.eyes.mean,w.eyes.peak,
                w.acquire.mean,w.acquire.peak,w.flush.mean,w.flush.peak,w.submit.mean,w.submit.peak,w.heldPairs,w.maxHeld,
                w.firstUse.pairs,w.firstUse.programs,w.firstUse.mean(),w.firstUse.peak,w.firstUse.other);
            api->Log(LOGL_INFO,title,line);
            {
                const auto& b=w.beat;
                std::snprintf(line,sizeof line,"Rhythm %u. From pair to pair in ms, mean / slow tenth, by place after a new world: first %.1f/%.1f (%u), second %.1f/%.1f (%u), third %.1f/%.1f (%u), later %.1f/%.1f (%u). The last one before a new world %.1f/%.1f (%u).",
                    w.serial,b[0].mean,b[0].slow,b[0].count,b[1].mean,b[1].slow,b[1].count,b[2].mean,b[2].slow,b[2].count,
                    b[3].mean,b[3].slow,b[3].count,b[4].mean,b[4].slow,b[4].count);
                api->Log(LOGL_INFO,title,line);
            }
            if(w.calls.draws) {
                DriverCalls::text(line,sizeof line,w.serial,w.calls,w.intervals);
                api->Log(LOGL_INFO,title,line);
            }
            if(apart.active && apart.serial) {
                std::snprintf(line,sizeof line,"Head thread %u. Headset %.1f pairs/s, world %.1f pairs/s at %ux%u, age %.1f ms. GPU ms headset %.2f, world %.2f. Missed refreshes %u, extra room %u.",
                    apart.serial,apart.shown,apart.world,apart.size.eye[0].width,apart.size.eye[0].height,apart.ageMs,
                    apart.warpMs,apart.gpuMs,apart.missed,apart.ease);
                api->Log(LOGL_INFO,title,line);
            }
            // Only the order and its times (LateImage.h, only by explicit request for this build).
            if(const auto& o=display.imageOrder;o.oldPairs || o.newPairs) {
                std::snprintf(line,sizeof line,"Image order %u. %s, block %u, pairs old %u new %u, changes %u%s%s%s, world %u, blocks ended early %u. Pairs/s %.2f, period %.2f ms, at the headset image %.2f ms.",
                    windowStats.serial,o.order(),o.block,o.oldPairs,o.newPairs,o.changes,o.alternates?", alternating":"",
                    o.failed?", the new order failed and is off":"",o.background?", background":"",o.width,o.ended,
                    windowStats.elapsedMs>0?1000.*windowStats.intervals/windowStats.elapsedMs:0.,
                    windowStats.intervals?windowStats.elapsedMs/windowStats.intervals:0.,display.gpuParts.ms[GpuParts::headsetImage]);
                int n=int(std::strlen(line));
                n+=std::snprintf(line+n,sizeof line-size_t(n)," Pictures of an eye %u, taken",o.images);
                for(unsigned i=0;i<std::min(o.images,LateImage::Window::most);++i) n+=std::snprintf(line+n,sizeof line-size_t(n),"%c%u",i?'/':' ',o.taken[i]);
                std::snprintf(line+n,sizeof line-size_t(n),", the same one again after %u at the earliest.",o.apart);
                api->Log(LOGL_INFO,title,line);
            }
            {
                auto& use=estimateUse;
                const auto take=[](std::atomic<uint32_t>& n) {return n.exchange(0,std::memory_order_relaxed);};
                const unsigned fresh=take(use.fresh),again=take(use.again),read=take(use.read);
                unsigned t[EstimateUse::turns];
                for(unsigned i=0;i<EstimateUse::turns;++i) t[i]=take(use.turned[i]);
                if(fresh) {
                    std::snprintf(line,sizeof line,"Light estimates. Pairs that made them for a new scene %u, again within it %u, read them %u. Later pairs by degrees turned since the scene's first pair, under 1/2/3/5/8/more: %u/%u/%u/%u/%u/%u.",
                        fresh,again,read,t[0],t[1],t[2],t[3],t[4],t[5]);
                    api->Log(LOGL_INFO,title,line);
                }
            }
#endif
            {
                auto& use=scenery::lightCounts;
                const unsigned records=use.recorded.exchange(0),reads=use.reprojected.exchange(0);
                const unsigned paused=use.paused.exchange(0),blocked=use.bypassed.exchange(0);
                const auto sample=use.probes.exchange(0);
                // Include an unmodified baseline for comparisons. A missing
                // report is never proof of a window with zero cache traffic.
#ifdef GW2VR_PLAYER_RELEASE
                (void)records; (void)paused; (void)blocked;
#else
                if(labControl.walking() || records || reads || blocked || paused || settings.sceneryLighting) {
                    std::snprintf(line,sizeof line,"Scenery light %u. Requested %u, active %u, first eyes recorded %u, reprojected %u, auto direct %u, bypassed %u, accepted per mille %d over %u probes, resident %u MiB.",
                        windowStats.serial,settings.sceneryLighting,unsigned(lab::lightingRate.load()),
                        records,reads,paused,blocked,use.coverage(sample),use.count(sample),use.residentMiB.load());
                    api->Log(LOGL_INFO,title,line);
                }
#endif
                const auto c=labControl.pacing.take();
                if(labControl.walking() && !labControl.mapPaused && display.worldReady) {
                    sceneryFeedback.select(settings.sceneryPace,settings.sceneryLighting);
                    sceneryFeedback.sample(GetTickCount64(),c.observed,c.deferred,reads,use.coverage(sample));
                } else sceneryFeedback={};
#ifndef GW2VR_PLAYER_RELEASE
                if(c.observed) {
                    std::snprintf(line,sizeof line,"Quiet scenes %u. Rate %u, posts %u, settled %u, skips %u, interrupted %u, latest %u.",
                        windowStats.serial,unsigned(labControl.pace),c.observed,c.settled,c.deferred,c.interrupts,c.longestMs);
                    api->Log(LOGL_INFO,title,line);
                }
#endif
            }
#if !defined(GW2VR_PLAYER_RELEASE) || defined(GW2VR_MOTION_AUDIT)
            if(const auto& parts=display.gpuParts;parts.pairs) {
#ifdef GW2VR_PLAYER_RELEASE
                char line[1024]{};
#endif
                int n=std::snprintf(line,sizeof line,"GPU parts %u. Mean ms per pair over %u, priority %d.",windowStats.serial,parts.pairs,display.gpuPriority);
                for(unsigned i=0;i<GpuParts::limit && n>0 && n<int(sizeof line)-32;++i) if(parts.ms[i]>=.02f)
                    n+=std::snprintf(line+n,sizeof line-n," %s %.2f",GpuParts::names[i],parts.ms[i]);
                api->Log(LOGL_INFO,title,line);
                float mean=0,quiet=0;
                for(unsigned i=0;i<GpuParts::limit;++i) {mean+=parts.ms[i];quiet+=parts.quiet[i];}
                n=std::snprintf(line,sizeof line,"GPU parts quiet %u. Cheapest pair per stage, sum %.2f of mean %.2f ms. Per pair, by how often each ran, %.2f ms.",windowStats.serial,quiet,mean,parts.perPair());
                for(unsigned i=0;i<GpuParts::limit && n>0 && n<int(sizeof line)-32;++i) if(parts.quiet[i]>=.02f)
                    n+=std::snprintf(line+n,sizeof line-n," %s %.2f",GpuParts::names[i],parts.quiet[i]);
                api->Log(LOGL_INFO,title,line);
#if defined(GW2VR_LAB) && defined(GW2VR_RIG)
                if(const auto solid=SolidCount::report();!solid.empty()) api->Log(LOGL_INFO,title,solid.c_str());
#endif
            }
#endif
#ifndef GW2VR_PLAYER_RELEASE
            if(const auto& m=windowStats.evidence.motion;m.pairs) {
                const auto used=drawsurvey::graphics().batch.substitutes();
                std::snprintf(line,sizeof line,"Character motion %u. Moved between poses on %u pairs, parts per pair %.1f, with the seat %.1f, not paired %u. Largest carry %.2f m, mean blend %.0f ms. Polished parts kept / missed %u/%u, simplified %u.",
                    windowStats.serial,m.pairs,float(m.blended)/m.pairs,float(m.seated)/m.pairs,m.snapped,m.carry,m.span/m.pairs,
                    used.polished,used.missed,used.simple);
                api->Log(LOGL_INFO,title,line);
                if(used.missed) {
                    char losses[200];used.losses(losses,sizeof losses);
                    std::snprintf(line,sizeof line,"Own material missed %u. Tries by the input that could not be copied: %s.",windowStats.serial,losses);
                    api->Log(LOGL_INFO,title,line);
                }
                if(used.simple) {
                    char causes[200];used.causes(causes,sizeof causes);
                    std::snprintf(line,sizeof line,"Simplified materials %u. Draws by the reason their own program was refused: %s.",windowStats.serial,causes);
                    api->Log(LOGL_INFO,title,line);
                }
                // What keeps the gliding from a part of his: it shows the new pose
                // at once while the rest of him is still on the way there.
                if(unsigned n=m.alone+m.stopped;true) {
                    for(unsigned w:m.why) n+=w;
                    if(n) {
                        std::snprintf(line,sizeof line,"Player gliding %u. Parts of his that did not glide into a new pose: new %u, size %u, no place %u, far %u, turned %u, joints %u, cloth size %u, cloth far %u. Left alone %u, poses where one stopped all %u, by the same reasons %u/%u/%u/%u/%u/%u/%u/%u.",
                            windowStats.serial,m.why[0],m.why[1],m.why[2],m.why[3],m.why[4],m.why[5],m.why[6],m.why[7],m.alone,m.stopped,
                            m.halt[0],m.halt[1],m.halt[2],m.halt[3],m.halt[4],m.halt[5],m.halt[6],m.halt[7]);
                        api->Log(LOGL_INFO,title,line);
                    }
                }
            }
            if(const auto& m=windowStats.evidence.motion;m.sampled) {
                const auto& s=m.spread;const auto& p=windowStats.evidence.parts;
                std::snprintf(line,sizeof line,"Player parts %u. Per eye %.1f, with a new pose %.1f, moved with the scene %.1f. Largest split %.3f m, seat out of reach %u, CPU %.2f ms. Body sway %.3f m, on the pivot %.3f m. Sorted %u of %u nearby draws, new %u, without a place %u. Measured %u pairs, %u eyes.",
                    windowStats.serial,m.perEye(s.parts),m.perEye(s.bound),m.perEye(s.riding),s.split,m.refused,m.cpuPerPair(),m.sway[0]/std::max(1u,m.swayed),m.sway[1]/std::max(1u,m.swayed),p.members,p.close,p.fresh,p.unplaced,m.sampled,m.eyes);
                api->Log(LOGL_INFO,title,line);
            }
            if(const auto& s=windowStats.evidence.motion.shown;s.pairs) {
                std::snprintf(line,sizeof line,"Player motion %u. Smoothing on for %u of %u pairs. Shown at an age of %.0f ms, p90 %.0f, newest pose %.0f. Speed deviation %.2f, pictures without motion %u of %u.",
                    windowStats.serial,s.smooth,s.pairs,s.age/s.pairs,s.p90(),s.newest/s.pairs,s.deviation(),s.repeated,s.steps);
                api->Log(LOGL_INFO,title,line);
            }
            if(const auto lane=drawsurvey::graphics().batch.animation().journal().take(CameraTrack::now());lane.total() || lane.dispute.count) {
                const int head=std::snprintf(line,sizeof line,"Player frames %u. ",windowStats.serial);
                lane.describe(line+head,sizeof line-head);
                api->Log(LOGL_INFO,title,line);
                if(lane.dispute.count) {lane.explain(line+head,sizeof line-head);api->Log(LOGL_INFO,title,line);}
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
            if(const auto card=cardLedger.take();card.pictures>1 || card.pairs+card.missedPairs) {
                char text[960];
                card.describe(text,sizeof text,windowStats.serial);
                api->Log(LOGL_INFO,title,text);
            }
            const auto& e=windowStats.evidence;
            const auto& f=e.fit;
            std::snprintf(line,sizeof line,"Scene evidence %u. Rigid %u, matrices %u, global votes %u, local votes %u, agreed scenes %u, corrected %u, peak %.4f m %.4f deg, disputed %u, withheld %u. Scenery observations %u, confirmed %u, retired %u, missing outside view %u, retained %u, before angle threshold %u. Wide views stable %u, absent %u, replayed %u. Texture transfers %u, sharper %u, staged %u, pressure frames %u.",
                windowStats.serial,f.examined,f.matrices,f.absolute,f.relative,e.supported,f.corrected,f.displacement,f.degrees,f.conflict,f.withheld,
                e.candidates,e.confirmed,e.retired,e.missing,e.held,e.early,e.stationary,e.absent,e.replayed,e.blockViews,e.sharper,e.fallback,e.pressured);
            api->Log(LOGL_INFO,title,line);
            if(const auto& h=e.pressure;h.scenes) {
                std::snprintf(line,sizeof line,"Rolling scenery %u. Scenes %u, limit MiB %u to %u, peak charged MiB %u, above 512 on %u. Refused slots / records / memory only %u/%u/%u.",
                    windowStats.serial,h.scenes,h.low,h.high,h.peak,h.extended,h.slots,h.records,h.memory);
                api->Log(LOGL_INFO,title,line);
            }
            if(e.kept.scenes) {
                std::snprintf(line,sizeof line,"Kept scenery %u. Scenes %u. Most surfaces %u, most memory %u MiB. Added %u, gone %u, dropped for space %u.",
                    windowStats.serial,e.kept.scenes,e.kept.most,e.kept.mib,e.kept.added,e.kept.gone,e.kept.evicted);
                api->Log(LOGL_INFO,title,line);
            }
            if(const auto& n=lab::outlineCounts;n[0].load() || n[6].load()) {
                char line[320];
                std::snprintf(line,sizeof line,"Outline under the pointer, since the start: scenes measured %u, line taken off in %u, eyes given their own %u. Last figure: %u marked pixels, %u explained by its draws, %u draws labelled per eye. Failures %u.",
                    n[0].load(),n[1].load(),n[2].load(),n[3].load(),n[4].load(),n[5].load(),n[6].load());
                api->Log(LOGL_INFO,title,line);
            }
            if(const auto smoothed=lab::edgesSmoothed.load(),refused=lab::edgesRefused.load();smoothed || refused) {
                std::snprintf(line,sizeof line,"Edges %u. Eye pictures smoothed since the start %llu, of them before enlarging %llu, refused %llu.",
                    windowStats.serial,smoothed,lab::edgesBeforeEnlarging.load(),refused);
                api->Log(LOGL_INFO,title,line);
            }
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
                if(keptLimit(settings.level().leastKept)>0) {
                    static unsigned long long before=0;
                    const auto leftOut=keptLeftOut.load();
                    std::snprintf(line,sizeof line,"Small kept scenery %u. Left out in this window %llu draws, since the start %llu.",
                        windowStats.serial,leftOut-before,leftOut);
                    before=leftOut;
                    api->Log(LOGL_INFO,title,line);
                }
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
            if(drawsurvey::Graphics::active()) {
                const auto directory=drawsurvey::graphics().batch.directoryUsage();
                std::snprintf(line,sizeof line,"Programs %u. VS creation calls %lu, distinct vertex / pixel / layout %zu/%zu/%zu, shared bindings %u, storage %.1f MiB, refused %u.",
                    windowStats.serial,drawsurvey::inspected.load(),directory.vertex,directory.pixel,directory.layout,
                    directory.aliases,double(directory.bytes)/1048576.,directory.refused);
                api->Log(directory.refused?LOGL_WARNING:LOGL_INFO,title,line);
            }
            if(const auto &l=e.inputs.eye[0],&r=e.inputs.eye[1];windowStats.intervals && (l.draws || r.draws)) {
                // Per pair. Direct draws have no geometry shader between the
                // game's vertices and the eye.
                const float n=float(windowStats.intervals);
                std::snprintf(line,sizeof line,"Eye draws %u. Draws / direct / geometry shader / retained / effects L %.0f/%.0f/%.0f/%.0f/%.0f R %.0f/%.0f/%.0f/%.0f/%.0f. Thousand indices L %.0f R %.0f. Recording ms mean/peak L %.2f/%.2f R %.2f/%.2f. Whole eye copies made / avoided L %.1f/%.1f R %.1f/%.1f.",
                    windowStats.serial,l.draws/n,l.direct/n,l.geometry/n,l.retained/n,l.late/n,
                    r.draws/n,r.direct/n,r.geometry/n,r.retained/n,r.late/n,
                    double(l.indices)/n*.001,double(r.indices)/n*.001,l.record/n,l.peak,r.record/n,r.peak,l.copies/n,l.saved/n,r.copies/n,r.saved/n);
                api->Log(LOGL_INFO,title,line);
            }
            if(!lensReported && display.lensMask[0].result!=LensReport::Waiting && display.lensMask[1].result!=LensReport::Waiting) {
                lensReported=true;
                const auto& m=display.lensMask;
                // -1: that form was not asked for (the visible mesh was there, or no extension).
                const auto n=[&](unsigned eye,unsigned kind) {
                    return m[eye].given[kind]==LensReport::notAsked?-1:int(m[eye].given[kind]);
                };
                std::snprintf(line,sizeof line,"Lens mask. Left %s, %.1f%% of the picture. Right %s, %.1f%%. Made from the %s / %s. Points the headset software gave as visible mesh, outline, hidden mesh: L %d, %d, %d R %d, %d, %d.",
                    LensReport::text(m[0].result),100.f*m[0].share,LensReport::text(m[1].result),100.f*m[1].share,
                    LensReport::from(m[0].kind),LensReport::from(m[1].kind),
                    n(0,0),n(0,1),n(0,2),n(1,0),n(1,1),n(1,2));
                api->Log(LOGL_INFO,title,line);
            }
            if(display.projected && display.worldSize.eye[0].valid()) {
                std::snprintf(line,sizeof line,"Stereo targets %u. World %u x %u, display %u x %u, adaptive %u. Lighting coverage %.1f%%.",
                    windowStats.serial,display.worldSize.eye[0].width,display.worldSize.eye[0].height,
                    display.width,display.height,settings.adaptiveWorld?settings.dynamicLevel:0u,100.f*display.lensCoverage);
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
#endif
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
            lensReported=false;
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
        labControl.pace=scenery::SceneryCadence::rate(settings.sceneryPace);
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope controlClock(PostCost::Control);
#endif
        labControl.tick(api,inWorld || (xr.capturing() && labControl.walking()),inWorld && display.worldReady,
                        xr.takeRendererChange());
#ifdef GW2VR_TEST_POST_COST
        controlClock.finish();
#endif
        xr.selectGeometry(labControl.wantsGeometry());
        auto& head=labControl.headInput;
        // The source picture and a newly observed world must agree. In
        // particular the geometry renderer can be completely cold here.
        const auto route=DepthOrbitRoute::match(Mode(settings.mode),labControl.wantsGeometry(),
            inWorld && !settings.demo && !stopping,
            projected && display.worldReady && !display.stage && !display.asleep &&
            phase.phase()==Phase::World && !labControl.overlayThisPost && !labControl.mapPaused &&
            labControl.worldThisPost && labControl.worldId.valid() && labControl.worldId.gameInput &&
            panelCapture.layers()==PanelLayers::None && xr.bridge.pickSource().depth && gameWindow,
            display.orbitPicture,GetTickCount64(),xr.bridge.generation(),labControl.lastWorld);
        const bool pausedTheater=head.theater() && DepthOrbitRoute::parked(Mode(settings.mode),
            labControl.wantsGeometry(),xr.capturing() && !settings.demo && !stopping,settings.immersive);
        if(route.selected && !head.theater())head.automaticAim(true);
        else if(!route.selected && head.theater() && !pausedTheater)head.stop();
        // Ending a capture must release the drag. On an automatic restart
        // restore the mode, never the old drag or its queued motion.
        if(!head.autoAim() && labControl.walking() && !labControl.closed) applyTurning();
        head.depthCamera(settings.depthCamera());
        const auto cameraMode=validMode(settings.mode);
        const auto elevation=elevationRoute(cameraMode,settings.horizontal);
        head.levelMouse(!head.theater() && interceptVertical(elevation));
        head.splitSteering(!head.theater() && settings.arrowTurn,settings.turnSensitivity);
        axis::hand.pace.speed=settings.cursorSpeed*.01f;
        axis::choose(settings.menuGuard,settings.aimSettle);
        axis::ringHold.enabled=settings.aimHold;
        if(!route.selected)head.heading(xr.bridge.deskHeading());
        // A real camera drag over the world resumes play even if Settings
        // was left open. Do not close a panel while a widget owns the mouse.
        if(visible && projected && labControl.walking() && inWorld && !labControl.mapPaused &&
           !ImGui::GetIO().WantCaptureMouse && !ImGui::GetIO().WantTextInput &&
           !axis::orbitWindow.load() && axis::active(axis::gameWindow) && axis::hidden() &&
           axis::held(VK_RBUTTON) && !axis::held(VK_LBUTTON)) visible=false;
        HWND axisWindow=nullptr;
        // Arm on the selected walking session. A single late XR pair or
        // temporarily missing avatar must not release the game pitch lock.
        const auto& mouseIO=ImGui::GetIO();
        const bool menuMouse=visible || mouseIO.WantCaptureMouse || mouseIO.WantTextInput;
        const bool theaterHand=theaterMouse.use(route,gameWindow && !menuMouse &&
            GetForegroundWindow()==gameWindow && !display.stage && !display.asleep &&
            phase.phase()==Phase::World && !labControl.overlayThisPost && !labControl.mapPaused &&
            panelCapture.layers()==PanelLayers::None,xr.bridge.generation(),GetTickCount64());
        const bool overMenu=menuMouse && windowsEnabled() && settings.worldCursor && projected && labControl.currentPair();
        if((settings.horizontal || head.handsFree() || overMenu || elevation==ElevationRoute::Native) && inWorld && labControl.walking() && lab::followAvatar &&
           !labControl.mapPaused && (!mouseIO.WantTextInput || overMenu) &&
           api->SwapChain && GetTickCount64()-labControl.lastWorld<400) {
            DXGI_SWAP_CHAIN_DESC desc{};
            if(SUCCEEDED(static_cast<IDXGISwapChain*>(api->SwapChain)->GetDesc(&desc))) axisWindow=desc.OutputWindow;
        }
        // A map, character screen, loading card and the Depth theater have
        // normal client coordinates. Let the desktop hand cross the rim
        // without arming the game's steering or its terrain targeting.
        bool sheet=false;
#ifndef GW2VR_EYE_AUDIT
        const bool roomButton=display.passthrough && settings.immersive && settings.cursor &&
            theaterMode(Mode(settings.mode)) && !labControl.wantsGeometry() && projected && !display.stage;
        sheet=gameWindow && xr.capturing() && !settings.demo && (roomButton || windowsEnabled() || (settings.controllerRay && (controllers.available || controllers.sheetHand.load()))) && settings.worldCursor &&
            (display.stage || (!labControl.wantsGeometry() && projected) || phase.phase()==Phase::Map ||
             panelCapture.layers()!=PanelLayers::None);
        if(sheet)axisWindow=gameWindow;
#endif
        if(theaterHand) {axisWindow=gameWindow;sheet=false;}
        const bool arming=axisWindow && !axis::gameWindow.load();
        axis::menuPointer=axisWindow && (overMenu || sheet);
        axis::worldPointer=theaterHand || (!sheet && axisWindow && projected && labControl.currentPair() &&
            head.autoAim() && settings.worldCursor && !menuMouse);
        axis::enableFor(axisWindow,sheet,theaterHand);
        // Only our own host can route the physical Settings mouse and the
        // virtual free-look drag independently. Keep the game pick off in
        // this mode. Map, loading and text input remain exclusive.
        const bool concurrent=axis::settingsCamera(visible && !sheet && projected && labControl.currentPair() &&
            head.autoAim() && settings.immersive && !settings.demo && !mouseIO.WantTextInput ? axisWindow:nullptr,
            mouseIO.WantCaptureMouse);
        const bool exclusiveMenu=visible && !concurrent;
        auto cameraTuning=settings.playerCamera();
        const bool liveCamera=settings.immersive && !settings.demo && !stopping && labControl.walking() &&
            labControl.wantsGeometry() && !labControl.pendingStart;
        const bool acceptTilt=liveCamera && !sheet && !route.selected && !menuMouse && axisWindow &&
            axis::active(axisWindow) && projected && !display.stage && !display.asleep &&
            phase.phase()==Phase::World && !labControl.mapPaused && labControl.worldId.gameInput &&
            !axis::surface.away() && !axis::settleDue && !axis::actions.current(axisWindow,GetTickCount64());
        // Protect a level pan even when a late picture, cursor action or
        // overlay temporarily revokes tilt. Never filter a theater sheet.
        const bool filterDrag=liveCamera && !sheet && !route.selected && axisWindow &&
            axis::target && axis::messages && !theaterMode(cameraMode);
        axis::level=!sheet && !route.selected && (interceptVertical(elevation) || filterDrag);
        axis::tiltRoute.set(cameraMode,labControl.worldId.map,
            filterDrag && acceptTilt ? elevation : ElevationRoute::Theater);
        recoverPitch(cameraMode,settings.horizontal && inWorld && !settings.demo && !stopping,
            acceptTilt && display.worldReady && panelCapture.layers()==PanelLayers::None);
        const auto tilt=mousePitch.update(axis::pitchCounts,cameraMode,labControl.worldId.map,
            liveCamera?elevation:ElevationRoute::Theater,acceptTilt,GetTickCount64(),
            settings.turnSensitivity,cameraTuning.degrees);
        cameraTuning.drag=tilt.degrees;
        head.orbitResponse(settings.depthOrbitSensitivity,cameraTuning);
        // Menu lifetime belongs to the painted HUD, not to successful
        // terrain picks. Check before the first possible camera press.
        if(settings.menuGuard && !sheet && axisWindow && (theaterHand ||
           (settings.gameHud && labControl.wantsGeometry())) && wantsHud() && GetForegroundWindow()==axisWindow){
            const auto now=GetTickCount64();
            axis::popup.observe(hud.current(now,xr.bridge.generation()).layout,now);
        } else if(settings.menuGuard) {
            axis::popup.leave();
        }
        // Use exactly the same route for the clear-world retry below.
        const auto steerFrame=[&] {
            if(head.theater())head.theaterTick(api,route,!theaterHand || axis::surface.away());
            else labControl.steer(api,projected,settings.lockHeading && settings.desk,exclusiveMenu);
        };
        steerFrame();
        if(api->Log && (head.on() || reportedHead) && (reportedHead!=head.on() || reportedHeadState!=head.message())) {
            reportedHeadState=head.message();
            reportedHead=head.on();
            api->Log(LOGL_INFO,title,reportedHeadState);
        }
        const bool canAim=axis::worldPointer && labControl.worldId.gameInput;
#ifdef GW2VR_FRAME_AUDIT
        auto menuBlock=[&]() -> const char* {
            if(concurrent || !visible)return head.message();
            if(!axisWindow)return "No axis window";
            if(!head.autoAim())return "No auto aim";
            if(!settings.immersive || settings.demo)return "Flat";
            if(mouseIO.WantTextInput)return "Text input";
            if(!axis::panelInput.widget)return "Missing host";
            if(axis::gameWindow.load()!=axisWindow)return "Changed client";
            if(!axis::active(axisWindow))return "Background";
            if(!axis::messages || !axis::target)return "Missing input route";
            if(axis::hidden() && axis::orbitWindow.load()!=axisWindow)return "No cursor";
            if(!axis::hand.engaged())return "No hand";
            return "No registration";
        };
        menuTest.step(inWorld && projected && labControl.walking() && labControl.currentPair() && !labControl.mapPaused,
                      visible,concurrent,mouseIO.WantCaptureMouse,head.tracking(),xr.bridge.deskHeading(),
                      int(settings.cameraOrigin),settings.renderScale,api->DataLink_Get?api->DataLink_Get(DL_MUMBLE_LINK):nullptr,
                      menuBlock());
#endif
        if(axis::actions.gameplay.exchange(canAim) && !canAim)axis::actions.clear();
        axis::pickFrame(axisWindow,GetTickCount64());
        const bool zoomInput=!route.selected && !sheet && projected && !ImGui::GetIO().WantCaptureMouse &&
            !ImGui::GetIO().WantTextInput && axis::active(axisWindow);
        const auto wheel=axis::wheelAt.exchange(0);
        const auto orbit=labControl.currentOrbit;
        const bool fitted=!settings.cameraOrigin && !settings.isTrueDepth();
        const bool zoomReady=labControl.updateZoom(fitted,zoomInput,wheel);
        if(!labControl.walking() || !fitted) zoomReport={};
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
        reportHudPath();
        const unsigned learned=drawsurvey::graphics().batch.autoLearnedShapes();
        if(api->Log && projected && labControl.walking() && lab::shown &&
           GetTickCount64()-lastCoverage>10000) {
            const auto s=lab::surfaceReport.load();
            if(s.id && s.id==lab::shown.load()) {
                lastCoverage=GetTickCount64();
                char msg[1024];
                if(wantsHud()) {
                    const auto c=hud.counts();
                    snprintf(msg,sizeof msg,"True VR interface. HUD %u, UI %u, submitted %u, masks %u, ready %u, rejected %u, frames with labels %u, maximum simultaneous labels %u. Native range quads %u, placed %u. Compass frames %u, dark source %u. Modals %u, max decode age %u ms. Newer packets queued %u, advanced %u, fallback %u, busy writer %u.",
                        c.hud,c.ui,c.submitted,c.masks,c.ready,c.rejected,c.withLabels,c.mostLabels,c.quads,c.nativeLabels,c.compasses,c.darkCompasses,
                        c.modals,c.maxDecode,xr.bridge.hudQueued.load(),xr.bridge.hudAdvanced.load(),xr.bridge.hudFallback.load(),xr.bridge.busyWriter.load());
                    api->Log(LOGL_INFO,title,msg);
                    snprintf(msg,sizeof msg,"HUD depth. Frames with menus %u, confirmations %u, most simultaneous panels %u. Changed window targets %u. Window reads deferred %u.",
                        c.raisedMenus,c.raisedDialogs,c.maxStack,c.noOwner,c.windowBusy);
                    api->Log(LOGL_INFO,title,msg);
                    snprintf(msg,sizeof msg,"HUD controls. Checked windows %u, missed %u. Globes %u, compass symbols %u, active tabs %u, slots %u.",
                        c.lateWindows,c.lostWindows,c.accent[HudDetail::Globe],c.accent[HudDetail::Marker],
                        c.accent[HudDetail::Tab],c.accent[HudDetail::Item]);
                    api->Log(LOGL_INFO,title,msg);
                    if(c.modals || c.dialogs.plainShape){
                        const auto& proof=c.dialogs;
                        snprintf(msg,sizeof msg,"Dialog depth. Shape %u, tiles %u. Flat primary %u, missing list %u, page %u, shape %u, bounds %u, ink %u. Drops %u, one-frame dips %u."
                            " Late lists %u, framed decisions with veil %u, without %u. Flat at entry %u, prior unknown %u.",
                            proof.byShape,proof.byTiles,proof.primary,proof.missing,proof.page,proof.shape,
                            proof.bounds,proof.ink,proof.dropped,proof.oneFrame,proof.listed,proof.dimmedShape,
                            proof.plainShape,proof.flatEntry,proof.flatUnknown);
                        api->Log(LOGL_INFO,title,msg);
                    }
                    snprintf(msg,sizeof msg,"Nameplates. Early passes %u, isolated %u, stabilized %u, grouped %u, tall %u, thin %u, later rows below %u, covered %u, largest width %u and height %u. Individual text runs %u/%u."
                        " Text hidden by the game %u, partly hidden about %u, same place twice %u, across left %u top %u right %u bottom %u, without letters %u. Draws over the limit %u, after both runs %u. Rejected faded %u, layout %u, range %u, shape %u, size %u, digit %u. Loose ink %u. Layouts replaced %u, expired %u, refreshes without one %u.",
                        c.namePasses,c.isolated,c.tracked,c.groups,c.tall,c.strips,c.neighbours,c.underlays,c.maxWidth,c.maxHeight,c.lettering,c.textRuns,
                        c.hiddenText,c.coveredText,c.duplicates,c.border[0],c.border[1],c.border[2],c.border[3],c.unpaged,c.overLimit,c.lateNames,
                        c.rejects[1],c.rejects[2],c.rejects[3],c.rejects[4],c.rejects[5],c.rejects[6],c.looseInk,c.replaced,c.expired,HudDraw::without.load());
                    api->Log(LOGL_INFO,title,msg);
                    snprintf(msg,sizeof msg,"Label detail. Health fills %u, attached to text %u. Combat glyphs %u, grouped into %u hits with %u glyphs placed. Resumed passes %u. Matched views %u, corrected %u, steadied by names %u. Text trails picture by %u%% of a frame.",
                        c.bars,c.attached,c.digits,c.numbers,c.placedDigits,c.resumed,c.matchedViews,c.correctedViews,c.registeredViews,c.textLagPercent);
                    api->Log(LOGL_INFO,title,msg);
                    const auto& v=c.camera;
                    snprintf(msg,sizeof msg,"Label cameras. Unmatched at decode with no ticket %u, no result yet %u. Reported misses (may overlap) scene %u, pose unavailable %u, few matrices %u, weak vote %u, scale %u, different %u, conflicting %u. Confirmed by slot reuse %u of %u.",
                        v.absent,v.quiet,v.scene,v.invalid,v.sparse,v.split,v.scale,v.different,v.conflict,v.late,v.checked);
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
                {
                    const auto& r=s.markRefused;
                    snprintf(msg,sizeof msg,"Ground marks %u. Draws %u in %u runs, read %u. Blended draws without a depth test refused for target %u, view %u, vertex program %u, no scene depth in shader %u, depth input %u, camera %u, too many runs %u, copy %u. Private pictures made since the start %u.",
                        s.id,s.markDraws,s.markRuns,s.marksRead,r[vr::GroundMarks::Target],r[vr::GroundMarks::View],
                        r[vr::GroundMarks::Vertex],r[vr::GroundMarks::Program],r[vr::GroundMarks::DepthInput],
                        r[vr::GroundMarks::Camera],r[vr::GroundMarks::Limit],r[vr::GroundMarks::Copy],s.picturesMade);
                    api->Log(LOGL_INFO,title,msg);
                    // An effect the eyes lack left this chain somewhere: the figure
                    // that rises with the effect and is not followed by "taken" names it.
                    const auto& e=s.effectsPath;
                    snprintf(msg,sizeof msg,"See-through draws %u. Tested %u. Left out for another target %u, comparison or stencil %u, blend %u, raster state or depth bias %u. State that can be drawn again %u, of them with a pixel program that can %u, taken %u, drawn in the eyes %u.",
                        s.id,s.effectsTested,e[0],e[1],e[2],e[3],e[4],e[5],s.effectsStaged,s.effectsRendered);
                    api->Log(LOGL_INFO,title,msg);
                    // In the game's ordered mode the see-through draws do not pass the
                    // gate counted above; this is the route they really take.
                    snprintf(msg,sizeof msg,"See-through surfaces %u. Candidates %u, staged %u, ready %u, drawn in the eyes %u.",
                        s.id,s.surfaceCandidates,s.surfaceStaged,s.surfaceReady,s.surfaceSubmitted);
                    api->Log(LOGL_INFO,title,msg);
                    // The two ways an effect of the flat picture can still miss the
                    // eyes: turned away before it is a candidate, or drawn again by
                    // the add-on in place of the game's own paint.
                    const auto& away=s.surfaceRefused;
                    snprintf(msg,sizeof msg,"See-through fates %u. Turned away before the count for shape %u, depth comparison %u, another target %u, no blend %u, part of the picture %u, generated or outlined %u. Of those ready: drawn again by the add-on %u, kept as the game painted them for blend %u, no material %u, no link %u. Blended sheets that write depth, taken in as see-through %u.",
                        s.id,away[SurfaceRefusal::Shape],away[SurfaceRefusal::Comparison],away[SurfaceRefusal::Target],
                        away[SurfaceRefusal::Unblended],away[SurfaceRefusal::View],away[SurfaceRefusal::Generated],
                        s.nativeReady,s.stateFallback,s.materialFallback,s.linkFallback,away[SurfaceRefusal::Writers]);
                    api->Log(LOGL_INFO,title,msg);
                }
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
                        snprintf(msg,sizeof msg,"Pointer actions. Starts %u, camera releases %u, hover updates %u, panel %u, unavailable %u, hand guards %u, delivered edges %u, hover mismatch %u, query hook %u, game polls %u, adjusted %u, submitted ring %u. Panel counts key edges, down and up. Key presses sent to the interface at the cursor's own pixel, by reason: a click there just before %u, a dialog open %u, interface drawn at the pixel %u, a faint cover there %u, neither of these there %u (a gap walled in by interface, or the picture changed since), unknown %u. Actions without direct window ink %u.",
                            a.starts.load(),a.releases.load(),a.refreshes.load(),a.panels.load(),a.unavailable.load(),
                            a.handGuards.load(),a.arrived.load(),a.mismatch.load(),unsigned(axis::readTarget!=nullptr),
                            a.polls.load(),a.corrected.load(),a.presented.load(),
                            a.panelWhy[1].load(),a.panelWhy[2].load(),a.panelWhy[3].load(),a.panelWhy[4].load(),a.panelWhy[5].load(),a.panelWhy[0].load(),a.panelWhy[6].load());
                        api->Log(LOGL_INFO,title,msg);
                    }
                    const auto& menu=axis::popup;
                    if(menu.armed || menu.inherited || a.freePolls || a.clickPolls) {
                        snprintf(msg,sizeof msg,"Right clicks. Watched for a menu %u, seen open %u, seen closed %u, head camera waited %u frames. Cursor polls during a click %u, free %u, moved to the hover %u. Already open on entry %u.",
                            menu.armed.load(),menu.opened.load(),menu.closed.load(),menu.paused.load(),
                            a.clickPolls.load(),a.freePolls.load(),a.hoverPolls.load(),menu.inherited.load());
                        api->Log(LOGL_INFO,title,msg);
                    }
                    if(const auto& ring=axis::ringHold;ring.armed) {
                        snprintf(msg,sizeof msg,"Ring holds. Skill keys that rested the camera %u, ended by a click %u, by the same key or Escape %u, camera starts held back %u.",
                            ring.armed.load(),ring.placed.load(),ring.repeated.load(),ring.refused.load());
                        api->Log(LOGL_INFO,title,msg);
                    }
                    if(const auto& k=axis::keyTap;k.keys) {
                        snprintf(msg,sizeof msg,"Key taps. Skill keys %u. The head camera waited for the key to come up %u times, it came up within %u ms %u times, keys held as a rule and not waited for %u.",
                            k.keys.load(),k.waited.load(),unsigned(axis::KeyTap::limit),k.released.load(),k.known.load());
                        api->Log(LOGL_INFO,title,msg);
                    }
                    if(castDrift.lag[0].count) {
                        const auto& n=castDrift.lag[0];const auto& f=castDrift.lag[1];
                        snprintf(msg,sizeof msg,"Cast camera. Casts %u, prediction %.2f frames of %.1f ms, held one frame %u, hurried %u. Aimed point against the next camera: median %.2f m %.2f deg, peak %.2f m %.2f deg. One later: median %.2f m %.2f deg, peak %.2f m %.2f deg.",
                            n.count,AimLead::share(settings.aimLead,switches::aimAhead.on(),castDrift.learned.value()),aimAhead.frameMs(),a.settled.load(),a.hurried.load(),
                            n.median(n.metres),n.median(n.degrees),n.peakMetres,n.peakDegrees,
                            f.median(f.metres),f.median(f.degrees),f.peakMetres,f.peakDegrees);
                        api->Log(LOGL_INFO,title,msg);
                        if(a.lowered || a.hidden || a.kept) {
                            snprintf(msg,sizeof msg,"Skill keys over a body. Sent to the ground under it %u, left where they were %u. Moves kept on the aimed ground %u. The last ground was %.1f m below (negative: none found within that depth).",
                                a.lowered.load(),a.hidden.load(),a.kept.load(),a.lastDrop.load());
                            api->Log(LOGL_INFO,title,msg);
                        }
                        if(const auto& b=castDrift.before;b.count) {
                            const auto& t=castDrift.turn[0];const auto& u=castDrift.turn[1];
                            snprintf(msg,sizeof msg,"Cast camera while it turned. Casts %u. The camera turned a median of %.2f deg in the frame before the key (peak %.2f). The pixel's camera against the next: median %.2f m %.2f deg, peak %.2f m. One later: median %.2f m %.2f deg, peak %.2f m.",
                                b.count,b.median(b.degrees),b.peakDegrees,t.median(t.metres),t.median(t.degrees),t.peakMetres,
                                u.median(u.metres),u.median(u.degrees),u.peakMetres);
                            api->Log(LOGL_INFO,title,msg);
                            if(const auto& q=castDrift.need[0];q.count) {
                                const auto& r=castDrift.need[1];const auto& m=castDrift.made;
                                snprintf(msg,sizeof msg,"Cast lead. Casts %u. In ms of the turn before the key: to meet the next camera the pixel's camera would have had to be a median of %.0f further ahead, to meet the one after %.0f. It was made %.0f ahead (as applied, the age of the camera report included). A game frame is %.1f. Learned from %u casts: %.2f of a game frame on top of that age.",
                                    q.count,q.median(q.metres),r.median(r.metres),m.median(m.metres),aimAhead.frameMs(),
                                    castDrift.learned.count,castDrift.learned.value());
                                api->Log(LOGL_INFO,title,msg);
                            }
                        }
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
#ifndef GW2VR_PLAYER_RELEASE
        if (survey.armed()) survey.finish(static_cast<IDXGISwapChain*>(api->SwapChain));
        if (watch.active()) watch.post(GetTickCount64());
#endif
        if (saveAfter && GetTickCount64() >= saveAfter) save();
        if (cleanup && !xr.active()) {
            xr.join();
#ifdef GW2VR_TEST_WINDOW_SHAPES
            const bool held=graphicsOwner.windowCopies.owner!=0;
            if(!audit::windowShapes.retire(graphicsOwner.windowCopies))return;
            if(held && api->Log) {
                char line[100];
                snprintf(line,sizeof line,"Window study retired. Take %u. XR joined, game bindings released.",samples);
                api->Log(LOGL_INFO,title,line);
            }
#endif
            xr.bridge.reset();
            cleanup = false;
            reportGraphicsFailure();
            device.Reset();
            auto status = xr.status();
            if (status.error && api->Log) api->Log(LOGL_WARNING, title, status.message.c_str());
        }
        // A new start waits here until the previous session has closed.
        if ((!start || xr.active()) && !xr.capturing()) {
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
#endif
#if defined(GW2VR_EYE_AUDIT) || defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_MAP_CHECK)
            fake::reset(adapter);
#endif
#if defined(GW2VR_LAB) && !defined(GW2VR_RIG)
            LateImage::trial(false);
#ifndef GW2VR_PLAYER_RELEASE
            orderTrial.prepare(file);
#endif
#endif
            xr.start(adapter, effectiveSettings());
            cleanup = true;
            return;
        }
        auto* info=api->DataLink_Get ?
            static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)) : nullptr;
#ifdef GW2VR_LAB
        const auto stack=panelCapture.layers();
        const auto hinted=labControl.gamePanel(!info || info->IsGameplay);
        const auto screen=panelFor(stack,phase.phase()==Phase::Map && !labControl.worldThisPost ?
                                    GamePanel::WorldMap : hinted);
        const bool hideWorld=screen!=GamePanel::Ordinary || labControl.withholdWorld(!info || info->IsGameplay);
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
        const bool onScreen=!settings.demo && (hideWorld || !settings.immersive);
        const bool worldPointer=!onScreen && labControl.walking() && labControl.currentPair() && projected;
        if(onScreen)pointer=settings.worldCursor || settings.cursor;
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
        if (pointer
#ifdef GW2VR_LAB
            || theaterHand
#endif
        ) {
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
                if(onScreen && settings.worldCursor)hasPoint=true; // Loading hides the hardware pointer, not the hand.
                if (worldPointer || theaterHand || axis::trackedHand(desc.OutputWindow)) hasPoint=axis::pointing(desc.OutputWindow,cursor,pt);
#endif
            }
            if (hasPoint) {
                RECT rc{};
                if (ScreenToClient(desc.OutputWindow, &pt) && GetClientRect(desc.OutputWindow, &rc) &&
                    PtInRect(&rc, pt) && rc.right && rc.bottom) {
#ifdef GW2VR_LAB
                    if(theaterHand && !hideWorld) {
                        const auto input=PointerInput::screen(xr.bridge.generation(),
                            (pt.x+.5f)/rc.right,(pt.y+.5f)/rc.bottom,travel);
                        axis::submitPointer(input,wantsHud()?hud.current(GetTickCount64(),input.generation).layout:nullptr);
                        axis::followTip(desc.OutputWindow);
                    } else if(worldPointer) registered=aimPixel(current.Get(),pt,rc,desc.OutputWindow,travel);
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
                    if(!waiting && pointer)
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
        if(!registered && (!theaterHand || hideWorld)) {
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
            } else releasePointer(concurrent || axis::trackedHand(axisWindow));
        }
        if(head.needsPatch() && concurrent && menuProbe.frame==ImGui::GetFrameCount() &&
           menuProbe.window==axisWindow) {
            axis::startOffset.store(menuProbe.offset);
            if(head.patch(menuProbe.clear)) steerFrame();
        } else if(head.needsPatch() && !concurrent) {
            POINT offset{};
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope patchClock(PostCost::Patch);
#endif
            const bool clear=xr.bridge.clearOrbitStart(back.Get(),&offset,&head.orbitSites());
#ifdef GW2VR_TEST_POST_COST
            patchClock.finish();
#endif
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
            if(head.patch(clear)) steerFrame();
        }
        drag=steering();
        panel=screen;
        motion.layers=stack;
#if defined(GW2VR_TEST_MAP_CHECK) && !defined(GW2VR_TEST_ADDON_WINDOWS)
        mapstudy::log.post(panel==GamePanel::WorldMap,stack==PanelLayers::Map,hud.counts());
#endif
        motion.panelAtlas=panelCapture.pixels();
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
            motion.trueDepth=motion.nativePair && settings.isTrueDepth();
            if(motion.nativePair)motion.elevation=tilt;
            motion.mousePan=head.mousePan();
            if(aimAvatar.valid) motion.feet=aimAvatar.position;
        }
        if(!hideWorld && panel==GamePanel::Ordinary && wantsHud() &&
           (labControl.wantsGeometry() || settings.depthLayout.worldLabels || settings.hud) &&
           (motion.nativePair || !labControl.wantsGeometry()))
            motion.hud=hud.current(GetTickCount64(),xr.bridge.generation());
        if(hideWorld || !settings.immersive || (labControl.wantsGeometry() ?
            !settings.gameHud && !settings.worldLabels : !wantsHud()))hud.reset();
#endif
#ifdef GW2VR_FRAME_AUDIT
        const double sourceMs=CameraTrack::now();
        const auto sourceTick=GetTickCount64();
        const auto packet=xr.bridge.pickSource();
#endif
#ifdef GW2VR_LAB
#ifdef GW2VR_TEST_PANEL_MAPS
        paneltest::present(!hideWorld && panel==GamePanel::Ordinary ? back.Get():nullptr);
#endif
#ifdef GW2VR_TEST_ADDON_WINDOWS
        if(panel!=GamePanel::Ordinary || hideWorld)menuCapture.windows.discard();
#endif
        showMenus(current.Get(),back.Get(),swap,projected);
#endif
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope publishClock(PostCost::Publish);
#endif
        xr.bridge.publish(back.Get(), x, y,drag,registered,contact,motion,panel);
#ifdef GW2VR_TEST_POST_COST
        publishClock.finish();
#endif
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

    // One place decides what the status line says.
    void describe(MenuView& v,const Status& state) {
        using Tone=MenuView::Tone;
        const auto say=[&](Tone tone,std::string head,std::string more={}) {
            v.tone=tone;v.title=std::move(head);v.text=std::move(more);
        };
        const auto& flat=settings.keys[size_t(KeyAction::FullScreen)];
        if(!v.busy && error.empty() && state.error && autoStart.mine() && state.end==SessionEnd::NoHeadset)
            say(Tone::Plain,"No headset yet","VR starts by itself when it is connected.");
        else if(!v.busy && (!error.empty() || state.error)) say(Tone::Warn,"VR stopped",error.empty()?state.message:error);
        else if(v.countdown>0) say(Tone::Good,"Headset found",std::string(modeName(Mode(settings.mode)))+" starts in a moment.");
        else if(!v.busy) say(Tone::Good,"Ready",settings.autoStart ?
            "VR starts by itself when a headset is connected. You can also choose a mode now." : "Choose a mode to start VR.");
        else if(v.stopping) say(Tone::Plain,"Stopping VR");
        else if(state.asleep) say(Tone::Plain,"The headset is asleep","Put it on to continue.");
        else if(!settings.immersive) say(Tone::Plain,"Flat game screen",
            flat ? "Press "+Hotkeys::name(flat)+" to go back, or choose a mode." : "Choose a mode to go back.");
#ifdef GW2VR_LAB
        else {
            const bool wanted=labControl.wantsGeometry();
            const char* mode=modeName(Mode(settings.mode));
            if(phase.phase()==Phase::Map || (wanted && labControl.mapPaused && !labControl.feedGap))
                say(Tone::Good,"World map");
            else if(!v.served) say(Tone::Warn,"World data is missing",gw2vr::hostlink::worldHelp());
            else if(wanted && !state.worldReady) say(Tone::Good,"Waiting for the world","Your view comes back by itself.");
            else if(!state.worldReady) say(Tone::Plain,"Waiting for the headset and the game",state.message);
            else if(wanted && state.projected && labControl.currentPair()) {
                if(!lab::avatarActive) say(Tone::Plain,std::string(mode)+" is on","Your character was not found, so the view follows the game camera.");
                else if(labControl.startup.basic) say(Tone::Warn,std::string(mode)+" is on","Some effects and parts of the sky are paused after a problem.");
                else say(Tone::Good,std::string(mode)+" is on",flat ? "Right-drag to turn. "+Hotkeys::name(flat)+" shows the whole game screen." : "Right-drag to turn.");
            } else if(wanted) {
                if(labControl.sceneryDelay>lab::WorldArrival::settleMs) say(Tone::Good,"Waiting for scenery");
                else say(Tone::Good,"Preparing the view","Hold still for a few seconds.");
            } else if(settings.mode==unsigned(Mode::DepthOrbit) && labControl.headInput.theaterStopped())
                say(Tone::Warn,"Head turns paused","Close this menu and drag with the left mouse button, or choose Recenter.");
            else if(settings.mode==unsigned(Mode::DepthOrbit))
                say(Tone::Good,"Depth Orbit is on","Close this menu to orbit with your head. The screen stays at your desk.");
            else if(labControl.closed && labControl.reason) say(Tone::Warn,"Depth is on",std::string(labControl.reason)+" Choose a True VR mode to try again.");
            else say(Tone::Good,"Depth is on","The screen stays at your desk. Face forward and press Recenter to move it.");
        }
#else
        else say(state.error ? Tone::Warn : Tone::Good,"VR is on",state.message);
#endif
    }
    MenuView view() {
        MenuView v;
#ifdef GW2VR_DISTRIBUTION
        v.pro=distribution.view();
#endif
        v.state=current;
        v.busy=xr.active() || start;
        v.stopping=stopping;
        v.served=slot && good_render::served(*link.block);
        v.countdown=autoStart.countdown(GetTickCount64());
        v.perf=perf.view();
        v.saveError=saveError;
        v.aspectState=aspectWindow.state();
        v.clientWidth=clientWidth;v.clientHeight=clientHeight;
#ifndef GW2VR_PLAYER_RELEASE
        v.watching=watch.active();v.surveying=survey.armed();
        v.cameraReport=watch.report().c_str();v.frameReport=survey.report().c_str();
#endif
        v.copied=xr.bridge.copied.load();v.skipped=xr.bridge.skipped.load();
#ifdef GW2VR_LAB
        v.scenerySupply=scenerySupply;
        v.scenery=sceneryFeedback.recent(GetTickCount64());
        if(v.busy && settings.immersive) v.running=int(runningMode(settings.mode,labControl.wantsGeometry(),settings.cameraOrigin));
        const bool live=renderingGeometry(v.running) && v.served && current.worldReady && !labControl.mapPaused && !labControl.pendingStart;
        v.canRebuild=live && (labControl.captures || labControl.closed);
        v.canLearn=live && labControl.walking() && lab::shown.load();
        v.learning=labControl.learnNext || (labControl.scanSequence && labControl.scanSequence==labControl.captures &&
                                            !canRecapture(labControl.captures));
        v.mouseFilter=axis::target && (!axis::gameWindow.load() || axis::messages);
        if(settings.controllerRay && controllers.active()) {
            const auto target=controllers.displayed.load();
            if(target && target.side<=2 && target.mouse==controllers.mouse()) {
                v.controllerHand=target.side;
                v.handClick=(controllers.triggerHands.load()&(1u<<(target.side-1)))!=0;
            }
        }
        v.drift=lastDrift;
#ifndef GW2VR_PLAYER_RELEASE
        v.probe=axis::probe.text();v.probing=axis::probe.busy();
#endif
        v.altTab=pane::InputThread::altTab();
#else
        v.trueVr=false;
#endif
        describe(v,current);
        return v;
    }
#ifdef GW2VR_LAB
    // Dismiss Settings when explicitly opening the row of cards. Already
    // open windows can be used with Settings left on the screen.
    void toggleWindows() {
        if(!windowsEnabled() || !xr.capturing()) return;
        visible=false;
        pane::hub.menuOpen=false;
        pane::hub.panelAsked=true;
    }
#endif
    void serve(const MenuWish& w) {
#ifdef GW2VR_DISTRIBUTION
        if(w.pro!=pro::Action::None && distribution.request(w.pro) && w.pro==pro::Action::Details)
            visible=true;
#endif
#ifdef GW2VR_LAB
#ifndef GW2VR_PLAYER_RELEASE
        if(w.probe) {
            if(axis::probe.busy()) axis::probe.cancel();
            else {axis::probe.arm();visible=false;} // it refuses while the menu is open
        }
#endif
        if(w.windows) toggleWindows();
#endif
        if(w.restore) {
#ifdef GW2VR_LAB
            labControl.headInput.stop();
            if(!theaterMode(Mode(settings.mode)))applyTurning();
#endif
        }
        if(w.changed) configure();
        if(w.prefer>=0) choose(Mode(w.prefer),false);
        if(w.mode>=0) choose(Mode(w.mode),true);
        if(w.start) choose(Mode(settings.mode),true);
        if(w.stop) stopVr();
        if(w.recenter) recenter();
#ifndef GW2VR_PLAYER_RELEASE
        if(w.watch) watch.start(GetTickCount64());
        if(w.survey) survey.arm();
#endif
#ifdef GW2VR_LAB
#ifndef GW2VR_PLAYER_RELEASE
        if(w.learn) labControl.learnNext=true;
#endif
        if(w.rebuild) {
            labControl.fullGeometry();
            if(!labControl.closed) labControl.end("Rebuilding the view.");
            labControl.queueStart();
        }
#endif
        if(w.toggle) visible=!visible;
    }
    // The game HUD is complete here. Check the pending start on this
    // frame before our own ImGui layer covers the world. The same frame's
    // PostRender still checks focus, world, head pose and physical input.
    // Don't retain a clear result across skipped or interrupted posts.
#ifdef GW2VR_LAB
    struct MenuProbe {
        int frame=-1;
        HWND window{};
        POINT offset{};
        bool clear{};
    } menuProbe;
    void checkUnderMenu() {
        menuProbe={};
        auto& head=labControl.headInput;
        auto* window=axis::gameWindow.load();
        if(!head.needsPatch() || !visible || !axis::panelCamera(window))return;
        auto* swap=static_cast<IDXGISwapChain*>(api->SwapChain);
        ComPtr<ID3D11Texture2D> back;
        menuProbe.frame=ImGui::GetFrameCount();
        menuProbe.window=window;
        menuProbe.clear=swap && SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back))) &&
            xr.bridge.clearOrbitStart(back.Get(),&menuProbe.offset,&head.orbitSites());
    }
#endif
    void paint() {
        const auto& io=ImGui::GetIO();
        MenuWish wish;
        const auto v=view();
        const auto where=phase.phase();
        if(io.DisplaySize.x>0 && io.DisplaySize.y>0 && where!=Phase::Starting && (where!=Phase::Loading || v.countdown>0)) {
            IconInput in;
            in.width=io.DisplaySize.x;in.height=io.DisplaySize.y;
            in.scale=settings.interfaceScale;
            in.place=settings.iconPlace;in.slots=settings.iconSlots;
            in.x=settings.iconX;in.y=settings.iconY;
            const auto shared=VrMenu::sharedBar(in.bar);
            if(shared==VrMenu::Bar::Unknown) {in.other=bars.present();in.bar=bars.bar();}
            else in.other=shared==VrMenu::Bar::Shown;
            auto at=placeIcon(in);
            if(settings.showIcon) menu.icon(at,in.scale,visible,settings,v,wish);
            else at.w=0;
            bool quick=settings.quickMenu && where==Phase::CharacterSelect && !visible;
#ifdef GW2VR_LAB
            // The gameplay flag can lag the first loading art by several seconds.
            if(panelCapture.layers()==PanelLayers::Loading)quick=false;
#endif
            if(v.countdown>0 || quick) menu.quick(at,settings,v,wish);
#ifdef GW2VR_DISTRIBUTION
            else if(!visible && v.pro.reminder)menu.reminder(v,wish);
#endif
            if(settings.performance && xr.capturing() && where!=Phase::CharacterSelect) menu.monitor(at,v.perf,settings,wish);
        }
        if(visible) menu.window(visible,settings,v,hotkeys,wish);
        else menu.closed(hotkeys);
#if defined(GW2VR_LAB) && defined(GW2VR_DEVELOPER)
        if(visible) {
            if(ImGui::Begin("GW2 VR developer")) labControl.panel(v.served && v.busy && current.worldReady,settings.lockHeading);
            ImGui::End();
        }
#endif
        serve(wish);
    }

    VrMenu menu;
    GamePhase phase;
#ifdef GW2VR_LAB
    PanelCapture panelCapture;
#ifdef GW2VR_TEST_MAP_CHECK
    bool countedMap{};
#endif
    void nextPanel() noexcept {
        // The expensive work is confined to screens that lack a live
        // world. The phase and the map callback can lead one another.
        const bool map=phase.phase()==Phase::Map || labControl.overlayThisPost || labControl.mapInterface;
        auto* swap=static_cast<IDXGISwapChain*>(api->SwapChain);
        if(!settings.demo && xr.capturing() && swap &&
           (map || !phase.playing() || !labControl.worldThisPost)) {
            ComPtr<ID3D11Texture2D> back;
            if(SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back)))) {
                D3D11_TEXTURE2D_DESC desc{};back->GetDesc(&desc);
                ComPtr<ID3D11Device> owner;back->GetDevice(&owner);
                panelCapture.begin(owner.Get(),desc.Width,desc.Height,map,current.stage?current.portrait:PortraitView{});
                return;
            }
        }
        panelCapture.reset();
    }
#endif
    PerfMonitor perf;
    AutoStart autoStart;
    HeadsetWatch headset;
    BarFinder bars;
    GameDpi gameDpi;
    Status current; // of this game frame
    std::atomic<bool> sawWorld{},sawUi{};
    bool stopping{};

    // The only way into a mode. Buttons, keys and the automatic start use it.
    void choose(Mode m,bool launch,bool automatic=false) {
        const bool busy=xr.active() || start;
        settings.selectMode(m);
        if(busy || launch) {
            error.clear();
            settings.immersive=true;
#ifdef GW2VR_LAB
            if(theaterMode(m)) selectLiveDepth();
            else if(!labControl.wantsGeometry()) {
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
#endif
            if(launch && !automatic) autoStart.started();
            // A session that still closes makes room first, see capture().
            if(launch && (!busy || stopping)) start=true;
        }
        configure();
    }
    void stopVr() {
        start=false;
#ifdef GW2VR_LAB
        if(labControl.headInput.theater())labControl.headInput.stop();
        closeOnReady=labControl.pendingStart=false;
#endif
        stopping=xr.active();
        if(stopping) xr.requestStop();
        autoStart.stopped();
    }
    // Once per finished game frame, whether or not VR runs.
    unsigned clientWidth{},clientHeight{};
    void pulse() {
        const auto now=GetTickCount64();
        const bool active=xr.active() || start; // before the status, which is final once inactive
        current=xr.status();
        if(!xr.active()) stopping=false;
        const auto game=GameLink::read(api->DataLink_Get ? api->DataLink_Get(DL_MUMBLE_LINK) : nullptr);
        const bool served=slot && good_render::served(*link.block);
        const bool world=sawWorld.exchange(false),ui=sawUi.exchange(false);
        const auto before=phase.phase(),where=phase.update(now,game,GetCurrentProcessId(),world,ui,served);
#ifdef GW2VR_TEST_HERO_STUDY
        hero::study.post(static_cast<IDXGISwapChain*>(api->SwapChain),
            drawsurvey::installed && drawsurvey::plainAddress && drawsurvey::manyAddress &&
            drawsurvey::instancedAddress,served && world && ui && phase.playing(),active,now);
#endif
#ifdef GW2VR_MOTION_AUDIT
        measureSupply(active,world,now);
#endif
#ifdef GW2VR_FRAME_AUDIT
        panelAudit.present(static_cast<IDXGISwapChain*>(api->SwapChain),unsigned(where),world,ui,phase.playing(),game.map,
                           panelCapture.pixels(),unsigned(panelCapture.layers()));
#endif
        if(where!=before) {
            if(phase.playing()) menu.newWorld();
            if(api->Log) {
                CURSORINFO cursor{sizeof(CURSORINFO)};
                GetCursorInfo(&cursor);
                char line[224];
                snprintf(line,sizeof line,"Game phase %s, was %s. Tick age %llu ms, own link %u, world drawn %u, interface drawn %u, map %u, cursor %u.",
                         GamePhase::names[unsigned(where)],GamePhase::names[unsigned(before)],phase.tickAge(),
                         unsigned(game.pid==GetCurrentProcessId()),unsigned(world),unsigned(ui),game.map,unsigned((cursor.flags&CURSOR_SHOWING)!=0));
                api->Log(LOGL_INFO,title,line);
            }
        }
        HWND window{};
        DXGI_SWAP_CHAIN_DESC desc{};
        if(api->SwapChain && SUCCEEDED(static_cast<IDXGISwapChain*>(api->SwapChain)->GetDesc(&desc))) window=desc.OutputWindow;
#ifdef GW2VR_DISTRIBUTION
        const auto& client=distribution.view();
        const bool inGame=client.offer() && where==Phase::World && phase.tickAge()<=300 &&
            game.pid==GetCurrentProcessId() && xr.capturing() && !current.asleep && !settings.demo &&
            game.map && (game.ui&MumbleUi::focused) && !(game.ui&MumbleUi::mapOpen) &&
            window && GetForegroundWindow()==window;
        // Don't open during a drag. Once shown, leave the buttons available
        // through the press and release that selects one of them.
        const auto& menuIO=ImGui::GetIO();
        const bool quiet=inGame && !visible && !stopping && !menuIO.WantTextInput &&
            !pane::hub.live.load(std::memory_order_relaxed) &&
            (client.reminder || (!menuIO.MouseDown[0] && !menuIO.MouseDown[1])) &&
            !(game.ui&(MumbleUi::inCombat|MumbleUi::competitive|MumbleUi::textEntry));
        if(distribution.tick(now,inGame,quiet)) {
            windowAccess.store(distribution.view().windowsAllowed(),std::memory_order_relaxed);
            xr.configure(effectiveSettings());
            bindKeys();
        }
#endif
        clientWidth=desc.BufferDesc.Width;clientHeight=desc.BufferDesc.Height;
#ifdef GW2VR_LAB
        if(window && api->WndProc_Register && api->WndProc_Deregister) {
            // Use the requested mode. Temporary loss of the scene during
            // loading or a map must not resize the window twice.
            bool useLayout=active && !stopping && settings.immersive && !theaterMode(Mode(settings.mode));
#ifdef GW2VR_FRAME_AUDIT
            if(settings.hudAspect && !recorderStarted && (where==Phase::CharacterSelect || phase.playing()))useLayout=true;
            if(switchClient && recorderStarted && useLayout && current.presented) {
                if(!switchStart)switchStart=now;
                const auto ms=now-switchStart;
                // Apply through the same request as the menu, during normal
                // in-world capture. Includes two native 1080-high clients.
                aspectWindow.preview1080=ms>=13500 && ms<25500;
                settings.hudAspect=ms<2200 ? 1 : ms<8000 ? 4 : ms<13500 ? ClientAspect::square :
                    ms<19000 ? 1 : ms<25500 ? ClientAspect::square : 1;
                if(api->Log && now>=nextClientReport) {
                    nextClientReport=now+500;
                    char line[256]{};
                    snprintf(line,sizeof line,"Client stereo %llu ms, client %u x %u, source %u x %u, armed %u x %u, projected %u, ready %u, captures %u, shown %u, pairs %llu.",
                        ms,clientWidth,clientHeight,labControl.worldProjection.width,labControl.worldProjection.height,
                        drawsurvey::width,drawsurvey::height,unsigned(current.projected),unsigned(labControl.currentPair()),
                        labControl.captures,lab::shown.load(),static_cast<unsigned long long>(current.projectionPairs));
                    api->Log(LOGL_INFO,title,line);
                }
            }
#endif
            aspectWindow.update(window,useLayout?settings.hudAspect:0,desc.Windowed!=FALSE,window==GetForegroundWindow(),
                                clientWidth,clientHeight,now);
#ifdef GW2VR_FRAME_AUDIT
            static unsigned previous=~0u;
            const auto state=unsigned(aspectWindow.state());
            if(previous!=state && api->Log) {
                RECT c{},outer{};POINT origin{};
                GetWindowRect(window,&outer);GetClientRect(window,&c);ClientToScreen(window,&origin);
                char line[256]{};
                snprintf(line,sizeof line,"Client layout %u, state %u. Windowed %u, frame %ld x %ld, client %ld x %ld at %ld,%ld, swap %u x %u.",
                    settings.hudAspect,state,unsigned(desc.Windowed),outer.right-outer.left,outer.bottom-outer.top,
                    c.right,c.bottom,origin.x-outer.left,origin.y-outer.top,clientWidth,clientHeight);
                api->Log(LOGL_INFO,title,line);previous=state;
            }
#endif
        }
#endif
        if(phase.playing() && game.scale>0) {
            // Remembered for the character screen, where the game does not say.
            const float scale=game.scale*gameDpi.sample(window,now);
            if(std::abs(scale-settings.interfaceScale)>.004f) {settings.interfaceScale=scale;saveAfter=now+450;}
        }
        try {bars.update(now,file.parent_path().parent_path());} catch(...) {}
        hotkeys.typing(ImGui::GetIO().WantTextInput || (phase.playing() && (game.ui&MumbleUi::textEntry)));

        const auto keys=hotkeys.take(~Hotkeys::bit(KeyAction::Menu));
        const auto pressed=[&](KeyAction k) {return (keys&Hotkeys::bit(k))!=0;};
        if(pressed(KeyAction::Recenter)) recenter();
#ifdef GW2VR_LAB
        const bool watching=active && !stopping && windowsEnabled() && desc.Windowed &&
            window && api->WndProc_Register && api->WndProc_Deregister && pane::hub.awake &&
            pane::hub.game==window && pane::Lease::fresh(pane::hub.browserSeen,now,500) &&
            IsWindowVisible(window) && !IsIconic(window);
        browserCover.update(window,watching,now);
        if(windowsEnabled()) {
            pane::hub.lease.game=now;
            pane::hub.menuOpen=visible;
#ifndef GW2VR_PLAYER_RELEASE
            pane::hub.probing=axis::probe.busy();
#endif
            if(pressed(KeyAction::Windows)) toggleWindows();
        }
#endif
        if(pressed(KeyAction::FullScreen) && active) {settings.immersive=!settings.immersive;configure();}
        if(pressed(KeyAction::NextMode)) choose(settings.nextMode(),false);
        if(pressed(KeyAction::Performance)) {
            settings.performance=!settings.performance;
            configure();
        }
        if(pressed(KeyAction::StartStop)) {
            if(active && !stopping) stopVr();
            else choose(Mode(settings.mode),true);
        }

        PerfInput in;
        in.active=xr.capturing() && !current.asleep;
        in.pairs=current.presented;in.scenes=current.scenes;in.copied=xr.bridge.copied.load();
        in.gpuMs=current.gpuMs;in.displayMs=current.displayMs;in.ageMs=current.sceneAge;
        in.world=current.worldSize.eye[0].width;in.eye=current.width;
        in.adaptive=settings.adaptiveWorld;
#ifdef GW2VR_LAB
        in.trueVr=settings.immersive && labControl.wantsGeometry();
        in.trueDepth=in.trueVr && settings.isTrueDepth();
        in.centers=current.centerSources;
#endif
        perf.sample(now,in);

#if defined(GW2VR_TEST_MAP_CHECK)
        if(!countedMap && phase.playing() && mapstudy::log.fp) {
            countedMap=true;
            choose(Mode::Depth,true,true);
        } else if(countedMap && !mapstudy::log.fp && !stopping && xr.active())stopVr();
#elif !defined(GW2VR_EYE_AUDIT) && !defined(GW2VR_MOTION_AUDIT) && !defined(GW2VR_TEST_HERO_STUDY)
        AutoStart::Input status;
        status.now=now;status.enabled=settings.autoStart;status.sign=headset.sign();
        status.ready=where==Phase::CharacterSelect || phase.playing();
        status.foreground=window && GetForegroundWindow()==window;
        status.active=xr.active() || start;status.end=current.end;
        // A session that ended since the status was read is judged next time.
        if(status.active==active && autoStart.update(status)) {
            if(api->Log) api->Log(LOGL_INFO,title,"A headset is connected. Starting VR in the last mode.");
            choose(Mode(settings.mode),true,true);
        }
        headset.want(settings.autoStart && autoStart.wantsWatch(xr.active() || start));
#endif
    }
};

Addon* addon = nullptr; // lives from load() to unload()
#ifndef GW2VR_STANDALONE
gw2vr::Instance instance; // our own host claims it for the whole process
#endif
void world(const good_render::Moment* moment) {
    auto& a = *addon;
    if (!moment) return;
#ifdef GW2VR_TEST_HERO_STUDY
    if(!drawsurvey::inDraw)hero::study.marker(moment->context,unsigned(moment->moment),moment->map!=nullptr);
#endif
#ifdef GW2VR_TEST_POST_COST
    PostCost::Scope worldClock(PostCost::World);
#endif
#ifdef GW2VR_FRAME_AUDIT
    audit::PanelAudit::moment(unsigned(moment->moment),moment->map!=nullptr);
#endif
#ifdef GW2VR_TEST_WINDOW_SHAPES
    if(!drawsurvey::inDraw && moment->context && moment->context==drawsurvey::arming.load() &&
       GetCurrentThreadId()==drawsurvey::renderThread)
        audit::windowShapes.boundary(a.graphicsOwner.windowCopies,moment->context,
            unsigned(moment->moment),moment->map!=nullptr);
#endif
    // Seen before any check of the world, for the game phase only.
    if(moment->moment==good_render::MOMENT_WORLD_FINISHED) a.sawWorld=true;
    else if(moment->moment==good_render::MOMENT_UI_FINISHED) a.sawUi=true;
#if defined(GW2VR_LAB) && defined(GW2VR_RIG)
    if(moment->context && moment->context==drawsurvey::arming.load() && GetCurrentThreadId()==drawsurvey::renderThread && !drawsurvey::inDraw)
        drawsurvey::graphics().spare.moment(moment->context,unsigned(moment->moment));
#endif
#ifdef GW2VR_LAB
    if(!a.labControl.acceptsWorld(*moment)) return;
    if(moment->map)
        a.mapOpen=moment->map->transition==good_render::MAP_OPEN ? 1.f : moment->map->progress;
#endif
    try {
#ifndef GW2VR_PLAYER_RELEASE
        if (a.survey.armed()) a.survey.observe(*moment);
#endif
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
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope observeClock(PostCost::Observe);
#endif
        a.labControl.observe(*moment,view);
#ifdef GW2VR_TEST_POST_COST
        observeClock.finish();
#endif
        a.measureDrag(*moment);
        if(moment->moment==good_render::MOMENT_WORLD_FINISHED) {
            a.aimAvatar=WalkAvatar::read(*moment);
#ifdef GW2VR_MOTION_AUDIT
            ++a.avatarSerial;
#endif
        }
#endif
#ifndef GW2VR_PLAYER_RELEASE
        if (a.watch.active()) a.watch.observe(*moment);
#endif
        if (moment->moment == good_render::MOMENT_WORLD_FINISHED &&
            a.settings.wantsDepth() && a.xr.capturing()) {
#ifdef GW2VR_LAB
#ifdef GW2VR_RIG
            if(a.settings.isTrueDepth() || !drawsurvey::graphics().spare.picture() || !a.xr.bridge.coverWorld(*moment))
#endif
            {
#ifdef GW2VR_TEST_POST_COST
                PostCost::Scope bridgeClock(PostCost::Bridge);
#endif
                a.xr.bridge.onWorld(*moment,view);
            }
            a.preparePointer();
#else
            a.xr.bridge.onWorld(*moment);
#endif
        }
#ifdef GW2VR_LAB
#ifdef GW2VR_RIG
        const bool leaveHud=switches::spareHud.on() && drawsurvey::graphics().spare.picture();
#else
        constexpr bool leaveHud=false;
#endif
#ifdef GW2VR_TEST_ADDON_WINDOWS
        if(moment->map || moment->moment==good_render::MOMENT_WORLD_FINISHED)
            a.menuCapture.windows.discard();
#endif
        if(!leaveHud && a.wantsHud() && a.xr.capturing()) {
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope hudClock(PostCost::Hud);
#endif
            a.hud.observe(*moment,a.xr.bridge,GetTickCount64(),view,true,
                          !a.labControl.wantsGeometry() && !a.settings.depthLayout.worldLabels);
#ifdef GW2VR_TEST_ADDON_WINDOWS
            if(!moment->map && moment->moment==good_render::MOMENT_UI_FINISHED && mapstudy::log.fp) {
                auto* swap=static_cast<IDXGISwapChain*>(a.api->SwapChain);
                ComPtr<ID3D11Texture2D> back;
                if(swap && SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back))))
                    a.menuCapture.windows.begin(moment->context,back.Get(),a.hud.awaitingGame(),
                                                a.menuCapture.due(GetTickCount64()));
            }
#endif
        }
#endif
    }
    catch (const std::exception& e) { a.xr.bridge.discardWorld(); a.fail(e.what()); }
}
#ifdef GW2VR_LAB
// The last presentation owned by GW2. POST also includes the Nexus or
// standalone add-on windows and would duplicate them on the game HUD.
void completeGameUi() {
    if(!addon || drawsurvey::inDraw)return;
#ifdef GW2VR_TEST_ADDON_WINDOWS
    addon->menuCapture.windows.seal();
#endif
    if(!addon->hud.awaitingGame())return;
    auto& a=*addon;
    auto* swap=static_cast<IDXGISwapChain*>(a.api->SwapChain);
    ComPtr<ID3D11Texture2D> back;
    if(!a.wantsHud() || !a.xr.capturing()){a.hud.finish();return;}
    if(swap && FAILED(swap->GetBuffer(0,IID_PPV_ARGS(&back))))back.Reset();
#ifdef GW2VR_TEST_ADDON_WINDOWS
    a.hud.endGame(a.menuCapture.windows.nativeImage(back.Get()),a.xr.bridge,GetTickCount64());
#else
    a.hud.endGame(back.Get(),a.xr.bridge,GetTickCount64());
#endif
}
#endif
void post() {
#ifdef GW2VR_LAB
    if(drawsurvey::inDraw) return;
#ifdef GW2VR_TEST_POST_COST
    postCost.nextPost();
    PostCost::Scope postClock(PostCost::Post);
#endif
    addon->panelCapture.finish();
#ifdef GW2VR_TEST_ADDON_WINDOWS
    addon->menuCapture.windows.requireSealed();
#endif
    // If a host omitted its pre-render callback, only the saved game
    // picture is eligible. The live back buffer now contains add-on UI.
    if(addon->hud.awaitingGame() && addon->wantsHud() && addon->xr.capturing())
        addon->hud.endGame(nullptr,addon->xr.bridge,GetTickCount64());
    else addon->hud.finish();
#endif
    // Runs even while the host hides all add-on windows.
#ifdef GW2VR_TEST_POST_COST
    PostCost::Scope pulseClock(PostCost::Pulse);
#endif
    addon->pulse();
#ifdef GW2VR_TEST_POST_COST
    pulseClock.finish();
#endif
    try {
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope captureClock(PostCost::Capture);
#endif
        addon->capture();
    }
    catch (const std::exception& e) { addon->fail(e.what()); }
#ifdef GW2VR_TEST_ADDON_WINDOWS
    // Also release a sealed group on skipped posts or a mode transition.
    addon->menuCapture.windows.discard();
    mapstudy::log.windowPost(addon->menuCapture.windows.counts,addon->menuCapture.updates());
#endif
#ifdef GW2VR_LAB
    addon->nextPanel();
    try { addon->showCard(); } catch(...) {}
#ifdef GW2VR_RIG
    addon->nextPicture();
#elif defined(GW2VR_LAB)
    if(auto* ctx=drawsurvey::arming.load();!ctx || GetCurrentThreadId()==drawsurvey::renderThread) {
        const auto& c=addon->labControl;
        const bool inWorld=ctx && addon->xr.capturing() && c.walking() && c.currentPair() && !c.parked && !c.overlayThisPost;
        drawsurvey::graphics().gamePicture.next(inWorld);
#ifdef GW2VR_TEST_COPY_TIME
        // Test-only separation of the game and pair queues. Submit the end
        // stamp first. Never hold a game frame on loading or on an overlay.
        static thread_local audit::PictureDelay delay;
        const auto period=audit::copyTimeline.period();
        const auto run=audit::copyTimeline.active();
        if(inWorld && !c.mapPaused && run && period) {
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope flushCost(PostCost::PostFlush);
#endif
            ctx->Flush();
#ifdef GW2VR_TEST_POST_COST
            flushCost.finish();
#endif
            const auto wait=delay.wait(run,period,CardStamps::now());
            if(wait) {
#ifdef GW2VR_TEST_POST_COST
                PostCost::Scope yieldCost(PostCost::PostYield);
#endif
                if(period==audit::PictureDelay::captureRate) {
                    static thread_local audit::PictureTimer timer;
                    timer.rest(wait);
                } else if(!audit::copyTimeline.service())Sleep(DWORD(wait));
                else {
#ifdef GW2VR_TEST_POST_COST
                    PostCost::Scope serviceCost(PostCost::PostService);
#endif
                    try {
                        audit::PictureDelay::service(unsigned(wait),[]{return CardStamps::now();},
                            [](unsigned ms){Sleep(ms);},[&]{
                                if(drawsurvey::inDraw || ctx!=drawsurvey::arming.load() ||
                                   GetCurrentThreadId()!=drawsurvey::renderThread ||
                                   !drawsurvey::pickupWindow() || !drawsurvey::graphics().batch.ready())return;
#ifdef GW2VR_TEST_POST_COST
                                PostCost::Scope readyCost(PostCost::PostPickup);
#endif
                                drawsurvey::Drawing own;
                                drawsurvey::graphics().batch.pickup(ctx);
                            });
                    } catch(...) {addon->fail("Cannot finish a pending VR capture");}
                }
            }
            delay.last=CardStamps::now();
        } else delay={};
#endif
    }
#endif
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
    ImGui::TextDisabled("Menu key: %s",Hotkeys::name(addon->settings.keys[size_t(KeyAction::Menu)]).c_str());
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
    if(hotkeys.take(Hotkeys::bit(KeyAction::Menu))) a.visible=!a.visible;
    a.paint();
#ifdef GW2VR_LAB
    a.checkUnderMenu();
#endif
}

void load(AddonAPI_t* api) {
    if (addon || !api || !api->ImguiContext || !api->ImguiMalloc || !api->ImguiFree ||
        !api->GUI_Register || !api->GUI_Deregister) return;
#ifndef GW2VR_STANDALONE
    if(!instance.claim()) {
        if(api->Log) api->Log(LOGL_WARNING,title,"Another copy of GW2VR is already running in this game. This one stays off.");
        return;
    }
#endif
#if defined(GW2VR_EYE_AUDIT) || defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_MAP_CHECK)
    // Never scan a data drive on an ordinary, unarmed launch. Validate
    // storage before consuming a request or subscribing to callbacks.
    const bool requested=GetFileAttributesA(GW2VR_AUDIT_DIR "run.once")!=INVALID_FILE_ATTRIBUTES;
    const char* denied=requested ? audit::storage::begin(GW2VR_CAPTURE_ROOT,GW2VR_AUDIT_DIR) : nullptr;
    if(!requested || denied || !audit::claim(GW2VR_AUDIT_DIR,std::time(nullptr))) {
        if(requested && !denied) audit::storage::release();
        if(api->Log) api->Log(denied?LOGL_WARNING:LOGL_INFO,title,
                              denied?denied:"Eye recorder inactive. No fresh one-use request.");
#ifndef GW2VR_STANDALONE
        instance.release();
#endif
        return;
    }
#endif
    hotkeys.reset();
    aspectWindow.start();
#ifdef GW2VR_LAB
    browserCover.start();
#endif
    auto& a = *(addon = new Addon);
    a.api = api;
    a.settings.immersive = true;
#ifdef GW2VR_LAB
    a.settings.lockHeading=a.settings.desk=false;
    a.settings.renderScale=.70f; // the Smooth preset
#ifdef GW2VR_PLAYER_RELEASE
        a.settings.recommended(true); // Existing profiles below keep their own choices.
#endif
    constexpr auto legacyScreen=Settings::LegacyScreen::Upgrade;
#else
    constexpr auto legacyScreen=Settings::LegacyScreen::Preserve;
#endif
#ifdef GW2VR_TEST_PANEL_MAPS
    paneltest::start();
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
                if (Settings::stored(dir)) a.settings = Settings::load(dir,legacyScreen);
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                a.saveError = bool(ec);
            }
        }
    } catch (...) { a.saveError = true; }
#ifdef GW2VR_DISTRIBUTION
    a.distribution.start();
    a.windowAccess.store(a.distribution.view().windowsAllowed(),std::memory_order_relaxed);
#endif
    a.link = good_render::open();
#ifdef GW2VR_LAB
#ifndef GW2VR_PLAYER_RELEASE
    if(ledger::configure(a.file.parent_path()) && api->Log)
        api->Log(LOGL_INFO,title,ledger::observer->recording ?
            "Local measurements and requested Geometry pairs enabled. No desktop or HUD capture." :
            ledger::observer->desktopEnabled() ?
            "Desktop and Geometry draw measurements enabled. Local counters only." :
            "Geometry draw measurements enabled. Local counters only.");
#endif
#ifdef GW2VR_TEST_MAP_CHECK
    a.settings.autoStart=a.settings.panes=a.visible=false;
    a.settings.hudAspect=0;a.settings.eyePixels=0;a.settings.renderScale=.60f;
    a.settings.hud=a.settings.depthLayout.worldLabels=true;
    if(!mapstudy::log.start() && api->Log)api->Log(LOGL_WARNING,title,"Local counter study inactive.");
#endif
    textureQuality=a.settings.detail;
    lab::wheelOrbit=OrbitSample{};
    captureOverlays=a.settings.effects;
    lab::smoothCharacters=a.settings.smoothMotion;
    streamTransferEnabled=blockTransferEnabled=a.settings.shareGpu;
    lab::keepScenery=a.settings.keepScenery;
    lab::sceneryLimitMiB=a.scenerySupply=scenery::SceneryBudget::base;
    TransferBudget::extra=false;
    lab::lightingRate=scenery::LightingRate::EveryFrame;
    lab::sceneSlots=a.settings.sceneSlots;
#ifdef GW2VR_MOTION_AUDIT
    a.settings.autoStart=a.settings.panes=a.visible=false;
    a.settings.hudAspect=0;
#endif
#ifdef GW2VR_EYE_AUDIT
    a.settings.immersive=a.settings.lockHeading=a.settings.desk=true;
#ifdef GW2VR_FRAME_AUDIT
    if(GetFileAttributesA(GW2VR_AUDIT_DIR "series/01/exact")!=INVALID_FILE_ATTRIBUTES) a.settings.cameraOrigin=2;
    else if(GetFileAttributesA(GW2VR_AUDIT_DIR "series/01/fixed")!=INVALID_FILE_ATTRIBUTES) a.settings.cameraOrigin=0;
#endif
    // The simulator only requests new desktop geometry when explicitly armed.
    a.settings.hudAspect=0;
    a.settings.renderScale=1.f;
#ifdef GW2VR_FRAME_AUDIT
    if(GetFileAttributesA(GW2VR_AUDIT_DIR "series/01/square-client")!=INVALID_FILE_ATTRIBUTES)
        a.settings.hudAspect=ClientAspect::square;
    else if(GetFileAttributesA(GW2VR_AUDIT_DIR "series/01/classic-client")!=INVALID_FILE_ATTRIBUTES)
        a.settings.hudAspect=4;

    if(GetFileAttributesA(GW2VR_AUDIT_DIR "series/01/switch-client")!=INVALID_FILE_ATTRIBUTES) {
        a.switchClient=true;
        a.settings.mode=unsigned(Mode::Fixed);
        a.settings.hudAspect=1;
    }
    // Explicit lab scale, never written to the user's headset configuration.
    if(GetFileAttributesA(GW2VR_AUDIT_DIR "scale-60")!=INVALID_FILE_ATTRIBUTES) a.settings.renderScale=.60f;
#endif
    a.settings.eyePixels=0;
    a.settings.hud=a.settings.cursor=false;
#ifdef GW2VR_NAME_PROBE
    a.settings.gameHud=false;
    a.settings.worldLabels=true;
#endif
    a.settings.effects=true;
    captureOverlays=true;
    a.visible=false;
#endif
    axis::attach(api);
    livePointer=&axis::livePointerNow;
    gw2vr::hostlink::ownDrawing=[](bool on){drawsurvey::inDraw=on;};
#endif
    gw2vr::hostlink::stopVr=[]{
#ifdef GW2VR_LAB
        pane::InputThread::drop();
#endif
        if(addon) addon->xr.requestStop();
    };
    gw2vr::hostlink::saveSettings=[]{if(addon) addon->save();};
    if (a.link.block) a.slot = good_render::subscribe(*a.link.block, world, 0);
#ifdef GW2VR_LAB
    api->GUI_Register(RT_PreRender, completeGameUi);
#endif
    api->GUI_Register(RT_Render, draw);
    api->GUI_Register(RT_OptionsRender, options);
    api->GUI_Register(RT_PostRender, post);
    if (api->GUI_RegisterCloseOnEscape && api->GUI_DeregisterCloseOnEscape)
        api->GUI_RegisterCloseOnEscape(title, &a.visible);
    a.bindKeys();
    if (api->WndProc_Register && api->WndProc_Deregister) api->WndProc_Register(message);
    else if (api->Log) api->Log(LOGL_WARNING,title,"No keyboard access. Shortcuts are off, use the icon.");
}
void unload() {
    if (!addon) return;
#ifdef GW2VR_TEST_HERO_STUDY
    hero::study.close();
#endif
#ifdef GW2VR_TEST_MAP_CHECK
    mapstudy::log.close();
#endif
#ifdef GW2VR_TEST_PANEL_MAPS
    paneltest::close();
#endif
    auto& a = *addon;
    auto* api = a.api;
#ifdef GW2VR_LAB
    pane::InputThread::drop(); // the keyboard hook first
#endif
    a.xr.requestStop();
    gw2vr::hostlink::ownDrawing=nullptr;
    gw2vr::hostlink::stopVr=nullptr;
    gw2vr::hostlink::saveSettings=nullptr;
#ifdef GW2VR_LAB
    livePointer=nullptr;
    browserCover.stop();
    axis::detach(api);
#endif
    aspectWindow.stop();
    if (api->WndProc_Register && api->WndProc_Deregister) api->WndProc_Deregister(message);
    hotkeys.reset();
    a.headset.stop();
#ifdef GW2VR_LAB
    api->GUI_Deregister(completeGameUi);
#endif
    api->GUI_Deregister(draw);
    api->GUI_Deregister(options);
    api->GUI_Deregister(post);
#ifdef GW2VR_DISTRIBUTION
    a.distribution.stop();
#endif
    if (api->GUI_DeregisterCloseOnEscape) api->GUI_DeregisterCloseOnEscape(title);
    if (a.slot) good_render::unsubscribe(*a.slot);
    good_render::close(a.link);
    a.xr.requestStop();
    a.xr.join();
    a.reportGraphicsFailure();
#ifdef GW2VR_LAB
    a.labControl.unload(api);
    releaseReplayDevices();
    ledger::close();
#endif
    a.save();
    delete addon;
    addon = nullptr;
#if defined(GW2VR_EYE_AUDIT) || defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_TEST_MAP_CHECK)
    audit::storage::release();
#endif
    ImGui::SetCurrentContext(nullptr);
#ifndef GW2VR_STANDALONE
    instance.release();
#endif
}
} // namespace

#ifdef GW2VR_STANDALONE
extern "C" AddonDefinition_t* GetAddonDef() { // for src/host only, so no other host can adopt this DLL
#else
// Tells our own host that this copy checks for a running one by itself.
extern "C" __declspec(dllexport) int GW2VR_InstanceGuard() { return 1; }
extern "C" __declspec(dllexport) AddonDefinition_t* GetAddonDef() {
#endif
    static AddonDefinition_t def{
#ifdef GW2VR_LAB
        0x47575652, NEXUS_API_VERSION, "GW2 VR Material Lab", {0, 9, 51, 0}, "Garret",
        "Experimental OpenXR support. Press Ctrl+Alt+V to choose Depth Mode or True VR Mode.",
        load, unload, AF_DisableHotloading, UP_None, ""
#else
        0x47575652, NEXUS_API_VERSION, title, {0, 9, 51, 0}, "Garret",
        "Head-tracked OpenXR projection with optional GW2 Good Render. Ctrl+Alt+V opens settings.",
        load, unload, AF_None, UP_None, ""
#endif
    };
    return &def;
}
