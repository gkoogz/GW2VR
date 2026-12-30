// Runs the real loader and the real host the way the game would: in a process
// of its own, from a folder that holds the loader under one of its names. No
// Guild Wars 2, no headset, software graphics only.
//
//   StandaloneTests <group> <loader> <shipped loader> <probe host> <other loader> <GW2VR.dll> <GoodRender.dll> [OpenXrFixture.dll]
//
// The program copies itself into a scratch folder and starts that copy with
// "--game <case>". The copy never names d3d11 or dxgi in its import table,
// because the game does not either.
#include "../src/host/SystemD3D.h"
#include "HostProbe.h"
#include <dxgi1_3.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <thread>
#include <vector>
namespace fs=std::filesystem;
using Microsoft::WRL::ComPtr;
#define NEED(x) do { if(!(x)) { std::fprintf(stderr,"FAILED line %d: %s (error %lu)\n",__LINE__,#x,GetLastError()); std::fflush(stdout); std::fflush(stderr); std::_Exit(1); } } while(0)

namespace game {
std::vector<UINT> seen;
LRESULT CALLBACK procedure(HWND w,UINT m,WPARAM a,LPARAM b) {
    if(m>=WM_APP && m<WM_APP+100) { seen.push_back(m); return m==WM_APP+1?0:55; }
    if(m==WM_KEYDOWN || m==WM_KEYUP || m==WM_RBUTTONDOWN || m==WM_RBUTTONUP || m==WM_LBUTTONDOWN || m==WM_LBUTTONUP) { seen.push_back(m); return 0; }
    if(m==WM_CLOSE) return 0;
    return DefWindowProcW(w,m,a,b);
}
size_t count(UINT m) { size_t n=0; for(UINT x:seen) n+=x==m; return n; }
std::wstring fileOf(HMODULE m) { wchar_t p[MAX_PATH]{}; GetModuleFileNameW(m,p,MAX_PATH); return p; }
std::wstring folder() { return fs::path(fileOf(nullptr)).parent_path().wstring(); }
bool isSystem(HMODULE m) { wchar_t p[MAX_PATH]{}; GetSystemDirectoryW(p,MAX_PATH); return _wcsnicmp(fileOf(m).c_str(),p,wcslen(p))==0; }

struct Game {
    HMODULE dxgi{},d3d{};
    ComPtr<IDXGIFactory1> factory;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> swap;
    HWND window{};
    // The order the game uses: DXGI, then the device, then the window's picture.
    void makeDevice() {
        dxgi=LoadLibraryA("dxgi.dll");
        NEED(dxgi);
        const auto create=reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(GetProcAddress(dxgi,"CreateDXGIFactory1"));
        NEED(create && SUCCEEDED(create(IID_PPV_ARGS(factory.ReleaseAndGetAddressOf()))));
        d3d=LoadLibraryA("d3d11.dll");
        NEED(d3d);
        const auto make=reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(d3d,"D3D11CreateDevice"));
        NEED(make && SUCCEEDED(make(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
            device.ReleaseAndGetAddressOf(),nullptr,context.ReleaseAndGetAddressOf())));
    }
    void makeWindow() {
        WNDCLASSW c{};
        c.lpfnWndProc=procedure;
        c.hInstance=GetModuleHandleW(nullptr);
        c.lpszClassName=L"ArenaNet_Dx_Window_Class"; // stays hidden during the test
        RegisterClassW(&c);
        window=CreateWindowExW(0,c.lpszClassName,L"",WS_POPUP,0,0,640,360,nullptr,nullptr,c.hInstance,nullptr);
        NEED(window);
    }
    static DXGI_SWAP_CHAIN_DESC desc(HWND w) {
        DXGI_SWAP_CHAIN_DESC d{};
        d.BufferDesc.Width=640;d.BufferDesc.Height=360;d.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        d.SampleDesc.Count=1;d.BufferCount=1;d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.OutputWindow=w;d.Windowed=TRUE;d.SwapEffect=DXGI_SWAP_EFFECT_SEQUENTIAL; // keeps the picture readable after Present
        return d;
    }
    void makeSwap() {
        swap.Reset();
        context->ClearState();
        context->Flush();
        auto d=desc(window);
        NEED(SUCCEEDED(factory->CreateSwapChain(device.Get(),&d,&swap)));
    }
    void frame() {
        ComPtr<ID3D11Texture2D> back;
        ComPtr<ID3D11RenderTargetView> target,after;
        NEED(SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back))));
        NEED(SUCCEEDED(device->CreateRenderTargetView(back.Get(),nullptr,&target)));
        const float blue[]{0,0,1,1};
        context->ClearRenderTargetView(target.Get(),blue);
        context->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        NEED(SUCCEEDED(swap->Present(0,0)));
        context->OMGetRenderTargets(1,&after,nullptr);
        NEED(after==target); // our drawing gives the game's targets back
        context->OMSetRenderTargets(0,nullptr,nullptr);
    }
    uint32_t pixel(UINT x,UINT y) {
        ComPtr<ID3D11Texture2D> back,copy;
        NEED(SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back))));
        D3D11_TEXTURE2D_DESC d{};
        back->GetDesc(&d);
        d.BindFlags=d.MiscFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        NEED(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&copy)));
        context->CopyResource(copy.Get(),back.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        NEED(SUCCEEDED(context->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)));
        const auto v=*reinterpret_cast<const uint32_t*>(static_cast<const BYTE*>(m.pData)+y*m.RowPitch+x*4);
        context->Unmap(copy.Get(),0);
        return v;
    }
    void frames(int n) { while(n-->0) frame(); }
    void all() { makeWindow(); makeDevice(); makeSwap(); }
    void close() {
        DestroyWindow(window);
        window=nullptr;
        swap.Reset();context.Reset();device.Reset();factory.Reset();
    }
};
HostProbe* probe() {
    const HMODULE core=GetModuleHandleW(L"GW2VR.dll");
    if(!core) return nullptr;
    const auto get=reinterpret_cast<HostProbe*(*)()>(GetProcAddress(core,"Probe"));
    return get?get():nullptr;
}
std::string logText() {
    std::ifstream in(fs::path(folder())/"addons/GW2VR/GW2VR.log",std::ios::binary);
    return {std::istreambuf_iterator<char>(in),{}};
}
bool logSays(const char* text) {
    for(int i=0;i<100;++i) { if(logText().find(text)!=std::string::npos) return true; Sleep(20); }
    std::fprintf(stderr,"The log does not say: %s\n%s\n",text,logText().c_str());
    return false;
}

// Order, drawing, resize, a new swap chain, a new device, messages, the end.
void whole(const char* role) {
    Game g;
    g.makeWindow();
    g.makeDevice();
    NEED(!GetModuleHandleW(L"GW2VR.dll")); // nothing is loaded before the first swap chain
    if(!std::strcmp(role,"dxgi")) {
        NEED(fs::path(fileOf(g.dxgi)).parent_path()==folder());
        NEED(isSystem(g.d3d)); // and the loader brought no d3d11.dll of its own choice
    }
    g.makeSwap();
    auto* p=probe();
    NEED(p && !p->loads); // the add-on waits for the game's first picture
    g.frames(300);
    NEED(p->loads==1 && p->render==300 && p->post==300 && !p->outOfOrder && p->drawing==300);
    NEED(p->thread==GetCurrentThreadId() && p->swap==g.swap.Get());
    const auto colour=[&](UINT x,UINT y){return g.pixel(x,y)&0xffffff;}; // the menu renderer leaves alpha at zero
    NEED(colour(60,45)==0x0000ff && colour(400,300)==0xff0000); // our red window on the game's blue

    // Somebody else's picture, from Windows' own device, is none of our business.
    {
        const HWND other=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        NEED(SUCCEEDED(gw2vr::createSystemDevice(nullptr,D3D_DRIVER_TYPE_WARP,0,nullptr,0,&device,nullptr,&context)));
        ComPtr<IDXGISwapChain> swap;
        auto d=Game::desc(other);
        NEED(SUCCEEDED(g.factory->CreateSwapChain(device.Get(),&d,&swap)));
        for(int i=0;i<10;++i) { NEED(SUCCEEDED(swap->Present(0,0))); g.frame(); }
        NEED(p->render==310 && p->loads==1);
        swap.Reset();
        DestroyWindow(other);
    }
    // A test Present shows nothing, so nothing may be drawn for it.
    g.swap->Present(0,DXGI_PRESENT_TEST);
    NEED(p->render==310);

    for(int i=0;i<20;++i) {
        g.context->ClearState();
        NEED(SUCCEEDED(g.swap->ResizeBuffers(0,640+16*i,360+8*i,DXGI_FORMAT_UNKNOWN,0)));
        g.frame();
    }
    NEED(p->render==330 && p->loads==1 && !p->outOfOrder);

    g.makeSwap();
    g.frames(5);
    NEED(p->render==335 && p->loads==1 && !p->unloads && p->swap==g.swap.Get());

    // Messages. The add-on sees them first, then our shortcuts, then the game.
    seen.clear();
    NEED(SendMessageW(g.window,WM_APP+5,0,0)==55 && count(WM_APP+5)==1);
    NEED(SendMessageW(g.window,probeSwallowed,0,0)==0 && !count(probeSwallowed) && p->swallowed==1);
    const auto before=p->messages;
    NEED(p->sendToGame(g.window,WM_APP+5,0,0)==55 && count(WM_APP+5)==2 && p->messages==before);
    NEED(p->sendToGame(g.window,WM_APP+1,0,0)==1); // delivered, although the game answered 0
    BYTE keys[256]{};
    keys[VK_CONTROL]=keys[VK_MENU]=0x80;
    const LPARAM v=1|(LPARAM(MapVirtualKeyW(LOBYTE(VkKeyScanA('v')),MAPVK_VK_TO_VSC))<<16);
    SendMessageW(g.window,WM_KEYDOWN,'V',v); // without Ctrl and Alt it is the game's
    NEED(!p->shortcutDown && count(WM_KEYDOWN)==1);
    SendMessageW(g.window,WM_KEYUP,'V',v|(3<<30));
    NEED(SetKeyboardState(keys));
    SendMessageW(g.window,WM_KEYDOWN,'V',v);
    SendMessageW(g.window,WM_KEYDOWN,'V',v|(1<<30)); // held down
    NEED(p->shortcutDown==1 && !p->shortcutUp && count(WM_KEYDOWN)==1);
    SendMessageW(g.window,WM_KEYUP,'V',v|(3<<30));
    NEED(p->shortcutUp==1 && count(WM_KEYUP)==1);
    SendMessageW(g.window,WM_KEYDOWN,'V',v);
    SendMessageW(g.window,WM_KILLFOCUS,0,0);
    NEED(p->shortcutDown==2 && p->shortcutUp==2);
    keys[VK_CONTROL]=keys[VK_MENU]=0;
    SetKeyboardState(keys);
    p->escapeOpen=true;
    g.frame();
    SendMessageW(g.window,WM_KEYDOWN,VK_ESCAPE,1);
    SendMessageW(g.window,WM_KEYUP,VK_ESCAPE,1);
    g.frame();
    NEED(!p->escapeOpen && count(WM_KEYDOWN)==1 && count(WM_KEYUP)==1);
    SendMessageW(g.window,WM_KEYDOWN,VK_ESCAPE,1);
    NEED(count(WM_KEYDOWN)==2); // nothing of ours is open, so the game gets it
    SendMessageW(g.window,WM_KEYUP,VK_ESCAPE,1);
    // A press the game got is released at the game, also over our menu, and
    // the mouse capture belongs to the game all the while.
    SetCapture(g.window);
    SendMessageW(g.window,WM_RBUTTONDOWN,0,0);
    p->capture=true;
    g.frames(2);
    SendMessageW(g.window,WM_LBUTTONDOWN,0,0);
    NEED(count(WM_LBUTTONDOWN)==1); // still the game's, a camera drag is running
    SendMessageW(g.window,WM_LBUTTONUP,0,0);
    SendMessageW(g.window,WM_RBUTTONUP,0,0);
    NEED(count(WM_RBUTTONUP)==1 && count(WM_LBUTTONUP)==1 && GetCapture()==g.window);
    ReleaseCapture();
    SendMessageW(g.window,WM_LBUTTONDOWN,0,0);
    NEED(GetCapture()==g.window);
    p->capture=false;
    g.frames(2);
    SendMessageW(g.window,WM_LBUTTONUP,0,0);
    NEED(count(WM_LBUTTONDOWN)==1 && count(WM_LBUTTONUP)==1); // the menu's from press to release
    NEED(!GetCapture());
    // A click that is over before the next frame still reaches the menu.
    p->capture=true;
    g.frames(2);
    const auto clicks=p->clicks,releases=p->releases;
    SendMessageW(g.window,WM_LBUTTONDOWN,0,0);
    SendMessageW(g.window,WM_LBUTTONUP,0,0);
    g.frame();
    NEED(p->clicks==clicks+1 && p->buttonHeld);
    p->capture=false;
    g.frames(2);
    NEED(p->clicks==clicks+1 && p->releases==releases+1 && !p->buttonHeld && !GetCapture());

    // A new graphics device starts the add-on again.
    g.swap.Reset();g.context.Reset();g.device.Reset();
    g.makeDevice();
    g.makeSwap();
    g.frames(5);
    NEED(p->loads==2 && p->unloads==1 && p->swap==g.swap.Get() && !p->outOfOrder);

    g.close();
    NEED(p->unloads==2);
    NEED(logSays("Stopped."));
    NEED(logText().find("could not")==std::string::npos);
}
// The add-on that was there first keeps working and is never bypassed.
void beside(bool chainloaded) {
    Game g;
    g.all();
    const auto calls=reinterpret_cast<int(*)()>(GetProcAddress(g.d3d,"OtherCalls"));
    NEED(calls && calls()==1 && !isSystem(g.d3d));
    g.frames(30);
    auto* p=probe();
    NEED(p && p->loads==1 && p->render==30 && !p->outOfOrder);
    const std::wstring ours=folder()+(chainloaded?L"\\d3d11_chainload.dll":L"\\dxgi.dll");
    NEED(GetModuleHandleW(ours.c_str()));
    g.close();
    NEED(p->unloads==1);
}
void chained() {
    Game g;
    g.all();
    const HMODULE next=GetModuleHandleW(L"dxgi_gw2vr_next.dll");
    NEED(next);
    const auto calls=reinterpret_cast<int(*)()>(GetProcAddress(next,"OtherCalls"));
    NEED(calls && calls()==1);
    g.frames(5);
    NEED(probe() && probe()->render==5);
    g.close();
}
void plain(const char* says) {
    Game g;
    g.all();
    g.frames(30);
    auto* p=probe();
    NEED(!p || !p->render);
    g.close();
    if(says) NEED(logSays(says));
}
void secondCopy() {
    wchar_t name[64];
    swprintf_s(name,L"Local\\GW2VR.instance.%lu",GetCurrentProcessId());
    NEED(CreateMutexW(nullptr,FALSE,name));
    plain("GW2VR did not start.");
}
void bothNames() {
    Game g;
    g.all();
    NEED(fs::path(fileOf(g.d3d)).parent_path()==folder() && fs::path(fileOf(g.dxgi)).parent_path()==folder());
    g.frames(10);
    NEED(probe() && probe()->loads==1 && probe()->render==10);
    g.close();
    NEED(probe()->unloads==1);
}
void olderAddon() {
    Game g;
    g.all();
    g.frames(5);
    auto* p=probe();
    NEED(p && p->loads==1);
    NEED(LoadLibraryW((folder()+L"\\GW2VRLab.dll").c_str())); // another loader brings the old add-on late
    for(const auto end=GetTickCount64()+4000;GetTickCount64()<end && !p->unloads;) { g.frame(); Sleep(20); }
    NEED(p->unloads==1);
    const auto quiet=p->render;
    g.frames(10);
    NEED(p->render==quiet && p->loads==1 && logSays("older GW2VR add-on"));
    g.close();
}
// Another add-on puts its window procedure in front of ours.
WNDPROC under{},under2{};
size_t passed{};
LRESULT CALLBACK inFront(HWND w,UINT m,WPARAM a,LPARAM b) {
    if(m==WM_APP+5) ++passed;
    return CallWindowProcW(under,w,m,a,b);
}
LRESULT CALLBACK secondWindow(HWND w,UINT m,WPARAM a,LPARAM b) {
    return m==WM_APP+5?66:CallWindowProcW(under2,w,m,a,b);
}
WNDPROC putProcedure(HWND w,WNDPROC p) { return reinterpret_cast<WNDPROC>(SetWindowLongPtrW(w,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(p))); }
void subclassed() {
    Game g;
    g.all();
    g.frames(3);
    auto* p=probe();
    NEED(p && p->loads==1);
    // One message reaches everybody once: them if they are there, us, the game.
    const auto once=[&](size_t them,unsigned us){
        const auto messages=p->messages;
        seen.clear();passed=0;
        return SendMessageW(g.window,WM_APP+5,0,0)==55 && count(WM_APP+5)==1 && passed==them && p->messages==messages+us;
    };
    const auto device=[&]{
        const auto loads=p->loads;
        g.swap.Reset();g.context.Reset();g.device.Reset();
        g.makeDevice();
        g.makeSwap();
        g.frames(3);
        NEED(p->loads==loads+1 && p->unloads==loads);
    };
    NEED(once(0,1));
    under=putProcedure(g.window,inFront);
    NEED(once(1,1));
    for(int i=0;i<3;++i) { device(); NEED(once(1,1)); }
    NEED(p->sendToGame(g.window,WM_APP+5,0,0)==55);
    NEED(putProcedure(g.window,under)==inFront && once(0,1)); // they leave
    device();
    NEED(once(0,1));
    // They leave while ours is not in use, having skipped us: ours goes in again.
    under=putProcedure(g.window,inFront);
    NEED(putProcedure(g.window,procedure)==inFront && once(0,0));
    device();
    NEED(once(0,1));

    // The picture moves to another window. The first one keeps its own way.
    under=putProcedure(g.window,inFront);
    const HWND old=g.window;
    g.makeWindow();
    under2=putProcedure(g.window,secondWindow);
    g.makeSwap();
    Sleep(1100); // only then may another window take over
    const auto loads=p->loads,messages=p->messages;
    g.frames(3);
    NEED(p->loads==loads+1 && p->unloads==loads);
    NEED(SendMessageW(g.window,WM_APP+5,0,0)==66 && p->messages==messages+1);
    seen.clear();passed=0;
    NEED(SendMessageW(old,WM_APP+5,0,0)==55 && passed==1 && count(WM_APP+5)==1 && p->messages==messages+1);
    DestroyWindow(old);
    // The one that was here before us leaves and puts the game's own procedure
    // back. That drops ours, so it has to go in again.
    NEED(under2==procedure);
    putProcedure(g.window,under2);
    NEED(once(0,0));
    for(int i=0;i<2;++i) { device(); NEED(once(0,1)); }
    g.close();
    NEED(p->unloads==p->loads);
}
// Someone looks at the graphics cards first and lets our loader go again. The
// table it patched still leads to it.
void letGo() {
    const HMODULE ours=LoadLibraryA("dxgi.dll");
    NEED(ours && !isSystem(ours));
    {
        ComPtr<IDXGIFactory1> factory;
        const auto create=reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(GetProcAddress(ours,"CreateDXGIFactory1"));
        NEED(create && SUCCEEDED(create(IID_PPV_ARGS(&factory))));
    }
    FreeLibrary(ours);
    NEED(GetModuleHandleW((folder()+L"\\dxgi.dll").c_str())==ours);
    Game g;
    g.all();
    g.frames(3);
    NEED(probe() && probe()->render==3);
    g.close();
}
// Only the hidden test window receives these messages. Block inside the
// probe widget so a second thread cannot pass by winning a scheduling race.
void splitInput(HWND window,HostProbe* p) {
    static std::atomic<bool> inside{};
    const auto hold=[] {
        const auto end=GetTickCount64()+5000;
        while(!inside) {
            NEED(GetTickCount64()<end);
            MSG msg;
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE))DispatchMessageW(&msg);
            Sleep(1);
        }
    };
    const auto next=[&]{inside=false;hold();};
    p->inputGate=[] {
        inside=true;
        const auto end=GetTickCount64()+5000;
        while(inside) {NEED(GetTickCount64()<end);Sleep(1);}
    };
    hold();
    p->escapeOpen=true;
    next();
    const auto send=[&](UINT m,WPARAM w) {SendMessageW(window,m,w,0);};
    send(WM_MOUSEWHEEL,MAKEWPARAM(0,120));
    send(WM_MOUSEHWHEEL,MAKEWPARAM(0,-60));
    send(WM_KEYDOWN,'M');
    send(WM_CHAR,'7');
    send(WM_LBUTTONDOWN,0);
    send(WM_LBUTTONUP,0);
    send(WM_KEYDOWN,VK_ESCAPE);
    send(WM_KEYUP,VK_ESCAPE);
    next();
    const auto clean=[](HostProbe::Input i) {
        return !i.wheel && !i.horizontal && !i.chars && !i.left && !i.key;
    };
    NEED(clean(p->after) && p->after.open);
    const auto& i=p->during;
    NEED(i.wheel==1 && i.horizontal==-.5f && i.chars==1 && i.first=='7' && i.key && i.left && !i.open);
    send(WM_KEYUP,'M');
    next();
    NEED(p->after.key && clean(i)); // a short click gets one press and one release
    send(WM_KEYDOWN,'M');send(WM_CHAR,'1');
    send(WM_MOUSEWHEEL,MAKEWPARAM(0,120));send(WM_LBUTTONDOWN,0);
    send(WM_KILLFOCUS,0);
    next();
    NEED(clean(p->after) && clean(i));
    p->inputGate=nullptr;
    inside=false;
}
// The window lives on one thread and the picture on another.
void twoThreads(bool drawing) {
    Game g;
    g.makeWindow();
    std::atomic<bool> stop{},ready{},pause{};
    std::thread render([&]{
        g.makeDevice();
        g.makeSwap();
        for(int i=0;!stop;++i) { if(!pause) g.frame(); if(i==20) ready=true; Sleep(2); }
    });
    while(!ready) { MSG m; while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m); Sleep(1); }
    auto* p=probe();
    NEED(p && p->loads==1 && p->thread==GetThreadId(render.native_handle()));
    if(drawing)splitInput(g.window,p);
    if(!drawing) { pause=true; Sleep(400); }
    const auto start=GetTickCount64();
    DestroyWindow(g.window);
    const auto took=GetTickCount64()-start;
    std::printf("closing took %llu ms\n",took);
    if(drawing) NEED(p->unloads==1 && took<1500 && !p->outOfOrder);
    else NEED(!p->unloads && p->saved==1 && took<700);
    stop=true;
    render.join();
}
// The Windows loader ignores runtime overrides at high integrity. Never
// start the physical headset from a test, even in an elevated build.
bool canUsePrivateRuntime() {
    HANDLE token{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return false;
    DWORD n{};
    alignas(TOKEN_MANDATORY_LABEL) BYTE data[sizeof(TOKEN_MANDATORY_LABEL)+SECURITY_MAX_SID_SIZE]{};
    const bool read=GetTokenInformation(token,TokenIntegrityLevel,data,sizeof data,&n)!=FALSE;
    CloseHandle(token);
    if(!read)return false;
    const auto sid=reinterpret_cast<TOKEN_MANDATORY_LABEL*>(data)->Label.Sid;
    if(!IsValidSid(sid) || !*GetSidSubAuthorityCount(sid))return false;
    return *GetSidSubAuthority(sid,*GetSidSubAuthorityCount(sid)-1)<SECURITY_MANDATORY_HIGH_RID;
}
void shippedRuntime() {
    NEED(canUsePrivateRuntime());
    const auto json=folder()+L"\\runtime.json";
    NEED(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",json.c_str()));
    const auto fixture=LoadLibraryW((folder()+L"\\OpenXrFixture.dll").c_str());
    NEED(fixture);
    const auto prepare=reinterpret_cast<void(*)(LUID)>(GetProcAddress(fixture,"prepareRuntime"));
    const auto frames=reinterpret_cast<int(*)()>(GetProcAddress(fixture,"submittedPairs"));
    const auto released=reinterpret_cast<bool(*)()>(GetProcAddress(fixture,"runtimeReleased"));
    NEED(prepare && frames && released);
    Game g;
    g.all();
    ComPtr<IDXGIDevice> dx;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    NEED(SUCCEEDED(g.device.As(&dx)) && SUCCEEDED(dx->GetAdapter(&adapter)) &&
         SUCCEEDED(adapter->GetDesc(&desc)));
    prepare(desc.AdapterLuid);
    g.frames(60);
    const auto press=[&](WPARAM key) {
        const LPARAM code=1|(LPARAM(0x3b+key-VK_F1)<<16);
        SendMessageW(g.window,WM_KEYDOWN,key,code);
        SendMessageW(g.window,WM_KEYUP,key,code|(3LL<<30));
    };
    const auto waitPairs=[&](int previous,int minimum) {
        const auto end=GetTickCount64()+10000;
        while(frames()>=0 && frames()<previous+minimum && GetTickCount64()<end) {g.frame();Sleep(3);}
        NEED(frames()>=previous+minimum);
    };
    for(int run=0;run<2;++run) {
        const int previous=frames();
        press(VK_F1);
        waitPairs(previous,4);
        // Use the real player's menu and settings writer while the private
        // runtime is running. Only this child process's window sees input.
        press(VK_F2);g.frames(5);
        NEED(g.pixel(200,200)!=0xffff0000);
        waitPairs(frames(),2);
        press(VK_F2);g.frames(5);
        NEED(g.pixel(200,200)==0xffff0000);
        if(run==1) {press(VK_F3);g.frames(3);}
        std::printf("Player session %d submitted %d projection pairs.\n",run+1,frames()-previous);
        press(VK_F1);
        const auto closing=GetTickCount64()+4000;
        while(!released() && GetTickCount64()<closing) {g.frame();Sleep(3);}
        NEED(released());
        g.frames(20);
    }
    g.close();
    NEED(released() && frames()>=12 && logSays("Stopped."));
    std::ifstream settings(fs::path(folder())/"addons/GW2VR/settings.ini");
    const std::string text{std::istreambuf_iterator<char>(settings),{}};
    NEED(text.find("\nperformance=1\n")!=std::string::npos);
    NEED(text.find("\nrenderScale=0.6\n")!=std::string::npos);
    NEED(text.find("\nkey.menu=sc3c\n")!=std::string::npos);
    FreeLibrary(fixture);
}
// The shipped GW2VR.dll with the shipped Good Render, outside the game. Good
// Render cannot find its way here, stays silent, and that must be noticed.
void shipped(const char* says) {
    Game g;
    g.all();
    // Never talk to a headset: this process has no runtime.
    SetEnvironmentVariableW(L"XR_RUNTIME_JSON",(folder()+L"\\none.json").c_str());
    g.frames(200);
    BYTE keys[256]{};
    keys[VK_CONTROL]=keys[VK_MENU]=0x80;
    SetKeyboardState(keys);
    const LPARAM v=1|(LPARAM(MapVirtualKeyW(LOBYTE(VkKeyScanA('v')),MAPVK_VK_TO_VSC))<<16);
    SendMessageW(g.window,WM_KEYDOWN,'V',v);
    SendMessageW(g.window,WM_KEYUP,'V',v|(3<<30));
    g.frames(5);
    NEED(g.pixel(200,200)!=0xffff0000); // the menu is on the picture
    g.context->ClearState();
    NEED(SUCCEEDED(g.swap->ResizeBuffers(0,800,450,DXGI_FORMAT_UNKNOWN,0)));
    g.frames(5);
    g.makeSwap(); // Good Render starts again with the new one
    g.frames(150);
    g.close();
    NEED(logSays("Stopped.") && logSays(says));
    NEED(logText().find("CRITICAL")==std::string::npos);
    // Everything that makes a device in there goes straight to Windows.
    const auto* base=reinterpret_cast<const BYTE*>(GetModuleHandleW(L"GW2VR.dll"));
    const auto* pe=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto* import=reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base+
        pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for(;import->Name;++import) {
        const char* name=reinterpret_cast<const char*>(base+import->Name);
        NEED(_stricmp(name,"d3d11.dll") && _strnicmp(name,"msvcp",5) && _strnicmp(name,"vcruntime",9) && _strnicmp(name,"api-ms-win-crt",14));
    }
}
// Every name Windows exports today can be found, and the undocumented ones
// arrive at the original with their arguments and results intact.
void exports(const wchar_t* name) {
    const HMODULE ours=LoadLibraryW((folder()+L"\\"+name).c_str()),original=gw2vr::systemModule(name);
    NEED(ours && original && ours!=original);
    const auto* base=reinterpret_cast<const BYTE*>(original);
    const auto* pe=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto* table=reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base+
        pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
    const auto* names=reinterpret_cast<const DWORD*>(base+table->AddressOfNames);
    const auto* indices=reinterpret_cast<const WORD*>(base+table->AddressOfNameOrdinals);
    const auto number=[&](const char* label) -> FARPROC {
        for(DWORD i=0;i<table->NumberOfNames;++i) {
            if(!std::strcmp(label,reinterpret_cast<const char*>(base+names[i])))
                return GetProcAddress(ours,MAKEINTRESOURCEA(table->Base+indices[i]));
        }
        return nullptr;
    };
    int absent=0;
    for(DWORD i=0;i<table->NumberOfNames;++i) {
        const char* text=reinterpret_cast<const char*>(base+names[i]);
        if(!number(text) || !GetProcAddress(ours,text)) { ++absent; std::fprintf(stderr,"%ls does not offer %s\n",name,text); }
    }
    NEED(!absent);
    if(!wcscmp(name,L"d3d11.dll")) {
        // About no device at all. Windows answers with its own error code.
        BYTE none[256]{};
        const auto a=reinterpret_cast<LONG(WINAPI*)(void*)>(GetProcAddress(ours,"D3DKMTGetDeviceState"));
        const auto b=reinterpret_cast<LONG(WINAPI*)(void*)>(GetProcAddress(original,"D3DKMTGetDeviceState"));
        NEED(a && b && b(none)!=0 && b(none)!=E_NOTIMPL && a(none)==b(none));
        NEED(a(none)==b(none)); // the first call and later calls take different paths
        const auto c=reinterpret_cast<LONG(WINAPI*)(void*)>(number("D3DKMTGetDeviceState"));
        NEED(c && c(none)==b(none) && c(none)==a(none));
        const auto make=reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(number("D3D11CreateDevice"));
        ComPtr<ID3D11Device> d;
        NEED(make && SUCCEEDED(make(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
            d.GetAddressOf(),nullptr,nullptr)) && d);
        const auto absentHere=reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(GetProcAddress(ours,"CreateDXGIFactory1"));
        void* out{};
        NEED(absentHere && absentHere(__uuidof(IDXGIFactory1),&out)==E_NOTIMPL && !out); // the other DLL's job
    } else {
        const auto a=reinterpret_cast<HRESULT(WINAPI*)(UINT,REFIID,void**)>(GetProcAddress(ours,"DXGIGetDebugInterface1"));
        const auto b=reinterpret_cast<HRESULT(WINAPI*)(UINT,REFIID,void**)>(GetProcAddress(original,"DXGIGetDebugInterface1"));
        ComPtr<IUnknown> x,y;
        NEED(a && b && a(0,IID_PPV_ARGS(&x))==b(0,IID_PPV_ARGS(&y)));
        const auto c=reinterpret_cast<HRESULT(WINAPI*)(UINT,REFIID,void**)>(number("DXGIGetDebugInterface1"));
        NEED(c && c(0,IID_PPV_ARGS(&x))==b(0,IID_PPV_ARGS(&y)));
        NEED(c(0,IID_PPV_ARGS(&x))==a(0,IID_PPV_ARGS(&y)));
        const auto create=reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(number("CreateDXGIFactory1"));
        ComPtr<IDXGIFactory1> f;
        NEED(create && SUCCEEDED(create(IID_PPV_ARGS(&f))) && f);
        const auto make=reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(ours,"D3D11CreateDevice"));
        ComPtr<ID3D11Device> device;
        NEED(make && !GetModuleHandleW(L"d3d11.dll"));
        NEED(make(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,nullptr)==E_NOTIMPL);
        NEED(!device && !GetModuleHandleW(L"d3d11.dll")); // as dxgi.dll it never loads d3d11
    }
}
int run(const std::string& name) {
    if(name=="dxgi" || name=="d3d11") whole(name.c_str());
    else if(name=="beside") beside(false);
    else if(name=="chainload") beside(true);
    else if(name=="next") chained();
    else if(name=="next-self") { Game g; g.all(); g.frames(3); NEED(probe() && probe()->render==3); g.close(); }
    else if(name=="missing") plain("GW2VR.dll is missing");
    else if(name=="broken") plain("GW2VR.dll could not be loaded");
    else if(name=="off" || name=="other-program") { plain(nullptr); NEED(!GetModuleHandleW(L"GW2VR.dll")); }
    else if(name=="crash") {
        Game g;
        g.all();
        g.frames(30);
        NEED(probe()->loads==1 && !probe()->render && logSays("GW2VR could not start"));
        g.close();
        NEED(!probe()->unloads);
    }
    else if(name=="second") secondCopy();
    else if(name=="both") bothNames();
    else if(name=="older") olderAddon();
    else if(name=="subclassed") subclassed();
    else if(name=="let-go") letGo();
    else if(name=="threads") twoThreads(true);
    else if(name=="threads-idle") twoThreads(false);
    else if(name=="shipped") shipped("does not support this version of the game");
    else if(name=="runtime" || name=="runtime-head") shippedRuntime();
    else if(name=="shipped-changed" || name=="shipped-without") shipped("missing or was changed");
    else if(name=="shipped-crashed") shipped("stopped the game twice");
    else if(name=="exports") { exports(L"dxgi.dll"); exports(L"d3d11.dll"); }
    else return 2;
    std::puts("done");
    return 0;
}
}

struct Files { fs::path loader,shippedLoader,probe,other,core,goodRender,self,root; };
bool play(const Files& f,const char* name,const std::function<void(const fs::path&)>& prepare) {
    const auto folder=f.root/name;
    fs::create_directories(folder/"addons"/"GW2VR");
    fs::copy_file(f.self,folder/"game.exe");
    prepare(folder);
    std::wstring command=L"\""+(folder/"game.exe").wstring()+L"\" --game "+std::wstring(name,name+std::strlen(name));
    STARTUPINFOW start{sizeof start};
    start.dwFlags=STARTF_USESTDHANDLES;
    start.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);
    start.hStdError=GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    std::fflush(stdout);
    NEED(CreateProcessW(nullptr,command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,folder.c_str(),&start,&process));
    DWORD code=99;
    const auto began=GetTickCount64();
    if(WaitForSingleObject(process.hProcess,60000)!=WAIT_OBJECT_0) { TerminateProcess(process.hProcess,98); WaitForSingleObject(process.hProcess,5000); }
    GetExitCodeProcess(process.hProcess,&code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    std::printf("%s %-16s exit %lx after %llu ms\n",code?"FAIL":"ok  ",name,code,GetTickCount64()-began);
    if(code) {
        std::ifstream log(folder/"addons/GW2VR/GW2VR.log");
        std::printf("%s\n",std::string(std::istreambuf_iterator<char>(log),{}).c_str());
    }
    return !code;
}
int wmain(int argc,wchar_t** argv) {
    if(argc==3 && !wcscmp(argv[1],L"--game")) {
        SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
        std::string name;
        for(const wchar_t* c=argv[2];*c;++c) {
            NEED(*c<128); // internal case names are ASCII
            name.push_back(static_cast<char>(*c));
        }
        const int code=game::run(name);
        std::fflush(stdout);
        return code; // an ordinary exit, with every DLL still loaded
    }
    NEED(argc==8 || argc==9);
    if(!wcscmp(argv[1],L"runtime") && !game::canUsePrivateRuntime())return 77;
    Files f{fs::absolute(argv[2]),fs::absolute(argv[3]),fs::absolute(argv[4]),fs::absolute(argv[5]),fs::absolute(argv[6]),fs::absolute(argv[7])};
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr,self,MAX_PATH);
    f.self=self;
    f.root=fs::current_path()/("standalone-test-"+std::to_string(GetCurrentProcessId()));
    fs::create_directory(f.root);
    const auto core=[&](const fs::path& d){fs::copy_file(f.probe,d/"addons/GW2VR/GW2VR.dll");};
    const auto as=[&](const char* name){return [=,&f](const fs::path& d){core(d);fs::copy_file(f.loader,d/name);};};
    const auto real=[&](const fs::path& d,bool renderer){
        fs::copy_file(f.loader,d/"dxgi.dll");
        fs::copy_file(f.core,d/"addons/GW2VR/GW2VR.dll");
        fs::create_directory(d/"addons/GW2VR/runtime");
        if(renderer) fs::copy_file(f.goodRender,d/"addons/GW2VR/runtime/GoodRender.dll");
    };
    bool ok=true;
    const std::wstring group=argv[1];
    if(group==L"roles") {
        ok&=play(f,"exports",[&](auto& d){fs::copy_file(f.shippedLoader,d/"dxgi.dll");fs::copy_file(f.shippedLoader,d/"d3d11.dll");});
        ok&=play(f,"dxgi",as("dxgi.dll"));
        ok&=play(f,"d3d11",as("d3d11.dll"));
        ok&=play(f,"both",[&](auto& d){as("dxgi.dll")(d);fs::copy_file(f.loader,d/"d3d11.dll");});
        ok&=play(f,"beside",[&](auto& d){as("dxgi.dll")(d);fs::copy_file(f.other,d/"d3d11.dll");});
        ok&=play(f,"chainload",[&](auto& d){as("d3d11_chainload.dll")(d);fs::copy_file(f.other,d/"d3d11.dll");});
        ok&=play(f,"next",[&](auto& d){as("dxgi.dll")(d);fs::copy_file(f.other,d/"dxgi_gw2vr_next.dll");});
        ok&=play(f,"next-self",[&](auto& d){as("dxgi.dll")(d);fs::copy_file(f.loader,d/"dxgi_gw2vr_next.dll");});
    } else if(group==L"faults") {
        ok&=play(f,"missing",[&](auto& d){fs::copy_file(f.loader,d/"dxgi.dll");});
        ok&=play(f,"broken",[&](auto& d){fs::copy_file(f.loader,d/"dxgi.dll");std::ofstream(d/"addons/GW2VR/GW2VR.dll")<<"not a program";});
        ok&=play(f,"off",[&](auto& d){as("dxgi.dll")(d);std::ofstream(d/"addons/GW2VR/disabled")<<"";});
        ok&=play(f,"other-program",[&](auto& d){core(d);fs::copy_file(f.shippedLoader,d/"dxgi.dll");});
        ok&=play(f,"second",as("dxgi.dll"));
        ok&=play(f,"crash",[&](auto& d){as("dxgi.dll")(d);std::ofstream(d/"addons/GW2VR/crash")<<"";});
        ok&=play(f,"older",[&](auto& d){as("dxgi.dll")(d);fs::copy_file(f.other,d/"GW2VRLab.dll");});
        ok&=play(f,"subclassed",as("dxgi.dll"));
        ok&=play(f,"let-go",as("dxgi.dll"));
        ok&=play(f,"threads",as("dxgi.dll"));
        ok&=play(f,"threads-idle",as("dxgi.dll"));
    } else if(group==L"runtime") {
        NEED(argc==9);
        for(bool worker:{false,true})ok&=play(f,worker?"runtime-head":"runtime",[&](const fs::path& d){
            real(d,false);
            fs::copy_file(argv[8],d/"OpenXrFixture.dll");
            std::ofstream(d/"runtime.json")<<R"({"file_format_version":"1.0.0","runtime":{"library_path":"./OpenXrFixture.dll"}})";
            // No world or Good Render. Exercise loading, presentation
            // and shutdown with the ordinary and the separate world paths.
            std::ofstream(d/"addons/GW2VR/settings.ini")<<"gw2vr 4\nmode="<<(worker?2:0)<<"\nheadThread="<<worker<<
                "\nimmersive=0\nrenderScale=0.6\n"
                "panes=0\npaneAltTab=0\npaneUse=0\nautoStart=0\nkey.startStop=sc3b\n"
                "performance=0\nkey.menu=sc3c\nkey.performance=sc3d\n";
        });
    } else if(group==L"shipped") {
        // Inspect the actual player DLL. Checking the global CMake flags
        // alone would miss a menu linked from the wrong static library.
        std::ifstream input(f.core,std::ios::binary);
        NEED(input.good());
        const std::string image{std::istreambuf_iterator<char>(input),{}};
        NEED(image.find("Rebuild the view")!=std::string::npos);
        for(const char* marker:{"Reports for the developer","Test the background camera",
                "Watch the camera for 15 seconds","Examine one game picture","GW2 VR developer",
                "observe-world.txt","Image order comparison started","Stereo window %u.",
                "switch-client","square-client","classic-client","ground-trace","ground.tsv",
                "frame-audit","panel-eyes","run.once","pose-fit.tsv","panel-vr.tsv"}) {
            std::string wide;
            for(const char* p=marker;*p;++p) {wide.push_back(*p);wide.push_back('\0');}
            if(image.find(marker)!=std::string::npos || image.find(wide)!=std::string::npos) {
                std::fprintf(stderr,"Development feature in player DLL: %s\n",marker);
                ok=false;
            }
        }
        ok&=play(f,"shipped",[&](auto& d){real(d,true);});
        ok&=play(f,"shipped-without",[&](auto& d){real(d,false);});
        ok&=play(f,"shipped-changed",[&](auto& d){
            real(d,true);
            std::ofstream(d/"addons/GW2VR/runtime/GoodRender.dll",std::ios::binary|std::ios::app)<<"x";
        });
        ok&=play(f,"shipped-crashed",[&](auto& d){
            real(d,true);
            // What two starts of this same program would have left behind.
            const auto* base=reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
            const auto* pe=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
            char text[80];
            sprintf_s(text,"good-render %08lx-%08lx 2\n",pe->OptionalHeader.SizeOfImage,pe->FileHeader.TimeDateStamp);
            std::ofstream(d/"addons/GW2VR/host.txt")<<text;
        });
    } else ok=false;
    std::error_code ec;
    if(ok) fs::remove_all(f.root,ec);
    std::puts(ok?"PASS: the loader and host behave in every role tested.":"FAILED");
    return ok?0:1;
}
