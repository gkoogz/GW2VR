#include "DeskWorker.h"
#include <dwmapi.h>

// Package C.
namespace vr::pane {
namespace {
// How far a program may go: 0x2000 ordinary, 0x3000 administrator. 0: not told.
DWORD rights(HANDLE process) noexcept {
    HANDLE token{};
    if(!OpenProcessToken(process,TOKEN_QUERY,&token))return 0;
    alignas(TOKEN_MANDATORY_LABEL) BYTE raw[sizeof(TOKEN_MANDATORY_LABEL)+SECURITY_MAX_SID_SIZE];
    DWORD size{},level{};
    if(GetTokenInformation(token,TokenIntegrityLevel,raw,sizeof raw,&size)) {
        const PSID sid=reinterpret_cast<TOKEN_MANDATORY_LABEL*>(raw)->Label.Sid;
        if(const auto count=*GetSidSubAuthorityCount(sid))level=*GetSidSubAuthority(sid,count-1u);
    }
    CloseHandle(token);
    return level;
}
bool higher(HWND window) noexcept {                          // windows of such a program do not listen to us
    DWORD pid{};
    if(!window || !GetWindowThreadProcessId(window,&pid) || !pid)return false;
    const HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process)return GetLastError()==ERROR_ACCESS_DENIED;
    const DWORD level=rights(process);
    CloseHandle(process);
    return !level || level>rights(GetCurrentProcess());
}
bool topmost(HWND window) noexcept {return (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0;}

struct Desk final:Loop{
    void answer(Request::Kind kind,Id id,Refusal why) noexcept {hub.answers.push({kind,id,why});}
    // At most 20 ms, and nobody takes this thread for dead meanwhile.
    void rest(DWORD ms) noexcept {
        hub.lease.desk=GetTickCount64();
        MsgWaitForMultipleObjectsEx(0,nullptr,ms,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        MSG m;
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE))DispatchMessageW(&m); // the stone below is a window
        hub.lease.desk=GetTickCount64();
    }
    template<class Done> bool wait(DWORD ms,Done done) noexcept {
        for(const auto end=GetTickCount64()+ms;!done();) {
            if(stop || GetTickCount64()>=end)return false;
            rest(10);
        }
        return true;
    }
    // ---- the window in use
    Request user{};                                          // its window, while mode is not Off
    Focus focus{};
    uint64_t strange{};                                      // since when something else is in front
    HWND stone{},raised{};
    void lower() noexcept {
        if(const HWND w=std::exchange(raised,nullptr);w && IsWindow(w))
            SetWindowPos(w,HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS);
    }

    void set(Mode mode,Id id,Refusal why=Refusal::None) noexcept {
        if(mode==Mode::Using) {
            LARGE_INTEGER t,f;
            QueryPerformanceCounter(&t);QueryPerformanceFrequency(&f);
            focus.entered=int64_t(double(t.QuadPart)*1e7/double(f.QuadPart));
        }
        focus.mode=mode;focus.user=id;focus.why=why;++focus.serial;
        focus.since=GetTickCount64();
        hub.focus.store(focus);
    }
    void leave() noexcept {                                  // the focus stays where it is
        InputThread::disarm();
        lower();
        if(focus.mode!=Mode::Off)set(Mode::Off,0);
        user={};strange=0;
    }
    static HWND root(HWND w) noexcept {return w?GetAncestor(w,GA_ROOTOWNER):nullptr;}
    static bool alive(const Request& r) noexcept {           // a handle can be given to a new window
        DWORD pid{};
        return IsWindow(r.window) && GetWindowThreadProcessId(r.window,&pid)==r.tid && pid==r.pid;
    }
    static bool belongs(HWND w,const Request& r) noexcept {  // the window itself, its dialogs and its menus
        if(!w)return false;
        if(root(w)==root(r.window))return true;
        DWORD pid{};
        GetWindowThreadProcessId(w,&pid);
        return pid && pid==r.pid;
    }
    static RECT bounds(HWND w) noexcept {
        RECT r{};
        if(FAILED(DwmGetWindowAttribute(w,DWMWA_EXTENDED_FRAME_BOUNDS,&r,sizeof r)))GetWindowRect(w,&r);
        return r;
    }
    void publish() noexcept {
        Real real;
        real.id=user.id;real.time=GetTickCount64();real.front=true;
        real.bounds=bounds(user.window);
        struct Find{const Request& user;Real& real;} find{user,real};
        EnumWindows([](HWND w,LPARAM l) -> BOOL {
            auto& f=*reinterpret_cast<Find*>(l);
            if(w==f.user.window)return FALSE;                // everything above it has been seen
            DWORD cloaked=0;
            if(IsWindowVisible(w) && belongs(w,f.user) &&
               !(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof cloaked)) && cloaked)) {
                // Its menus and dialogs, but not a second main window of the
                // same program, and nothing that only casts a shadow.
                const auto style=GetWindowLongPtrW(w,GWL_STYLE),ex=GetWindowLongPtrW(w,GWL_EXSTYLE);
                const RECT r=bounds(w);
                if((root(w)==root(f.user.window) || (style&WS_CAPTION)!=WS_CAPTION) && !(ex&WS_EX_TRANSPARENT) &&
                   r.right-r.left>=32 && r.bottom-r.top>=16 && f.real.popupCount<maxPopups) {
                    auto& menu=f.real.menus[f.real.popupCount];
                    menu.id=menuIds|(uint32_t(reinterpret_cast<uintptr_t>(w))&0x3fffffffu);menu.window=w;
                    menu.tid=GetWindowThreadProcessId(w,&menu.pid);
                    f.real.popups[f.real.popupCount++]=r;
                }
            }
            return TRUE;
        },reinterpret_cast<LPARAM>(&find));
        std::reverse(real.popups,real.popups+real.popupCount);
        std::reverse(real.menus,real.menus+real.popupCount);
        hub.real.store(real);
    }
    // Windows lets the program in front choose the next one. A window of ours
    // that was clicked makes us that program. It is 8 pixels wide, nearly
    // clear, and there for a few milliseconds. The click also closes an open
    // menu of the other program.
    bool step() noexcept {
        static constexpr wchar_t name[]=L"GW2VR step";
        HMODULE module{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&topmost),&module);
        if(!stone) {
            WNDCLASSW c{};
            c.lpfnWndProc=DefWindowProcW;c.hInstance=module;c.lpszClassName=name;
            RegisterClassW(&c);
            stone=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_LAYERED,name,L"",WS_POPUP,0,0,8,8,nullptr,nullptr,module,nullptr);
            if(!stone)return false;
            SetLayeredWindowAttributes(stone,0,1,LWA_ALPHA);
        }
        POINT p{};
        if(!GetCursorPos(&p))return false;
        SetWindowPos(stone,HWND_TOPMOST,p.x-4,p.y-4,8,8,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        const bool under=wait(60,[&] {return WindowFromPoint(p)==stone;});
        if(under && delivery::pair(SendInput)) {
            wait(100,[&] {return GetForegroundWindow()==stone;});
        }
        return GetForegroundWindow()==stone;
    }
    void unstep() noexcept {if(stone)ShowWindow(stone,SW_HIDE);}
    bool bring(HWND w,bool (*there)(HWND,const Request&),const Request& r) noexcept {
        const auto done=[&] {return there(GetForegroundWindow(),r);};
        SetForegroundWindow(w);
        bool ok=wait(60,done);
        for(int i=0;i<2 && !ok && !stop;++i) {
            if(step())SetForegroundWindow(w);
            ok=wait(150,done);
        }
        unstep();
        return ok;
    }
    Refusal enter(const Request& r) noexcept {
        if(!alive(r))return Refusal::Gone;
        if(!hub.input || GetSystemMetrics(SM_SWAPBUTTON))return Refusal::NoInput;
        if(higher(r.window))return Refusal::Elevated;
        if(IsHungAppWindow(r.window))return Refusal::Hung;
        if(IsIconic(r.window))if(const auto why=restore(r);why!=Refusal::None)return why;
        if(raised!=r.window)lower();
        user=r;strange=0;
        set(Mode::Entering,r.id);
        if(!InputThread::arm())return Refusal::NoInput;
        InputThread::settle();
        HWND target=GetLastActivePopup(r.window);            // an open dialog
        if(!target || !IsWindowVisible(target))target=r.window;
        if(!bring(target,belongs,r))return Refusal::Failed;
        const auto spot=[&] {
            const RECT b=bounds(r.window);
            return POINT{b.left+LONG(std::clamp(r.u,0.f,.9999f)*float(b.right-b.left)),b.top+LONG(std::clamp(r.v,0.f,.9999f)*float(b.bottom-b.top))};
        };
        if(!MonitorFromPoint(spot(),MONITOR_DEFAULTTONULL)) {
            // The clicked place hangs over the edge of the desktop.
            MONITORINFO m{sizeof m};
            RECT w{};
            if(GetMonitorInfoW(MonitorFromWindow(r.window,MONITOR_DEFAULTTONEAREST),&m) && GetWindowRect(r.window,&w)) {
                const POINT p=spot();
                const LONG x=p.x<m.rcWork.left?m.rcWork.left+8-p.x:p.x>=m.rcWork.right?m.rcWork.right-8-p.x:0,
                           y=p.y<m.rcWork.top?m.rcWork.top+8-p.y:p.y>=m.rcWork.bottom?m.rcWork.bottom-8-p.y:0;
                SetWindowPos(r.window,nullptr,w.left+x,w.top+y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS);
                wait(300,[&] {return MonitorFromPoint(spot(),MONITOR_DEFAULTTONULL)!=nullptr;});
            }
        }
        // Never click on a place that was not checked a moment ago.
        POINT p{};
        const auto free=[&] {p=spot();return belongs(WindowFromPoint(p),r);};
        if(!wait(120,free)) {
            // Something that is always on top lies there. For the time of
            // the use this window is on top of it.
            if(topmost(r.window))return Refusal::Covered;
            raised=r.window;
            SetWindowPos(raised,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS);
            if(!wait(300,free))return Refusal::Covered;
        }
        publish();
        // Focus acquisition and publishing can span a window move. Only
        // deliver to the verified pixel of the same live app, never to the
        // previous cursor position or whatever replaced the destination.
        if(stop || !hub.enabled || !hub.awake || !hub.input)return Refusal::NoInput;
        if(!alive(r))return Refusal::Gone;
        if(!belongs(GetForegroundWindow(),r) || !free())return Refusal::Covered;
        const auto move=[](POINT to,POINT& at) noexcept {
            return SetCursorPos(to.x,to.y) && GetCursorPos(&at);
        };
        const auto valid=[&](POINT at) noexcept {
            const auto check=spot();
            return !stop && hub.enabled && hub.awake && hub.input && alive(r) &&
                   check.x==at.x && check.y==at.y && belongs(GetForegroundWindow(),r) &&
                   belongs(WindowFromPoint(at),r);
        };
        const auto result=delivery::click(p,move,valid,SendInput);
        if(result==Refusal::None)set(Mode::Using,r.id);
        return result;
    }
    void use(const Request& r) noexcept {
        const bool before=user.window!=nullptr;
        const auto why=enter(r);
        if(why==Refusal::None)++hub.useAccepted;
        else ++hub.useRefused;
        answer(Request::Kind::Use,r.id,why);
        if(why==Refusal::None)return;
        if(GetForegroundWindow()!=hub.game && (before || focus.mode!=Mode::Off))home();
        leave();
    }
    void watch() noexcept {
        const HWND front=GetForegroundWindow();
        if(front==hub.game || !hub.awake || !hub.enabled) {leave();return;}
        if(!alive(user) || IsIconic(user.window) || !IsWindowVisible(user.window)) {home();return;}
        const auto now=GetTickCount64();
        if(belongs(front,user))strange=0;
        else if(!strange)strange=now;
        else if(now-strange>250) {leave();return;}           // another program jumped in. The ordinary notice speaks
        publish();
    }
    // A window that was minimized before goes back to that.
    void forget(const Request& r) noexcept {
        if(user.window && user.id==r.id)home();
        if(!alive(r) || IsIconic(r.window) || root(GetForegroundWindow())==root(r.window))return;
        ShowWindowAsync(r.window,SW_SHOWMINNOACTIVE);
    }

    void home(HomeRequest request={}) noexcept {
        if(!request.current(focus))return;
        const bool clicked=request.cause==HomeCause::Click;
        const HWND game=hub.game;
        if(!game || !IsWindow(game)) {leave();answer(Request::Kind::Home,0,Refusal::Gone);return;}
        const bool used=user.window!=nullptr;
        const auto owned=[&] {
            const auto front=GetForegroundWindow();
            return used && alive(user) && (!front || front==game || belongs(front,user));
        };
        if(clicked && !owned())return;
        // Where the player points now, there his hand goes on in the game.
        float u=.5f,v=.5f;
        if(used) {
            Scene scene;
            Hand hand;
            float range;
            if(hub.scene.load(scene) && hub.desk.hand.load(hand) && scene.sheet.meets(pointerAt(scene,hand),u,v,range)) {
                u=std::clamp(u,.02f,.98f);v=std::clamp(v,.02f,.98f);
            } else u=v=.5f;
            set(Mode::Returning,user.id);
            lower();                                         // before the game comes, or it would end above it
            InputThread::settle();
            if(request.cause==HomeCause::Shortcut && (GetAsyncKeyState(VK_MENU)&0x8000)) {
                // Alt alone would open the menu of that program. This key means nothing.
                INPUT in[2]{};
                for(auto& i:in) {i.type=INPUT_KEYBOARD;i.ki.wVk=0xe8;i.ki.dwExtraInfo=ownInput;}
                in[1].ki.dwFlags=KEYEVENTF_KEYUP;
                SendInput(2,in,sizeof(INPUT));
            }
        }
        if(IsIconic(game)) {
            ShowWindowAsync(game,SW_RESTORE);
            wait(1000,[&] {return !IsIconic(game);});
        }
        const auto there=[&] {return GetForegroundWindow()==game;};
        // A click to return was already consumed on the release. Ask for
        // the real game window once, without a second click or an Alt key.
        // In particular a slow game can take longer than bring()'s 60 ms
        // to acknowledge activation. Do not activate a helper in that gap.
        if(clicked){
            // Restoration can take several frames. Recheck who owns the
            // foreground before a delayed click can change it.
            if(!stop && !there() && owned()){
                const bool accepted=SetForegroundWindow(game)!=FALSE;
                wait(accepted?500:120,there);
            }
            if(there()){
                hub.lastReturn=GetTickCount64();
                ++hub.directReturns;
            } else ++hub.returnFailures;
        } else if(!stop && !there()) {
            bring(game,[](HWND w,const Request&) {return w==hub.game;},user);
        }
        RECT rc{};
        if(used && there() && GetClientRect(game,&rc) && rc.right>0 && rc.bottom>0) {
            POINT p{LONG(u*float(rc.right)),LONG(v*float(rc.bottom))};
            if(ClientToScreen(game,&p))SetCursorPos(p.x,p.y);
        }
        leave();
        answer(Request::Kind::Home,0,there()?Refusal::None:higher(GetForegroundWindow())?Refusal::ElevatedFront:Refusal::KeptFocus);
    }
    Refusal restore(const Request& r) noexcept {
        const HWND w=r.window;
        const auto same=[&] {return alive(r);};
        if(!same())return Refusal::Gone;
        if(!IsIconic(w))return Refusal::None;
        if(IsHungAppWindow(w))return Refusal::Hung;
        // Windows puts a restored window on top, although it does not become
        // the front window. A window that wants to be on top of everything
        // stays so: moving it would take that away from it.
        const auto below=[&] {
            const HWND game=hub.game;
            if(game && IsWindow(game) && !topmost(game) && !topmost(w))
                SetWindowPos(w,game,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_ASYNCWINDOWPOS);
        };
        ShowWindowAsync(w,SW_SHOWNOACTIVATE);
        below();                                             // both wait in the same queue, in this order
        wait(1000,[&] {
            if(auto ask=hub.homeAsked.exchange({}))home(ask);
            return !IsIconic(w) || !IsWindow(w);
        });
        if(!same())return Refusal::Gone;
        if(!IsIconic(w)) {below();return Refusal::None;}
        return higher(w)?Refusal::Elevated:IsHungAppWindow(w)?Refusal::Hung:Refusal::Failed;
    }
    void serve(const Request& r) noexcept {
        switch(r.kind) {
        case Request::Kind::Restore:answer(r.kind,r.id,restore(r));break;
        case Request::Kind::Home:home();break;
        case Request::Kind::Use:use(r);break;
        case Request::Kind::Forget:forget(r);break;
        default:break;
        }
    }
    void run() noexcept override {
        hub.homeAsked.store({});                             // not one from the last session
        deskThread=id.load();
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // the same pixels as the mouse hook
        set(Mode::Off,0);
        while(!stop) {
            Request r;
            if(auto ask=hub.homeAsked.exchange({}))home(ask);
            else if(hub.wishes.pop(r))serve(r);
            else if(user.window) {watch();rest(8);}
            else rest(50);
        }
        leave();
        if(stone)DestroyWindow(stone);
        hub.lease.desk=0;
        DWORD mine=id;
        deskThread.compare_exchange_strong(mine,0);
    }
};
} // namespace

bool DeskWorker::start(InputThread&) noexcept {
    if(runner_.running())return true;
    try {return runner_.start(std::make_shared<Desk>());} catch(...) {return false;}
}
void DeskWorker::stop() noexcept {runner_.stop();}
} // namespace vr::pane
