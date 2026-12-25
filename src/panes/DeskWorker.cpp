#include "DeskWorker.h"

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
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) {}
        hub.lease.desk=GetTickCount64();
    }
    template<class Done> bool wait(DWORD ms,Done done) noexcept {
        for(const auto end=GetTickCount64()+ms;!done();) {
            if(stop || GetTickCount64()>=end)return false;
            rest(10);
        }
        return true;
    }
    void home() noexcept {
        const HWND game=hub.game;
        if(!game || !IsWindow(game)) {answer(Request::Kind::Home,0,Refusal::Gone);return;}
        if(IsIconic(game)) {
            ShowWindowAsync(game,SW_RESTORE);
            wait(1000,[&] {return !IsIconic(game);});
        }
        const auto there=[&] {return GetForegroundWindow()==game;};
        for(int i=0;i<3 && !stop && !there();++i) {
            SetForegroundWindow(game);
            wait(100,there);
        }
        answer(Request::Kind::Home,0,there()?Refusal::None:higher(GetForegroundWindow())?Refusal::ElevatedFront:Refusal::KeptFocus);
    }
    Refusal restore(const Request& r) noexcept {
        const HWND w=r.window;
        const auto same=[&] {                                // a handle can be given to a new window
            DWORD pid{};
            return IsWindow(w) && GetWindowThreadProcessId(w,&pid)==r.tid && pid==r.pid;
        };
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
        case Request::Kind::Use:answer(r.kind,r.id,Refusal::NoInput);break; // milestone 2
        default:break;
        }
    }
    void run() noexcept override {
        hub.homeAsked=false;                                 // not one from the last session
        deskThread=id.load();
        while(!stop) {
            Request r;
            if(hub.homeAsked.exchange(false))home();
            else if(hub.wishes.pop(r))serve(r);
            else rest(50);
        }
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
