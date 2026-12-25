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
    HWND stone{};
    struct Kept{Id id{};HWND window{};bool maximized{};} kept[maxPanes]{}; // restored for us, and large before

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
                const RECT r=bounds(w);
                if(r.right-r.left>1 && r.bottom-r.top>1 && f.real.popupCount<maxPopups)f.real.popups[f.real.popupCount++]=r;
            }
            return TRUE;
        },reinterpret_cast<LPARAM>(&find));
        hub.real.store(real);
    }
    static void click(bool own=true) noexcept {
        INPUT in[2]{};
        in[0].type=in[1].type=INPUT_MOUSE;
        in[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;in[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
        in[0].mi.dwExtraInfo=in[1].mi.dwExtraInfo=own?ownInput:0;
        SendInput(2,in,sizeof(INPUT));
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
        if(under) {
            click();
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
        if(!wait(200,[&] {p=spot();return belongs(WindowFromPoint(p),r);}))return Refusal::Covered;
        SetCursorPos(p.x,p.y);
        publish();
        set(Mode::Using,r.id);
        click();
        return Refusal::None;
    }
    void use(const Request& r) noexcept {
        const bool before=user.window!=nullptr;
        const auto why=enter(r);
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
        bool large=false;
        for(auto& k:kept)if(k.id==r.id) {large=k.maximized;k={};}
        if(!alive(r) || IsIconic(r.window) || root(GetForegroundWindow())==root(r.window))return;
        WINDOWPLACEMENT p{sizeof p};
        if(large && GetWindowPlacement(r.window,&p)) {
            p.flags|=WPF_RESTORETOMAXIMIZED|WPF_ASYNCWINDOWPLACEMENT;p.showCmd=SW_SHOWMINNOACTIVE;
            SetWindowPlacement(r.window,&p);
        } else ShowWindowAsync(r.window,SW_SHOWMINNOACTIVE);
    }

    void home() noexcept {
        const HWND game=hub.game;
        if(!game || !IsWindow(game)) {leave();answer(Request::Kind::Home,0,Refusal::Gone);return;}
        const bool used=user.window!=nullptr;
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
            InputThread::settle();
            if(GetAsyncKeyState(VK_MENU)&0x8000) {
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
        for(int i=0;i<2 && !stop && !there();++i)bring(game,[](HWND w,const Request&) {return w==hub.game;},user);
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
        // It comes back in its smaller size, because only a window in front
        // may be shown at full size. When it goes, it is told what it was.
        WINDOWPLACEMENT was{sizeof was};
        if(GetWindowPlacement(w,&was) && (was.flags&WPF_RESTORETOMAXIMIZED))
            for(auto& k:kept)if(!k.id || k.id==r.id) {k={r.id,w,true};break;}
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
            if(hub.homeAsked.exchange(false))home();         // never waits for a slow program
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
        hub.homeAsked=false;                                 // not one from the last session
        deskThread=id.load();
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // the same pixels as the mouse hook
        set(Mode::Off,0);
        while(!stop) {
            Request r;
            if(hub.homeAsked.exchange(false))home();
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
