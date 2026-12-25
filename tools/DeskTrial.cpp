#include "panes/DeskWorker.h"
#include "Settings.h"
#include <tlhelp32.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <thread>

// Tries the keyboard hook, Ctrl+Alt+W and the way back for real, with a small
// window in the place of the game. Started by hand. It takes Alt+Tab while
// its window is in front, and says what happened without naming any key.
//
//   DeskTrial              90 s to try Alt+Tab, Ctrl+Alt+W and minimizing
//   DeskTrial raw          the same, but this program reads the keyboard as
//                          raw input after 10 s, as the game may do
//   DeskTrial freeze       stops the hook's thread for 10 s and measures how
//                          long Windows makes every key wait
using namespace vr;
using namespace vr::pane;
namespace {
std::atomic<bool> done{};
LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b) {
    if(withhold(w,m,a,b))return 0;
    if(m==WM_DESTROY) {PostQuitMessage(0);return 0;}
    return DefWindowProcW(w,m,a,b);
}
const char* name(AltTab s) {
    switch(s) {
    case AltTab::Off:return "off";
    case AltTab::Waiting:return "the hook waits for a first key";
    case AltTab::Ready:return "ready";
    case AltTab::GameReads:return "this program reads the keyboard, so there is no hook";
    default:return "Windows refuses";
    }
}
const char* name(Refusal r) {
    switch(r) {
    case Refusal::None:return "worked";
    case Refusal::KeptFocus:return "Windows kept the focus";
    case Refusal::ElevatedFront:return "an administrator window is in front";
    case Refusal::Gone:return "the window is gone";
    default:return "failed";
    }
}
// In the place of the headset.
void headset() {
    auto last=AltTab::Off;
    bool key=false;
    while(!done) {
        const auto now=GetTickCount64();
        hub.lease.headset=hub.lease.game=now;
        Event e;
        while(hub.desk.events.pop(e)) switch(e.kind) {
        case Event::Kind::Open:hub.panel=true;std::puts("  panel: open");break;
        case Event::Kind::Step:std::printf("  panel: step %d\n",e.amount);break;
        case Event::Kind::Choose:hub.panel=false;std::puts("  panel: chosen");break;
        case Event::Kind::Tap:hub.panel=false;std::puts("  panel: tap");break;
        case Event::Kind::Close:hub.panel=false;std::puts("  panel: closed");break;
        default:break;
        }
        Answer a;
        while(hub.answers.pop(a))std::printf("  way back: %s\n",name(a.why));
        if(InputThread::altTab()!=last)std::printf("Alt+Tab: %s\n",name(last=InputThread::altTab()));
        if(hub.homeKey!=key)std::printf("Ctrl+Alt+W: %s\n",(key=hub.homeKey)?"registered":"not registered");
        Sleep(10);
    }
}
// Every thread of this program except the calling one.
void suspend(bool stop) {
    const HANDLE all=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    THREADENTRY32 t{sizeof t};
    for(BOOL ok=Thread32First(all,&t);ok;ok=Thread32Next(all,&t)) {
        if(t.th32OwnerProcessID!=GetCurrentProcessId() || t.th32ThreadID==GetCurrentThreadId())continue;
        if(const HANDLE h=OpenThread(THREAD_SUSPEND_RESUME,FALSE,t.th32ThreadID)) {
            if(stop)SuspendThread(h);else ResumeThread(h);
            CloseHandle(h);
        }
    }
    CloseHandle(all);
}
// Key 0xE8 has no meaning anywhere.
double press(bool up) {
    INPUT in{INPUT_KEYBOARD};
    in.ki.wVk=0xe8;in.ki.dwFlags=up?KEYEVENTF_KEYUP:0;in.ki.dwExtraInfo=ownInput;
    LARGE_INTEGER a,b,f;
    QueryPerformanceCounter(&a);
    SendInput(1,&in,sizeof in);
    QueryPerformanceCounter(&b);QueryPerformanceFrequency(&f);
    return 1000.*double(b.QuadPart-a.QuadPart)/double(f.QuadPart);
}
void freeze() {
    // No output in between: a stopped thread may hold its lock.
    static double took[400];
    int count=0;
    suspend(true);
    for(const auto end=GetTickCount64()+10000;GetTickCount64()<end && count<400;++count) {took[count]=press(count&1);Sleep(25);}
    suspend(false);
    if(count&1)press(true);
    double sum=0,most=0;
    int slow=0;
    for(int i=0;i<count;++i) {sum+=took[i];most=std::max(most,took[i]);slow+=took[i]>20;}
    std::printf("Frozen for 10 s: %d key events, %d of them waited, the longest %.0f ms, together %.0f ms. The last one took %.1f ms.\n",
                count,slow,most,sum,count?took[count-1]:0.);
}
} // namespace

int main(int argc,char** argv) {
    if(FindWindowW(L"ArenaNet_Gr_Window_Class",nullptr)) {std::puts("Close Guild Wars 2 first.");return 1;}
    const bool raw=argc>1 && !std::strcmp(argv[1],"raw"),frozen=argc>1 && !std::strcmp(argv[1],"freeze");
    WNDCLASSW c{};
    c.lpfnWndProc=proc;c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"GW2VRDeskTrial";
    c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    RegisterClassW(&c);
    const HWND window=CreateWindowExW(0,c.lpszClassName,L"GW2VR DeskTrial: stands for the game",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
                                      200,200,700,400,nullptr,nullptr,c.hInstance,nullptr);
    if(!window)return 1;
    SetForegroundWindow(window);
    hub.game=window;
    hub.homeChord=0x11u|uint32_t(KeyChord::ctrl|KeyChord::alt)<<16;
    hub.enabled=hub.altTab=hub.awake=true;
    std::thread view(headset);
    InputThread input;
    DeskWorker desk;
    if(!input.start() || !desk.start(input))std::puts("A thread did not start.");
    if(!frozen)std::puts("With the window in front: Alt+Tab, held or tapped, arrows, Enter, Esc. No Windows switcher may appear.\n"
                         "Then click another program, or minimize the window: Ctrl+Alt+W has to bring it back. Ctrl+Alt+Tab stays Windows' own.");
    const auto start=GetTickCount64();
    bool registered=false,tried=false;
    for(bool run=true;run && GetTickCount64()-start<(frozen?14000u:90000u);) {
        MsgWaitForMultipleObjectsEx(0,nullptr,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        for(MSG m;PeekMessageW(&m,nullptr,0,0,PM_REMOVE);) {
            if(m.message==WM_QUIT) {run=false;break;}
            TranslateMessage(&m);DispatchMessageW(&m);
        }
        if(raw && !registered && GetTickCount64()-start>10000) {
            RAWINPUTDEVICE d{1,6,0,window};
            registered=true;
            std::printf("Raw keyboard registered: %d\n",RegisterRawInputDevices(&d,1,sizeof d));
        }
        if(frozen && !tried && GetTickCount64()-start>1000) {tried=true;press(false);press(true);freeze();}
    }
    input.stop();
    desk.stop();
    done=true;
    view.join();
    std::printf("Longest hook call %u us.\n",hub.longestHookUs.load());
    return 0;
}
