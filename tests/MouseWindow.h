#pragma once
// Exercise the shipping window hook through a hidden, non-activating
// window. Neither the real foreground window nor the mouse is touched.
#include <windows.h>
#include "../src/host/Abi.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
static HWND focus{};
static bool hide{},physicalRight{},physicalLeft{},shiftDown{},ctrlDown{};
static unsigned inputs{};
static LPARAM extra{};
static HWND fakeFocus(){return focus;}
static POINT cursorPos{320,270};
static unsigned passedThrough{};
static BOOL WINAPI mockPosition(int,int) {++passedThrough;return FALSE;}
static BOOL fakeInfo(PCURSORINFO c){c->flags=hide?0:CURSOR_SHOWING;c->ptScreenPos=cursorPos;return TRUE;}
static SHORT fakeKey(int k){
    return ((k==VK_RBUTTON && physicalRight) || (k==VK_LBUTTON && physicalLeft) ||
            (k==VK_SHIFT && shiftDown) || (k==VK_CONTROL && ctrlDown))?SHORT(-32768):SHORT(0);
}
static UINT WINAPI mockRead(HRAWINPUT,UINT,LPVOID,PUINT,UINT) {return sizeof(RAWINPUT);}
static int fakeMetric(int){return 0;}
static HWND noCapture(){return nullptr;}
static LPARAM fakeExtra(){return extra;}
static ULONG_PTR tag{};
static UINT sink(UINT n,INPUT* m,int bytes){
    if(n!=1 || bytes!=sizeof(INPUT) || m->type!=INPUT_MOUSE || m->mi.dwFlags!=MOUSEEVENTF_MOVE) std::abort();
    if(m->mi.dx || m->mi.dy) std::abort();
    ++inputs;tag=m->mi.dwExtraInfo;return 1;
}
#define GetForegroundWindow fakeFocus
#define GetCursorInfo fakeInfo
#define GetAsyncKeyState fakeKey
#define GetKeyState fakeKey
#define GetSystemMetrics fakeMetric
#define GetCapture noCapture
#define GetMessageExtraInfo fakeExtra
#define SendInput sink
#include "DragAxis.h"
#undef SendInput
#undef GetMessageExtraInfo
#undef GetCapture
#undef GetSystemMetrics
#undef GetKeyState
#undef GetAsyncKeyState
#undef GetCursorInfo
#undef GetForegroundWindow

// Windows sends the loss of the focus straight to the window procedure. It
// never enters the queue, so a message hook cannot see it. This procedure
// passes it on as the add-on's window callback does.
inline WNDPROC plainProcedure{};
inline LRESULT CALLBACK gameProcedure(HWND w,UINT code,WPARAM a,LPARAM b){
    vr::axis::windowMessage(w,code);
    return CallWindowProcW(plainProcedure,w,code,a,b);
}
inline void likeTheGame(HWND w){
    plainProcedure=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(w,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&gameProcedure)));
    if(!plainProcedure)std::abort();
}
static void check(bool ok,int line){
    if(!ok){std::fprintf(stderr,"Mouse queue check failed at line %d, error %lu\n",line,GetLastError());std::exit(1);}
}
#define REQUIRE(x) check(bool(x),__LINE__)
