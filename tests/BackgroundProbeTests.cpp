// The background camera test against a hidden window, with a stand-in game
// that reads its mouse the way the engine does. No real cursor, foreground
// window or input queue of another program is involved.
#include <windows.h>
#include "MumbleUi.h"
static RECT clipRect{0,0,1920,1080};
static BOOL fakeClip(RECT* r){*r=clipRect;return TRUE;}
#define GetClipCursor fakeClip
#include "MouseWindow.h"
#undef GetClipCursor
#include "FocusReport.h"
#include <cstring>
#include <string>

using namespace vr::axis;
using vr::BackgroundProbe;
using vr::BackgroundPackets;

static POINT pointer{400,300};
static unsigned readsDown{},refusals{},clipCalls{},topCalls{};
static BOOL WINAPI realPointer(POINT* p){*p=pointer;return TRUE;}
static UINT WINAPI windowsRead(HRAWINPUT,UINT,LPVOID,PUINT,UINT){++readsDown;SetLastError(ERROR_INVALID_HANDLE);return UINT(-1);}
static BOOL WINAPI realClip(const RECT*){++clipCalls;return TRUE;}
static BOOL WINAPI realTop(HWND){++topCalls;return TRUE;}
static HWND WINAPI realFocus(HWND w){++topCalls;return w;}

// The host. Enabled detours are the only way into the probe's handlers.
struct Hook {void* target{};void* detour{};bool on{};};
static std::vector<Hook> hooks;
static bool hooksFail{};
static EMHStatus __stdcall create(LPVOID target_,LPVOID detour,LPVOID* out){
    if(hooksFail)return EMHStatus(1);
    const auto user=GetModuleHandleW(L"user32.dll");
    *out=target_==GetProcAddress(user,"ClipCursor")?reinterpret_cast<void*>(&realClip):
        target_==GetProcAddress(user,"SetFocus")?reinterpret_cast<void*>(&realFocus):reinterpret_cast<void*>(&realTop);
    hooks.push_back({target_,detour});
    return MH_OK;
}
static Hook* find(void* t){for(auto& h:hooks)if(h.target==t)return &h;return nullptr;}
static EMHStatus __stdcall enable(LPVOID t){find(t)->on=true;return MH_OK;}
static EMHStatus __stdcall disable(LPVOID t){find(t)->on=false;return MH_OK;}
static EMHStatus __stdcall removeHook(LPVOID t){for(size_t i=0;i<hooks.size();++i)if(hooks[i].target==t){hooks.erase(hooks.begin()+i);break;}return MH_OK;}
static std::string logged;
static void logLine(ELogLevel,const char*,const char* text){logged+=text;logged+='\n';}
static alignas(8) unsigned char mumble[8192];
static NexusLinkData_t nexus{};
static void* link(const char* name){return !std::strcmp(name,DL_NEXUS_LINK)?static_cast<void*>(&nexus):mumble;}

// What the engine does with its queue: a drag needs a press and a move,
// and only raw motion turns the camera.
struct Game {
    HWND w{};
    float yaw=20,body=5,gain=.24f;
    bool obeys=true,pressed=false,moved=false,grabs=true;
    unsigned downs{},ups{},packets{},others{};
    long travel{};
    uint32_t tick=1;
    uint64_t now=1000000;
    AddonAPI_t api{};
    const char* blocked{};
    void link_() {
        const auto put=[](size_t at,float degrees){
            const float v[3]{std::sin(degrees/57.2957795f),0,std::cos(degrees/57.2957795f)};
            std::memcpy(mumble+at,v,12);
        };
        put(20,body);put(568,yaw);
        std::memcpy(mumble+4,&tick,4);
    }
    void read(const MSG& m) {
        UINT size=0;
        const auto raw=reinterpret_cast<HRAWINPUT>(m.lParam);
        if(readMouse(raw,RID_INPUT,nullptr,&size,sizeof(RAWINPUTHEADER))==UINT(-1) || size!=sizeof(RAWINPUT)) {++refusals;return;}
        RAWINPUT in{};
        if(readMouse(raw,RID_INPUT,&in,&size,sizeof(RAWINPUTHEADER))!=sizeof(RAWINPUT)) {++refusals;return;}
        REQUIRE(in.header.dwType==RIM_TYPEMOUSE && !in.data.mouse.usButtonFlags && !in.data.mouse.usFlags && !in.data.mouse.lLastY);
        REQUIRE(readMouse(raw,RID_INPUT,&in,&size,sizeof(RAWINPUTHEADER))==UINT(-1)); // used once
        ++packets;travel+=in.data.mouse.lLastX;
        if(pressed && moved && obeys)yaw+=gain*in.data.mouse.lLastX;
    }
    void pump() {
        MSG m{};
        for(int n=0;PeekMessageW(&m,w,0,0,PM_REMOVE);++n) {
            REQUIRE(n<100);
            if(m.message==WM_LBUTTONDOWN) {
                ++downs;pressed=true;
                if(grabs) { // what a client may try on a drag
                    const RECT r{1,1,2,2};
                    call<BOOL(WINAPI*)(const RECT*)>("ClipCursor",&r);
                    call<BOOL(WINAPI*)(const RECT*)>("ClipCursor",static_cast<const RECT*>(nullptr));
                    call<BOOL(WINAPI*)(HWND)>("SetForegroundWindow",w);
                    call<HWND(WINAPI*)(HWND)>("SetFocus",w);
                    call<BOOL(WINAPI*)(HWND)>("BringWindowToTop",w);
                    REQUIRE(!restorePosition(640,360));
                    POINT p{};REQUIRE(gameCursor(&p) && p.x==25+640 && p.y==37+371);
                }
            } else if(m.message==WM_MOUSEMOVE && pressed) {REQUIRE(m.wParam==MK_LBUTTON);moved=true;}
            else if(m.message==WM_LBUTTONUP) {++ups;pressed=moved=false;if(grabs)restorePosition(25+640,37+371);}
            else if(m.message==WM_INPUT)read(m);
            else if(m.message==WM_RBUTTONDOWN)++others;
        }
    }
    template<class F,class... A> void call(const char* name,A... a) {
        const auto t=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),name));
        auto* h=find(t);
        if(h && h->on)reinterpret_cast<F>(h->detour)(a...);
        else ++refusals;
    }
    void post(bool newTick=true,bool pumped=true) {
        now+=16;if(newTick)++tick;
        link_();
        auto look=BackgroundProbe::look(&api,w,true);
        look.now=now;if(blocked)look.blocked=blocked;
        probe.step(&api,look);
        if(pumped)pump();
    }
    void until(bool (*done)(Game&),const char* why,int frames=1200) {
        while(frames-- && !done(*this))post();
        if(!done(*this)) {std::fprintf(stderr,"%s: %s\n",why,probe.text());REQUIRE(false);}
    }
};
static HWND other; // a real window of another process, only compared

static void start(Game& g) {
    focus=g.w;physicalLeft=physicalRight=false;
    probe.arm();
    for(int i=0;i<20;++i)g.post();
    REQUIRE(probe.busy() && !g.downs);           // armed, but the game is still in front
    focus=other;
    for(int i=0;i<300;++i)g.post();
    REQUIRE(!g.downs && !g.packets && !probe.contains()); // 4.8 s, nothing yet
    g.until([](Game& x){return x.packets>=2;},"The drag never began");
    REQUIRE(g.downs==1 && !g.ups && probe.contains());
}
int main() {
    other=GetDesktopWindow();
    DWORD process{};
    REQUIRE(other && GetWindowThreadProcessId(other,&process) && process!=GetCurrentProcessId());
    const HWND w=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,25,37,1280,743,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(w);
    nexus.IsGameplay=true;
    const auto fresh=[&]{
        Game g;g.w=w;
        g.api.DataLink_Get=&link;g.api.Log=&logLine;
        g.api.MinHook_Create=&create;g.api.MinHook_Enable=&enable;g.api.MinHook_Disable=&disable;g.api.MinHook_Remove=&removeHook;
        logged.clear();focus=w;pointer={400,300};
        return g;
    };
    focus=w;enableFor(w);
    original=windowsRead;previousPosition=mockPosition;previousRead=realPointer;
    first=0;limit=UINTPTR_MAX;
    probe.bind(first,limit,realPointer);

    {   // Tags. Exact counts, once, in time, and only for a handle of ours.
        BackgroundPackets p;
        RAWINPUT in{};UINT size=sizeof in,got{};
        const auto ask=[&](uint32_t t,uint64_t now,UINT command=RID_INPUT,void* to=nullptr) {
            return p.answer(reinterpret_cast<HRAWINPUT>(uintptr_t(t)),command,to,&size,sizeof(RAWINPUTHEADER),now,got);
        };
        const auto t=p.put(-37,12,100);
        REQUIRE(t && !p.put(49,0,100) && !p.put(0,0,100));
        REQUIRE(!ask(t+8,100,RID_INPUT,&in) && !ask(0x12345,100,RID_INPUT,&in));
        size=10;REQUIRE(ask(t,100,RID_INPUT,&in) && got==UINT(-1) && size==sizeof(RAWINPUT));
        REQUIRE(ask(t,100,RID_HEADER,&in) && got==sizeof(RAWINPUTHEADER));
        REQUIRE(ask(t,100) && !got && size==sizeof(RAWINPUT));
        REQUIRE(ask(t,100,RID_INPUT,&in) && got==sizeof(RAWINPUT) && in.data.mouse.lLastX==-37 && in.data.mouse.lLastY==12);
        REQUIRE(!ask(t,100,RID_INPUT,&in));
        const auto late=p.put(5,0,100);
        REQUIRE(!ask(late,101+BackgroundPackets::lifeMs,RID_INPUT,&in));
        const auto dropped=p.put(5,0,100);p.clear();
        REQUIRE(!ask(dropped,100,RID_INPUT,&in) && p.read==1);
    }
    {   // Not armed. The game in the background is left entirely alone.
        auto g=fresh();focus=other;
        for(int i=0;i<900;++i)g.post();
        REQUIRE(!g.downs && !g.packets && hooks.empty() && !probe.busy() && !probe.contains() && logged.empty());
        POINT p{};REQUIRE(gameCursor(&p) && p.x==pointer.x);
    }
    {   // The whole run.
        auto g=fresh();
        const auto before=passedThrough;
        start(g);
        g.until([](Game&){return !probe.busy();},"The test never ended",400);
        const auto& r=probe.result();
        REQUIRE(r.done && r.go && std::abs(r.out-9.6f)<.05f && std::abs(r.back)<.05f && r.bodyMost==0);
        REQUIRE(r.cursorKept && r.clipKept && r.frontKept);
        REQUIRE(g.downs==1 && g.ups==1 && g.packets==8 && g.travel==0 && probe.packets.read==8);
        REQUIRE(probe.moves==2 && probe.clips==1 && probe.fronts==3 && clipCalls==1 && !topCalls && passedThrough==before);
        REQUIRE(hooks.size()==4 && !hooks[0].on && !hooks[1].on && !hooks[2].on && !hooks[3].on);
        REQUIRE(logged.find("Background camera test: GO.")!=std::string::npos);
        const auto end=g.downs;
        for(int i=0;i<900;++i)g.post();
        REQUIRE(g.downs==end && g.packets==8 && !probe.busy()); // once per press of the button
        std::fputs(logged.c_str(),stdout);
    }
    {   // An engine that ignores the background, and one that moves too much.
        auto g=fresh();g.obeys=false;start(g);
        g.until([](Game&){return !probe.busy();},"The test never ended",400);
        REQUIRE(probe.result().done && !probe.result().go && g.ups==1 && logged.find("NO GO")!=std::string::npos);
        g=fresh();g.gain=-.24f;start(g);
        g.until([](Game&){return !probe.busy();},"The test never ended",400);
        REQUIRE(probe.result().done && !probe.result().go && g.ups==1);
        g=fresh();start(g);pointer={401,300};
        g.until([](Game&){return !probe.busy();},"The test never ended",400);
        REQUIRE(probe.result().done && !probe.result().go && !probe.result().cursorKept);
        g=fresh();start(g);clipRect.right=100;
        g.until([](Game&){return !probe.busy();},"The test never ended",400);
        REQUIRE(probe.result().done && !probe.result().go && !probe.result().clipKept);
        clipRect.right=1920;
    }
    // Every reason to stop. One release, then no more motion.
    const struct {const char* name;void (*happen)(Game&);const char* text;} stops[]{
        {"left button",[](Game&){physicalLeft=true;},"A mouse button was pressed."},
        {"right button",[](Game&){physicalRight=true;},"A mouse button was pressed."},
        {"foreground",[](Game& g){focus=g.w;},"Guild Wars 2 came to the front."},
        {"map",[](Game&){const uint32_t ui=vr::MumbleUi::mapOpen;std::memcpy(mumble+1108+48,&ui,4);},"The world map is open."},
        {"chat",[](Game&){const uint32_t ui=vr::MumbleUi::textEntry;std::memcpy(mumble+1108+48,&ui,4);},"A text field is active."},
        {"loading",[](Game&){nexus.IsGameplay=false;},"Loading or character select."},
        {"walking",[](Game&){nexus.IsMoving=true;},"The character is moving."},
        {"VR stop",[](Game& g){g.blocked="True VR is not showing the world.";},"True VR is not showing the world."},
        {"character turned",[](Game& g){g.body+=1.5f;},"The character turned."},
        {"cancel",[](Game&){probe.cancel();},"Cancelled."},
        {"game window",[](Game& g){g.w=nullptr;},"The game window changed."},
        {"slow frame",[](Game& g){g.now+=500;},"Guild Wars 2 stopped responding."},
    };
    for(const auto& s:stops) {
        auto g=fresh();start(g);
        const auto packets=g.packets;
        s.happen(g);
        g.post(true,false); // the stop reaches the game with the next pump
        const bool lost=!g.w;g.w=w;
        g.pump();
        REQUIRE(!g.pressed && g.ups==1);
        if(lost)g.w=nullptr;
        for(int i=0;i<200 && probe.busy();++i) {g.post(true,false);const HWND keep=g.w;g.w=w;g.pump();g.w=keep;}
        if(probe.busy() || g.ups!=1 || g.downs!=1 || g.packets>packets+1 || std::strcmp(probe.text(),s.text)) {
            std::fprintf(stderr,"%s: %s, releases %u, packets %u to %u\n",s.name,probe.text(),g.ups,packets,g.packets);
            REQUIRE(false);
        }
        REQUIRE(!probe.contains() && !probe.result().go && logged.find("ended early")!=std::string::npos);
        physicalLeft=physicalRight=false;nexus.IsGameplay=true;nexus.IsMoving=false;
        std::memset(mumble+1108+48,0,4);
    }
    {   // Frames without a new game tick.
        auto g=fresh();start(g);
        for(int i=0;i<30;++i)g.post(false);
        REQUIRE(g.ups==1 && !g.pressed);
        g.until([](Game&){return !probe.busy();},"A frozen game kept the test",200);
        REQUIRE(!std::strcmp(probe.text(),"Guild Wars 2 stopped responding."));
        // No present at all. The headset thread releases the button.
        g=fresh();start(g);
        probe.watch(g.now+300);g.pump();REQUIRE(g.pressed);
        probe.watch(g.now+401);g.pump();REQUIRE(!g.pressed && g.ups==1);
        g.until([](Game&){return !probe.busy();},"A silent game kept the test",200);
        REQUIRE(g.ups==1);
    }
    {   // The player's own press arrives first. Release, then his press.
        auto g=fresh();start(g);
        REQUIRE(PostMessageW(w,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(51,63)));
        focus=w;physicalRight=true;
        MSG m{};std::vector<UINT> order;
        for(int n=0;n<20 && PeekMessageW(&m,w,0,0,PM_REMOVE);++n)
            if(m.message==WM_LBUTTONUP || m.message==WM_RBUTTONDOWN)order.push_back(m.message);
        REQUIRE(order.size()==2 && order[0]==WM_LBUTTONUP && order[1]==WM_RBUTTONDOWN);
        physicalRight=false;manualUntil=turnUntil=0;grip.clear(w);
        g.until([](Game&){return !probe.busy();},"The test never ended",200);
        REQUIRE(!g.ups && probe.ups==1); // the loop above already took it
    }
    {   // No hooks, no run. An unusable moment is refused before any press.
        auto g=fresh();probe.close(&g.api);REQUIRE(hooks.empty());
        hooksFail=true;probe.arm();g.post();focus=other;
        g.until([](Game&){return !probe.busy();},"A run without safety hooks",500);
        REQUIRE(!g.downs && !g.packets && !std::strcmp(probe.text(),"The safety hooks are not available."));
        hooksFail=false;
        g=fresh();g.blocked="The world map is open.";probe.arm();g.post();focus=other;
        g.until([](Game&){return !probe.busy();},"A run over the map",500);
        REQUIRE(!g.downs && !probe.contains());
        g=fresh();probe.arm();
        for(int i=0;i<7600;++i)g.post();
        REQUIRE(!g.downs && !probe.busy()); // two minutes in front of the game
        // The probe is refused while the shared hooks are missing.
        g=fresh();probe.arm();focus=other;target=nullptr;
        stepProbe(&g.api,w,true,false);REQUIRE(probe.busy());
        probe.cancel();stepProbe(&g.api,w,true,false);REQUIRE(!probe.busy());
    }
    {   // Unload in the middle of the drag.
        auto g=fresh();start(g);
        probe.close(&g.api);g.pump();
        REQUIRE(probe.ups==1 && !probe.busy() && !probe.contains() && hooks.empty());
        MSG m{w,WM_INPUT,RIM_INPUT,LPARAM(0x47560001)};
        DispatchMessageW(&m); // an unread tag is an unknown handle to Windows
    }
    REQUIRE(!inputs); // SendInput was never called, in any case above

    {   // The line about a stay in the background.
        vr::FocusWatch watch;vr::FocusReport report;
        char line[200]{};uint64_t now=5000;unsigned shown=10;
        const vr::Foreground front{true,true,false},away{true,false,false},icon{true,false,true};
        for(int i=0;i<10;++i,now+=20)REQUIRE(!report.step(watch.step(true,front,now),now,shown,line,sizeof line));
        for(int i=0;i<100;++i,now+=20)REQUIRE(!report.step(watch.step(true,i==50?icon:away,now),now,++shown,line,sizeof line));
        REQUIRE(report.step(watch.step(true,front,now),now,shown,line,sizeof line));
        REQUIRE(std::string(line)=="Focus returned after 2.0 s. Game frames 101, longest pause 0.0 s, new scenes 99, minimized yes.");
        REQUIRE(!report.step(watch.step(true,front,now+=20),now,shown,line,sizeof line));
        // The game did not present once. The headset thread kept the time.
        for(int i=0;i<200;++i,now+=20)watch.step(true,away,now);
        REQUIRE(report.step(watch.step(true,front,now),now,shown,line,sizeof line));
        REQUIRE(std::string(line)=="Focus returned after 4.0 s. Game frames 1, longest pause 4.0 s, new scenes 0, minimized no.");
        REQUIRE(vr::mouseRegistration(line,sizeof line));
    }
    enableFor(nullptr);
    if(messages){UnhookWindowsHookEx(messages);messages=nullptr;}
    DestroyWindow(w);
    std::puts("PASS: one contained background drag on request, one release for every stop, and no input to anyone else.");
    return 0;
}
