#pragma once
// One question, asked once and only when the owner asks for it: does the
// game turn its camera while another program is in front? Included by
// DragAxis.h, which owns the shared hooks and calls the entry points below.
//
// Nothing here reaches another program. The drag and its counts are window
// messages posted to the game's own window and answered inside this process.
// There is no SendInput, no key and no raw input registration, and the game
// is never told that it is in front.
#include "FocusWatch.h"
#include "MumbleUi.h"
#include "host/Abi.h"
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace vr {
// Single-use counts for the game's raw input reader. The game receives a
// WM_INPUT whose handle is one of these tags, never a real device packet.
class BackgroundPackets {
    static constexpr unsigned count=8;
    static constexpr uint32_t prefix=0x47560000;
    struct Slot {std::atomic<uint64_t> value{},expires{};} slots_[count];
    std::atomic<unsigned> serial_{};
public:
    static constexpr uint64_t lifeMs=500;
    std::atomic<unsigned> read{};
    uint32_t put(int dx,int dy,uint64_t now) noexcept {
        if(std::abs(dx)>48 || std::abs(dy)>48 || (!dx && !dy))return 0;
        const uint32_t tag=prefix|((++serial_)&0xffff);
        auto& s=slots_[tag%count];
        s.value=0;s.expires=now+lifeMs;
        s.value=(uint64_t(tag)<<32)|(uint32_t(uint16_t(dy))<<16)|uint16_t(dx);
        return tag;
    }
    void clear() noexcept {for(auto& s:slots_)s.value=0;}
    // GetRawInputData for our own tags. False leaves the call to Windows,
    // which refuses a used, expired or unknown handle by itself.
    bool answer(HRAWINPUT raw,UINT command,void* data,UINT* size,UINT headerSize,uint64_t now,UINT& result) noexcept {
        const auto handle=reinterpret_cast<uintptr_t>(raw);
        if((handle>>16)!=(prefix>>16) || !size || headerSize!=sizeof(RAWINPUTHEADER) ||
           (command!=RID_INPUT && command!=RID_HEADER))return false;
        auto& s=slots_[handle%count];
        auto value=s.value.load();
        if((value>>32)!=handle || now>s.expires.load())return false;
        constexpr UINT whole=UINT(offsetof(RAWINPUT,data)+sizeof(RAWMOUSE));
        const UINT need=command==RID_HEADER?UINT(sizeof(RAWINPUTHEADER)):whole;
        if(!data) {*size=need;result=0;return true;}
        if(*size<need) {*size=need;SetLastError(ERROR_INSUFFICIENT_BUFFER);result=UINT(-1);return true;}
        if(command==RID_INPUT && !s.value.compare_exchange_strong(value,0))return false;
        RAWINPUT out{};
        out.header.dwType=RIM_TYPEMOUSE;out.header.dwSize=whole;out.header.wParam=RIM_INPUT;
        out.data.mouse.lLastX=short(LOWORD(value));out.data.mouse.lLastY=short(HIWORD(value));
        std::memcpy(data,&out,need);
        if(command==RID_INPUT)++read;
        result=need;
        return true;
    }
};

class BackgroundProbe {
public:
    // What the game thread sees once per game frame.
    struct Look {
        uint64_t now{};
        HWND window{};
        const char* blocked{}; // why the game is not in an ordinary live world
        uint32_t tick{};
        float yaw{},body{};    // degrees, positive to the right
    };
    static constexpr uint64_t armedMs=120000,delayMs=5000,limitMs=10000,stallMs=400,restMs=500,answerMs=1000;
    static constexpr int counts=40,part=10; // counts one way, and per game frame

    // The only way in. Called by a button the owner presses.
    void arm() noexcept {request_=1;}
    void cancel() noexcept {request_=2;}
    const char* text() const noexcept {return text_.load();}
    bool busy() const noexcept {return phase_.load()!=Phase::Idle;}

    // Game thread, every present, also while VR is off.
    void step(AddonAPI_t* api,const Look& in) noexcept {
        const auto request=request_.exchange(0);
        if(request==2 && busy()) {
            if(driving())stop("Cancelled.");
            else if(phase_==Phase::Armed || phase_==Phase::Waiting)finish(api,"Cancelled.");
        }
        if(request==1 && !busy()) {
            result_={};
            armedAt_=lastStep_=in.now;
            phase_=Phase::Armed;
            text_="Armed. Click another app now, then leave the mouse alone.";
            log(api,LOGL_INFO,"Background camera test armed by the player.");
        }
        if(!busy())return;
        const auto gap=in.now-lastStep_.exchange(in.now);
        if(driving() && gap>stallMs)stop("Guild Wars 2 stopped responding.");
        if(tick_!=in.tick) {tick_=in.tick;tickAt_=in.now;}
        switch(phase_.load()) {
        case Phase::Armed:
            if(in.now-armedAt_>armedMs)finish(api,"Timed out before another app was in front.");
            else if(elsewhere(in.window)) {
                lostAt_=in.now;phase_=Phase::Waiting;
                text_="Starting in a few seconds. Leave the mouse alone.";
            }
            break;
        case Phase::Waiting:
            if(!elsewhere(in.window)) {phase_=Phase::Armed;text_="Armed. Click another app now, then leave the mouse alone.";}
            else if(in.now-lostAt_>=delayMs)begin(api,in);
            break;
        case Phase::Press: case Phase::Out: case Phase::Settle: case Phase::Back: case Phase::Rest:
            if(const char* why=refusal(in))stop(why);
            if(!stopped_)drive(in);
            if(stopped_) {phase_=Phase::Release;at_=in.now;}
            break;
        case Phase::Release:
            // The window thread confirms the release. If it cannot see our
            // message any more, hand it the plain button message once.
            if(pressed_ && in.now-at_>answerMs && pressed_.exchange(false)) {
                ++ups;PostMessageW(window_,WM_LBUTTONUP,0,point_);
            }
            if(!pressed_) {phase_=Phase::Observe;at_=in.now;}
            break;
        case Phase::Observe:
            result_.bodyMost=std::max(result_.bodyMost,std::abs(turn(in.body,result_.body)));
            if(in.now-at_>=restMs) {
                result_.done=stopped_==completed;
                // Compare before the detours go. A late effect still counts.
                result_.cursorKept=same(result_.cursor,cursor());
                result_.clipKept=sameClip();
                result_.frontKept=GetForegroundWindow()==front_;
                finish(api,stopped_.load());
            }
            break;
        default: break;
        }
    }
    // Headset thread. A game that stops drawing cannot stop its own drag.
    void watch(uint64_t now) noexcept {
        if(!driving() || stopped_)return;
        const auto last=lastStep_.load();
        if(now>last && now-last>stallMs)stop("Guild Wars 2 stopped responding.");
        else if(GetForegroundWindow()==window_)stop("Guild Wars 2 came to the front.");
        else if(anyButton())stop("A mouse button was pressed.");
    }
    // Add-on unload. The hooks go away next, so nothing may stay behind.
    void close(AddonAPI_t* api) noexcept {
        if(busy()) {
            mayPress_=false;packets.clear();
            if(pressed_.exchange(false)) {
                ++ups;
                if(GetWindowThreadProcessId(window_,nullptr)==GetCurrentThreadId())SendMessageW(window_,WM_LBUTTONUP,0,point_);
                else PostMessageW(window_,WM_LBUTTONUP,0,point_);
            }
            result_.done=false;
            finish(api,"The add-on closed.");
        }
        remove(api);
    }

    // The game window's thread, from the message hook. True when the
    // message is ours and complete. Every change is made on this thread, so
    // a press and its release can never cross.
    bool message(MSG& msg) noexcept {
        if(!id_ || (msg.message!=id_ && !pressed_))return false;
        if(msg.message!=id_) {
            // The player is back with a button of his own. End ours first.
            const auto m=msg.message;
            if(msg.hwnd!=window_ || !(m==WM_LBUTTONDOWN || m==WM_RBUTTONDOWN || m==WM_MBUTTONDOWN || m==WM_XBUTTONDOWN ||
               m==WM_LBUTTONDBLCLK || m==WM_RBUTTONDBLCLK) || held_.hwnd)return false;
            held_=msg;
            if(!PostMessageW(window_,id_,Replay,0)) {held_={};return false;}
            stop("A mouse button was pressed.");
            release(msg);
            return true;
        }
        const auto kind=msg.wParam;
        const auto epoch=msg.lParam;
        const HWND at=msg.hwnd;
        msg.message=WM_NULL;msg.wParam=0;msg.lParam=0;
        if(kind==Replay) {
            if(!held_.hwnd)return true;
            msg=held_;held_={};
            return false; // the player's own press takes the ordinary path
        }
        if(at!=window_ || epoch!=LPARAM(epoch_.load()))return true;
        if(kind==Release) {release(msg);return true;}
        if(!mayPress_ || GetForegroundWindow()==window_)return true;
        POINT p{short(LOWORD(point_)),short(HIWORD(point_))};
        if(kind==Press && !pressed_) {
            p.x-=14;
            msg.message=WM_LBUTTONDOWN;msg.wParam=MK_LBUTTON;msg.lParam=MAKELPARAM(p.x,p.y);
            pressed_=true;++downs;
        } else if(kind==Move && pressed_) {
            msg.message=WM_MOUSEMOVE;msg.wParam=MK_LBUTTON;msg.lParam=point_;
            moved_=true;
        } else return true;
        ClientToScreen(window_,&p);
        msg.pt=p;
        return true;
    }

    // Detours. Only calls made by the game itself, only during the drag.
    bool contains() const noexcept {
        return contained_.load(std::memory_order_relaxed) && GetForegroundWindow()!=window_;
    }
    bool answer(HRAWINPUT raw,UINT command,void* data,UINT* size,UINT headerSize,UINT& result) noexcept {
        return contained_.load(std::memory_order_relaxed) && mayPress_ &&
            packets.answer(raw,command,data,size,headerSize,GetTickCount64(),result);
    }
    bool cursorRead(POINT* p) const noexcept {
        if(!p || !contains())return false;
        *p=centre_;
        return true;
    }
    bool cursorMove(int x,int y) noexcept {
        // The game puts the pointer back after a drag. That place was ours,
        // so refuse it even when the player has just returned.
        if(!contained_.load(std::memory_order_relaxed) || !(contains() || (x==centre_.x && y==centre_.y)))return false;
        ++moves;
        return true;
    }
    // A refusal is what Windows itself answers to a program in the
    // background. Nothing here pretends that the game has the focus.
    static BOOL WINAPI clip(const RECT* r) {
        auto& p=*self();
        if(r && p.fromGame(_ReturnAddress()) && p.contains()) {++p.clips;return FALSE;}
        return p.realClip_(r);
    }
    static BOOL WINAPI foreground(HWND w) {
        auto& p=*self();
        if(p.fromGame(_ReturnAddress()) && p.contains()) {++p.fronts;return FALSE;}
        return p.realForeground_(w);
    }
    static HWND WINAPI keyboard(HWND w) {
        auto& p=*self();
        if(p.fromGame(_ReturnAddress()) && p.contains()) {++p.fronts;return nullptr;}
        return p.realFocus_(w);
    }
    static BOOL WINAPI top(HWND w) {
        auto& p=*self();
        if(p.fromGame(_ReturnAddress()) && p.contains()) {++p.fronts;return FALSE;}
        return p.realTop_(w);
    }
    // The game's image, and the unhooked cursor read of the shared detour.
    void bind(uintptr_t first,uintptr_t limit,decltype(&GetCursorPos) read) noexcept {
        first_=first;limit_=limit;realCursor_=read;self()=this;
    }

    // Read the public camera link. Unlike head steering this expects the
    // game's own focus flag to be off.
    static Look look(AddonAPI_t* api,HWND window,bool live) noexcept {
        Look out;
        out.now=GetTickCount64();out.window=window;
        const auto* nexus=api && api->DataLink_Get?static_cast<const NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)):nullptr;
        const auto* m=api && api->DataLink_Get?static_cast<const std::byte*>(api->DataLink_Get(DL_MUMBLE_LINK)):nullptr;
        out.blocked="The world is not ready.";
        if(!nexus || !m)return out;
        float front[3],body[3];uint32_t ui{};
        std::memcpy(&out.tick,m+4,4);
        std::memcpy(body,m+20,12);std::memcpy(front,m+568,12);std::memcpy(&ui,m+1108+48,4);
        if(!(std::abs(std::hypot(front[0],front[1],front[2])-1)<.025f && std::hypot(front[0],front[2])>.1f &&
             std::abs(std::hypot(body[0],body[1],body[2])-1)<.025f && std::hypot(body[0],body[2])>.1f))return out;
        constexpr float degrees=57.2957795f;
        out.yaw=degrees*std::atan2(front[0],front[2]);out.body=degrees*std::atan2(body[0],body[2]);
        if(!live)out.blocked="True VR is not showing the world.";
        else if(!nexus->IsGameplay)out.blocked="Loading or character select.";
        else if(ui&MumbleUi::mapOpen)out.blocked="The world map is open.";
        else if(ui&MumbleUi::textEntry)out.blocked="A text field is active.";
        else if(nexus->IsMoving)out.blocked="The character is moving.";
        else out.blocked=nullptr;
        return out;
    }

    BackgroundPackets packets;
    std::atomic<unsigned> downs{},ups{},moves{},clips{},fronts{};
    struct Result {
        bool done{},go{};
        float yaw{},body{},out{},back{},bodyMost{};
        POINT cursor{};
        RECT clip{};
        bool cursorKept{},clipKept{},frontKept{};
    };
    const Result& result() const noexcept {return result_;}
private:
    enum class Phase : unsigned {Idle,Armed,Waiting,Press,Out,Settle,Back,Rest,Release,Observe};
    static constexpr char completed[]="Completed.";
    enum Kind : WPARAM {Press=1,Move,Release,Replay};

    static BackgroundProbe*& self() noexcept {static BackgroundProbe* p{};return p;}
    bool fromGame(void* caller) const noexcept {
        const auto a=reinterpret_cast<uintptr_t>(caller);
        return a>=first_ && a<limit_;
    }
    bool driving() const noexcept {const auto p=phase_.load();return p>=Phase::Press && p<=Phase::Rest;}
    static float turn(float to,float from) noexcept {return std::remainder(to-from,360.f);}
    static bool same(POINT a,POINT b) noexcept {return a.x==b.x && a.y==b.y;}
    static bool anyButton() noexcept {
        for(int key:{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2})
            if(GetAsyncKeyState(key)&0x8000)return true;
        return false;
    }
    // Another program has the foreground. No window at all does not count.
    static bool elsewhere(HWND game) noexcept {
        const HWND f=GetForegroundWindow();
        DWORD process{};
        return game && f && f!=game && GetWindowThreadProcessId(f,&process) && process!=GetCurrentProcessId();
    }
    POINT cursor() const noexcept {POINT p{};if(realCursor_)realCursor_(&p);return p;}
    bool sameClip() const noexcept {
        RECT r{};
        return GetClipCursor(&r) && EqualRect(&r,&result_.clip);
    }
    const char* refusal(const Look& in) const noexcept {
        if(in.window!=window_)return "The game window changed.";
        if(in.blocked)return in.blocked;
        if(IsIconic(window_))return "Guild Wars 2 is minimized.";
        if(!elsewhere(window_))return "Guild Wars 2 came to the front.";
        if(anyButton())return "A mouse button was pressed.";
        if(in.now-tickAt_>stallMs)return "Guild Wars 2 stopped responding.";
        if(in.now-startedAt_>limitMs)return "The test took too long.";
        if(std::abs(turn(in.body,result_.body))>=1)return "The character turned.";
        return nullptr;
    }
    void begin(AddonAPI_t* api,const Look& in) noexcept {
        window_=in.window;front_=GetForegroundWindow();
        startedAt_=in.now;stopped_=nullptr;
        result_.yaw=in.yaw;result_.body=in.body;
        RECT client{};
        DWORD process{};
        if(!GetWindowThreadProcessId(window_,&process) || process!=GetCurrentProcessId()) {finish(api,"The game window changed.");return;}
        if(const char* why=refusal(in)) {finish(api,why);return;}
        if(!GetClientRect(window_,&client) || client.right<480 || client.bottom<320 || client.right>32000 || client.bottom>32000) {
            finish(api,"The game window has no usable size.");return;
        }
        if(!realCursor_ || !GetClipCursor(&result_.clip) || !install(api)) {
            finish(api,"The safety hooks are not available.");return;
        }
        result_.cursor=cursor();
        centre_={client.right/2,client.bottom/2};
        point_=MAKELPARAM(centre_.x,centre_.y);
        ClientToScreen(window_,&centre_);
        if(!id_)id_=RegisterWindowMessageW(L"GW2VR.BackgroundProbe.1");
        downs=ups=moves=clips=fronts=packets.read=0;
        moved_=pressed_=false;sent_=0;
        ++epoch_;
        contained_=mayPress_=true;
        phase_=Phase::Press;at_=in.now;
        text_="Running. Leave the mouse alone.";
        if(!id_ || !PostMessageW(window_,id_,Press,epoch_.load()) || !PostMessageW(window_,id_,Move,epoch_.load()))
            stop("The game window takes no messages.");
    }
    void drive(const Look& in) noexcept {
        result_.bodyMost=std::max(result_.bodyMost,std::abs(turn(in.body,result_.body)));
        switch(phase_.load()) {
        case Phase::Press:
            if(moved_) {phase_=Phase::Out;at_=in.now;sentTick_=in.tick;}
            else if(in.now-at_>answerMs)stop("Guild Wars 2 did not take the press.");
            break;
        case Phase::Out: case Phase::Back: {
            if(in.tick==sentTick_)break; // one step per frame of the game
            sentTick_=in.tick;
            const bool out=phase_==Phase::Out;
            const auto tag=packets.put(out?part:-part,0,GetTickCount64());
            if(!tag || !PostMessageW(window_,WM_INPUT,RIM_INPUT,LPARAM(tag))) {stop("The game window takes no messages.");break;}
            if((sent_+=part)>=counts) {sent_=0;phase_=out?Phase::Settle:Phase::Rest;at_=in.now;}
            break;
        }
        case Phase::Settle:
            if(in.now-at_>=restMs) {result_.out=turn(in.yaw,result_.yaw);phase_=Phase::Back;}
            break;
        case Phase::Rest:
            if(in.now-at_>=restMs) {result_.back=turn(in.yaw,result_.yaw);stop(completed);}
            break;
        default: break;
        }
    }
    // Any thread. The first reason wins and the button always comes up.
    void stop(const char* why) noexcept {
        const char* none=nullptr;
        if(!stopped_.compare_exchange_strong(none,why))return;
        mayPress_=false;
        packets.clear();
        if(id_)PostMessageW(window_,id_,Release,epoch_.load());
    }
    void release(MSG& msg) noexcept {
        if(!pressed_.exchange(false))return;
        ++ups;
        POINT p{short(LOWORD(point_)),short(HIWORD(point_))};
        ClientToScreen(window_,&p);
        msg.hwnd=window_;msg.message=WM_LBUTTONUP;msg.wParam=0;msg.lParam=point_;msg.pt=p;
    }
    void finish(AddonAPI_t* api,const char* why) noexcept {
        const bool ran=contained_.exchange(false);
        mayPress_=false;
        packets.clear();
        disable(api);
        phase_=Phase::Idle;
        const auto& r=result_;
        result_.go=r.done && r.out>=1 && r.bodyMost<1 && r.cursorKept && r.clipKept && r.frontKept;
        char line[320];
        if(!r.done) {
            text_=why?why:"Stopped.";
            std::snprintf(line,sizeof line,"Background camera test ended early. %s Presses %u, releases %u.",text_.load(),
                          ran?downs.load():0,ran?ups.load():0);
            log(api,LOGL_INFO,line);
            return;
        }
        text_=r.go?"It works. The camera turned in the background.":
            r.out<1?"It does not work. The camera did not turn.":"Not safe. Something else moved too.";
        std::snprintf(line,sizeof line,"Background camera test: %s. Camera turned %+.2f deg out, %+.2f deg after the way back. "
            "Character %.2f deg. Counts read %u of %u. Presses %u, releases %u.",r.go?"GO":"NO GO",r.out,r.back,r.bodyMost,
            packets.read.load(),unsigned(2*counts/part),downs.load(),ups.load());
        log(api,LOGL_INFO,line);
        std::snprintf(line,sizeof line,"Pointer kept %u, pointer limits kept %u, front app kept %u. "
            "Refused from the game: pointer moves %u, pointer limits %u, requests to come to the front %u.",
            unsigned(r.cursorKept),unsigned(r.clipKept),unsigned(r.frontKept),moves.load(),clips.load(),fronts.load());
        log(api,LOGL_INFO,line);
    }
    static void log(AddonAPI_t* api,ELogLevel level,const char* text) noexcept {
        if(api && api->Log)api->Log(level,"GW2 VR",text);
    }

    struct Detour {void* target{};bool on{};} detours_[4];
    bool install(AddonAPI_t* api) noexcept {
        if(!api || !api->MinHook_Create || !api->MinHook_Enable || !api->MinHook_Disable || !api->MinHook_Remove ||
           self()!=this)return false;
        const struct {const char* name;void* detour;void** original;} wanted[]{
            {"ClipCursor",reinterpret_cast<void*>(&clip),reinterpret_cast<void**>(&realClip_)},
            {"SetForegroundWindow",reinterpret_cast<void*>(&foreground),reinterpret_cast<void**>(&realForeground_)},
            {"SetFocus",reinterpret_cast<void*>(&keyboard),reinterpret_cast<void**>(&realFocus_)},
            {"BringWindowToTop",reinterpret_cast<void*>(&top),reinterpret_cast<void**>(&realTop_)}};
        const auto user=GetModuleHandleW(L"user32.dll");
        for(int i=0;i<4;++i) {
            auto& d=detours_[i];
            if(!d.target) {
                auto* target=reinterpret_cast<void*>(GetProcAddress(user,wanted[i].name));
                if(!target || api->MinHook_Create(target,wanted[i].detour,wanted[i].original)!=MH_OK) {disable(api);return false;}
                d.target=target;
            }
            if(api->MinHook_Enable(d.target)!=MH_OK) {disable(api);return false;}
            d.on=true;
        }
        return true;
    }
    // Out of the way after every run. The original entry points stay valid
    // until unload, because another thread may be inside a detour.
    void disable(AddonAPI_t* api) noexcept {
        for(auto& d:detours_)if(d.on) {api->MinHook_Disable(d.target);d.on=false;}
    }
    void remove(AddonAPI_t* api) noexcept {
        disable(api);
        for(auto& d:detours_)if(d.target) {api->MinHook_Remove(d.target);d.target=nullptr;}
    }

    std::atomic<unsigned> request_{};
    std::atomic<Phase> phase_{Phase::Idle};
    std::atomic<const char*> text_{"Not armed."},stopped_{};
    std::atomic<bool> contained_{},mayPress_{},pressed_{},moved_{};
    std::atomic<uint64_t> lastStep_{};
    std::atomic<unsigned> epoch_{};
    std::atomic<UINT> id_{};
    HWND window_{},front_{};
    LPARAM point_{};
    POINT centre_{};
    MSG held_{}; // window thread only
    uint64_t armedAt_{},lostAt_{},startedAt_{},at_{},tickAt_{};
    uint32_t tick_{},sentTick_{};
    int sent_{};
    Result result_{};
    uintptr_t first_{},limit_{};
    decltype(&GetCursorPos) realCursor_{};
    decltype(&ClipCursor) realClip_{};
    decltype(&SetForegroundWindow) realForeground_{};
    decltype(&SetFocus) realFocus_{};
    decltype(&BringWindowToTop) realTop_{};
};
} // namespace vr
