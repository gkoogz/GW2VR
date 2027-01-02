#pragma once
#include <windows.h>
#include "PointerPresentation.h"
#include "PointerHand.h"
#include "PointerAction.h"
#include "HudFrame.h"
#include "OrbitSites.h"
#include "PopupGuard.h"
#include "CastSettle.h"
#include "AimLead.h"
#include "MouseElevation.h"
#include "MouseTilt.h"
#include "LockedPitch.h"
#include <cstdint>
#include <initializer_list>
#include <atomic>
#include <cstring>
#include <cstddef>
#include <cmath>

namespace vr {
// Filter only a completed relative mouse packet delivered to the playing
// client. Sizes, button transitions, wheel data and horizontal motion survive.
// Never edit a header-only read, tablet/absolute input or background input.
inline bool horizontalDrag(void* data,UINT bytes,UINT command,UINT headerSize,
                           bool focused,bool right,bool left,bool cursorHidden,
                           PitchStep* recovery=nullptr,uint64_t now=0,int tilt=0) noexcept {
    constexpr auto size=offsetof(RAWINPUT,data)+sizeof(RAWMOUSE);
    if(!data || command!=RID_INPUT || headerSize!=sizeof(RAWINPUTHEADER) || bytes==UINT(-1) ||
       bytes<size || !focused || !(right || left) || !cursorHidden) return false;
    RAWINPUTHEADER header{};
    std::memcpy(&header,data,sizeof(header));
    if(header.dwType!=RIM_TYPEMOUSE || header.dwSize<size || header.dwSize>bytes ||
       GET_RAWINPUT_CODE_WPARAM(header.wParam)!=RIM_INPUT) return false;
    auto* record=static_cast<unsigned char*>(data)+offsetof(RAWINPUT,data);
    RAWMOUSE m{};
    std::memcpy(&m,record,sizeof(m));
    // A second button keeps the same hidden GW2 camera. Filter Y over
    // both edges of that chord. A final release is ordinary pointer input.
    const bool remainingRight=(right || (m.usButtonFlags&RI_MOUSE_RIGHT_BUTTON_DOWN)) &&
        !(m.usButtonFlags&RI_MOUSE_RIGHT_BUTTON_UP);
    const bool remainingLeft=(left || (m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_DOWN)) &&
        !(m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_UP);
    if((m.usFlags&MOUSE_MOVE_ABSOLUTE) || !(remainingRight || remainingLeft)) return false;
    LONG y=0;
    if(remainingRight!=remainingLeft && !m.usButtonFlags && (m.lLastX || m.lLastY))
        y=recovery ? recovery->physical(now) : std::clamp<LONG>(tilt,std::min(0L,m.lLastY),std::max(0L,m.lLastY));
    if(!m.lLastY && !y)return false;
    std::memcpy(record+offsetof(RAWMOUSE,lLastY),&y,sizeof(y));
    return true;
}
// For the recentering camera GW2 converts WM_MOUSEMOVE into screen
// coordinates and subtracts the centre of its client rectangle. Match the
// signed midpoint (even on monitors above the primary) before dispatch.
// The game keeps its original X, timestamp, cursor position and buttons.
// Button identity matters for a click. Once GW2 has hidden the cursor,
// pitch filtering also covers overlapping physical drags.
inline bool cameraDrag(WPARAM keys) noexcept {
    return (keys&(MK_RBUTTON|MK_LBUTTON))!=0;
}
inline bool singleDrag(WPARAM keys) noexcept {
    const auto buttons=keys&(MK_RBUTTON|MK_LBUTTON);
    return buttons==MK_LBUTTON || buttons==MK_RBUTTON;
}
inline bool levelCameraMove(MSG& msg,HWND game,bool focused,bool hidden,const RECT& screen,
                            PitchStep* recovery=nullptr,uint64_t now=0,TiltStroke* native=nullptr,
                            uint32_t route=0,uint32_t stroke=0) noexcept {
    if(!game || msg.hwnd!=game || !focused || !hidden || msg.message!=WM_MOUSEMOVE ||
       !cameraDrag(msg.wParam) ||
       screen.right<=screen.left || screen.bottom<=screen.top) return false;
    const auto x=(int64_t(screen.left)+screen.right)/2-screen.left;
    auto y=(int64_t(screen.top)+screen.bottom)/2-screen.top;
    if(y<0 || y>32767)return false;
    if((recovery || native) && singleDrag(msg.wParam) && !(msg.wParam&MK_MBUTTON) &&
       (LOWORD(msg.lParam)!=WORD(x) || HIWORD(msg.lParam)!=WORD(y))) {
        const auto offset=recovery ? recovery->client(now) :
            native->client(route,stroke,int(short(HIWORD(msg.lParam)))-int(y),now);
        if(y+offset>=0 && y+offset<=32767 && y+offset<screen.bottom-screen.top)y+=offset;
    }
    if(HIWORD(msg.lParam)==WORD(y)) return false;
    msg.lParam=MAKELPARAM(LOWORD(msg.lParam),WORD(y));
    return true;
}

// Sample GW2's own camera, never XR head pitch. Include one pre-drag
// sample and two trailing frames to catch delayed input processing.
struct DragPitch {
    float previous{},base{},peak{};
    unsigned frames{},tail{},raw{},moves{},missed{};
    bool fresh{},active{};
    bool observe(float pitch,bool down,unsigned r,unsigned m,unsigned skipped) noexcept {
        if(!std::isfinite(pitch) || std::abs(pitch)>90.01f) { *this={};return false; }
        if(!active && (down || r || m || skipped)) {
            base=fresh?previous:pitch;
            active=true;
            frames=tail=raw=moves=missed=0;
            peak=0;
        }
        fresh=true;
        previous=pitch;
        if(!active) return false;
        const float delta=std::abs(pitch-base);
        if(delta>peak) peak=delta;
        ++frames;raw+=r;moves+=m;missed+=skipped;
        if(down || r || m || skipped) tail=0;
        else if(++tail>=2) {active=false;return true;}
        return false;
    }
};
} // namespace vr

#if defined(GW2VR_LAB) && !defined(GW2VR_OFFLINE_HEAD_TEST)
#include "host/Abi.h"
#include "host/HostLink.h"
#include "host/MenuInput.h"
#include "BackgroundProbe.h"
#include "panes/SurfaceHand.h"
#include "ControllerPointer.h"
#include <intrin.h>
#include <psapi.h>
namespace vr::axis {
using gw2vr::hostlink::cameraDispatch;
inline auto& panelInput=gw2vr::hostlink::settings;
using Read=decltype(&GetRawInputData);
inline Read original{};
inline void* target{};
#ifndef GW2VR_PLAYER_RELEASE
inline BackgroundProbe probe; // idle until the player asks for it
#endif
inline uintptr_t first{},limit{};
inline std::atomic<HWND> gameWindow{};
inline std::atomic<POINT> startOffset{};
inline std::atomic<unsigned> alternateStarts{};
inline std::atomic<ULONGLONG> validThrough{};
inline std::atomic<ULONGLONG> wheelAt{};
inline std::atomic<unsigned> filtered{},moves{},missed{};
inline HHOOK messages{};
inline DWORD hookThread{};
// A player can extend a real left drag past its physical release. Only
// defer an up event on the same game window. Never manufacture a down.
inline std::atomic<bool> level{true};
inline PitchMailbox pitchCounts;
inline PitchStep pitchStep;
inline TiltRoute tiltRoute;
inline thread_local TiltStroke handTilt,gripTilt;
inline void splitPitch(unsigned stroke,int x,int y,uint64_t now) noexcept {
    const auto route=tiltRoute.read();
    if(TiltRoute::kind(route)==ElevationRoute::Steered)
        pitchCounts.put(gripTilt.physical(route,stroke,x,y,now),now);
}
inline std::atomic<HWND> pendingHold{},heldWindow{};
inline std::atomic<ULONGLONG> holdThrough{};
inline std::atomic<LPARAM> releasePoint{};
// A release of our own that is on its way through the queue. The game is
// owed it, also while the player holds left on a floating window. One for
// each place that posts, as each has only one under way.
struct OwnUp {
    std::atomic<LPARAM> point{};
    std::atomic<ULONGLONG> until{};
    void post(HWND w,LPARAM p) noexcept {
        point=p;until=GetTickCount64()+5000;
        if(!PostMessageW(w,WM_LBUTTONUP,0,p))until=0;
    }
    bool take(const MSG& m) noexcept { // message thread, for every release, window or not
        return until && m.message==WM_LBUTTONUP && !m.wParam && m.lParam==point && GetTickCount64()<=until.exchange(0);
    }
};
inline OwnUp ownLook,ownOrbit;
inline void releaseLook() noexcept {
    pendingHold=nullptr;
    if(HWND w=heldWindow.exchange(nullptr)) {
        if(GetWindowThreadProcessId(w,nullptr)==GetCurrentThreadId())
            SendMessageW(w,WM_LBUTTONUP,0,releasePoint.load());
        else ownLook.post(w,releasePoint.load());
    }
}
inline bool keepLook(HWND window) noexcept {
    if(!messages || gameWindow.load()!=window || !window) return false;
    holdThrough=GetTickCount64()+250;
    if(heldWindow.load()!=window) pendingHold=window;
    return true;
}

// Floating windows. While none is open, engaged() is false and nothing here
// that asks for it does anything. A left button on a window is not down for
// the game, nor for the camera, so head steering goes on during a drag.
inline pane::SurfaceHand surface;
inline std::atomic<unsigned> gameLeft{}; // the game was given this press: 1 raw, 2 message
inline bool ours(int key) noexcept {
    if(panelInput.owner && panelInput.active(gameWindow.load()) && panelInput.holds(key))return true;
    return key==VK_LBUTTON && surface.engaged() && !gameLeft && surface.holdsLeft();
}
inline bool held(int button) noexcept {
    // The game can drain queued motion after the physical button has
    // already come up, especially at low VR frame rates.
    return ((GetKeyState(button)|GetAsyncKeyState(button))&0x8000)!=0 && !ours(button);
}
inline bool active(HWND window) noexcept {
    return window && GetTickCount64()<=validThrough.load(std::memory_order_relaxed) &&
           GetForegroundWindow()==window && !GetSystemMetrics(SM_SWAPBUTTON);
}
inline bool hidden() noexcept {
    CURSORINFO ci{sizeof(CURSORINFO)};
    return GetCursorInfo(&ci) && ci.flags==0;
}
inline bool panelCamera(HWND w) noexcept {
    return panelInput.active(w) && active(w);
}

// HMD motion belongs exclusively to this game window. Queue it before
// GW2's message translation, where physical camera deltas are consumed.
// Only the initial drag uses the window queue. Subsequent head motion
// requires a hidden camera cursor. Never set global mouse button state.
inline std::atomic<UINT> gazeMessage{};
inline std::atomic<ULONG_PTR> gazeEpoch{1};
inline std::atomic<ULONG_PTR> queuedMotion{};
inline std::atomic<unsigned> orbitStarts{},orbitSteps{},orbitHidden{},orbitEnds{};
inline std::atomic<unsigned> relativeMoves{};
inline std::atomic<ULONGLONG> gazeUntil{};
inline std::atomic<HWND> orbitWindow{};
inline std::atomic<LPARAM> orbitPoint{},queuedRepeat{};
inline std::atomic<ULONGLONG> repeatThrough{},acquiringThrough{};
inline std::atomic<unsigned> orbitRepeats{};
// A release and a hardware press can both be in flight between the
// renderer and GW2's queue. Keep ownership until the window thread sees
// the release. Never post a second copy of an actual button press.
inline std::atomic<bool> releaseQueued{};
inline std::atomic<ULONGLONG> manualUntil{};
inline std::atomic<unsigned> handoffs{},staleMoves{},rightPresses{};
// A camera count belongs to GW2's raw input reader. Do not give the
// desktop any displacement: an orbit of the head can otherwise drive the
// hidden Windows pointer to an edge and move the next real mouse press.
// The zero-travel wakeup carries an index only. The game must own a
// current drag and a single-use, bounded command to receive any counts.
struct CameraPackets {
    static constexpr ULONG prefix=0x47560000;
    std::atomic<unsigned> serial{};
    std::atomic<uint64_t> slots[16]{};
    std::atomic<unsigned> source[16]{};
    std::atomic<ULONGLONG> expires[16]{};
    static bool tagged(ULONG_PTR value) noexcept {return (value&0xffff0000u)==prefix;}
    ULONG put(int x,int y,unsigned leftId=0) noexcept {
        if(std::abs(x)>48 || std::abs(y)>48 || (!x && !y)) return 0;
        const ULONG id=prefix|(++serial&0xffff);
        slots[id&15]=0;
        source[id&15]=leftId;
        expires[id&15]=GetTickCount64()+85;
        slots[id&15]=(uint64_t(id)<<32)|(uint32_t(uint16_t(y))<<16)|uint16_t(x);
        return id;
    }
    bool take(ULONG id,LONG& x,LONG& y,unsigned* leftId=nullptr) noexcept {
        auto& entry=slots[id&15];
        auto value=entry.load();
        const auto issued=source[id&15].load();
        const auto until=expires[id&15].load();
        if(!tagged(id) || ULONG(value>>32)!=id || !entry.compare_exchange_strong(value,0) ||
           GetTickCount64()>until) return false;
        if(leftId) *leftId=issued;
        x=short(LOWORD(value));y=short(HIWORD(value));
        return true;
    }
    void clear() noexcept {for(auto& v:slots) v=0;}
};
inline CameraPackets packets;
inline std::atomic<ULONGLONG> aimUntil{},lastOrbitEnd{};
// GW2 resolves a free hover on its next input tick. Release our free
// look at the start of a real pointing gesture so its first click isn't
// applied to the last object hovered before the orbit. One brief window
// per burst, never a rolling timeout while moving the mouse or walking.
struct HoverOpportunity {
    ULONGLONG last{},yielded{};
    bool begin(ULONGLONG now,bool eligible) noexcept {
        const bool fresh=!last || now-last>=120;
        last=now;
        if(!eligible || !fresh || (yielded && now-yielded<320)) return false;
        yielded=now;
        return true;
    }
};
inline thread_local HoverOpportunity hoverOpportunity{};
inline std::atomic<POINT> orbitCursor{}; // unmodified visible screen pixel at entry
inline std::atomic<unsigned> delivered{},pointerYields{},keptPoints{},sharedMoves{};
inline std::atomic<bool> worldPointer{};
// Menu clicks are physical client coordinates. They may hit a Windows
// pane, but must never arm a world pick, camera turn or skill correction.
inline std::atomic<bool> menuPointer{};
// The client cursor is the hand throughout a game screen. Keep only
// desktop-window routing active. No steering, wheel capture, free look,
// or targeting is permitted to rewrite map/character selection input.
inline std::atomic<bool> sheetInput{};
// Raw and window events are two observations of one mouse. The native
// sheet path returns before the ordinary steering release recovery. One
// observed release with the left button up must retire both observations
// there, even when the other stream lost its up. SurfaceHand still owns
// and pairs both streams independently through their final releases.
inline void gameLeftUp(unsigned stream) noexcept {
    if(sheetInput && !((GetKeyState(VK_LBUTTON)|GetAsyncKeyState(VK_LBUTTON))&0x8000))
        gameLeft=0;
    else gameLeft&=~stream;
}
// The theater camera borrows free look. It needs the same ordered handoff
// as the world, but the pointer still belongs to the native screen.
inline std::atomic<bool> theaterInput{};
inline std::atomic<PointerInput> pointerField{};
// Immutable 4x4 hit coverage and proven, exposed action rectangles.
// No D3D resources on the message queue.
// Re-test each actual mouse position, including the one just before a tap.
inline std::shared_ptr<const HudFrame> pointerHud;
// A button release or Escape may have removed a context list after
// the capture but before its delayed decode. Suppress only the extra
// button evidence until a later capture. Original ink remains valid.
inline std::atomic<ULONGLONG> actionThrough{};
inline std::atomic<ULONGLONG> fieldThrough{};
// Last free hover actually forwarded by this hook, in client pixels.
// A queued, cancelled or superseded correction does not count.
inline std::atomic<POINT> lastHover{POINT{-1,-1}};
inline std::atomic<uint64_t> hoverTravel{}; // of the hand, when that hover left
// Settings, passed on once per game frame.
inline std::atomic<bool> menuGuard{true},aimSettle{};
// Optional, for GW2's Normal ground targeting. The key only shows the ring
// and the next click places it. The left press that starts our camera drag
// would be that click, in the middle of the picture. So from a skill key
// the camera rests until the player clicks, presses that key again, presses
// Escape, or has waited long enough to have given up.
struct RingHold {
    static constexpr ULONGLONG limit=3000,after=150;
    std::atomic<bool> enabled{};
    std::atomic<ULONGLONG> until{};
    std::atomic<WPARAM> code{};
    std::atomic<unsigned> armed{},placed{},repeated{},refused{};
    bool holds(ULONGLONG now) const noexcept {return enabled && now<until;}
    // The cast that ends it still needs its own hover and frame.
    void end(ULONGLONG now,std::atomic<unsigned>& why) noexcept {
        if(!holds(now))return;
        ++why;code=0;
        if(until>now+after)until=now+after;
    }
    // Strafing, picking up and dodging show no ring and come all the time.
    static bool other(WPARAM k) noexcept {return k=='Q' || k=='E' || k=='F' || k=='V';}
    void key(const MSG& m,ULONGLONG now,bool playing) noexcept {
        if(!enabled || m.message!=WM_KEYDOWN || (m.lParam&(LPARAM(1)<<30)))return;
        if(m.wParam==VK_ESCAPE || (holds(now) && code==m.wParam)) {end(now,repeated);return;}
        if(!playing || other(m.wParam) || !PointerAction::eligible(m))return;
        ++armed;code=m.wParam;until=now+limit;
    }
    void clear() noexcept {until=0;code=0;}
};
inline RingHold ringHold;
inline PopupGuard popup;
inline thread_local CastSettle settle{};
inline thread_local CastPoint castPoint{};
inline std::atomic<ULONGLONG> settleDue{}; // a key waits, for other threads
inline std::atomic<bool> cameraRests{};     // reported since that key was pressed
inline std::atomic<CastView> castView{};
// The game may also ask Windows for the cursor while a right click is on
// its way, when the cursor is still hidden or at the last camera site.
struct RightClick {
    struct Point {
        HWND window{};
        LPARAM client{};
        ULONGLONG until{};
        unsigned interfaceHit{},pending{};
        bool usable(HWND w,ULONGLONG now) const noexcept {
            return w && window==w && now<=until;
        }
    };
    std::atomic<Point> at{};
    void clear() noexcept {at=Point{};}
    void queued(HWND w,LPARAM client,bool panel) noexcept {
        at=Point{w,client,GetTickCount64()+600,unsigned(panel),1};
    }
    bool live(HWND w) const noexcept {
        return at.load().usable(w,GetTickCount64());
    }
    bool sample(HWND w,POINT& screen) const noexcept {
        const auto p=at.load();
        if(!p.usable(w,GetTickCount64()))return false;
        POINT client{short(LOWORD(p.client)),short(HIWORD(p.client))};
        if(GetForegroundWindow()!=w || !ClientToScreen(w,&client))return false;
        screen=client;
        return true;
    }
    // The button-up has left for the game. A menu can open from here on.
    void sent(HWND w,LPARAM up) noexcept {
        auto p=at.load();
        const auto now=GetTickCount64();
        if(!w || p.window!=w || !p.pending)return;
        auto afterUp=p;
        afterUp.pending=0;
        if(p.usable(w,now))afterUp.until=now+60;
        // Do not resurrect a point invalidated by a concurrent mode change.
        if(!at.compare_exchange_strong(p,afterUp))return;
        // Only a matching, still-focused UI delivery can outlive cursor
        // sampling. A late world release must never inherit a new menu.
        if(!p.usable(w,now) && (!p.interfaceHit || p.client!=up || GetForegroundWindow()!=w))return;
        RECT rc{};
        if(p.interfaceHit)actionThrough=now;
        if(!menuGuard || !worldPointer || !GetClientRect(w,&rc) || rc.right<=0 || rc.bottom<=0)return;
        const float u=(short(LOWORD(p.client))+.5f)/rc.right,v=(short(HIWORD(p.client))+.5f)/rc.bottom;
        const auto hud=std::atomic_load(&pointerHud);
        if(p.interfaceHit || (hud && PopupChange::nearInterface(*hud,u,v)))popup.arm(hud,u,v,now,theaterInput);
    }
};
inline RightClick rightClick;
// A physical tap and a camera drag start with the same button. Keep
// the actual press point across the short hidden-cursor interval until
// either input stream establishes travel. Never move the Windows cursor.
struct ClickAnchor {
    POINT screen{};
    ULONGLONG through{};
    uint64_t generation{},epoch{};
    POINT client{};
    bool orbit{},panel{},released{},action{};
    bool live(const PointerInput& input,ULONGLONG now) const noexcept {
        return through && now<=through && generation==input.generation &&
               epoch==input.epoch && orbit==input.orbit;
    }
    static constexpr int radius=3;
    // Modifier keys and a double-click's second down can still pick
    // the world. A mouse chord belongs to the movement controls.
    static bool accepts(const MSG& m) noexcept {
        return (m.message==WM_LBUTTONDOWN || m.message==WM_LBUTTONDBLCLK) &&
               (m.wParam&~WPARAM(MK_SHIFT|MK_CONTROL))==MK_LBUTTON;
    }
    static bool close(LPARAM a,LPARAM b) noexcept {
        return std::abs(short(LOWORD(a))-short(LOWORD(b)))<=radius &&
               std::abs(short(HIWORD(a))-short(HIWORD(b)))<=radius;
    }
};
inline std::atomic<ClickAnchor> clickAnchor{};
inline PointerHand hand{};
inline bool trackedHand(HWND w) noexcept {
    return w && w==gameWindow && (controllers.sheetHand==w || controllers.displayed.load().side);
}
inline PointerAction actions{};
inline std::atomic<HWND> splitHand{};
inline std::atomic<POINT> splitOrigin{};

// Session totals only. The headset build never logs cursor positions.
inline std::atomic<unsigned> worldClicks{},deferredClicks{},interruptedClicks{};
#ifdef GW2VR_EYE_AUDIT
inline std::atomic<unsigned> mappedMoves{},hoverPresses{};
#endif
// An expired projection cannot be used to pick. A brief missed render
// can still know where the device is. Focus and world loss clear both.
inline void clearField(bool keepHand=false) noexcept {
    actions.clear();
    presentedPick.store({});
    if(!keepHand) {hand.reset();splitHand=nullptr;rightClick.clear();}
    clickAnchor=ClickAnchor{};
    fieldThrough=0;
    actionThrough=0;
    pointerField=PointerInput{};
    std::atomic_store(&pointerHud,std::shared_ptr<const HudFrame>{});
    lastHover=POINT{-1,-1};
}
inline void submitPointer(PointerInput input,std::shared_ptr<const HudFrame> hud={}) noexcept {
    popup.update(hud,GetTickCount64());
    std::atomic_store(&pointerHud,std::move(hud));
    hand.submit(input);
    pointerField=input;
    fieldThrough=GetTickCount64()+90;
}
inline void submitField(PointerField field,PointerProjection projection={}) noexcept {
    submitPointer(PointerInput{{field,projection}});
}
// Route both eyes and the game's free hover at the physical client
// pixel. The world contact can be hundreds of pixels away on a desktop
// camera with a different origin. Keep a pressed control through its
// own highlight/coverage change, even if the next HUD read misses it.
inline PointerRoute pointerRoute(const PointerInput& input,float u,float v,int width,int height,
                                 ULONGLONG now,const ClickAnchor& click,bool* onAction=nullptr) noexcept {
    if(onAction)*onAction=false;
    if(click.panel && click.live(input,now) &&
       std::abs(u*width-click.client.x-.5f)<=ClickAnchor::radius &&
       std::abs(v*height-click.client.y-.5f)<=ClickAnchor::radius)return PointerRoute::Panel;
    const auto hud=std::atomic_load(&pointerHud);
    if(!hud || !hud->current(now,input.generation))return PointerRoute::FromOverlay;
    const bool allow=hud->time>actionThrough.load() && hud->width==unsigned(width) &&
                     hud->height==unsigned(height);
    if(hud->over(u,v,allow)==HudPlane::None)return PointerRoute::World;
    if(onAction && allow && !hud->front.buttons.empty())
        *onAction=hud->actionButton(std::min(unsigned(u*hud->width),hud->width-1),
                                    std::min(unsigned(v*hud->height),hud->height-1));
    return PointerRoute::Panel;
}
// Why that was Panel, for the log only, asked once per key that went there:
// 1 a click on the interface there a moment ago, 2 a dialog is open, 3 the
// interface is drawn at that pixel, 4 a faint cover on or around it, 5
// neither: a walled gap or the picture has changed since the route was
// decided (the walls are not looked at again here), 6 a proven action
// without direct window ink. 0: no longer known.
inline unsigned panelReason(HWND w,POINT client,const PointerInput& input,ULONGLONG now) noexcept {
    RECT r{};
    if(!GetClientRect(w,&r) || r.right<=0 || r.bottom<=0)return 0;
    const float u=(client.x+.5f)/r.right,v=(client.y+.5f)/r.bottom;
    const auto click=clickAnchor.load();
    if(click.panel && click.live(input,now) && std::abs(u*r.right-click.client.x-.5f)<=ClickAnchor::radius &&
       std::abs(v*r.bottom-click.client.y-.5f)<=ClickAnchor::radius)return 1;
    const auto hud=std::atomic_load(&pointerHud);
    if(!hud || !(u>=0 && u<1 && v>=0 && v<1))return 0;
    if(hud->modal)return 2;
    const unsigned cw=(hud->width+3)/4,ch=(hud->height+3)/4;
    if(!cw || !ch || hud->coverage.size()!=size_t(cw)*ch)return 0;
    const unsigned px=std::min(unsigned(u*hud->width),hud->width-1)/4,py=std::min(unsigned(v*hud->height),hud->height-1)/4;
    const unsigned middle=hud->coverage[size_t(py)*cw+px];
    if(middle&0x40)return 3;
    if(hud->time>actionThrough.load() && hud->width==unsigned(r.right) && hud->height==unsigned(r.bottom) &&
       hud->actionButton(unsigned(client.x),unsigned(client.y)))return 6;
    if(middle&0x80)return 5;
    unsigned total=0,n=0;
    for(unsigned j=py?py-1:0;j<std::min(py+2,ch);++j)
        for(unsigned i=px?px-1:0;i<std::min(px+2,cw);++i) {total+=hud->coverage[size_t(j)*cw+i]&31;++n;}
    return (middle&31)>=6 || total>=6*n ? 4:5;
}
// GW2 picks from the last free pointer move. Button events are used
// separately for travel/capture. Rewriting either button (even when both
// are rewritten identically) can turn a valid click into a rejected drag.
// Only the unpressed client coordinate is in the corrected pick space.
// Preserve the physical screen point and button stream. A keyboard
// action can also poll the projected target during its own input tick.
struct PickSpace {
    uint64_t generation{},epoch{};
    bool atHand{};
    AimSource source{};
};
// Only the keyboard path retains a finite target. Preserve the observation
// that produced this hover even if XR publishes again before the key goes out.
struct ActionPick {
    PresentedPick point{};
    uint64_t motion{};
    int width{},height{};
};
inline bool mapHover(HWND window,MSG& msg,PickSpace* world=nullptr,
                     const PointerInput* sampled=nullptr,ActionPick* pick=nullptr,
                     CastPoint* releaseAim=nullptr) noexcept {
    if(world)*world={};
    if(pick)*pick={};
    if(msg.message!=WM_MOUSEMOVE || msg.wParam&(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2) ||
       !window || window!=msg.hwnd || !worldPointer || window!=gameWindow.load() ||
       GetTickCount64()>fieldThrough || !active(window)) return false;
    RECT r{};
    POINT p{short(LOWORD(msg.lParam)),short(HIWORD(msg.lParam))};
    if(!GetClientRect(window,&r) || !PtInRect(&r,p)) return false;
    const auto input=sampled ? *sampled:pointerField.load();
    if(input.theater!=theaterInput.load())return false;
    const auto now=GetTickCount64();
    const auto motion=hand.travel.load();
    if(pick) {pick->motion=motion;pick->width=r.right;pick->height=r.bottom;}
    if(input.theater) {
        if(releaseAim)releaseAim->clear();
        return input.generation!=0 && input.epoch==input.generation;
    }
    // An actual change of the hand before key-up is a new aim. Do not
    // switch back to the old point after the short input poll retires.
    if(releaseAim && releaseAim->point.travel!=motion)releaseAim->clear();
    // A visible desktop control owns its original pixel. Compensating
    // for the game camera here would shift the click during a head turn.
    if(pointerRoute(input,(p.x+.5f)/r.right,(p.y+.5f)/r.bottom,r.right,r.bottom,
                    now,clickAnchor.load())==PointerRoute::Panel) {
        if(releaseAim)releaseAim->clear();
        else castPoint.panel(now);
        return true;
    }
    PointerMap::Pixel pixel{};
    const auto rig=currentPointerRig(now);
    AimSource source{};
    if(releaseAim && releaseAim->resolve(input,rig,GetTickCount64(),r.right,r.bottom,pixel)) {
        if(pick)pick->point=releaseAim->point;
        source=AimSource::Retained;
    } else {
        const auto shown=presentedPick.load();
        source=resolveWorld(input,rig,shown,GetTickCount64(),motion,
                            p.x,p.y,r.right,r.bottom,pixel,pick?&pick->point:nullptr);
    }
    if(source==AimSource::None)return false;
    if(world && input.generation) {
        const auto& field=input.original.field;
        *world={input.generation,input.epoch,
                std::abs(field.sourceX*r.right-p.x-.5f)<=ClickAnchor::radius &&
                std::abs(field.sourceY*r.bottom-p.y-.5f)<=ClickAnchor::radius,source};
    }
    msg.lParam=MAKELPARAM(pixel.x,pixel.y);
#ifdef GW2VR_EYE_AUDIT
    ++mappedMoves;
#endif
    return true;
}
inline std::atomic<bool> movedWhileHidden{};
// Moving a visible *VR* pointer alone is not a request to turn the
// camera. Windows retains the true absolute click position. Only hide
// the corresponding relative motion from an active headset drag in GW2.
// A press, wheel, menu, pointer leaving the client, or change of focus
// always ends sharing before another camera command can be delivered.
inline bool canPoint(HWND window,bool* acquiring=nullptr) noexcept {
    if((!worldPointer && !panelCamera(window)) || !window || !active(window) || releaseQueued ||
       held(VK_LBUTTON) || held(VK_RBUTTON) || held(VK_MBUTTON) ||
       held(VK_XBUTTON1) || held(VK_XBUTTON2)) return false;
    CURSORINFO ci{sizeof(ci)};
    RECT r{};
    if(!GetCursorInfo(&ci)) return false;
    if(!ci.flags) acquiringThrough=0;
    else {
        // GW2 can read dozens of physical mouse packets after our press
        // but before hiding its cursor. Keep that pointer independent of
        // the pending drag. A real button still takes the ordered handoff.
        if(!acquiring || ci.flags!=CURSOR_SHOWING || orbitWindow.load()!=window ||
           GetTickCount64()>=acquiringThrough || (GetCapture() && GetCapture()!=window)) return false;
        *acquiring=true;
    }
    return GetClientRect(window,&r) && ScreenToClient(window,&ci.ptScreenPos) &&
           PtInRect(&r,ci.ptScreenPos);
}
inline std::atomic<ULONGLONG> retainUntil{},turnUntil{};
inline std::atomic<bool> manualDrag{};
inline std::atomic<ULONGLONG> lastDragMotion{};
inline thread_local WPARAM physicalButtons{};
inline thread_local PitchTravel pitchTravel{};
inline thread_local LPARAM pressClient{};
inline thread_local WPARAM pressKeys{};
inline thread_local POINT rawTravel{};
inline thread_local POINT switchMotion{};
inline bool handAllowed(HWND w) noexcept {
    return (worldPointer || panelInput.active(w)) && !manualDrag && w && w==gameWindow && active(w) &&
           (!held(VK_RBUTTON) || splitHand==w) && !held(VK_MBUTTON);
}
// Called from the host before ImGui starts the frame. This same pixel is
// projected onto the headset menu after layout, even when GW2 hides its
// Windows cursor to rotate the camera.
inline bool panelPoint(HWND w,POINT& p) noexcept {
    return (panelCamera(w) || (trackedHand(w) && active(w))) && hand.at(w,p) && ScreenToClient(w,&p);
}
inline bool settingsCamera(HWND w,bool hover) noexcept {
    // When our last mouse-up leaves the queue, GW2 has not necessarily
    // made the Windows cursor visible yet. The panel already has a real
    // client pixel. Losing it here also clears the headset pose history.
    const auto retainHand=[&]() noexcept {
        if(panelInput.active(w) && hand.track(w))return true;
        if((orbitWindow.load()==w || GetTickCount64()<retainUntil.load()) &&
           hand.menu(w,orbitCursor.load()))return true;
        CURSORINFO ci{sizeof(ci)};
        return GetCursorInfo(&ci) && ci.flags==CURSOR_SHOWING && hand.menu(w,ci.ptScreenPos);
    };
    if(!w || !panelInput.widget || gameWindow.load()!=w || !active(w) || sheetInput ||
       !target || !messages || !retainHand()) {
        panelInput.leave();
        return false;
    }
    panelInput.hover=hover;
    panelInput.owner=w;
    return true;
}
inline void handPacket(HWND w,const RAWMOUSE& m,bool steering=false) noexcept {
    const bool down=(m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_DOWN)!=0;
    const bool travel=m.lLastX || m.lLastY;
    // Decide who owns the packet before counting *any* movement.
    // The down can lead or trail the window message. A button-up
    // packet can likewise trail the release and carry the last delta.
    if(!(m.usFlags&MOUSE_MOVE_ABSOLUTE) &&
       !(m.usButtonFlags&~(RI_MOUSE_RIGHT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_UP|
                            RI_MOUSE_WHEEL|RI_MOUSE_HWHEEL))) {
        const bool tail=(m.usButtonFlags&RI_MOUSE_RIGHT_BUTTON_UP) && hand.relative();
        if(splitHand==w || (steering && worldPointer && actions.gameplay) || tail) {
            if(m.usButtonFlags)actions.clear();
            if(!tail && worldPointer && actions.gameplay && !hand.relative())hand.track(w);
            hand.ignore();
            return;
        }
    }
    if((travel || m.usButtonFlags || (m.usFlags&MOUSE_MOVE_ABSOLUTE)) && actions.armed)actions.clear();
    if(m.usFlags&MOUSE_MOVE_ABSOLUTE) {++hand.travel;hand.clear();return;}
    if(!worldPointer) {hand.releaseTap();return;}
    // A confirmed foreground relative stream owns hand translation.
    // A game restore, absolute WM_MOUSEMOVE or head packet never does.
    if(actions.gameplay && !manualDrag && !hand.relative() && !physicalButtons &&
       (travel || down) && !(m.usButtonFlags&~RI_MOUSE_LEFT_BUTTON_DOWN))hand.track(w);
    if(hand.relative() && physicalButtons && !orbitWindow && hidden()) {
        hand.park(w,pressClient);
        hand.ignore();
        return;
    }
    const auto motion=travel ? ++hand.travel : 0;
    if((manualDrag && !hand.relative()) ||
       (m.usButtonFlags&(RI_MOUSE_RIGHT_BUTTON_DOWN|RI_MOUSE_MIDDLE_BUTTON_DOWN|
                          RI_MOUSE_BUTTON_4_DOWN|RI_MOUSE_BUTTON_5_DOWN))) {
        hand.releaseTap();
        return;
    }
    if(travel && hand.engaged()) {
        if(physicalButtons==MK_LBUTTON && !manualDrag && !(m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_UP)) {
            // Keep switch chatter inside the click tolerance. Yield on
            // cumulative travel even before GW2 hides its cursor.
            constexpr LONG radius=ClickAnchor::radius,span=2*radius+1;
            switchMotion.x+=std::clamp(m.lLastX,-span,span);
            switchMotion.y+=std::clamp(m.lLastY,-span,span);
            if(std::abs(switchMotion.x)>radius || std::abs(switchMotion.y)>radius) {
                if(hand.relative()) {
                    clickAnchor=ClickAnchor{};
                    hand.move(w,m.lLastX,m.lLastY,motion);
                } else hand.clear();
            }
        } else hand.move(w,m.lLastX,m.lLastY,motion);
    }
    if(down) {
        const auto now=GetTickCount64();
        const auto input=pointerField.load();
        const auto click=clickAnchor.load();
        const bool pending=!click.released && click.live(input,now);
        hand.rawDown(w,now,pending?&click.screen:nullptr,travel);
    }
}
inline void beginClick(HWND window,const MSG& msg) noexcept {
    rawTravel=switchMotion={};
    pressClient=msg.lParam;
    ClickAnchor click{};
    const auto now=GetTickCount64();
    if(ClickAnchor::accepts(msg) && worldPointer &&
       !manualDrag && active(window) && now<=fieldThrough) {
        POINT p{short(LOWORD(pressClient)),short(HIWORD(pressClient))};
        RECT rc{};
        if(GetClientRect(window,&rc) && PtInRect(&rc,p)) {
            const auto input=pointerField.load();
            bool action=false;
            const bool ui=pointerRoute(input,(p.x+.5f)/rc.right,(p.y+.5f)/rc.bottom,
                                        rc.right,rc.bottom,now,{},&action)==PointerRoute::Panel;
            const auto client=p;
            if(ClientToScreen(window,&p))
                click={p,now+180,input.generation,input.epoch,client,input.orbit,ui,false,action};
        }
    }
    clickAnchor=click;
    if(click.through)++worldClicks;
    if(ClickAnchor::accepts(msg) && handAllowed(window)) {
        POINT client{short(LOWORD(pressClient)),short(HIWORD(pressClient))};
        if(ClientToScreen(window,&client))hand.press(window,now,client);
    } else hand.releaseTap();
    // A return to the prior orbit's origin stays stale even if this
    // click becomes a drag. Allow it if the new click began there too.
    const auto old=orbitCursor.load();
    const auto where=click.through?click.screen:msg.pt;
    if((!movedWhileHidden && !click.through) || (old.x==where.x && old.y==where.y))
        retainUntil=0;
}
inline void endClick(HWND window,const MSG& msg) noexcept {
    auto click=clickAnchor.load();
    const auto now=GetTickCount64();
    // The hardware button poll, queued up, and camera restore are three
    // distinct events. Bridge the last restore only for a registered tap.
    // The next real count, drag, or new press takes ownership immediately.
    if(msg.message==WM_LBUTTONUP && click.generation && worldPointer &&
       physicalButtons==MK_LBUTTON && !(msg.wParam&(MK_RBUTTON|MK_MBUTTON)) &&
       !manualDrag && active(window) && ClickAnchor::close(pressClient,msg.lParam) &&
       click.live(pointerField.load(),now)) {
        click.released=true;
        click.through=now+100;
        clickAnchor=click;
    } else clickAnchor=ClickAnchor{};
}
inline void dragMotion() noexcept {
    if(!manualDrag) {clickAnchor=ClickAnchor{};hand.releaseTap();}
    manualDrag=true;
    lastDragMotion=GetTickCount64();
    if(!worldPointer || physicalButtons!=MK_LBUTTON) retainUntil=0;
}
inline void rawMotion(LONG dx,LONG dy) noexcept {
    // A physical click can move the switch by one count. Accumulate net
    // travel so even slow intentional drags take control. A single packet
    // spanning both ends of the tolerance box always leaves the box.
    if(worldPointer && physicalButtons==MK_LBUTTON && !manualDrag) {
        constexpr LONG radius=ClickAnchor::radius, span=2*radius+1;
        rawTravel.x+=std::clamp(dx,-span,span);
        rawTravel.y+=std::clamp(dy,-span,span);
        if(std::abs(rawTravel.x)<=radius && std::abs(rawTravel.y)<=radius) return;
    }
    dragMotion();
}
inline bool turning() noexcept {
    return GetTickCount64()<turnUntil || (manualDrag && (held(VK_LBUTTON) || held(VK_RBUTTON)) &&
           (!hand.relative() || hidden()));
}
using Position=decltype(&SetCursorPos);
inline Position previousPosition{};
inline void* positionTarget{};
inline bool aiming() noexcept {return GetTickCount64()<aimUntil.load();}
// Keep the visible pointer during our own camera capture and a short
// physical tap. Physical drags and losing focus must still hide it.
inline bool pointing(HWND window,const CURSORINFO& ci,POINT& screen) noexcept {
    if(!window || window!=GetForegroundWindow()) return false;
    if(trackedHand(window) && active(window) && hand.at(window,screen))return true;
    const auto click=clickAnchor.load();
    const auto now=GetTickCount64();
    const bool left=held(VK_LBUTTON);
    const bool eligible=worldPointer && !manualDrag && active(window) &&
        !held(VK_RBUTTON) && !held(VK_MBUTTON);
    if(worldPointer && active(window) && hand.relative() && ci.flags==CURSOR_SHOWING &&
       hand.sample(window,ci.ptScreenPos,screen))return true;
    if(worldPointer && !manualDrag && active(window) && splitHand==window &&
       !left && !held(VK_MBUTTON) && (ci.flags==0 || ci.flags==CURSOR_SHOWING)) {
        // The button can precede the first usable depth or outlast a
        // missed frame. Its origin remains a real physical measurement.
        if(hand.sample(window,ci.ptScreenPos,screen))return true;
        screen=splitOrigin.load();
        return true;
    }
    // The asynchronous button may already be down while the raw and
    // window streams are queued. Do not render the desktop edge in the
    // interval before the split grip claims its first packet.
    if(worldPointer && actions.gameplay && !manualDrag && active(window) &&
       !left && held(VK_RBUTTON) && !held(VK_MBUTTON) && (ci.flags==0 || ci.flags==CURSOR_SHOWING) &&
       hand.sample(window,ci.ptScreenPos,screen))return true;
    const bool picking=left && eligible;
    if(eligible && (left || click.generation) && click.through && now<=click.through &&
       (ci.flags==0 || ci.flags==CURSOR_SHOWING) && click.live(pointerField.load(),now)) {
        screen=click.screen;
        return true;
    }
    if(eligible && (ci.flags==CURSOR_SHOWING || (!ci.flags && (left || orbitWindow==window ||
       now-lastOrbitEnd.load()<=120)))) {
        if(hand.sample(window,ci.ptScreenPos,screen))return true;
    }
    if(ci.flags==CURSOR_SHOWING) {screen=ci.ptScreenPos;return true;}
    if(ci.flags!=0 || !active(window) || held(VK_RBUTTON) || held(VK_MBUTTON)) return false;
    const bool owned=orbitWindow.load()==window;
    if(!owned && now-lastOrbitEnd.load()>(worldPointer?120u:40u)) return false;
    // GetAsyncKeyState can see the switch before the game's window
    // receives its down. During our own orbit, continue the previous
    // sample until the queued press identifies its physical origin.
    if(left && (!picking || click.through || now>fieldThrough)) return false;
    // Never resurrect the old entry pixel after a press takes over.
    // A combined motion/button packet may have no preceding move.
    screen=(owned && !left && !aiming() && !movedWhileHidden)?orbitCursor.load():ci.ptScreenPos;
    return true;
}
#ifdef GW2VR_EYE_AUDIT
// Aggregate only camera-window activity, never keys or text. The test
// DLL snapshots these counters on the source thread at frame boundaries.
inline std::atomic<unsigned> rawOwn{},rawReal{},tagged{},centered{},untagged{},leftPresses{},ups{};
inline std::atomic<POINT> lastMove{},lastPress{};
inline void watchPointer(const char* kind,long x,long y,unsigned flags=0,unsigned buttons=0,DWORD stamp=0) {
    static std::atomic<unsigned> n{};
    const auto err=GetLastError();
    CURSORINFO ci{sizeof(ci)};
    if(GetCursorInfo(&ci) && ++n<3200) {
        FILE* out=nullptr;
        if(!fopen_s(&out,GW2VR_AUDIT_DIR "pointer.tsv","a") && out) {
            fprintf(out,"%llu %s %ld %ld %u %u %ld %ld %u %d %d %d %d %d %lu\n",
                GetTickCount64(),kind,x,y,flags,buttons,ci.ptScreenPos.x,ci.ptScreenPos.y,ci.flags,
                int(orbitWindow.load()!=nullptr),int(releaseQueued.load()),int(held(VK_LBUTTON)),int(held(VK_RBUTTON)),int(aiming()),stamp);
            fclose(out);
        }
    }
    SetLastError(err);
}
#endif
// GW2 saves the visible pixel on entering free look and restores it
// on exit. If the player moved the real pointer to aim while we owned
// free look, that specific restore would move their following click.
// Only decline that exact, stale restore. Never warp to a new position.
// A physical drag always keeps its own normal restore behaviour.
inline bool staleRestore(HWND w,int x,int y) noexcept {
    if(handAllowed(w) && hand.suppress(w,x,y))return true;
    const auto until=retainUntil.load();
    if(!until || GetTickCount64()>until || orbitWindow || !active(w)) return false;
    const auto p=orbitCursor.load();
    if(x!=p.x || y!=p.y) return false;
    CURSORINFO ci{sizeof(ci)};
    RECT r{};
    if(!GetCursorInfo(&ci) || (ci.ptScreenPos.x==x && ci.ptScreenPos.y==y) ||
       !GetClientRect(w,&r) || !ScreenToClient(w,&ci.ptScreenPos) || !PtInRect(&r,ci.ptScreenPos)) return false;
    // Legacy and WM-only path. Only the exact old camera site qualifies
    // when we have no registered physical hand.
    const auto click=clickAnchor.load();
    if(worldPointer && click.generation && click.live(pointerField.load(),GetTickCount64()) &&
       (click.screen.x!=x || click.screen.y!=y) && !manualDrag)return true;
    return retainUntil.exchange(0)==until;
}
inline BOOL WINAPI restorePosition(int x,int y) {
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
#ifndef GW2VR_PLAYER_RELEASE
    if(caller>=first && caller<limit && probe.cursorMove(x,y))return FALSE;
#endif
    if(caller>=first && caller<limit && (retainUntil.load() || hand.engaged() ||
       (actions.gameplay && orbitWindow.load()))) {
        const auto err=GetLastError();
        const auto w=gameWindow.load();
        // The client's automatic camera restore may be requested before
        // its key message. Acquire from the rendered hand only in our own
        // camera interval, and never after an unrendered hardware move.
        const auto now=GetTickCount64();
        if(actions.gameplay && w && !hand.engaged() && handAllowed(w) &&
           now<=fieldThrough && (orbitWindow==w || now<=retainUntil) &&
           !held(VK_LBUTTON) && hand.anchor(w))++actions.handGuards;
        const bool stale=staleRestore(w,x,y);
#ifdef GW2VR_EYE_AUDIT
        if(worldPointer && active(gameWindow.load())) watchPointer(stale?"kept":"restore",x,y);
#endif
        SetLastError(err);
        if(stale) {++keptPoints;return TRUE;}
    }
    const BOOL done=previousPosition(x,y);
    if(done) {
        const auto err=GetLastError();
        hand.warped({x,y});
        SetLastError(err);
    }
    return done;
}
// Headset thread. A camera drag or a grip parks the hand where it was.
inline bool livePointerNow(uint64_t generation,float& u,float& v,PointerGrid* grid=nullptr) noexcept {
    const auto w=gameWindow.load();
    if(!worldPointer || !w || !active(w))return false;
    const bool moving=!manualDrag && !splitHand.load() && !held(VK_LBUTTON) && !held(VK_RBUTTON) && !held(VK_MBUTTON) &&
                      !surface.away();
    if(!hand.live(generation,moving,u,v,grid))return false;
    // Preserve an explicit decision for the same pixel. Crossing a control
    // needs the new pixel's decision, including the click hold and HUD age.
    if(grid && (int(grid->x*grid->width)!=int(u*grid->width) ||
                int(grid->y*grid->height)!=int(v*grid->height))) {
        const auto input=pointerField.load();
        grid->route=input.generation==generation && input.epoch==grid->epoch && input.orbit==grid->orbit ?
            pointerRoute(input,u,v,grid->width,grid->height,GetTickCount64(),clickAnchor.load()) :
            PointerRoute::FromOverlay;
    }
    return true;
}
inline constexpr WPARAM resumeMouse=~WPARAM(0);
// Reserve a return slot before substituting a message. A click during
// head motion can require both a camera release and a fresh hover. A
// Queue overflow must never eat the real button or invent another one.
struct Handoff {
    MSG first{},second{};
    void clear() noexcept {first={};second={};}
    bool holding(HWND w) const noexcept {return w && first.hwnd==w;}
    bool keyboard() const noexcept {
        return PointerAction::key(first.message) || PointerAction::key(second.message);
    }
    bool button() const noexcept {
        const auto edge=[](UINT m) {
            return m>=WM_LBUTTONDOWN && m<=WM_RBUTTONDBLCLK;
        };
        return edge(first.message) || edge(second.message);
    }
    bool reserve(HWND w,const MSG& event) noexcept {
        if(second.hwnd || !w || event.hwnd!=w || !active(w) ||
            !PostMessageW(w,gazeMessage,resumeMouse,0)) return false;
        if(first.hwnd) second=event;
        else first=event;
        return true;
    }
    // The game has lost its window. Drop everything it has not seen yet. A
    // button or key it did see go down must still come up, exactly once.
    void abandon() noexcept {
        const MSG waiting[]{first,second};
        clear();
        for(int i=0;i<2;++i) {
            auto up=waiting[i];
            if(!release(up.message) || (i && presses(waiting[0],up)))continue;
            // Any other button may have come up elsewhere in the meantime.
            if(!PointerAction::key(up.message))
                up.wParam&=~WPARAM(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2);
            PostMessageW(up.hwnd,up.message,up.wParam,up.lParam);
        }
    }
    static bool release(UINT code) noexcept {
        return code==WM_KEYUP || code==WM_LBUTTONUP || code==WM_RBUTTONUP || code==WM_MBUTTONUP || code==WM_XBUTTONUP;
    }
    // Windows numbers a button as down, up, double click.
    static bool presses(const MSG& down,const MSG& up) noexcept {
        if(up.message==WM_KEYUP)return down.message==WM_KEYDOWN && down.wParam==up.wParam;
        return (down.message==up.message-1 || down.message==up.message+1) &&
               (up.message!=WM_XBUTTONUP || HIWORD(down.wParam)==HIWORD(up.wParam));
    }
    MSG pop(MSG replacement={}) noexcept {
        auto out=first;
        if(second.hwnd) {first=second;second=replacement;}
        else first=replacement;
        return out;
    }
    void hover(HWND w,const MSG& from,bool beforeButton) noexcept {
        if(!worldPointer || !active(w)) return;
        MSG point=from;
        if(!beforeButton) {
            CURSORINFO ci{sizeof(ci)};
            if(!GetCursorInfo(&ci)) return;
            POINT heldPoint{};
            if(pointing(w,ci,heldPoint))ci.ptScreenPos=heldPoint;
            point.pt=ci.ptScreenPos;
            if(!ScreenToClient(w,&ci.ptScreenPos)) return;
            point.lParam=MAKELPARAM(ci.ptScreenPos.x,ci.ptScreenPos.y);
        }
        point.message=WM_MOUSEMOVE;
        point.wParam=beforeButton ? from.wParam&(MK_CONTROL|MK_SHIFT) : 0;
        if(!mapHover(w,point) || !reserve(w,point)) return;
        if(beforeButton) {second=first;first=point;}
#ifdef GW2VR_EYE_AUDIT
        watchPointer("resumeHover",short(LOWORD(point.lParam)),short(HIWORD(point.lParam)),unsigned(beforeButton));
#endif
    }
    // The tap handler has already ruled out waiting for a free frame.
    // Order the new hover immediately before the original press.
    bool refresh(HWND w,MSG& click) noexcept {
        if(!ClickAnchor::accepts(click) || first.hwnd || orbitWindow ||
           !worldPointer || !gazeMessage || turning()) return false;
        const auto previous=lastHover.load();
        MSG hover=click;
        hover.message=WM_MOUSEMOVE;
        hover.wParam=click.wParam&(MK_CONTROL|MK_SHIFT);
        if(!mapHover(w,hover) || hover.lParam==MAKELPARAM(previous.x,previous.y)) return false;
        if(!reserve(w,click)) return false;
        click=hover;
        return true;
    }
};
inline thread_local Handoff pendingMouse{};
// A button arriving in the same game tick as our camera release can
// select the previous hover. Give a stationary left tap one free pick
// interval. There is no sleep or manufactured click. Hold at most one
// original pair, only in the playing window. Real travel or another
// button ends the interval on the first delta, before the camera move.
inline constexpr WPARAM finishPick=resumeMouse-1;
inline constexpr WPARAM finishCast=resumeMouse-3,resumeCast=resumeMouse-4;
inline std::atomic<ULONGLONG> lastPickFrame{},pickDue{};
inline void pickFrame(HWND window,ULONGLONG now) noexcept {
    const bool usable=window && worldPointer && active(window);
    lastPickFrame=usable?now:0;
    if(const auto cast=settleDue.load();cast && window && (cameraRests || now-cast>=CastSettle::rest))PostMessageW(window,gazeMessage,finishCast,LPARAM(cast));
    const auto due=pickDue.load();
    if(!due) return;
    if(!window || GetForegroundWindow()!=window) {pickDue=0;return;}
    // Without a pointer there is no hover to wait for, but the click is
    // still the player's.
    if(!usable || now>=due) PostMessageW(window,gazeMessage,finishPick,LPARAM(due));
}
inline bool onInterface(HWND w,const MSG& msg) noexcept;
struct PendingTap {
    MSG down{},up{};
    LPARAM pick{};
    PickSpace world{};
    ULONGLONG due{};
    bool right{}; // reserved right tap, or a theater down awaiting its up
    void clear() noexcept {pickDue=0;*this={};}
    // A late frame or a lost pointer ends the wait, never the click. Only
    // another window in front does.
    bool owed(HWND w) const noexcept {
        return w && down.hwnd==w && due && pickDue==due && GetForegroundWindow()==w;
    }
    bool live(HWND w,ULONGLONG now) const noexcept {
        return owed(w) && worldPointer && now<=due+80 && active(w);
    }
    void release(HWND w,MSG& out,bool interrupt) noexcept {
        if(giveBack(w,out,interrupt))return;
        // A full queue cannot carry extra records. Never retain a
        // real input beyond the validity of its original window.
        SendMessageW(w,down.message,down.wParam,down.lParam);
        if(up.hwnd) SendMessageW(w,up.message,up.wParam,up.lParam);
        if(right && up.hwnd)rightClick.sent(w,up.lParam);
        clear();
    }
    // The add-on lets go of the window, for a map or a loading screen.
    void abandon() noexcept {
        if(owed(down.hwnd)) {
            PostMessageW(down.hwnd,down.message,down.wParam,down.lParam);
            if(up.hwnd) PostMessageW(up.hwnd,up.message,up.wParam,up.lParam);
        }
        if(down.hwnd)clear();
    }
    // In a theater even the press just behind the camera's free hover
    // has a native client pixel. A skill cannot overtake it, either in
    // that queue or while the tap waits for a game tick. Leave walking,
    // modifiers and repeats alone.
    bool precedes(HWND w,const MSG& m) const noexcept {
        if(!w || m.hwnd!=w || m.message!=WM_KEYDOWN || (m.lParam&(LPARAM(1)<<30)))return false;
        const bool screen=theaterInput.load();
        if(!(down.hwnd==w && (right || screen)) &&
           !(screen && pendingMouse.holding(w) && pendingMouse.button()))return false;
        const auto k=m.wParam;
        return k!='W' && k!='A' && k!='S' && k!='D' && k!=VK_SHIFT && k!=VK_CONTROL && k!=VK_MENU;
    }
    bool key(HWND w,MSG& msg) noexcept {
        if(!precedes(w,msg))return false;
        if(!owed(w)) {clear();return false;}
        release(w,msg,true);
        return true;
    }
    bool giveBack(HWND w,MSG& out,bool interrupt) noexcept {
        // No other camera handoff can start while pickDue is set.
        if(up.hwnd && !pendingMouse.reserve(w,up)) return false;
        if(interrupt && !pendingMouse.reserve(w,out)) {
            if(up.hwnd) pendingMouse.clear();
            return false;
        }
#ifdef GW2VR_EYE_AUDIT
        watchPointer(interrupt?"pickDrag":"pickReady",down.pt.x,down.pt.y,unsigned(up.hwnd!=nullptr));
#endif
        out=down;
        if(interrupt) ++interruptedClicks;
        clear();
        manualUntil=GetTickCount64()+32;
        return true;
    }
    // The pointer can move from a panel to the ground before its first
    // depth read finishes. Only revise the hover for the original world
    // point. A drag, panel, focus change or a new view cancels refinement.
    bool latest(HWND w,MSG& point) const noexcept {
        if(!world.generation || manualDrag || orbitWindow || GetCapture() ||
           (physicalButtons&~WPARAM(MK_LBUTTON)))return false;
        point=down;
        point.message=WM_MOUSEMOVE;
        point.wParam=0;
        PickSpace current{};
        return mapHover(w,point,&current) && current.generation==world.generation &&
               current.epoch==world.epoch && current.atHand && point.lParam!=pick;
    }
    void refine(HWND w,MSG& msg) noexcept {
        const auto now=GetTickCount64();
        MSG point{};
        if(!live(w,now) || now>=due || !latest(w,point))return;
        pick=point.lParam;
        msg=point;
    }
    void wake(HWND w,MSG& msg,ULONGLONG token) noexcept {
        if(token!=due || !due) return;
        const auto now=GetTickCount64();
        if(!owed(w)) {clear();return;}
        if(!live(w,now)) {release(w,msg,false);return;}
        if(now<due)return;
        // The last pose may arrive on the deadline itself. Put the
        // corresponding hover immediately before the original buttons.
        // Do not start a second wait or shift either button's origin.
        MSG point{};
        if(!pendingMouse.first.hwnd && now>=lastOrbitEnd.load()+62 &&
           latest(w,point) && pendingMouse.reserve(w,down)) {
            if(!up.hwnd || pendingMouse.reserve(w,up)) {
                msg=point;
                clear();
                manualUntil=now+32;
                return;
            }
            pendingMouse.clear();
        }
        release(w,msg,false);
    }
    void physical(HWND w,MSG& msg,bool directPress=false) noexcept {
        if(!w || msg.hwnd!=w || msg.message<WM_MOUSEFIRST || msg.message>WM_MOUSELAST) return;
        const auto now=GetTickCount64();
        if(down.hwnd && !live(w,now)) {
            if(owed(w)) {release(w,msg,true);return;}
            clear();
        }
        if(right && down.hwnd && up.hwnd) {
            // The hand is never quite still. The click keeps its place and
            // the next hover brings the pointer back to the hand.
            if(msg.message==WM_MOUSEMOVE && !(msg.wParam&(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2))) {
                msg=down;
                msg.message=WM_MOUSEMOVE;msg.wParam=down.wParam&(MK_SHIFT|MK_CONTROL);
                msg.lParam=pick;
            } else release(w,msg,true);
            return;
        }
        if(!down.hwnd) {
            // One deadline for both admission and delivery. Windows
            // can report a 47 ms gap even on consecutive input ticks.
            const auto mature=std::max(lastOrbitEnd.load()+62,castPoint.clicked+CastPoint::catchUp);
            if(pendingMouse.first.hwnd || orbitWindow || !worldPointer) return;
            // A map lasts 90 ms, but we only queue an ordinary tap
            // behind a recent (62 ms) game tick. Decide in one place.
            // Otherwise both paths can decline the same press. A down
            // replayed from the handoff already had its hover.
            const bool panelRight=theaterInput && msg.message==WM_RBUTTONDOWN &&
                msg.wParam==MK_RBUTTON && now<lastOrbitEnd.load()+62 && onInterface(w,msg);
            if((!panelRight && (msg.message!=WM_LBUTTONDOWN || msg.wParam!=MK_LBUTTON)) ||
               now-lastPickFrame.load()>62 || now>=mature) {
                if(directPress) pendingMouse.refresh(w,msg);
                return;
            }
            MSG hover=msg;
            hover.message=WM_MOUSEMOVE;hover.wParam=0;
            if(!mapHover(w,hover,&world)) return;
            down=msg;
            right=panelRight;
            pick=hover.lParam;
            ++deferredClicks;
            due=mature;
            pickDue=due;
            msg=hover;
#ifdef GW2VR_EYE_AUDIT
            watchPointer("pickWait",short(LOWORD(hover.lParam)),short(HIWORD(hover.lParam)),unsigned(due-now));
#endif
            return;
        }
        // The free WM_MOUSEMOVE sent when capture ends has already
        // passed mapHover. Test its untouched screen position. A new
        // free move after release, even by a pixel, must be delivered.
        const auto& last=up.hwnd?up:down;
        const bool repeat=msg.message==WM_MOUSEMOVE && !msg.wParam &&
                          last.pt.x==msg.pt.x && last.pt.y==msg.pt.y;
        const UINT releaseEdge=right?WM_RBUTTONUP:WM_LBUTTONUP;
        const bool atPoint=!up.hwnd && ClickAnchor::close(down.lParam,msg.lParam) &&
            ((msg.message==releaseEdge && !msg.wParam) ||
             (msg.message==WM_MOUSEMOVE && msg.wParam==WPARAM(right?MK_RBUTTON:MK_LBUTTON)));
        if(!manualDrag && (repeat || atPoint)) {
            if(msg.message==releaseEdge) up=msg;
            msg=down;
            msg.message=WM_MOUSEMOVE;msg.wParam=0;
            msg.lParam=pick;
            return;
        }
        release(w,msg,true);
    }
};
inline thread_local PendingTap tap{};
inline bool manualRecent() noexcept {return pickDue || GetTickCount64()<manualUntil.load();}
inline bool press(UINT message) noexcept {
    return message==WM_LBUTTONDOWN || message==WM_RBUTTONDOWN || message==WM_MBUTTONDOWN ||
        message==WM_XBUTTONDOWN || message==WM_LBUTTONDBLCLK || message==WM_RBUTTONDBLCLK ||
        message==WM_MBUTTONDBLCLK || message==WM_XBUTTONDBLCLK;
}
// A physical right hold belongs to the player, not the automatic
// camera. During a split hold GW2 sees free look only. Do not submit
// overlapping left/right game buttons (the game's run chord).
enum class Under {World,Unseen,Beside,Panel};
inline Under under(HWND w,const MSG& msg) noexcept;
inline bool onInterface(HWND w,const MSG& msg) noexcept {return under(w,msg)>=Under::Beside;}
struct RightGrip {
    // Counts survive one slow game frame. Dropping them felt like a sticky
    // mouse, exactly when the frame rate was already low.
    static constexpr ULONGLONG staleMotion=250;
    std::atomic<HWND> window{};
    std::atomic<ULONGLONG> through{},since{};
    std::atomic<bool> drag{},native{};
    // A click on an item, a skill or a name in chat has to reach the game
    // even from an unsteady hand. In the world the same movement may
    // already be a turn, so there the limits stay close to a real tap.
    std::atomic<bool> panel{};
    bool aside{}; // it began on a floating window or outside the rectangle
    std::atomic<bool> kept{}; // and may not steer, see KeptRight
    int slack() const noexcept {return panel?48:8;}
    ULONGLONG patience() const noexcept {return panel && !byText?600:220;}
    // A press that never moved asked for no turn. On the desktop it is a
    // click however long it lasted, and a careful hand in a headset is
    // slow: 5 of 11 still presses in one session were lost to a time limit.
    // In the world a long hold can also wait for the head to steer, so it
    // ends there, and no press is a click once the character was turned.
    static constexpr ULONGLONG hold=1500;
    bool tap(ULONGLONG now) const noexcept {
        const auto held=now-since.load();
        const int moved=travel.load();
        // High sensitivity can issue a body turn inside the tap allowance.
        // Once we sent that command the same press cannot also be a click.
        if(turns.load()!=turnsBefore)return false;
        if(moved<=slack() && held<patience())return true;
        if(panel && !byText)return moved<=slack();
        return moved<=(byText?slack():3) && held<hold;
    }
    // Aggregates only. Why a released press was not a click.
    std::atomic<unsigned> panels{},worlds{},movedRaw{},movedCursor{},slow{},blocked{},crowded{},steered{};
    std::atomic<unsigned> beside{},unseen{}; // on the interface only by its text nearby, no picture to ask
    // Only text nearby, no window under the hand. It may be a name, and it
    // may be the ground between two names: room to wobble, the world's times.
    std::atomic<bool> byText{};
    std::atomic<unsigned> longest{}; // ms, of a motionless press that was too slow
    void refuse(ULONGLONG now,bool receiving) noexcept {
        if(travel>slack()) {++(byCursor?movedCursor:movedRaw);return;}
        if(turns.load()!=turnsBefore) {++steered;return;}
        if(!tap(now)) {
            ++slow;
            longest=std::max(longest.load(),unsigned(std::min<ULONGLONG>(now-since.load(),60000)));
        } else ++(receiving?crowded:blocked);
    }
    std::atomic<unsigned> refused{},busy{},other{},foreign{};
    std::atomic<int> horizontal{},travel{};
    std::atomic<ULONGLONG> movedAt{},strokeAt{};
    std::atomic<unsigned> revoked{};
    std::atomic<unsigned> starts{},taps{},rawMoves{},turns{};
    WNDPROC_SENDTOGAME send{};
    std::atomic<int> pressed{};
    // Only the game message thread reads or writes this real press.
    MSG original{};
    // Where Windows had its cursor at the press. The message itself may
    // carry the logical hand, which can be anywhere else.
    POINT screenDown{};
    unsigned turnsBefore{};
    bool relativeDown{},byCursor{};
    // Raw button packets can beat WM_RBUTTONDOWN. Retain only the
    // displacement from that hardware press and its immediate followups.
    // The window press must independently qualify before it can be used.
    struct Leading {
        HWND owner{};
        HANDLE device{};
        ULONGLONG when{};
        unsigned permit{};
        int x{},distance{},y{};
    } leading;
    void precede(HWND w,HANDLE device,const RAWMOUSE& m) noexcept {
        if(m.usButtonFlags&RI_MOUSE_RIGHT_BUTTON_DOWN)
            leading={w,device,GetTickCount64(),revoked.load()};
        if(!leading.owner) return;
        if(leading.owner!=w || leading.device!=device || leading.permit!=revoked.load() ||
           GetTickCount64()-leading.when>50 || !receiving(w) || native ||
           (m.usFlags&MOUSE_MOVE_ABSOLUTE) || (m.usButtonFlags&~RI_MOUSE_RIGHT_BUTTON_DOWN) ||
           m.lLastX>4096 || m.lLastX< -4096 || m.lLastY>4096 || m.lLastY< -4096) {
            leading={};return;
        }
        leading.x=std::clamp(leading.x+int(m.lLastX),-4096,4096);
        leading.y=std::clamp(leading.y+int(m.lLastY),-4096,4096);
        leading.distance=std::min(4096,leading.distance+int(std::abs(m.lLastX)+std::abs(m.lLastY)));
    }

    bool isolated(HWND w) const noexcept {
        return w && w==gameWindow.load() && !panelInput.active(w) &&
            active(w) && !held(VK_MENU) && !held(VK_CONTROL) && !held(VK_ESCAPE) &&
            !held(VK_LWIN) && !held(VK_RWIN) && !held(VK_LBUTTON) && !held(VK_MBUTTON) &&
            !held(VK_XBUTTON1) && !held(VK_XBUTTON2);
    }
    bool allowed(HWND w) const noexcept {return through.load()>=GetTickCount64() && isolated(w);}
    // Preserve ownership of a physical press over a single long game
    // frame. This grants no ability to turn, move the camera or send keys.
    // Those still require a fresh permit. An explicit revocation wins.
    bool recent() const noexcept {
        const auto until=through.load();
        const auto now=GetTickCount64();
        return until && (now<=until || now-until<=150);
    }
    bool receiving(HWND w) const noexcept {return recent() && isolated(w);}
    bool owns(HWND w) const noexcept {return w && window.load()==w;}
    bool cameraCursor(HWND w) const noexcept {
        // GW2 can restore its cursor one input tick after it has seen
        // the free-look release. Preserve ownership across that gap.
        const auto end=lastOrbitEnd.load();
        return orbitWindow.load()==w || !hidden() || (end && GetTickCount64()-end<=125);
    }
    // The asynchronous button can precede BOTH the raw packet and
    // WM_RBUTTONDOWN. Do not stop a valid XR orbit while that press is
    // in flight. Only the real delivered button can authorize a turn.
    bool arriving(HWND w) const noexcept {
        return !native && !kept && !owns(w) && (GetAsyncKeyState(VK_RBUTTON)&0x8000) &&
            receiving(w) && cameraCursor(w);
    }
    // Keep the distinction between a captured grip and a new permission
    // to inject a camera packet. After a missed XR sample the first one
    // survives, so a valid feed can recover without a physical re-grip.
    bool claimed(HWND w) const noexcept {
        return owns(w) && isolated(w) && (GetAsyncKeyState(VK_RBUTTON)&0x8000);
    }
    bool holding(HWND w) const noexcept {
        return owns(w) && allowed(w) && (GetAsyncKeyState(VK_RBUTTON)&0x8000);
    }
    bool confirmed(HWND w) const noexcept {
        return holding(w) && (drag || ((!panel || byText) && GetTickCount64()-since.load()>=120));
    }
    void allow(bool on) noexcept {
        through=on ? GetTickCount64()+110 : 0;
        if(!on) {horizontal=0;++revoked;}
    }
    void message(HWND w,int direction,bool down) const noexcept {
        if(!w || !send || !direction) return;
        const UINT vk=direction>0 ? VK_LEFT : VK_RIGHT;
        const UINT scan=MapVirtualKeyW(vk,MAPVK_VK_TO_VSC_EX)&255;
        const LPARAM flags=LPARAM(1u|(scan<<16)|(1u<<24)|(down?0u:0xc0000000u));
        send(w,down?WM_KEYDOWN:WM_KEYUP,vk,flags);
    }
    bool canTurn(HWND w,unsigned id) const noexcept {
        return confirmed(w) && hidden() && orbitWindow.load()==w && !releaseQueued &&
               !held(VK_LEFT) && !held(VK_RIGHT) && starts.load()==id;
    }
    // Send only to the Nexus host. Never take over a physical arrow.
    void turn(HWND w,int direction,unsigned id) noexcept {
        if(direction && !canTurn(w,id)) direction=0;
        press(w,direction);
    }
    // Letting go of the button ends the player's stroke, not the turn it
    // already asked for. The view is there. Bring the body along, within
    // the same private free look and never against any other input.
    bool canFinish(HWND w) const noexcept {
        return !owns(w) && isolated(w) && !(GetAsyncKeyState(VK_RBUTTON)&0x8000) && hidden() &&
               orbitWindow.load()==w && !releaseQueued && !held(VK_LEFT) && !held(VK_RIGHT);
    }
    void finish(HWND w,int direction) noexcept {
        if(direction && !canFinish(w)) direction=0;
        press(w,direction);
    }
    void press(HWND w,int direction) noexcept {
        const int old=pressed.exchange(direction);
        if(old==direction) return;
        if(old && !held(old>0?VK_LEFT:VK_RIGHT)) message(w,old,false);
        if(direction) {message(w,direction,true);++turns;}
    }
    void turn(HWND w,int direction) noexcept {turn(w,direction,starts.load());}
    void clear(HWND w) noexcept {
        // The window up can beat the raw up carrying the last camera
        // counts. Rebase the headset preview before it can treat those
        // counts as free pointer movement. The registered hand stays put.
        if(w && splitHand.load()==w)hand.ignore();
        splitHand=nullptr;
        window=nullptr;
        turn(w,0);
        horizontal=travel=0;drag=false;
    }
    bool begin(HWND w,const MSG& msg) noexcept {
        const auto initial=leading;
        leading={};
        if(!recent()) {++refused;return false;}
        if(!isolated(w) || (msg.wParam&(MK_LBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2|MK_CONTROL))) {
            ++other;return false;
        }
        if((physicalButtons&MK_LBUTTON) || pendingMouse.first.hwnd || pickDue) {++busy;return false;}
        if(!cameraCursor(w)) {++foreign;return false;}
        native=false;
        if(owns(w)) clear(w);
        original=msg;horizontal=travel=0;drag=false;movedAt=strokeAt=0;
        screenDown=msg.pt;turnsBefore=turns;byCursor=false;
        panel=!aside && onInterface(w,msg);
        ++(panel?panels:worlds);
        const auto where=under(w,msg);
        byText=panel && where==Under::Beside;
        if(byText)++beside;
        else if(where==Under::Unseen)++unseen;
        since=GetTickCount64();
        relativeDown=initial.owner==w && initial.permit==revoked.load() && since.load()-initial.when<=50;
        if(relativeDown &&
           initial.distance && (GetAsyncKeyState(VK_RBUTTON)&0x8000)) {
            horizontal=initial.x;travel=initial.distance;drag=initial.distance>(panel?slack():3);
            if(drag && !aside)splitPitch(starts.load()+1,initial.x,initial.y,initial.when);
            if(initial.x) movedAt=strokeAt=initial.when;
            ++rawMoves;
        }
        if(worldPointer && actions.gameplay) {
            // The OS down coordinates can be the previous turn's end.
            // A valid logical hand wins, even on a second or third turn.
            if(!hand.engaged())hand.anchor(w);
            if(hand.engaged())hand.message(w,original);
            POINT p{short(LOWORD(original.lParam)),short(HIWORD(original.lParam))};
            RECT rc{};
            if(GetClientRect(w,&rc) && PtInRect(&rc,p) && ClientToScreen(w,&p)) {
                splitOrigin=p;
                hand.hold(w,p);
                if(relativeDown)hand.track(w);
                splitHand=w;
            }
        }
        ++starts;
        window=w;
        return true;
    }
    void move(LONG dx,LONG dy) noexcept {
        // Never accumulate discontinuities, device warps or a cursor
        // restoration as intent. Only relative hardware counts arrive here.
        if((!dx && !dy) || dx>4096 || dx< -4096 || dy>4096 || dy< -4096) return;
        ++rawMoves;
        if(dx) {
            const auto now=GetTickCount64();
            const auto previous=movedAt.exchange(now);
            if(!previous || now-previous>staleMotion) horizontal=0;
            if(!previous || now-previous>=140) strokeAt=now;
            horizontal.fetch_add(int(dx));
        }
        const int distance=int(std::abs(dx)+std::abs(dy));
        if(travel.fetch_add(distance)+distance>(panel?slack():3)) drag=true;
        if(drag && !aside) {
            if(held(VK_LBUTTON) || held(VK_MBUTTON))gripTilt={};
            else splitPitch(starts.load(),int(dx),int(dy),GetTickCount64());
        }
    }
    int takeMotion() noexcept {
        const int x=horizontal.exchange(0);
        return GetTickCount64()-movedAt.load()<=staleMotion ? x : 0;
    }
};
inline RightGrip grip;
// Is this press on the game's own interface? Ask the picture the wearer
// is looking at, at the hand he is pointing with.
inline Under under(HWND w,const MSG& msg) noexcept {
    MSG at=msg;
    if(hand.relative())hand.message(w,at);
    RECT rc{};
    if(!GetClientRect(w,&rc) || rc.right<=0 || rc.bottom<=0)return Under::World;
    const float u=(short(LOWORD(at.lParam))+.5f)/rc.right,v=(short(HIWORD(at.lParam))+.5f)/rc.bottom;
    const auto input=pointerField.load();
    const auto now=GetTickCount64();
    if(pointerRoute(input,u,v,rc.right,rc.bottom,now,{})==PointerRoute::Panel)return Under::Panel;
    // A name in the chat or the party list is thin text without a window
    // behind it. Between two letters, or on a stroke that fills a third of
    // a cell, the plane test says world, and the press got the world's
    // limits: 0 of 18 right presses in one session began "on interface".
    const auto hud=std::atomic_load(&pointerHud);
    if(!hud || !hud->current(now,input.generation))return Under::Unseen;
    return PopupChange::nearInterface(*hud,u,v)?Under::Beside:Under::World;
}
inline uint64_t steeringStamp() noexcept {
    const uint64_t id=grip.starts.load();
    return (id<<1) | unsigned(splitHand.load()!=nullptr);
}
// The raw left button and its first physical deltas can reach GW2
// before the window gets its down. Observe these counts on the input
// thread only. They cannot turn the desk until GW2 has captured a
// confirmed drag. Neither button records nor X are replayed to GW2.
struct LeftStart {
    HWND owner{};
    HANDLE device{};
    ULONGLONG when{};
    int x{};
    void observe(HWND w,HANDLE source,const RAWMOUSE& m) noexcept {
        const auto now=GetTickCount64();
        if(m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_DOWN)*this={w,source,now};
        if(!owner)return;
        if(owner!=w || device!=source || now-when>50 || (m.usFlags&MOUSE_MOVE_ABSOLUTE) ||
           (m.usButtonFlags&~RI_MOUSE_LEFT_BUTTON_DOWN) || m.lLastX>4096 || m.lLastX< -4096 ||
           held(VK_RBUTTON) || held(VK_CONTROL) || held(VK_MENU) || physicalButtons) {
            *this={};
            return;
        }
        x=std::clamp(x+int(m.lLastX),-4096,4096);
    }
    int take(HWND w) noexcept {
        const int dx=owner==w && GetTickCount64()-when<=50 ? x:0;
        *this={};
        return dx;
    }
};
inline thread_local LeftStart leftStart{};
// Observe X on a native left drag. GW2 owns both button edges and all
// original movement. Only a current, hidden game capture may accept the
// extra headset contribution and only for the matching physical press.
struct LeftOrbit {
    std::atomic<unsigned> id{},permitted{},mirrored{};
    std::atomic<int> horizontal{};
    std::atomic<uint64_t> through{},moved{};
    std::atomic<HWND> window{};
    void clear() noexcept {
        window=nullptr;
        permitted=mirrored=0;through=0;
        horizontal=0;moved=0;
    }
    void begin(HWND w) noexcept {
        clear();
        ++id;
        window=w;
        record(w,leftStart.take(w));
    }
    bool alone(HWND w) const noexcept {
        return w && w==window && active(w) && gameWindow.load()==w &&
            (GetAsyncKeyState(VK_LBUTTON)&0x8000) && !held(VK_RBUTTON) &&
            !held(VK_CONTROL) && !held(VK_MENU) && !held(VK_LWIN) && !held(VK_RWIN) &&
            !held(VK_ESCAPE) && !held(VK_MBUTTON) && !held(VK_XBUTTON1) && !held(VK_XBUTTON2);
    }
    void record(HWND w,LONG x) noexcept {
        if(!x || !alone(w) || x>4096 || x< -4096) return;
        const auto now=GetTickCount64();
        if(now-moved.exchange(now)>88) horizontal=0;
        horizontal.fetch_add(int(x));
    }
    bool acquired(HWND w) const noexcept {
        return alone(w) && !orbitWindow && !releaseQueued && !grip.owns(w) &&
               manualDrag && hidden() && !pickDue;
    }
    unsigned read(HWND w,int& x) noexcept {
        const auto stamp=id.load();
        if(!stamp || !acquired(w)) return 0;
        const auto now=GetTickCount64();
        const int count=horizontal.exchange(0);
        x=now-moved.load()<=88 ? count:0;
        return id==stamp?stamp:0;
    }
    void confirm(unsigned stamp,bool steering,bool fresh) noexcept {
        if(!steering || stamp!=id) stamp=0;
        mirrored=stamp;
        if(!fresh) stamp=0;
        if(!stamp && permitted.exchange(0)) packets.clear();
        if(stamp) {
            through=GetTickCount64()+85;
            permitted=stamp;
        }
    }
    bool current(HWND w,unsigned stamp) const noexcept {
        return stamp && stamp==permitted && stamp==id && GetTickCount64()<=through && acquired(w);
    }
};
inline LeftOrbit leftOrbit;
// Ctrl shows names in the game and is held for seconds while the player
// looks about. A held modifier stopped the head camera 26 times in 50
// minutes of play, 78 s in all, 12 of them in the middle of a head turn. A
// drag the game has already taken (our press is down, its cursor hidden)
// needs no new press, so it can go on under the key. Starting one stays
// forbidden: that press would be a Ctrl click. A skill key with Ctrl still
// takes the press away in order (actionEdge), a mouse button too. Alt is
// left out: its keys arrive as system keys and would not.
inline bool underCtrl(HWND w) noexcept {
    return !switches::ctrlRest.on() && w && orbitWindow.load()==w && !releaseQueued && hidden();
}
// Every button and key that ends a camera drag, but for Ctrl itself.
inline bool nothingButCtrl() noexcept {
    for(int key:{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2,VK_ESCAPE,VK_MENU,VK_SHIFT,VK_LWIN,VK_RWIN})
        if(GetAsyncKeyState(key)&0x8000) return false;
    return true;
}
inline bool idleMouse() noexcept {
    if(controllers.gameButton)return false;
    if(settleDue || actions.current(gameWindow,GetTickCount64()))return false;
    if(grip.claimed(gameWindow) || grip.arriving(gameWindow)) return true;
    if(underCtrl(gameWindow)) return !manualRecent() && !aiming() && !turning() && nothingButCtrl();
    if(manualRecent() || aiming() || turning()) return false;
    for(int key:{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2,
                 VK_ESCAPE,VK_MENU,VK_CONTROL,VK_SHIFT,VK_LWIN,VK_RWIN})
        if((GetAsyncKeyState(key)&0x8000) && !ours(key)) return false;
    return true;
}
inline void invalidateOrbit() noexcept {
    gazeUntil=0;
    ++gazeEpoch;
    packets.clear();
    queuedRepeat=acquiringThrough=0;
    queuedMotion=0;
}
inline bool finishOrbit(HWND w) noexcept {
    if(!w || !orbitWindow.compare_exchange_strong(w,nullptr)) return false;
    invalidateOrbit();
    releaseQueued=false;
    lastOrbitEnd=GetTickCount64();
    // The stop message can precede the WM_INPUT for a real move.
    // Require movement and a matching restoration inside the game even
    // if the render-thread button poll wins this race.
    retainUntil=lastOrbitEnd.load()+(movedWhileHidden?90:48);
#ifdef GW2VR_EYE_AUDIT
    if(active(w)) watchPointer("release",orbitCursor.load().x,orbitCursor.load().y);
#endif
    ++orbitEnds;
    return true;
}
// Keep a synthetic release paired with the camera, including when a
// physical press takes over in the middle of the game's message queue.
inline void cameraUp(MSG& msg) noexcept {
    msg.message=WM_LBUTTONUP;msg.wParam=0;msg.lParam=orbitPoint.load();
    cameraDispatch.mark(msg);
}
inline void releaseNow(HWND w) noexcept {
    MSG up{w};
    cameraUp(up);
    SendMessageW(w,up.message,up.wParam,up.lParam);
    cameraDispatch={};
}
inline void endOrbit(bool unhook=false) noexcept {
    invalidateOrbit();
    const HWND w=orbitWindow.load();
    if(!w) return;
    if(!unhook) {
        if(releaseQueued.exchange(true)) return;
        if(w!=orbitWindow.load()) {releaseQueued=false;return;}
        if(PostMessageW(w,gazeMessage,0,0)) return;
    }
    if(finishOrbit(w)) {
        if(GetWindowThreadProcessId(w,nullptr)==GetCurrentThreadId()) releaseNow(w);
        else ownOrbit.post(w,orbitPoint.load());
    }
}
inline bool orbitReady(HWND w) noexcept {
    if(!messages || !target || !gazeMessage || releaseQueued || gameWindow.load()!=w || !active(w) || pickDue || !idleMouse()) return false;
    gazeUntil=GetTickCount64()+125;
    return true;
}
inline bool relative(HWND w,int dx,int dy,unsigned leftId=0) noexcept {
    if(!target || releaseQueued || !active(w)) return false;
    if(leftId) {
        if(!leftOrbit.current(w,leftId)) return false;
    } else if(orbitWindow.load()!=w || !hidden() || !idleMouse()) return false;
    else acquiringThrough=0;
    INPUT move{};move.type=INPUT_MOUSE;
    move.mi.dwFlags=MOUSEEVENTF_MOVE;
    move.mi.dwExtraInfo=packets.put(dx,dy,leftId);
    if(!move.mi.dwExtraInfo || SendInput(1,&move,sizeof move)!=1) return false;
    ++relativeMoves;
    return true;
}
inline bool orbit(HWND w,int dx,int dy,bool initiate) noexcept {
    if(!orbitReady(w) || (!dx && !dy) || std::abs(dx)>48 || std::abs(dy)>48) return false;
    if(grip.owns(w) && !grip.holding(w)) return false;
    if(!initiate) return relative(w,dx,dy);
    // A registered message is only a wake-up. Never trust window
    // message data for deltas or for permission to begin an orbit.
    const ULONG_PTR motion=ULONG_PTR(uint16_t(dx))|(ULONG_PTR(uint16_t(dy))<<16)|
                           (initiate ? ULONG_PTR(1)<<32 : 0);
    ULONG_PTR empty=0;
    if(!queuedMotion.compare_exchange_strong(empty,motion)) return true;
    if(PostMessageW(w,gazeMessage,gazeEpoch.load(),0)) return true;
    queuedMotion=0;
    return false;
}
// Both halves of a reserved right press, now known to be a click. Send the
// hover first, as for a left click, and let a camera release settle. msg
// holds the up and becomes the first message for the game.
inline bool deliverRightTap(HWND w,const MSG& down,bool panel,MSG& msg) noexcept {
    // One click is one place. An absolute device reports its up elsewhere
    // if the game has put the cursor back at an old camera site.
    if(worldPointer) {msg.lParam=down.lParam;msg.pt=down.pt;}
    const MSG up=msg;
    const auto now=GetTickCount64();
    popup.press(now);
    rightClick.queued(w,down.lParam,panel);
    const bool owned=finishOrbit(w);
    if(worldPointer && active(w)) {
        MSG hover=down;
        hover.message=WM_MOUSEMOVE;hover.wParam=down.wParam&(MK_SHIFT|MK_CONTROL);
        PickSpace world{};
        mapHover(w,hover,&world);
        const auto mature=lastOrbitEnd.load()+62,frame=lastPickFrame.load();
        if(frame && now-frame<=250 && now<mature) {
            tap.down=down;tap.up=up;tap.pick=hover.lParam;tap.world=world;
            tap.right=true;tap.due=mature;
            pickDue=mature;
            if(owned && pendingMouse.reserve(w,hover))cameraUp(msg);
            else {
                if(owned)releaseNow(w);
                msg=hover;
            }
            return true;
        }
        if(!owned && pendingMouse.reserve(w,down)) {
            if(pendingMouse.reserve(w,up)) {msg=hover;return true;}
            pendingMouse.clear();
        }
    }
    if(owned) {
        if(pendingMouse.reserve(w,down) && pendingMouse.reserve(w,up)) {cameraUp(msg);return true;}
        pendingMouse.clear();
        releaseNow(w);
    }
    if(pendingMouse.reserve(w,up)) msg=down;
    else SendMessageW(w,down.message,down.wParam,down.lParam);
    return true;
}
// A right press that began outside the rectangle and may not steer. The game
// gets it once the mouse really moves, as its own drag. A click there is
// not meant for whatever lies under the resting hand.
struct KeptRight {
    MSG down{};
    int travel{};
    bool go{},outsideSheet{};
    void set(const MSG& m,bool onSheet=false) noexcept {
        down=m;travel=0;go=false;outsideSheet=onSheet;grip.kept=true;surface.keepRight(true);
    }
    void clear(bool given=false) noexcept {
        if(down.hwnd) {grip.kept=false;surface.keepRight(false);}
        down={};travel=0;go=given;outsideSheet=false;
    }
};
inline thread_local KeptRight keptRight{};
// Retain a potential tap until release or real travel. During an existing
// XR orbit keep its cursor capture, including when the player grips right
// in the middle of a head turn. A tap returns the original events once.
inline bool splitMessage(HWND w,MSG& msg) noexcept {
    // Keep just the original panel point on the queue thread. A native
    // drag still goes straight to GW2. If a small wobble nevertheless
    // opens a list, the next head movement must not close it.
    static thread_local MSG panelPress{};
    const auto code=msg.message;
    const auto eat=[&] {msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;return true;};
    if(code==WM_KEYDOWN && msg.wParam==VK_ESCAPE) {
        leftStart={};leftOrbit.clear();
        actionThrough=GetTickCount64();
        if(clickAnchor.load().action)clickAnchor=ClickAnchor{};
        popup.clear();
        grip.native=false;grip.allow(false);grip.clear(w);return false;
    }
    // A reserved right button can still be a drag. It cannot close a
    // game menu until it is actually handed to the game.
    if(press(code)) {
        panelPress={};
        if(code!=WM_RBUTTONDOWN && code!=WM_RBUTTONDBLCLK)popup.press(GetTickCount64());
        rightClick.clear();
    }
    if(press(code) || code==WM_LBUTTONUP) {
        leftOrbit.clear();
        if(code!=WM_LBUTTONDOWN && code!=WM_LBUTTONDBLCLK)leftStart={};
    }
    if(code==WM_RBUTTONDOWN || code==WM_RBUTTONDBLCLK) {
        clickAnchor=ClickAnchor{};
        const bool again=keptRight.go;
        keptRight.clear();
        grip.aside=!again && surface.engaged() && surface.aside();
        if(again || !grip.begin(w,msg)) {
            if(grip.aside) {keptRight.set(msg);return eat();}
            popup.press(GetTickCount64());
            if(worldPointer && active(w) && hand.relative())hand.message(w,msg);
            if(theaterInput && menuGuard && worldPointer && active(w) && onInterface(w,msg))
                panelPress=msg;
            hand.releaseTap();grip.native=true;return false;
        }
        ++rightPresses;
        manualUntil=aimUntil=turnUntil=0;
        return eat();
    }
    if(code==WM_RBUTTONUP) {
        // The game had this press all along. A menu may follow it too.
        if(grip.native && worldPointer && active(w) && (!manualDrag || panelPress.hwnd==w)) {
            MSG at=msg;
            const bool relative=hand.relative();
            if(relative)hand.message(w,at);
            if(theaterInput && panelPress.hwnd==w && DWORD(msg.time-panelPress.time)<=600 &&
               std::abs(short(LOWORD(at.lParam))-short(LOWORD(panelPress.lParam)))<=12 &&
               std::abs(short(HIWORD(at.lParam))-short(HIWORD(panelPress.lParam)))<=12)
                rightClick.queued(w,panelPress.lParam,true);
            else if(!manualDrag && relative)rightClick.queued(w,at.lParam,onInterface(w,at));
        }
        panelPress={};
        grip.native=false;grip.leading={};
    }
    if(!grip.owns(w)) return false;
    if(code==WM_RBUTTONUP && grip.aside) {grip.clear(w);return eat();}
    if(code==WM_RBUTTONUP) {
        const auto now=GetTickCount64();
        // A hover on its way back is not a reason to lose a click.
        if(pendingMouse.first.hwnd && !pendingMouse.second.hwnd &&
           pendingMouse.first.message==WM_MOUSEMOVE && !pendingMouse.first.wParam)pendingMouse.clear();
        // The headset may have revoked its permit in the meantime. That
        // ends the steering. The game is still owed the press it never saw.
        const bool receiving=grip.isolated(w),panel=grip.panel;
        const bool click=grip.tap(now) && receiving && !pendingMouse.first.hwnd;
        if(!click)grip.refuse(now,receiving);
        grip.clear(w);
        if(!click) return eat();
        if((grip.relativeDown || hand.relative()) && handAllowed(w))hand.rightTap(w,grip.original,msg);
        manualUntil=now+32;
        ++grip.taps;
        return deliverRightTap(w,grip.original,panel,msg);
    }
    if(code==WM_MOUSEMOVE) {
        // Free look recentres the system pointer, sometimes before the
        // cursor hides. Only raw physical counts prove travel in this
        // state. Keep the pixel fallback for a normal visible pointer of
        // an absolute device, from where Windows had it at the press.
        if(!grip.relativeDown && !hand.relative() && orbitWindow.load()!=w && !hidden() &&
           !CameraPackets::tagged(ULONG_PTR(GetMessageExtraInfo()))) {
            const int moved=int(std::max(std::abs(msg.pt.x-grip.screenDown.x),std::abs(msg.pt.y-grip.screenDown.y)));
            if(moved>grip.slack()/2) {
                if(grip.travel<=grip.slack())grip.byCursor=true;
                grip.drag=true;grip.travel=std::max(grip.travel.load(),grip.slack()+1);
            } else grip.travel=std::max(grip.travel.load(),moved);
        }
        return eat();
    }
    if(code==WM_MOUSEWHEEL || code==WM_MOUSEHWHEEL) {
        // Zoom never transfers the right button to GW2 or breaks the
        // player's hold. Let the wheel itself reach the normal handler.
        msg.wParam&=~WPARAM(MK_RBUTTON);return true;
    }
    // A real left press during a reserved right hold belongs to GW2.
    // End our private free look first. Hand back the two physical presses
    // in order, so both-button movement works without a synthetic chord.
    if((code==WM_LBUTTONDOWN || code==WM_LBUTTONDBLCLK) && (msg.wParam&MK_RBUTTON) &&
       active(w) && !pendingMouse.first.hwnd && !pickDue) {
        const auto right=grip.original;
        grip.clear(w);
        grip.native=true;
        manualUntil=GetTickCount64()+70;
        physicalButtons=pressKeys=MK_LBUTTON|MK_RBUTTON;
        beginClick(w,msg);
        if(finishOrbit(w)) {
            if(pendingMouse.reserve(w,right) && pendingMouse.reserve(w,msg)) {
                cameraUp(msg);
                return true;
            }
            pendingMouse.clear();
            releaseNow(w);
        }
        if(pendingMouse.reserve(w,msg)) msg=right;
        else SendMessageW(w,right.message,right.wParam,right.lParam);
        return true;
    }
    if(press(code)) {
        grip.clear(w);
        msg.wParam&=~WPARAM(MK_RBUTTON);
    }
    return false;
}
inline void levelPhysical(MSG& msg,HWND window) noexcept {
    if(msg.message!=WM_MOUSEMOVE || !cameraDrag(msg.wParam))return;
    const auto route=tiltRoute.read();
    const bool native=TiltRoute::kind(route)==ElevationRoute::Native;
    if(!level && !native)return;
    // Windows can repeat the down pixel when GW2 hides the cursor.
    // Centre only real camera travel. Otherwise a motionless click near
    // the top or bottom becomes a drag hundreds of pixels long.
    if((msg.wParam&pressKeys) && ClickAnchor::close(pressClient,msg.lParam) && !manualDrag) {
#ifdef GW2VR_EYE_AUDIT
        if(active(window)) watchPointer("stationary",short(LOWORD(msg.lParam)),short(HIWORD(msg.lParam)),unsigned(msg.wParam));
#endif
        return;
    }
    const auto error=GetLastError();
    RECT rect{};
    if(active(window) && hidden() && GetClientRect(window,&rect)) {
        POINT origin{};
        const bool physical=(native || pitchStep.mirrored()) && manualDrag && singleDrag(physicalButtons) && (physicalButtons&msg.wParam) &&
            !orbitWindow && !panelInput.active(window) && !CameraPackets::tagged(ULONG_PTR(GetMessageExtraInfo()));
        if(ClientToScreen(window,&origin) && OffsetRect(&rect,origin.x,origin.y) &&
           levelCameraMove(msg,window,true,true,rect,physical && !native?&pitchStep:nullptr,GetTickCount64(),
                           physical && native?&handTilt:nullptr,route,pitchStep.stroke())) ++moves;
    }
    SetLastError(error);
}
// A wake-up can repeat the initial motion of an existing orbit. It cannot
// choose a point or create a press. Validate ownership on both threads.
inline constexpr LPARAM freeLookRepeat=-1;
inline bool mayRepeat(HWND w,LPARAM owner) noexcept {
    if(!w || gameWindow.load()!=w || orbitWindow.load()!=w || releaseQueued ||
       queuedMotion || !active(w) || GetTickCount64()>gazeUntil) return false;
    if(owner!=freeLookRepeat) return owner && owner==LPARAM(grip.starts.load()) && grip.confirmed(w);
    return !grip.owns(w) && !grip.arriving(w) && !pickDue && idleMouse();
}
inline bool repeatOrbitMove(HWND w,unsigned id,ULONGLONG through) noexcept {
    const auto token=gazeEpoch.load();
    const auto owner=id?LPARAM(id):freeLookRepeat;
    if(!mayRepeat(w,owner) || GetTickCount64()>=through) return false;
    LPARAM empty=0;
    if(!queuedRepeat.compare_exchange_strong(empty,owner)) return false;
    repeatThrough=through;
    if(token==gazeEpoch && PostMessageW(w,gazeMessage,token,owner)) return true;
    queuedRepeat=0;
    return false;
}
// A stationary mouse can point at a different game pixel after the
// headset turns. GW2 picks at its last free hover (including for skills
// activated by keyboard). Coalesce render samples and resolve on the
// input thread, where capture, other buttons and the cursor are current.
// Never advance camera acquisition, move the OS cursor or make a click.
inline constexpr WPARAM updateHover=finishPick-1;
inline std::atomic<HWND> hoverPending{};
inline void followTip(HWND w) noexcept {
    if(!w || !messages || !gazeMessage || gameWindow!=w || !worldPointer || settleDue ||
       actions.current(w,GetTickCount64()) || releaseQueued || queuedMotion || grip.owns(w) ||
       turning() || !active(w))return;
    HWND free{};
    if(hoverPending.compare_exchange_strong(free,w) &&
       !PostMessageW(w,gazeMessage,updateHover,0))hoverPending=nullptr;
}
inline void refreshHover(HWND w,MSG& msg) noexcept {
    auto expected=w;
    if(!hoverPending.compare_exchange_strong(expected,nullptr) ||
       !active(w) || !worldPointer || releaseQueued || queuedMotion || settleDue ||
       actions.current(w,GetTickCount64()) || pendingMouse.first.hwnd ||
       turning() || grip.owns(w) || GetTickCount64()>fieldThrough)return;
    for(int key:{VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2,
                 VK_ESCAPE,VK_MENU,VK_LWIN,VK_RWIN})
        if(held(key))return;
    if(pickDue){tap.refine(w,msg);return;}
    if(physicalButtons || held(VK_LBUTTON))return;
    CURSORINFO ci{sizeof(ci)};
    const auto owner=orbitWindow.load();
    const auto capture=GetCapture();
    if(!GetCursorInfo(&ci))return;
    // While the add-on owns a hidden orbit, relative raw input drives
    // the camera. Keep the independent buttonless absolute pick current
    // at the same physical pixel that feeds the beam. Never enter the
    // acquisition stroke or a drag owned by the game or the player.
    POINT screen=ci.ptScreenPos;
    if(owner){
        if(owner!=w || (capture && capture!=w) || ci.flags ||
           !pointing(w,ci,screen))return;
    } else if(capture || ci.flags!=CURSOR_SHOWING || !pointing(w,ci,screen))return;
    POINT p=screen;
    if(!ScreenToClient(w,&p))return;
    MSG point=msg;
    point.pt=screen;
    point.message=WM_MOUSEMOVE;
    point.wParam=(held(VK_SHIFT)?MK_SHIFT:0)|(held(VK_CONTROL)?MK_CONTROL:0);
    point.lParam=MAKELPARAM(p.x,p.y);
    if(!mapHover(w,point))return;
    const auto old=lastHover.load();
    if(point.lParam!=MAKELPARAM(old.x,old.y))msg=point;
}
inline void orbitMessage(MSG& msg,HWND window) noexcept {
    const auto token=msg.wParam;
    const auto key=msg.lParam;
    const auto to=msg.hwnd;
    msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
    if(token==resumeMouse) {
        // A reserved event is the player's own. The game is owed it even if
        // the add-on has let go of the window since, for a map or loading.
        if(!pendingMouse.holding(to) || GetForegroundWindow()!=to) {pendingMouse.abandon();return;}
        msg=pendingMouse.pop();
        if(to!=window) return;
        if(!tap.key(window,msg))tap.physical(window,msg);
        levelPhysical(msg,window);
        return;
    }
    if(!window || to!=window) return;
    if(token==updateHover) {
        refreshHover(window,msg);
        return;
    }
    if(token==finishPick) {
        tap.wake(window,msg,ULONGLONG(key));
        return;
    }
    if(!token) {
        if(releaseQueued && finishOrbit(window)) {
            cameraUp(msg);
            if(!pendingMouse.first.hwnd) pendingMouse.hover(window,msg,false);
        }
        return;
    }
    if(token!=gazeEpoch || releaseQueued || pendingMouse.first.hwnd) return;
    if(key) {
        // The game may miss the first move of a drag while drawing a long
        // frame. Re-present the same endpoint only to that unclaimed drag.
        // Never create another press or displace an already hidden cursor.
        LPARAM expected=key;
        if(!queuedRepeat.compare_exchange_strong(expected,0) || !mayRepeat(window,key) ||
           GetTickCount64()>=repeatThrough || (key==freeLookRepeat && physicalButtons)) return;
        CURSORINFO ci{sizeof(ci)};
        if(!GetCursorInfo(&ci) || ci.flags!=CURSOR_SHOWING ||
           (GetCapture() && GetCapture()!=window)) return;
        const auto point=orbitPoint.load();
        POINT pt{short(LOWORD(point)),short(HIWORD(point))};
        if(!ClientToScreen(window,&pt)) return;
        if(token!=gazeEpoch || releaseQueued) return;
        ++orbitRepeats;
        msg.message=WM_MOUSEMOVE;msg.wParam=MK_LBUTTON;
        msg.lParam=point;msg.pt=pt;
        cameraDispatch.mark(msg);
        return;
    }
    const auto data=queuedMotion.exchange(0);
    if(!data || !active(window) || !idleMouse() || GetTickCount64()>gazeUntil) return;
    RECT rc{};
    if(!GetClientRect(window,&rc) || rc.right<480 || rc.bottom<320 || rc.right>32000 || rc.bottom>32000) return;
    const auto offset=startOffset.load();
    if(!OrbitSites::contains(rc.right,rc.bottom,offset.x,offset.y)) return;
    const int x=rc.right/2+offset.x,y=rc.bottom/2+offset.y;
    const int dx=short(LOWORD(data)),dy=short(HIWORD(data));
    if((!dx && !dy) || std::abs(dx)>48 || std::abs(dy)>48) return;
    POINT pt{x+dx,y+dy};
    if(!ClientToScreen(window,&pt)) return;
    if((data>>32) && !orbitWindow.load()) {
        // A ring or menu may have opened since the render thread
        // requested this start. A confirmed physical drag still wins.
        const auto now=GetTickCount64();
        if(ringHold.holds(now)) {++ringHold.refused;return;}
        const bool steering=grip.confirmed(window);
        if(menuGuard && !steering && popup.blocks(now,false))return;
        CURSORINFO ci{sizeof(ci)};
        if(!GetCursorInfo(&ci) || ci.flags!=CURSOR_SHOWING || GetCapture()) return;
        POINT client=ci.ptScreenPos;
        if(!ScreenToClient(window,&client) || !PtInRect(&rc,client)) return;
        retainUntil=0;
        movedWhileHidden=false;
        POINT origin=ci.ptScreenPos;
        if(handAllowed(window))hand.sample(window,ci.ptScreenPos,origin);
        orbitCursor=origin;
#ifdef GW2VR_EYE_AUDIT
        watchPointer("start",ci.ptScreenPos.x,ci.ptScreenPos.y);
#endif
        // GW2 translates input before DispatchMessage. A synchronous
        // SendMessage bypasses that path. Return the press through this
        // same queue, only after reserving the first motion behind it.
        const int start=x+(dx>=0?-14:14);
        POINT initial{start,y};
        if(!ClientToScreen(window,&initial)) return;
        ULONG_PTR empty=0;
        if(!queuedMotion.compare_exchange_strong(empty,data&0xffffffffu)) return;
        if(!PostMessageW(window,gazeMessage,token,0)) {queuedMotion=0;return;}
        orbitPoint=MAKELPARAM(x+dx,y+dy);
        acquiringThrough=GetTickCount64()+135;
        orbitWindow=window;
        if(token!=gazeEpoch || releaseQueued || !idleMouse()) {orbitWindow=nullptr;releaseQueued=false;return;}
        ++orbitStarts;
        if(offset.x || offset.y) ++alternateStarts;
        msg.message=WM_LBUTTONDOWN;msg.wParam=MK_LBUTTON;msg.lParam=MAKELPARAM(start,y);
        msg.pt=initial;
        if(steering)popup.press(now);
        cameraDispatch.mark(msg);
        return;
    }
    if(orbitWindow.load()!=window || releaseQueued || token!=gazeEpoch) return;
    ++orbitSteps;
    if(hidden()) ++orbitHidden;
    msg.message=WM_MOUSEMOVE;msg.wParam=MK_LBUTTON;msg.lParam=MAKELPARAM(x+dx,y+dy);
    msg.pt=pt;
    cameraDispatch.mark(msg);
}

// All callers are restricted to the foreground game, a registered
// True VR pointer and a current gameplay context (no chat, map or menus).
inline bool actionTarget(HWND w,PointerAction::Target& t) noexcept {
    const auto now=GetTickCount64();
    if(!worldPointer || !actions.current(w,now) || !active(w) || turning() || now>fieldThrough)return false;
    const auto input=pointerField.load();
    if(input.theater!=theaterInput.load() || !actions.matches(w,input,hand.travel.load(),now,t))return false;
    return input.theater ? t.generation && t.epoch==t.generation :
        pointerRig.load().current(now,t.orbit,t.generation,t.epoch);
}
using CursorRead=decltype(&GetCursorPos);
inline CursorRead previousRead{};
inline void* readTarget{};
inline BOOL WINAPI gameCursor(LPPOINT point) {
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
#ifndef GW2VR_PLAYER_RELEASE
    if(caller>=first && caller<limit && probe.cursorRead(point))return TRUE;
#endif
    const BOOL result=previousRead(point);
    if(!result || !point || caller<first || caller>=limit)return result;
    const auto w=gameWindow.load();
    if(!worldPointer) {
        if(trackedHand(w) && active(w))hand.at(w,*point);
        return result;
    }
    // With a chat line open only a right click needs an answer here.
    if(!actions.gameplay && !grip.native && !rightClick.live(w))return result;
    const auto error=GetLastError();
    PointerAction::Target t{};
    POINT screen{};
    if(actionTarget(w,t)) {
        POINT client=*point;
        RECT box{};
        POINT mapped=t.pixel;
        if(GetClientRect(w,&box) && ScreenToClient(w,&client) && PtInRect(&box,client) &&
           PtInRect(&box,mapped) && ClientToScreen(w,&mapped) &&
           mapped.x==t.screen.x && mapped.y==t.screen.y) {
            ++actions.polls;
            if(point->x!=mapped.x || point->y!=mapped.y)++actions.corrected;
            *point=mapped;
        }
    } else if(rightClick.sample(w,screen)) {
        ++actions.clickPolls;
        *point=screen;
    } else if(w && hand.relative() && !orbitWindow && !hidden() &&
              (handAllowed(w) || (grip.native && !manualDrag && active(w) && !held(VK_MBUTTON)))) {
        // A visible control can poll the cursor between window events.
        // Match the logical click origin, not Windows' last camera site.
        if(hand.sample(w,*point,screen)) {
            ++actions.freePolls;
            *point=screen;
            // Over the world the last hover carries the projected point. A
            // poll must not move the pick back to the hand behind it.
            const auto hover=lastHover.load();
            if(hover.x>=0 && hover.y>=0 && !held(VK_LBUTTON) && !held(VK_RBUTTON) && ScreenToClient(w,&screen)) {
                MSG at{w,WM_MOUSEMOVE,0,MAKELPARAM(screen.x,screen.y)};
                POINT mapped=hover;
                if(GetTickCount64()<=fieldThrough && (hoverTravel==hand.travel || mapHover(w,at))) {
                    if(hoverTravel!=hand.travel)mapped={short(LOWORD(at.lParam)),short(HIWORD(at.lParam))};
                    if(ClientToScreen(w,&mapped)) {
                        if(point->x!=mapped.x || point->y!=mapped.y)++actions.hoverPolls;
                        *point=mapped;
                    }
                }
            }
        }
    }
    SetLastError(error);
    return result;
}

// Use the actual key edge. A key is never created or repeated by the
// add-on. If the last free hover is stale, let GW2 read the correction
// first through its normal pre-dispatch queue, without a frame timer.
inline bool actionEdge(HWND w,MSG& event) noexcept {
    if(!actions.gameplay || !worldPointer || !PointerAction::eligible(event) ||
       (event.message==WM_KEYDOWN && (event.lParam&(LPARAM(1)<<30))) ||
       !active(w) || manualDrag || turning() || physicalButtons || pickDue ||
       held(VK_LBUTTON) || held(VK_MBUTTON) || held(VK_MENU) || held(VK_ESCAPE) ||
       held(VK_LWIN) || held(VK_RWIN) || (held(VK_RBUTTON) && !grip.owns(w)))return false;
    const HWND capture=GetCapture();
    if(capture && capture!=w)return false;
    const auto now=GetTickCount64();
    const bool owned=orbitWindow.load()==w;
    // A camera-up may have crossed this key in the queue. Its free
    // hover still has a reserved wake. Refresh that slot in place so
    // a stale camera position cannot be replayed after the key.
    const bool returning=!owned && pendingMouse.holding(w) && !pendingMouse.second.hwnd &&
        pendingMouse.first.message==WM_MOUSEMOVE && !pendingMouse.first.wParam;
    if(pendingMouse.first.hwnd && !returning)return false;
    CURSORINFO ci{sizeof(ci)};
    if(!GetCursorInfo(&ci) || (ci.flags!=CURSOR_SHOWING && (ci.flags || (!owned &&
       !grip.owns(w) && now-lastOrbitEnd.load()>120))))return false;
    const auto input=pointerField.load();
    if(!input.generation || !input.epoch || now>fieldThrough) {
        if(!input.generation || !input.epoch)++actions.emptyField;
        return actions.miss(actions.noField);
    }
    if(!hand.engaged() && (splitHand==w ? hand.hold(w,splitOrigin.load()) : hand.anchor(w)))
        ++actions.handGuards;
    POINT screen{};
    if(!pointing(w,ci,screen))return actions.miss(actions.noHand);
    auto client=screen;
    if(!ScreenToClient(w,&client))return false;
    MSG hover=event;
    hover.message=WM_MOUSEMOVE;
    hover.wParam=(held(VK_SHIFT)?MK_SHIFT:0)|(held(VK_CONTROL)?MK_CONTROL:0);
    hover.lParam=MAKELPARAM(client.x,client.y);
    hover.pt=screen;
    PickSpace world{};
    ActionPick pick{};
    if(!mapHover(w,hover,&world,&input,&pick,event.message==WM_KEYUP?&castPoint:nullptr))
        return actions.miss(actions.noProjection);
    auto& shown=pick.point;
    // A retained ground point was already lowered on key down.
    if(world.generation && world.source!=AimSource::Retained) {
        auto adjusted=shown;
        PointerMap::Pixel feet{};
        if(adjusted.lower(input.drop) && adjusted.project(input,pick.width,pick.height,feet)) {
            shown=adjusted;
            hover.lParam=MAKELPARAM(feet.x,feet.y);
            if(event.message==WM_KEYDOWN) {++actions.lowered;actions.lastDrop=input.drop.metres;}
        } else if(event.message==WM_KEYDOWN && (input.drop || input.drop.hidden)) {
            ++actions.hidden;actions.lastDrop=input.drop?input.drop.metres:-input.drop.hidden;
        }
    }
    const POINT pixel{short(LOWORD(hover.lParam)),short(HIWORD(hover.lParam))};
    auto game=pixel;
    if(!ClientToScreen(w,&game))return false;
    // Mouse motion may already have advanced past the published grid.
    // Use that fresh point, never the coordinates of an older render.
    if(!hand.engaged() && hand.hold(w,screen))++actions.handGuards;
    const auto previous=lastHover.load();
    const bool refresh=returning || owned || previous.x!=pixel.x || previous.y!=pixel.y;
    const auto frame=lastPickFrame.load();
    const bool wait=(aimSettle || !switches::castAtOnce.on()) && owned && event.message==WM_KEYDOWN &&
                    shown.time && !pendingMouse.first.hwnd && frame && now-frame<=250;
    if(returning)pendingMouse.first=event;
    else if(refresh && (!gazeMessage || !pendingMouse.reserve(w,wait?hover:event)))return actions.miss(actions.noQueue);
    if(owned && !wait && !pendingMouse.reserve(w,hover)) {
        pendingMouse.clear();
        return actions.miss(actions.noQueue);
    }
    // Keep this only through a short client input tick. New physical
    // movement can immediately replace the hand. A press that reaches
    // the game directly needs no wait, even on a slow render frame.
    actions.target=PointerAction::Target{w,pixel,game,input.generation,input.epoch,pick.motion,
                                         now+PointerAction::lifetime+(wait?CastSettle::limit:0),input.orbit};
    actions.armed=true;
    if(event.message==WM_KEYDOWN) {
        if(shown.time && switches::castKeepsPoint.on())castPoint.aim(shown,hover.lParam,now);
        else castPoint.clear();
        const unsigned id=++actions.starts;
        keyTap.down(event.wParam,now);
        // A held key goes out with a newer pixel than this one.
        if(!wait) {
            CastView current{id,input.source,{}};
            PointerMap::Pixel check{};
            if(shown.project(input,pick.width,pick.height,check,current.local))castView=current;
        }
    }
    if(!world.generation) {
        ++actions.panels;
        if(event.message==WM_KEYDOWN)++actions.panelWhy[panelReason(w,client,input,now)];
    }
    if(world.source==AimSource::Presented)++actions.presented;
    if(queuedMotion && !owned)invalidateOrbit();
    if(!refresh)return false;
    ++actions.refreshes;
    if(owned) {
        // Reserve both return slots BEFORE giving up the camera. A key
        // up already queued behind this down must not overtake it.
        if(!wait)std::swap(pendingMouse.first,pendingMouse.second);
        if(finishOrbit(w)) {
            ++actions.releases;
            if(grip.owns(w))grip.turn(w,0);
            if(wait) {
                settle.clear();
                settle.push(event);settle.hover=hover;settle.due=now;
                settle.point=shown;
                cameraRests=false;settleDue=now;++actions.settled;
            }
            cameraUp(event);
            return true;
        }
        pendingMouse.pop(wait?event:MSG{});
    }
    event=hover;
    return true;
}
// Hand back a held cast and everything behind it, one wake-up per record.
inline void startCast(HWND w) noexcept {
    settle.due=0;settleDue=0;
    for(unsigned i=0;i<settle.size();++i)PostMessageW(w,gazeMessage,resumeCast,0);
}
// The frame is over in which the game saw our button come up. The player
// aimed at a point, so follow that point into the newest camera.
inline void finishHeldCast(HWND w,MSG& msg) noexcept {
    const auto token=ULONGLONG(msg.lParam);
    msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
    if(!settle.due || token!=settle.due || !settle.holding(w))return;
    const auto now=GetTickCount64();
    RECT rc{};
    if(worldPointer && active(w) && GetClientRect(w,&rc)) {
        auto hover=settle.hover;
        const auto input=pointerField.load();
        PointerMap::Pixel p{};
        CastView current{actions.starts.load(),input.source,{}};
        const auto rig=currentPointerRig(now);
        if(now>fieldThrough || !rig.current(GetTickCount64(),input.orbit,input.generation,input.epoch) ||
           !settle.point.project(input,rc.right,rc.bottom,p,current.local)) {
            // Keep key order, but never feed a pixel from the retired camera to the game.
            actions.clear();castPoint.clear();startCast(w);return;
        }
        hover.lParam=MAKELPARAM(p.x,p.y);
        const POINT pixel{short(LOWORD(hover.lParam)),short(HIWORD(hover.lParam))};
        auto game=pixel;
        if(ClientToScreen(w,&game)) {
            actions.target=PointerAction::Target{w,pixel,game,input.generation,input.epoch,hand.travel.load(),
                                                 now+PointerAction::lifetime,input.orbit};
            actions.armed=true;
            msg=hover;
            castView=current;
        }
    }
    startCast(w);
}
// Everything pressed behind a held cast keeps its place. Returns true if
// msg is now a key, or nothing, that goes straight to the game.
inline bool queueBehindCast(HWND w,MSG& msg) noexcept {
    const bool isKey=PointerAction::key(msg.message);
    if(!settle.holding(w) || !(isKey || press(msg.message) || msg.message==WM_MOUSEWHEEL || msg.message==WM_MOUSEHWHEEL ||
       msg.message==WM_LBUTTONUP || msg.message==WM_RBUTTONUP || msg.message==WM_MBUTTONUP || msg.message==WM_XBUTTONUP))return false;
    const bool waiting=settle.due!=0;
    settle.push(msg);
    if(waiting && isKey && !settle.full() && GetTickCount64()<=settle.due+CastSettle::limit) {
        msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
        return true;
    }
    // A mouse button or a full queue cannot wait for the frame.
    settle.pop(w,msg);
    if(waiting) {++actions.hurried;startCast(w);}
    return PointerAction::key(msg.message);
}

// Floating windows, message thread. SurfaceHand decides, this gives it what
// it asks about and moves the game's resting hand.
inline thread_local pane::Scene surfaceScene{}; // the last one that could be read
inline bool surfacesOpen() noexcept {
    const bool on=surface.engaged();
    hand.keep(on || panelInput.active(gameWindow.load()) || controllers.sheetHand.load());
    return on;
}
inline pane::SurfaceHand::Around around(HWND w,bool steering,const MSG* msg=nullptr) noexcept {
    pane::SurfaceHand::Around a;
    a.now=GetTickCount64();
    a.front=GetForegroundWindow()==w;
    const bool game=worldPointer.load();
    a.pointer=(game || menuPointer) && active(w);
    a.relative=(game || panelInput.active(w) || controllers.sheetHand==w) && hand.relative();
    a.sheet=sheetInput;
    a.menu=!a.relative && !game && menuPointer && (a.sheet || pane::hub.menuOpen);
    a.gameButton=physicalButtons || gameLeft || (panelInput.active(w) && panelInput.buttons);
    a.grip=steering || grip.owns(w);
    // Without a registered hand the Windows cursor is the hand.
    RECT rc{};
    POINT p{};
    bool known=a.relative && hand.at(w,p);
    if(!known && msg) {
        p={short(LOWORD(msg->lParam)),short(HIWORD(msg->lParam))};
        known=msg->message==WM_MOUSEWHEEL || msg->message==WM_MOUSEHWHEEL || ClientToScreen(w,&p);
    }
    CURSORINFO ci{sizeof(ci)};
    if(!known && GetCursorInfo(&ci)) {p=ci.ptScreenPos;known=true;}
    if(known && GetClientRect(w,&rc) && ScreenToClient(w,&p) && PtInRect(&rc,p)) {
        a.u=(p.x+.5f)/rc.right;a.v=(p.y+.5f)/rc.bottom;
        if(a.menu) {
            a.edgeX=(p.x==rc.right-1)-(p.x==0);
            a.edgeY=(p.y==rc.bottom-1)-(p.y==0);
        }
    } else a.pointer=false;
    return a;
}
inline void placeHand(HWND w,float u,float v,bool registerIt=false) noexcept {
    RECT rc{};
    if(!GetClientRect(w,&rc) || rc.right<=0 || rc.bottom<=0)return;
    POINT p{std::clamp<LONG>(LONG(u*rc.right),0,rc.right-1),std::clamp<LONG>(LONG(v*rc.bottom),0,rc.bottom-1)};
    if(!ClientToScreen(w,&p))return;
    // A gap in the picture may have ended the registration meanwhile.
    if(registerIt && hand.hold(w,p))hand.track(w);
    // The menu consumes actual Windows pixels. Return its cursor to the
    // sheet intersection once, without requiring a previous terrain pick.
    if(registerIt && menuPointer && !worldPointer && !panelInput.active(w) && previousPosition && active(w) &&
       pane::Lease::fresh(pane::hub.lease.game,GetTickCount64(),250) &&
       !held(VK_LBUTTON) && !held(VK_RBUTTON) && previousPosition(p.x,p.y))hand.warped(p);
    // What was aimed at from the old pixel is over.
    if(hand.place(w,p)) {actions.clear();lastHover=POINT{-1,-1};}
}
// The pointer has left. The game keeps a still hand, away from its own
// controls, so that no tooltip stays open.
inline void restHand(HWND w,float u,float v) noexcept {
    RECT rc{};
    if(GetClientRect(w,&rc) && rc.right>0 && rc.bottom>0 &&
       pointerRoute(pointerField.load(),u,v,rc.right,rc.bottom,GetTickCount64(),{})==PointerRoute::Panel) {
        const auto clear=startOffset.load();
        u=(rc.right/2+clear.x+.5f)/rc.right;v=(rc.bottom/2+clear.y+.5f)/rc.bottom;
    }
    placeHand(w,u,v);
}
inline void settleHand(HWND w,bool wasAway,const pane::SurfaceHand::Around& a) noexcept {
    float u=a.u,v=a.v;
    if(!wasAway && surface.away())restHand(w,u,v);
    if(surface.home(surfaceScene,a,u,v))placeHand(w,u,v,true);
    gw2vr::hostlink::mouseAway=surface.away();
}
// True: the packet was changed.
inline bool surfacePacket(HWND w,RAWMOUSE& m,bool steering) noexcept {
    pane::hub.scene.load(surfaceScene);
    const auto a=around(w,steering);
    const bool away=surface.away();
    LONG x=m.lLastX,y=m.lLastY;
    if((x || y) && !(m.usFlags&MOUSE_MOVE_ABSOLUTE) && !a.grip && !a.gameButton) {
        if(keptRight.down.hwnd && x<=4096 && x>=-4096 && y<=4096 && y>=-4096)
            keptRight.travel=std::min(4096,keptRight.travel+int(std::abs(x)+std::abs(y)));
        if(away)hand.stray(w,x,y);
    }
    const bool changed=surface.packet(m,x,y,surfaceScene,a);
    settleHand(w,away,a);
    return changed;
}
// After the ordinary hand has moved.
inline void surfaceMoved(HWND w,const pane::SurfaceHand::Around& before,bool steering,const RAWMOUSE& raw) noexcept {
    const auto a=around(w,steering);
    float u{},v{};
    POINT spill=hand.spill;
    if(a.menu) {
        const bool free=before.menu && !(raw.usFlags&MOUSE_MOVE_ABSOLUTE) && !raw.usButtonFlags &&
                        !manualDrag && !held(VK_LBUTTON) && !held(VK_RBUTTON) && !held(VK_MBUTTON);
        spill=free?POINT{raw.lLastX,raw.lLastY}:POINT{};
    }
    if(surface.moved(spill,before.u,before.v,a.u,a.v,surfaceScene,a,u,v)) {
        restHand(w,u,v);
        gw2vr::hostlink::mouseAway=surface.away();
    } else settleHand(w,false,a);
}
// True: not for the game.
inline bool surfaceMessage(HWND w,MSG& msg) noexcept {
    const UINT code=msg.message;
    if(code<WM_MOUSEFIRST || code>WM_MOUSELAST)return false;
    if(code==WM_MOUSEMOVE && CameraPackets::tagged(ULONG_PTR(GetMessageExtraInfo()))) {
        surface.message(WM_NULL,msg.wParam,surfaceScene,{});
        return false;
    }
    const auto eat=[&] {msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;return true;};
    pane::hub.scene.load(surfaceScene);
    const auto a=around(w,false,&msg);
    const bool away=surface.away(),right=(msg.wParam&MK_RBUTTON)!=0;
    const bool taken=surface.message(code,msg.wParam,surfaceScene,a);
    settleHand(w,away,a);
    if(taken)return eat();
    // On a game screen the steering hook is deliberately bypassed. Keep
    // ownership of an outside press through release here, even if travel
    // finishes mid-drag. The resting client pixel is never a map target.
    if(sheetInput && (code==WM_RBUTTONDOWN || code==WM_RBUTTONDBLCLK) && surface.aside()) {
        keptRight.set(msg,true);
        return eat();
    }
    if(!keptRight.down.hwnd)return false;
    if(code==WM_RBUTTONUP || (code==WM_MOUSEMOVE && !right)) {
        keptRight.clear();
        return code==WM_RBUTTONUP && eat();
    }
    if(code==WM_MOUSEMOVE && keptRight.travel>3 && !keptRight.outsideSheet && !sheetInput) {
        msg.message=keptRight.down.message;msg.lParam=keptRight.down.lParam;
        msg.wParam|=MK_RBUTTON;
        keptRight.clear(true);
    }
    return false;
}
// Headset thread, through hub.hand. The pointer at this very moment.
inline bool handNow(pane::Hand& now) noexcept {
    now={};
    const auto w=gameWindow.load();
    if(!w || GetForegroundWindow()!=w || !surface.away())return true;
    if(!pane::hub.play.hand.load(now))return false;
    float x{},y{};
    if(worldPointer && !manualDrag && !splitHand.load() && !held(VK_LBUTTON) && !held(VK_RBUTTON) && hand.fresh(w,x,y)) {
        now.x+=x;now.y+=y;
    }
    return true;
}
// Headset thread, through hub.park, once per frame. The hand moves by raw
// counts, so the Windows cursor only has to stay where a click cannot hit
// another program and where its own travel can be seen. With no window open
// nobody touches it. A game that hangs gets its cursor back at once.
inline bool parkCursor() noexcept {
    static bool owed{}; // the hand has come back, its cursor has not
    const auto w=gameWindow.load();
    const bool away=surface.away();
    const bool menu=menuPointer && !worldPointer && !panelInput.active(w);
    // Inside Settings the OS cursor is authoritative. It needs parking
    // only after the ray has left, never on approach to the rim.
    if(menu && !away) {owed=false;return false;}
    if(away)owed=true;
    if((!owed && !surface.engaged()) || !w || !previousPosition || !active(w) ||
       (!menu && ((!worldPointer && !panelInput.active(w)) || !hand.relative())) ||
       !pane::Lease::fresh(pane::hub.lease.game,GetTickCount64(),250) || held(VK_LBUTTON) || held(VK_RBUTTON))return false;
    CURSORINFO ci{sizeof(ci)};
    RECT rc{};
    POINT origin{};
    if(!GetCursorInfo(&ci) || ci.flags!=CURSOR_SHOWING || !GetClientRect(w,&rc) || rc.right<=0 || rc.bottom<=0 ||
       !ClientToScreen(w,&origin))return false;
    const LONG x=ci.ptScreenPos.x-origin.x,y=ci.ptScreenPos.y-origin.y;
    POINT to{origin.x+rc.right/2,origin.y+rc.bottom/2};
    if(away) {
        if(std::abs(x-rc.right/2)<=rc.right/4 && std::abs(y-rc.bottom/2)<=rc.bottom/4)return false;
    } else if(owed) {
        owed=false;
        if(!hand.at(w,to))return false;
    } else if(!pane::hub.live || (x>=rc.right/8 && x<rc.right-rc.right/8 && y>=rc.bottom/8 && y<rc.bottom-rc.bottom/8))
        return false;
    hand.parking(true);
    const bool done=previousPosition(to.x,to.y)!=FALSE;
    if(done)hand.parked(ci.ptScreenPos,to);
    hand.parking(false);
    return done;
}

#include "ControllerDispatch.inl"

// Another window takes over. The release of a held button may never arrive
// here, so nothing may stay grabbed. Window thread only, safe to run twice.
inline void focusLost(HWND w) noexcept {
    const HWND game=gameWindow.load();
    if(!w || (game && game!=w))return;
    pitchCounts.enable(false);
    tiltRoute.invalidate();
    pitchStep.edge();
    controllers.physical();controllers.sheetHand=nullptr;controllers.displayed=HandContact{};
    releaseTrigger();
    panelInput.leave();
    leftStart={};leftOrbit.clear();
    popup.leave();
    grip.native=false;grip.allow(false);grip.clear(w);
    if(settle.due)startCast(w);
    castPoint.clear();clearField();pendingMouse.abandon();tap.clear();ringHold.clear();
    physicalButtons=pressKeys=0;manualDrag=false;
    turnUntil=retainUntil=0;
    surface.lost();gameLeft=0;gw2vr::hostlink::mouseAway=false;
    endOrbit();
}
// Windows sends these two straight to the window procedure. The queue hook
// below only sees posted copies, so the add-on's window callback calls this.
inline void windowMessage(HWND w,UINT code) noexcept {
    if(code==WM_KILLFOCUS || code==WM_CANCELMODE)focusLost(w);
}

inline void deliveredAction(HWND w,MSG& m) noexcept {
    if(!PointerAction::eligible(m) || (m.message==WM_KEYDOWN && (m.lParam&(LPARAM(1)<<30))))return;
    PointerAction::Target t{};
    if(!actionTarget(w,t))return;
    m.pt=t.screen;
    actions.delivered(t);
    ++actions.arrived;
    const auto hover=lastHover.load();
    if(hover.x!=t.pixel.x || hover.y!=t.pixel.y || orbitWindow.load()==w)++actions.mismatch;
}

// The last word on a free move around a skill key, see CastPoint.
inline void keepCastPoint(HWND w,MSG& m) noexcept {
    if(!castPoint.until)return;
    const auto now=GetTickCount64();
    // Our own camera press is no click of the player's.
    if(!castPoint.live(now) || (press(m.message) && orbitWindow.load()!=w) || !active(w)) {castPoint.clear();return;}
    if(m.message!=WM_MOUSEMOVE || m.wParam&(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2))return;
    RECT rc{};
    PointerMap::Pixel p{};
    const auto input=pointerField.load();
    const auto rig=currentPointerRig(now);
    if(!worldPointer || now>fieldThrough || !GetClientRect(w,&rc) ||
       !castPoint.resolve(input,rig,GetTickCount64(),rc.right,rc.bottom,p)) {
        castPoint.clear();
        return;
    }
    if(m.lParam!=castPoint.pixel) {m.lParam=castPoint.pixel;++actions.kept;}
}

// WH_GETMESSAGE on just the GW2 window's own thread. The client can
// translate its camera events before DispatchMessage reaches Nexus.
inline LRESULT CALLBACK cameraMessage(int code,WPARAM remove,LPARAM data) {
    if(code==HC_ACTION && remove==PM_REMOVE && data) {
        cameraDispatch={};
        auto& msg=*reinterpret_cast<MSG*>(data);
#ifndef GW2VR_PLAYER_RELEASE
        if(probe.message(msg))return CallNextHookEx(nullptr,code,remove,data);
#endif
        const auto window=gameWindow.load(std::memory_order_relaxed);
        // Every release, also one that is queued or leaves below before the key path.
        if(msg.message==WM_KEYUP && window && msg.hwnd==window)keyTap.up(msg.wParam,GetTickCount64());
#ifdef GW2VR_EYE_AUDIT
        const bool generated=gazeMessage && msg.message==gazeMessage &&
                             msg.wParam!=resumeMouse && msg.wParam!=finishPick && msg.wParam!=updateHover;
#endif
        const auto forward=[&]() {
            // Record the outgoing message. This includes an uncorrected
            // move during a slow frame and a hover released from the queue.
            // Preparing a correction does not mean it reached this point.
            if(window && msg.hwnd==window && worldPointer) {
                keepCastPoint(window,msg);
                if(PointerAction::key(msg.message))deliveredAction(window,msg);
                if(msg.message==WM_MOUSEMOVE && !(msg.wParam&
                   (MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2))) {
                    hoverTravel=hand.travel.load();
                    lastHover=active(window) ? POINT{short(LOWORD(msg.lParam)),short(HIWORD(msg.lParam))}
                                             : POINT{-1,-1};
                }
#ifdef GW2VR_EYE_AUDIT
                if(!generated && ClickAnchor::accepts(msg) && active(window)) {
                    const auto hover=lastHover.load();
                    watchPointer("sentHover",hover.x,hover.y,msg.message,unsigned(msg.wParam),msg.time);
                }
#endif
            }
            if(window && msg.hwnd==window && msg.message==WM_LBUTTONUP && clickAnchor.load().action)
                actionThrough=GetTickCount64();
            if(window && msg.hwnd==window && msg.message==WM_RBUTTONUP)rightClick.sent(window,msg.lParam);
            return CallNextHookEx(nullptr,code,remove,data);
        };
        bool resumed=false;
        if(gazeMessage && msg.message==gazeMessage) {
            if(msg.wParam==ControllerRay::wake) {
                controllerMessage(window,msg);
                return forward();
            }
            if(msg.wParam==resumeCast) {
                resumed=settle.pop(msg.hwnd,msg);
                if(!resumed) {msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;}
                if(!resumed || PointerAction::key(msg.message))return forward();
                // A mouse button goes on below as if it had just arrived.
            } else {
                if(msg.wParam==finishCast)finishHeldCast(msg.hwnd,msg);
                else orbitMessage(msg,window);
                return forward();
            }
        }
        bool directPress=false;
        if(window && msg.hwnd==window) {
            if(!resumed && ownOrbit.take(msg)) {cameraDispatch.mark(msg);return forward();}
            if(!resumed && (press(msg.message) || msg.message==WM_MOUSEWHEEL || msg.message==WM_MOUSEHWHEEL))
                controllers.physical();
            const bool owed=!resumed && ownLook.take(msg);
            if(!resumed && surfacesOpen() && !owed && surfaceMessage(window,msg))return forward();
            if(!resumed && !owed && panelCamera(window) && msg.message>=WM_MOUSEFIRST && msg.message<=WM_MOUSELAST &&
               !physicalButtons && !grip.owns(window) && !manualDrag) {
                if(hand.relative())hand.message(window,msg);
                // Only physical edges enter the widget route. They must
                // never start a native drag, turn the body or close a cast.
                if((msg.message!=WM_MOUSEMOVE || panelInput.buttons) &&
                   panelInput.widget(window,msg.message,msg.wParam,msg.lParam)) {
                    msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
                    return forward();
                }
            }
            if(!resumed && (msg.message==WM_LBUTTONDOWN || msg.message==WM_LBUTTONDBLCLK))gameLeft|=2;
            if(!resumed && msg.message==WM_LBUTTONUP)gameLeftUp(2u);
            if(sheetInput && !resumed && !owed) {
                if(gameLeft && msg.message==WM_MOUSEMOVE && !(msg.wParam&MK_LBUTTON) &&
                   !CameraPackets::tagged(ULONG_PTR(GetMessageExtraInfo())))gameLeftUp(0);
                if(controllers.sheetHand==window && hand.relative() && msg.message>=WM_MOUSEFIRST && msg.message<=WM_MOUSELAST)
                    hand.message(window,msg);
                return forward();
            }
            if(!resumed && queueBehindCast(window,msg))return forward();
            // Observe before a split hold masks MK_RBUTTON. Leave wheel
            // delivery, direction and magnitude entirely under GW2 control.
            if(msg.message==WM_MOUSEWHEEL && HIWORD(msg.wParam) && active(window))
                wheelAt=GetTickCount64();
            const bool trackedRelease=msg.message==WM_LBUTTONUP && leftOrbit.mirrored.load()!=0;
            if(press(msg.message) || msg.message==WM_MOUSEWHEEL || msg.message==WM_MOUSEHWHEEL)
                actions.clear();
            // Before the hover that goes ahead of the click is made. Our own
            // camera press never comes this way.
            if(press(msg.message))castPoint.click(GetTickCount64());
            if(msg.message==WM_LBUTTONDOWN || msg.message==WM_LBUTTONDBLCLK)ringHold.end(GetTickCount64(),ringHold.placed);
            else if(msg.message==WM_KEYDOWN && active(window))ringHold.key(msg,GetTickCount64(),actions.gameplay);
            if(splitMessage(window,msg)) return forward();
            if(PointerAction::key(msg.message)) {
                if(pendingMouse.holding(window) && (pendingMouse.keyboard() || tap.precedes(window,msg))) {
                    msg=pendingMouse.pop(msg);
                    return forward();
                }
                if(tap.key(window,msg))return forward();
                if(actionEdge(window,msg))return forward();
            }
            windowMessage(window,msg.message);
            // A free move proves that both buttons are up, wherever their
            // releases went. Our own camera packets say nothing about that.
            if(msg.message==WM_MOUSEMOVE && !cameraDrag(msg.wParam) &&
               !CameraPackets::tagged(ULONG_PTR(GetMessageExtraInfo()))) {
                if(physicalButtons)pitchStep.edge();
                physicalButtons=pressKeys=0;manualDrag=grip.native=false;gameLeft=0;
            }
            if(msg.message==WM_MOUSEMOVE && CameraPackets::tagged(ULONG_PTR(GetMessageExtraInfo())) &&
               (orbitWindow.load()!=window || releaseQueued || !idleMouse())) {
                ++staleMoves;
                msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
                return forward();
            }
            // Normalize once, before drag classification or queueing.
            // Camera commands and already compensated hovers bypass this.
            const bool mouseWheel=msg.message==WM_MOUSEWHEEL || msg.message==WM_MOUSEHWHEEL;
            const bool logical=hand.relative() && worldPointer && active(window) &&
                               (!manualDrag || !hidden());
            if(logical && (mouseWheel || (msg.message>=WM_MOUSEFIRST && msg.message<=WM_MOUSELAST)))
                hand.message(window,msg);
            else if((msg.message==WM_MOUSEMOVE || msg.message==WM_LBUTTONUP || ClickAnchor::accepts(msg)) &&
                    hand.engaged() && handAllowed(window))hand.message(window,msg);
            const bool down=press(msg.message);
            const bool wasDragging=manualDrag.load();
#ifdef GW2VR_EYE_AUDIT
            if(active(window)) {
                POINT client{short(LOWORD(msg.lParam)),short(HIWORD(msg.lParam))};
                if(down || msg.message==WM_LBUTTONUP || msg.message==WM_RBUTTONUP)
                    watchPointer("button",client.x,client.y,msg.message,unsigned(msg.wParam),msg.time);
                if(msg.message==WM_MOUSEMOVE) {
                    if(!CameraPackets::tagged(ULONG_PTR(GetMessageExtraInfo())) &&
                       (client.x!=lastMove.load().x || client.y!=lastMove.load().y))
                        watchPointer("move",client.x,client.y,msg.message,unsigned(msg.wParam));
                    RECT rect{}; GetClientRect(window,&rect);
                    if(CameraPackets::tagged(ULONG_PTR(GetMessageExtraInfo()))) ++tagged;
                    else if(client.x==rect.right/2 && client.y==rect.bottom/2) ++centered;
                    else {++untagged;lastMove=client;}
                }
                if(down) {lastPress=client;if(msg.message==WM_LBUTTONDOWN || msg.message==WM_LBUTTONDBLCLK) ++leftPresses;}
                if(msg.message==WM_LBUTTONUP || msg.message==WM_RBUTTONUP) ++ups;
            }
#endif
            // A press alone is not a turn. Distinguish a direct click
            // from the first actual drag delta while the previous
            // camera command is still coasting.
            if(down) {
                pitchStep.edge();
                if(!physicalButtons) {manualDrag=false;lastDragMotion=0;}
                beginClick(window,msg);
                physicalButtons=msg.wParam&(MK_LBUTTON|MK_RBUTTON);
                pressKeys=physicalButtons;
                if((msg.message==WM_LBUTTONDOWN || msg.message==WM_LBUTTONDBLCLK) &&
                   physicalButtons==MK_LBUTTON && !(msg.wParam&MK_CONTROL) && active(window))
                    leftOrbit.begin(window);
            } else if(msg.message==WM_MOUSEMOVE && physicalButtons && cameraDrag(msg.wParam) &&
                      (physicalButtons&msg.wParam) && active(window) &&
                      !ClickAnchor::close(pressClient,msg.lParam)) {
                dragMotion();
            } else if(msg.message==WM_LBUTTONUP || msg.message==WM_RBUTTONUP) {
                pitchStep.edge();
                endClick(window,msg);
                physicalButtons=msg.wParam&(MK_LBUTTON|MK_RBUTTON);
                if(!physicalButtons && manualDrag.exchange(false)) {
                    // GW2 can still have horizontal camera smoothing in
                    // flight. Count that tail from the most recent actual
                    // motion, not from a later button release after rest.
                    const ULONGLONG now=GetTickCount64(),last=lastDragMotion.exchange(0);
                    turnUntil=trackedRelease ? 0 : last && last<=now ? last+64 : now+64;
                }
            }
            if(msg.message==WM_MOUSEMOVE && !orbitWindow && !wasDragging && !manualDrag) {
                // Absolute devices can provide a free move without a raw
                // delta. A repeated camera restore is not physical travel.
                const auto click=clickAnchor.load();
                if(click.released && !physicalButtons && msg.lParam!=MAKELPARAM(click.client.x,click.client.y)) {
                    const auto old=orbitCursor.load();
                    if(GetTickCount64()<=retainUntil && msg.pt.x==old.x && msg.pt.y==old.y &&
                       click.live(pointerField.load(),GetTickCount64()))
                        msg.lParam=MAKELPARAM(click.client.x,click.client.y);
                    else clickAnchor=ClickAnchor{};
                }
                mapHover(window,msg);
            }
#ifdef GW2VR_EYE_AUDIT
            if(down && active(window) && worldPointer) {
                auto p=lastHover.load();
                watchPointer("hoverAtPress",p.x,p.y,msg.message,++hoverPresses);
            }
#endif
            const bool wheel=msg.message==WM_MOUSEWHEEL || msg.message==WM_MOUSEHWHEEL;
            if(down || wheel || msg.message==WM_LBUTTONUP || msg.message==WM_RBUTTONUP ||
               msg.message==WM_MBUTTONUP || msg.message==WM_XBUTTONUP) {
                aimUntil=0;
                manualUntil=GetTickCount64()+(down || wheel ? 70 : 32);
                if(msg.message==WM_RBUTTONDOWN || msg.message==WM_RBUTTONDBLCLK) ++rightPresses;
                if(queuedMotion) invalidateOrbit();
            }
            // Deliver release, hover, then the original stream. A move
            // or up already in the queue slides into the vacated slot.
            if(pendingMouse.holding(window) && msg.message>=WM_MOUSEFIRST && msg.message<=WM_MOUSELAST) {
                msg=pendingMouse.pop(msg);
            } else if((down || wheel) && finishOrbit(window)) {
                ++handoffs;
                if(pendingMouse.reserve(window,msg)) {
                    if(down && singleDrag(msg.wParam)) pendingMouse.hover(window,msg,true);
                    cameraUp(msg);
                } else releaseNow(window);
                return forward();
            } else directPress=down && !wasDragging && !tap.down.hwnd;
        }
        if(window && msg.hwnd==window && orbitWindow.load()==window &&
           (!active(window) || (GetTickCount64()>gazeUntil &&
                 !(grip.claimed(window) && grip.recent())) || !idleMouse() ||
            msg.message==WM_LBUTTONDOWN || msg.message==WM_RBUTTONDOWN || msg.message==WM_MBUTTONDOWN ||
            (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE))) endOrbit();
        if(window && msg.hwnd==window) {
            const bool current=GetTickCount64()<=holdThrough && active(window);
            if(heldWindow.load()==window && (!current || msg.message==WM_LBUTTONDOWN ||
                    msg.message==WM_RBUTTONDOWN || msg.message==WM_MBUTTONDOWN ||
                    (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE))) releaseLook();
            if(msg.message==WM_LBUTTONUP && pendingHold.exchange(nullptr)==window &&
               current && hidden() && !(msg.wParam&(MK_RBUTTON|MK_MBUTTON|MK_SHIFT|MK_CONTROL))) {
                releasePoint=msg.lParam;
                heldWindow=window;
                msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
            }
        }
        if(window && msg.hwnd==window && msg.message==WM_MOUSEMOVE && orbitWindow.load()==window) {
            // Only orbitMessage can supply an artificial button. In
            // particular, do not turn a move towards an NPC into a drag.
            if(!(msg.wParam&(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2)) &&
               active(window) && hidden()) {
                acquiringThrough=0;
                const auto p=orbitCursor.load();
                if(!CameraPackets::tagged(ULONG_PTR(GetMessageExtraInfo())) &&
                   (msg.pt.x!=p.x || msg.pt.y!=p.y) && !releaseQueued) {
                    if(canPoint(window)) movedWhileHidden=true;
                    else {
                        aimUntil=GetTickCount64()+110;
                        ++pointerYields;
                        endOrbit();
                    }
                }
                msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
            }
            else if(!physicalButtons && !(msg.wParam&(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2))) {
                bool acquiring=false;
                if(canPoint(window,&acquiring) && acquiring) {
                    const auto p=orbitCursor.load();
                    if(msg.pt.x!=p.x || msg.pt.y!=p.y) movedWhileHidden=true;
                    msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
                }
            }
        } else if(window && msg.hwnd==window && msg.message==WM_MOUSEMOVE && heldWindow.load()==window) {
            // Keep the game's own message stream consistent with its deferred
            // button-up. The physical drag filter must not strip headset pitch.
            if(hidden() && !(msg.wParam&(MK_RBUTTON|MK_MBUTTON|MK_SHIFT|MK_CONTROL)))
                msg.wParam|=MK_LBUTTON;
            else releaseLook();
        } else if(window && msg.hwnd==window) {
            tap.physical(window,msg,directPress);
            levelPhysical(msg,window);
        }
        return forward();
    }
    return CallNextHookEx(nullptr,code,remove,data);
}

// This runs only in the Nexus host process. Limit it further to reads by
// the main executable so overlays and other add-ons keep their own input.
inline UINT WINAPI readMouse(HRAWINPUT raw,UINT command,LPVOID data,PUINT size,UINT headerSize) {
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
#ifndef GW2VR_PLAYER_RELEASE
    if(UINT own{};caller>=first && caller<limit && probe.answer(raw,command,data,size,headerSize,own))return own;
#endif
    const auto bytes=original(raw,command,data,size,headerSize);
    if(!data || command!=RID_INPUT || bytes==UINT(-1) || bytes<sizeof(RAWINPUTHEADER) ||
       caller<first || caller>=limit || headerSize!=sizeof(RAWINPUTHEADER)) return bytes;
    const auto window=gameWindow.load(std::memory_order_relaxed);
    if(!window) return bytes;
    DWORD type{};
    std::memcpy(&type,data,sizeof(type));
    if(type!=RIM_TYPEMOUSE) return bytes;
    const auto error=GetLastError();
    const bool right=held(VK_RBUTTON);
    bool left=held(VK_LBUTTON);
    if(active(window) &&
       bytes>=offsetof(RAWINPUT,data)+sizeof(RAWMOUSE)) {
        RAWMOUSE m{};
        std::memcpy(&m,static_cast<BYTE*>(data)+offsetof(RAWINPUT,data),sizeof(m));
        RAWINPUTHEADER header{};
        std::memcpy(&header,data,sizeof(header));
        const bool foreground=header.dwSize<=bytes && header.dwSize>=offsetof(RAWINPUT,data)+sizeof(RAWMOUSE) &&
           GET_RAWINPUT_CODE_WPARAM(header.wParam)==RIM_INPUT;
        const bool fromHead=CameraPackets::tagged(m.ulExtraInformation) &&
           !(m.usFlags&MOUSE_MOVE_ABSOLUTE) && !m.usButtonFlags;
        const auto steers=[&] {return foreground && !fromHead && (grip.owns(window) || grip.arriving(window) ||
            ((m.usButtonFlags&RI_MOUSE_RIGHT_BUTTON_DOWN) && grip.receiving(window) &&
             !physicalButtons && !pickDue && !pendingMouse.first.hwnd && grip.cameraCursor(window)));};
        if(foreground && !fromHead && (m.lLastX || m.lLastY || m.usButtonFlags))
            controllers.physical();
        // A floating window takes its part before anybody else looks.
        const bool surfaces=foreground && !fromHead && surfacesOpen();
        if(surfaces) {
            if(surfacePacket(window,m,!sheetInput && steers()))
                std::memcpy(static_cast<BYTE*>(data)+offsetof(RAWINPUT,data),&m,sizeof(m));
            left=held(VK_LBUTTON);
        }
        // Physical counts move the Settings hand even when GW2 has
        // captured its cursor. Keep the tagged camera lane below intact.
        // Stop before gameplay grip, cast, wheel and drag classification.
        if(foreground && !fromHead && panelInput.active(window) && !physicalButtons &&
           !manualDrag && !grip.owns(window) && !surface.away()) {
            const auto before=surfaces?around(window,false):pane::SurfaceHand::Around{};
            hand.spill={};
            if(m.usFlags&MOUSE_MOVE_ABSOLUTE) {
                CURSORINFO ci{sizeof(ci)};
                if(GetCursorInfo(&ci))hand.place(window,ci.ptScreenPos);
            } else if(m.lLastX || m.lLastY) {
                hand.move(window,m.lLastX,m.lLastY,++hand.travel);
            }
            if(surfaces)surfaceMoved(window,before,false,m);
            if(panelInput.widgetPacket(m.usButtonFlags) || !m.usButtonFlags) {
                m.usFlags&=~USHORT(MOUSE_MOVE_ABSOLUTE|MOUSE_VIRTUAL_DESKTOP);
                m.lLastX=m.lLastY=0;
                m.usButtonFlags=m.usButtonData=0;
                std::memcpy(static_cast<BYTE*>(data)+offsetof(RAWINPUT,data),&m,sizeof(m));
                SetLastError(error);
                return bytes;
            }
        }
        if(foreground && !fromHead && (m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_DOWN))gameLeft|=1;
        if(foreground && !fromHead && (m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_UP))gameLeftUp(1u);
        if(sheetInput && !fromHead) {
            if(foreground && controllers.sheetHand==window && !surface.away() && (m.lLastX || m.lLastY)) {
                if(m.usFlags&MOUSE_MOVE_ABSOLUTE) {
                    CURSORINFO pos{sizeof(pos)};
                    if(GetCursorInfo(&pos))hand.place(window,pos.ptScreenPos);
                } else hand.move(window,m.lLastX,m.lLastY,++hand.travel);
            }
            if(surfaces && !surface.away())surfaceMoved(window,around(window,false),false,m);
            SetLastError(error);
            return bytes;
        }
        // Some clients read the wheel here. The paired window packet can
        // refresh the timestamp but cannot double a measured zoom.
        if(foreground && (m.usButtonFlags&RI_MOUSE_WHEEL) && m.usButtonData)
            wheelAt=GetTickCount64();
#ifdef GW2VR_EYE_AUDIT
        if(fromHead) ++rawOwn;
        else {
            if(m.lLastX || m.lLastY) ++rawReal;
            if(m.lLastX || m.lLastY || m.usButtonFlags) watchPointer("raw",m.lLastX,m.lLastY,m.usFlags,m.usButtonFlags);
        }
#endif
        // Both consumers must agree on the packet's owner. In
        // particular, the hand must never adopt the desktop coordinate
        // of a packet the camera is about to consume.
        const bool steering=steers();
        const bool inside=surfaces && !surface.away();
        const auto before=inside ? around(window,steering):pane::SurfaceHand::Around{};
        if(inside)hand.spill={};
        if(foreground && !fromHead)handPacket(window,m,steering);
        if(inside)surfaceMoved(window,before,steering,m);
        if(foreground && !fromHead && ((m.usFlags&MOUSE_MOVE_ABSOLUTE) || m.lLastX || m.lLastY ||
           (m.usButtonFlags&~RI_MOUSE_LEFT_BUTTON_UP)) &&
           clickAnchor.load().released)
            clickAnchor=ClickAnchor{};
        if(foreground && !fromHead && (leftStart.owner || (m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_DOWN)))
            leftStart.observe(window,header.hDevice,m);
        // A raw right down can precede the window press. Keep it out of
        // the free-look chord. The corresponding window event still
        // decides tap vs hold. Never mix physical X with tagged XR counts.
        if(steering) {
            if(!grip.owns(window)) grip.precede(window,header.hDevice,m);
            else if(!(m.usFlags&MOUSE_MOVE_ABSOLUTE)) {
                if(m.usButtonFlags&RI_MOUSE_RIGHT_BUTTON_DOWN)grip.relativeDown=true;
                if(grip.claimed(window) && grip.recent() && !(m.usButtonFlags&RI_MOUSE_RIGHT_BUTTON_UP))
                    grip.move(m.lLastX,m.lLastY);
            }
            m.usButtonFlags&=~USHORT(RI_MOUSE_RIGHT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_UP);
            if(!(m.usFlags&MOUSE_MOVE_ABSOLUTE)) {m.lLastX=0;m.lLastY=0;}
            std::memcpy(static_cast<BYTE*>(data)+offsetof(RAWINPUT,data),&m,sizeof(m));
            if(!m.usButtonFlags || !(m.usButtonFlags&~USHORT(RI_MOUSE_WHEEL|RI_MOUSE_HWHEEL))) {SetLastError(error);return bytes;}
        }
        // A raw press may reach GW2 before its window button message.
        // Retire our outstanding motion immediately. The ordered window
        // handoff below remains the sole owner of the matching release.
        if(foreground && !fromHead && (m.usButtonFlags&(RI_MOUSE_LEFT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_DOWN|
           RI_MOUSE_MIDDLE_BUTTON_DOWN|RI_MOUSE_BUTTON_4_DOWN|RI_MOUSE_BUTTON_5_DOWN|RI_MOUSE_WHEEL|RI_MOUSE_HWHEEL))) {
            manualUntil=GetTickCount64()+70;
            if(queuedMotion || orbitWindow.load()==window) endOrbit();
        }
        if(foreground && fromHead) {
            LONG move[2]{};
            unsigned leftId=0;
            if(packets.take(m.ulExtraInformation,move[0],move[1],&leftId)) {
                if(leftId ? !leftOrbit.current(window,leftId) : (releaseQueued || orbitWindow.load()!=window || !idleMouse() || !hidden() ||
                   (grip.owns(window) && !grip.holding(window)) ||
                   GetTickCount64()>gazeUntil)) {move[0]=move[1]=0;++staleMoves;}
                else ++delivered;
                std::memcpy(static_cast<BYTE*>(data)+offsetof(RAWINPUT,data)+offsetof(RAWMOUSE,lLastX),move,sizeof(move));
            }
        } else if(foreground && !m.usButtonFlags && (m.lLastX || m.lLastY) &&
                  (orbitWindow.load()==window || (!left && !right))) {
            // Real pointing takes priority before a click. Yield on raw
            // motion, not WM_MOUSEMOVE, which can repeat every game frame
            // without any user input at all.
            const bool pointingOnly=worldPointer && !left && !right;
            bool acquiring=false;
            const bool shared=pointingOnly && orbitWindow.load()==window &&
                canPoint(window,physicalButtons?nullptr:&acquiring);
            const auto now=GetTickCount64();
            const bool firstMove=pointingOnly && hoverOpportunity.begin(now,shared && !acquiring && now<=fieldThrough.load());
            // Do not extend the post-release guard on every free cursor
            // move. A user can keep moving for seconds after a drag.
            if(!pointingOnly) aimUntil=GetTickCount64()+110;
            if(orbitWindow.load()==window) {
                // The asynchronous key state can already refer to a
                // later press. Until that press is delivered, motion
                // belongs to the pointer. An absolute device needs a
                // relative zero, never an absolute (0,0).
                m.usFlags&=~USHORT(MOUSE_MOVE_ABSOLUTE|MOUSE_VIRTUAL_DESKTOP);
                m.lLastX=m.lLastY=0;
                std::memcpy(static_cast<BYTE*>(data)+offsetof(RAWINPUT,data),&m,sizeof(m));
                if(shared) {
                    movedWhileHidden=true;
                    ++sharedMoves;
                    if(firstMove) {
                        aimUntil=now+52;
                        ++pointerYields;
                        endOrbit();
                    }
                }
                else if(!releaseQueued) {++pointerYields;endOrbit();}
            } else if(!pointingOnly && queuedMotion) invalidateOrbit();
        } else if(foreground && (right || left) && (m.lLastX || m.lLastY)) {
            if(left && !right && !(m.usButtonFlags&~RI_MOUSE_LEFT_BUTTON_DOWN) &&
               !(m.usFlags&MOUSE_MOVE_ABSOLUTE))
                leftOrbit.record(window,m.lLastX);
            const bool captured=hidden();
            PitchStep* recovery=nullptr;
            const auto route=tiltRoute.read();
            const auto lane=TiltRoute::kind(route);
            int nativeY=0;
            if(captured && !orbitWindow && physicalButtons && !(m.usFlags&MOUSE_MOVE_ABSOLUTE)) {
                rawMotion(m.lLastX,m.lLastY);
                // Only a physical drag over the world. Never accept
                // synthetic recentering, a controller, a release or a chord.
                if(manualDrag && singleDrag(physicalButtons) && !panelInput.active(window) &&
                   !(m.usButtonFlags&~(RI_MOUSE_LEFT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_DOWN))) {
                    const auto now=GetTickCount64();
                    if(lane==ElevationRoute::Native || lane==ElevationRoute::Steered) {
                        if(!m.usButtonFlags && !held(VK_MBUTTON) && !surface.away() && (right!=left) &&
                           physicalButtons==WPARAM(right?MK_RBUTTON:MK_LBUTTON)) {
                            const int dy=handTilt.physical(route,pitchStep.stroke(),m.lLastX,m.lLastY,now);
                            if(lane==ElevationRoute::Native)nativeY=dy;
                            else pitchCounts.put(dy,now);
                        } else handTilt={};
                    }
                    if(pitchStep.offered() && !m.usButtonFlags && header.hDevice && !surface.away() && !held(VK_MBUTTON) &&
                       ((right && physicalButtons==MK_RBUTTON) || (left && physicalButtons==MK_LBUTTON)) &&
                       pitchTravel.add(pitchStep.stroke(),m.lLastX,m.lLastY,ClickAnchor::radius))
                        recovery=&pitchStep;
                }
            }
            if((level || lane==ElevationRoute::Native) && (m.lLastY || recovery)) {
                if(horizontalDrag(data,bytes,command,headerSize,true,right,left,captured,recovery,GetTickCount64(),nativeY)) ++filtered;
                else if(m.lLastY)++missed;
            }
        }
    }
    SetLastError(error);
    return bytes;
}
// Once per game frame, from the settings.
inline void choose(bool guard,bool wait) noexcept {
    menuGuard=guard;aimSettle=wait;
    if(!guard)popup.leave();
}
inline void enableFor(HWND window,bool sheet=false,bool theater=false) noexcept {
    const bool changed=window!=gameWindow.load();
    const bool changedSheet=sheetInput.exchange(window && sheet)!=(window && sheet);
    const bool turnTheater=window && theater && !sheet;
    const bool routeChanged=theaterInput.exchange(turnTheater)!=turnTheater || changedSheet;
    if(changed || routeChanged) {
        pitchCounts.enable(false);
        tiltRoute.invalidate();
        pitchStep.edge();
        releaseTrigger();
        panelInput.leave();
        tap.abandon();popup.leave();
        if(settle.due)startCast(settle.window());
        actions.gameplay=false;
        leftStart={};leftOrbit.clear();
        grip.native=false;grip.allow(false);grip.clear(gameWindow.load());
        hoverPending=nullptr;
        clearField();endOrbit(true);releaseLook();
        lastPickFrame=pickDue=0;
        wheelAt=0;
        manualUntil=aimUntil=lastOrbitEnd=retainUntil=turnUntil=0;
        manualDrag=false;
        movedWhileHidden=false;
        lastDragMotion=0;
        // A window drag can span a loading screen. Reset only the
        // in-game controls when the app and window are unchanged.
        if(changed) {surface.lost();gameLeft=0;gw2vr::hostlink::mouseAway=false;}
        if(routeChanged)physicalButtons=pressKeys=0;
    }
    if(window && window!=gameWindow.load()) {
        if(!gazeMessage) gazeMessage=RegisterWindowMessageW(L"GW2VR.Geometry.CameraMotion.1");
        DWORD pid{};
        const DWORD thread=GetWindowThreadProcessId(window,&pid);
        if(!thread || pid!=GetCurrentProcessId()) {gameWindow=nullptr;return;}
        if(hookThread!=thread || !messages) {
            if(messages) UnhookWindowsHookEx(messages);
            hookThread=thread;
            messages=SetWindowsHookExW(WH_GETMESSAGE,cameraMessage,nullptr,thread);
        }
    }
    if(window) validThrough=GetTickCount64()+400;
    gameWindow=window;
    controllers.connect(window && messages?window:nullptr,gazeMessage,changed || routeChanged,panelPoint);
}
#ifndef GW2VR_PLAYER_RELEASE
// Once per present. The probe needs all shared hooks for its safety.
inline void stepProbe(AddonAPI_t* api,HWND window,bool live,bool menu) noexcept {
    auto look=BackgroundProbe::look(api,window,live);
    if(!target || !readTarget || !positionTarget || !messages || !window || gameWindow.load()!=window)
        look.blocked="Mouse handling is not ready. Play in True VR first.";
    else if(menu)look.blocked="Close the VR menu first.";
    probe.step(api,look);
}
inline void watchProbe(uint64_t now) noexcept {probe.watch(now);}
#endif
inline void attach(AddonAPI_t* api) {
    panelInput.position=panelPoint;
    grip.send=api->WndProc_SendToGameOnly;
    if(target || !api->MinHook_Create || !api->MinHook_Enable || !api->MinHook_Disable || !api->MinHook_Remove) return;
    MODULEINFO exe{};
    if(!K32GetModuleInformation(GetCurrentProcess(),GetModuleHandleW(nullptr),&exe,sizeof(exe))) return;
    first=reinterpret_cast<uintptr_t>(exe.lpBaseOfDll);
    limit=first+exe.SizeOfImage;
    auto* entry=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetRawInputData"));
    if(!entry || api->MinHook_Create(entry,reinterpret_cast<void*>(&readMouse),
                                    reinterpret_cast<void**>(&original))!=MH_OK) return;
    if(api->MinHook_Enable(entry)==MH_OK) target=entry;
    else api->MinHook_Remove(entry);
    auto* read=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetCursorPos"));
    if(read && api->MinHook_Create(read,reinterpret_cast<void*>(&gameCursor),
                                    reinterpret_cast<void**>(&previousRead))==MH_OK) {
        if(api->MinHook_Enable(read)==MH_OK)readTarget=read;
        else api->MinHook_Remove(read);
    }
    auto* pos=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetCursorPos"));
    if(pos && !positionTarget && api->MinHook_Create(pos,reinterpret_cast<void*>(&restorePosition),
                                   reinterpret_cast<void**>(&previousPosition))==MH_OK) {
        if(api->MinHook_Enable(pos)==MH_OK) positionTarget=pos;
        else api->MinHook_Remove(pos);
    }
    if(positionTarget) {pane::hub.hand.open(&handNow);pane::hub.park.open(&parkCursor);}
#ifndef GW2VR_PLAYER_RELEASE
    if(readTarget)probe.bind(first,limit,previousRead);
    focusWatchdog=&watchProbe;
#endif
}
inline void detach(AddonAPI_t* api) {
    focusWatchdog=nullptr;
    // The headset thread still runs. It moves the cursor through our hook.
    const bool looked=pane::hub.hand.shut(500),still=pane::hub.park.shut(500) && looked;
    if(!still) { // so what it stands in has to stay
        HMODULE self{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN|GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&parkCursor),&self);
    }
#ifndef GW2VR_PLAYER_RELEASE
    probe.close(api);
#endif
    enableFor(nullptr);grip.send=nullptr;
    if(messages) UnhookWindowsHookEx(messages);
    messages=nullptr;hookThread=0;
    if(readTarget) {
        api->MinHook_Disable(readTarget);
        api->MinHook_Remove(readTarget);
        readTarget=nullptr;
    }
    if(positionTarget && still) {
        api->MinHook_Disable(positionTarget);
        api->MinHook_Remove(positionTarget);
        positionTarget=nullptr;
    }
    if(target) {
        api->MinHook_Disable(target);
        api->MinHook_Remove(target);
        target=nullptr;
    }
}
} // namespace vr::axis
#endif
