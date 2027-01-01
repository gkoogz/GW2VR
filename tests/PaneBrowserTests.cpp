// No keyboard, mouse, desktop capture or visible windows. Exercise the actual
// region transfer and the asynchronous message contract on an owned HWND.
#include "panes/BrowserCover.h"
#include <cstdio>
#include <stdexcept>

namespace {
using vr::pane::BrowserCover;
void check(bool ok,const char* reason) {if(!ok)throw std::runtime_error(reason);}
BrowserCover cover;
LRESULT CALLBACK procedure(HWND w,UINT m,WPARAM a,LPARAM b) {
    if(cover.message(w,m))return 0;
    return DefWindowProcW(w,m,a,b);
}
void pump(HWND w) {
    MSG msg{};
    for(int n=0;PeekMessageW(&msg,w,0,0,PM_REMOVE);++n) {
        check(n<100,"message loop");
        DispatchMessageW(&msg);
    }
}
void active(HWND w,bool on) {
    cover.update(w,on,GetTickCount64());
    pump(w);
}
void normal(HWND w) {
    RECT box{};
    check(GetWindowRgnBox(w,&box)==ERROR,"expected default shape");
}
void keeps(HWND w) {
    RECT frame{},r{};
    check(GetWindowRect(w,&frame)!=0,"frame");
    static unsigned index{};
    ++index;
    if(GetWindowRgnBox(w,&r)!=COMPLEXREGION) {
        std::printf("Expected complex region at step %u\n",index);
        throw std::runtime_error("ordinary occluder");
    }
    OffsetRect(&frame,-frame.left,-frame.top);
    HRGN region=CreateRectRgn(0,0,0,0),missing=CreateRectRgnIndirect(&frame);
    check(GetWindowRgn(w,region)==COMPLEXREGION,"shape");
    check(CombineRgn(missing,missing,region,RGN_DIFF)==NULLREGION,"clipping");
    check(PtInRegion(region,0,0)&&PtInRegion(region,frame.right-1,frame.bottom-1),"corner");
    DeleteObject(region);DeleteObject(missing);
}
void run() {
    WNDCLASSW c{};
    c.lpfnWndProc=procedure;c.hInstance=GetModuleHandleW(nullptr);
    c.lpszClassName=L"GW2VR browser visibility offline test";
    check(RegisterClassW(&c)!=0,"register");
    const auto make=[&] {
        HWND w=CreateWindowExW(WS_EX_NOACTIVATE,c.lpszClassName,L"",WS_POPUP,
            11,17,320,188,nullptr,nullptr,c.hInstance,nullptr);
        check(w!=nullptr,"create");
        return w;
    };
    cover.start();
    const HWND first=make(),second=make();
    RECT before{},client{},after{},clientAfter{};
    GetWindowRect(first,&before);GetClientRect(first,&client);
    const auto style=GetWindowLongPtrW(first,GWL_STYLE),ext=GetWindowLongPtrW(first,GWL_EXSTYLE);
    normal(first);
    active(first,true);keeps(first);normal(second);
    check(cover.status()==BrowserCover::Status::Applied,"active status");
    for(int t=0;t<100;++t)active(first,true);
    check(GetWindowRect(first,&after) && EqualRect(&before,&after),"moved");
    check(GetClientRect(first,&clientAfter) && EqualRect(&client,&clientAfter),"client");
    check(style==GetWindowLongPtrW(first,GWL_STYLE) && ext==GetWindowLongPtrW(first,GWL_EXSTYLE),"style");
    check(!IsWindowVisible(first) && !GetFocus(),"focus");
    active(first,false);normal(first);
    cover.update(first,true,GetTickCount64());
    cover.update(first,false,GetTickCount64()); // unpinned before the message ran
    pump(first);normal(first);
    cover.update(first,true,GetTickCount64()-2000);
    pump(first);normal(first);
    active(first,true);keeps(first);
    check(SetWindowPos(first,nullptr,11,17,512,230,SWP_NOZORDER|SWP_NOACTIVATE)!=FALSE,"resize");
    normal(first);active(first,true);keeps(first);
    active(second,true);pump(first);normal(first);active(second,true);keeps(second);
    active(second,false);normal(second);

    check(SetWindowRgn(first,CreateRectRgn(1,1,15,15),FALSE)!=0,"other");
    active(first,true);
    check(cover.status()==BrowserCover::Status::Refused,"refused status");
    active(first,false);
    check(cover.status()==BrowserCover::Status::Idle,"released status");
    RECT box{};
    check(GetWindowRgnBox(first,&box)==SIMPLEREGION && box.right==15,"previous simple shape");
    check(SetWindowRgn(first,nullptr,FALSE)!=0,"clear");
    active(first,true);keeps(first);
    check(SetWindowRgn(first,CreateRoundRectRgn(0,0,50,40,12,12),FALSE)!=0,"replacement");
    active(first,false);
    check(GetWindowRgnBox(first,&box)==COMPLEXREGION && box.right<=50,"subsequent complex shape");
    active(first,true);active(first,false);
    check(GetWindowRgnBox(first,&box)==COMPLEXREGION && box.right<=50,"previous complex shape");

    active(second,true);keeps(second);
    cover.stop();normal(second);
    cover.start();
    cover.update(second,true,GetTickCount64());
    cover.stop();pump(second);normal(second);
    cover.start();
    active(second,true);DestroyWindow(second);
    check(SetWindowRgn(first,nullptr,FALSE)!=0,"clear");
    for(int t=0;t<100;++t) {
        active(first,true);keeps(first);
        active(first,false);normal(first);
    }
    cover.stop();
    DestroyWindow(first);
    UnregisterClassW(c.lpszClassName,c.hInstance);
}
}
int main() try {
    run();std::puts("PASS browser cover: no clipping, size, style or focus change. Ownership, expiry, restore and resize passed.");
    return 0;
} catch(const std::exception& e) {
    std::printf("FAIL browser cover: %s\n",e.what());return 1;
}
