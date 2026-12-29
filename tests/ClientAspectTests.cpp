// Real window messages, hidden window. No game, display changes or input.
#include "AspectWindow.h"
#include <cstdio>
#include <stdexcept>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
using namespace vr;
namespace {
using Ratio=ClientAspect;
using State=ClientAspect::State;
AspectWindow layout;
D3D_DRIVER_TYPE driver=D3D_DRIVER_TYPE_WARP;
unsigned changes{},lastSizeX{},lastSizeY{};
void require(bool b,const char* s) { if(!b)throw std::runtime_error(s); }

void fit() {
    constexpr auto huge=Ratio::native(Ratio::square,INT_MAX,INT_MAX);
    static_assert(huge.width==INT_MAX && huge.height==INT_MAX-2);
    const auto square=Ratio::fit(Ratio::square,2560,1440);
    require(square.width==1440 && square.height==1440 && square.x==560 && square.y==0,"1440p pillars");
    const auto frame=Ratio::native(Ratio::square,2560,1440);
    require(frame.width==1442 && frame.height==1440 && frame.x==559 && frame.y==0,"square world callback");
    const auto classic=Ratio::fit(4,2560,1440);
    require(classic.width==1920 && classic.x==320 && classic.height==1440,"1440p classic");
    const auto portrait=Ratio::fit(1,1080,1920);
    require(portrait.width==1080 && portrait.height==608 && portrait.y==656,"portrait letterbox");
    require(Ratio::fit(0,810,632).full(810,632) && Ratio::fit(77,810,632).full(810,632),"default changed size");
    constexpr double ratios[]={1,16./9,1.6,1.5,4./3,1.25,1};
    for(int w=800;w<=8192;w+=31) for(int h=600;h<=4464;h+=17) {
        for(unsigned i=1;i<Ratio::count;++i) {
            auto b=Ratio::fit(i,w,h);
            require(b.x>=0 && b.y>=0 && b.x+b.width<=w && b.y+b.height<=h,"out of range");
            require((w==b.width || h==b.height) && std::abs(b.width-ratios[i]*b.height)<1,"aspect");
            require(std::abs(w-2*b.x-b.width)<=1 && std::abs(h-2*b.y-b.height)<=1,"centre");
            require(Ratio::fit(i,b.width,b.height).full(b.width,b.height),"rechecking changed aspect");
        }
    }
}

LRESULT CALLBACK callback(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    if(layout.message(w,m,wp,lp))return 0;
    if(m==WM_GETMINMAXINFO && layout.testScreen.right>layout.testScreen.left) {
        // A hidden 4K surface can exceed the actual virtual desktop.
        // Match the track limits a monitor at this size would supply.
        const auto& r=layout.testScreen;
        auto& bounds=*reinterpret_cast<MINMAXINFO*>(lp);
        bounds.ptMaxTrackSize.x=std::max(bounds.ptMaxTrackSize.x,r.right-r.left);
        bounds.ptMaxTrackSize.y=std::max(bounds.ptMaxTrackSize.y,r.bottom-r.top);
        return 0;
    }
    if(m==WM_SIZE && wp!=SIZE_MINIMIZED) {
        ++changes;lastSizeX=LOWORD(lp);lastSizeY=HIWORD(lp);
    }
    return DefWindowProcW(w,m,wp,lp);
}
void drain() {
    MSG m{};
    for(int i=0;i<50 && PeekMessageW(&m,nullptr,0,0,PM_REMOVE);++i) DispatchMessageW(&m);
}
void lifecycle(DWORD flags) {
    layout.start();
    HWND w=CreateWindowExW(WS_EX_NOACTIVATE,L"GW2VR.AspectTest",L"",flags,
                           27,32,872,658,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(w!=nullptr && !IsWindowVisible(w),"hidden window");
    RECT before{},client{};
    GetWindowRect(w,&before);GetClientRect(w,&client);
    const auto originalStyle=GetWindowLongPtrW(w,GWL_STYLE);
    auto restored=[&]{
        RECT now{},c{};GetWindowRect(w,&now);GetClientRect(w,&c);
        require(EqualRect(&now,&before) && EqualRect(&client,&c) && GetWindowLongPtrW(w,GWL_STYLE)==originalStyle,
                "lost the original frame, position or dimensions");
    };
    MONITORINFO mon{sizeof mon};
    require(GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&mon)!=0,"monitor");
    const auto r=mon.rcMonitor;
    if(r.right-r.left<1100 || r.bottom-r.top<800){DestroyWindow(w);return;}
    uint64_t now=1;
    auto tick=[&](unsigned n,bool windowed=true,bool focus=true,unsigned stale=0){
        RECT c{};GetClientRect(w,&c);
        layout.update(w,n,windowed,focus,stale?stale:unsigned(c.right),unsigned(c.bottom),now++);
    };
    tick(0);tick(190);drain();restored();
    tick(6,false);drain();restored();
    require(layout.state()==State::NeedsWindow,"resized an exclusive swap chain");
    tick(6,true,false);drain();restored();
    for(unsigned n:{6u,4u,3u,2u,5u,1u,6u}) {
        tick(n);drain();
        // A windowed game can respond to WM_SIZE with another
        // SetWindowPos requesting the same content plus its title bar.
        const auto request=Ratio::native(n,r.right-r.left,r.bottom-r.top);
        SetWindowLongPtrW(w,GWL_STYLE,originalStyle);
        require(SetWindowPos(w,nullptr,r.left+request.x-8,r.top+request.y-31,
            request.width+16,request.height+20,SWP_NOACTIVATE|SWP_NOZORDER|SWP_FRAMECHANGED)!=0,"game resize reply");
        require(layout.state()==State::Waiting,"published before the game resized");
        tick(n);
        require(layout.state()==State::Applied,"layout failed");
        const auto b=Ratio::native(n,r.right-r.left,r.bottom-r.top);
        RECT c{};GetClientRect(w,&c);require(c.right==b.width && c.bottom==b.height,"native shape");
        for(int x:{0,b.width/2,b.width-1}) for(int y:{0,b.height/2,b.height-1}) {
            POINT p{x,y};
            require(ClientToScreen(w,&p) && p.x==r.left+b.x+x && p.y==r.top+b.y+y,"ray origin");
            require(ScreenToClient(w,&p) && p.x==x && p.y==y,"mouse hit");
        }
        require(!IsWindowVisible(w),"window stole focus");
    }
    tick(0);drain();tick(0);restored();
    tick(6);tick(0);drain();tick(0);restored();
    require(layout.state()==State::Original,"queued resize escaped Stop");
    tick(6);drain();tick(6);
    tick(4,true,false);tick(0,true,false);drain();restored();
    tick(6);drain();tick(6,true,true,759);
    now+=2000;tick(6,true,true,759);drain();tick(6);
    require(layout.state()==State::Refused,"stale back buffer");
    restored();
    tick(4);drain();tick(4);require(layout.state()==State::Applied,"no recovery");
    // A monitor change can be reported while GW2 is in the background.
    // The old size must not become the new restore target.
    layout.testScreen={-1920,0,0,1080};layout.testDpi=120;
    layout.message(w,WM_DISPLAYCHANGE,32,MAKELPARAM(1920,1080));
    tick(4,true,false);drain();
    tick(4);drain();tick(4);
    POINT origin{};
    require(layout.state()==State::Applied && ClientToScreen(w,&origin) &&
            origin.x==-1680 && origin.y==0 && lastSizeX==1440 && lastSizeY==1080,
            "moving a running game did not update its native frame");
    layout.testScreen={0,0,1920,1080};layout.testDpi=192;
    layout.message(w,WM_DPICHANGED,MAKELONG(192,192),LPARAM(&layout.testScreen));
    tick(4);drain();tick(4);
    origin={};
    require(layout.state()==State::Applied && ClientToScreen(w,&origin) && origin.x==240 && origin.y==0,
            "equal size but different DPI retained the previous click origin");
    layout.testScreen={};layout.testDpi=96;
    layout.stop();restored();
    layout.start();tick(6);layout.stop();drain();restored();
    layout.start();tick(6);drain();tick(6);
    layout.message(w,WM_CLOSE,0,0);restored();
    DestroyWindow(w);layout.stop();
}
// Duplicate the native swap-chain contract. The window proc owns the
// shape, DXGI sees WM_SIZE later, and the client pixel must survive
// both the offset of the black border and the resize back to 16:9.
void swapChain(int width,int height,UINT dpi,int x0,int y0,bool flip=false) {
    using Microsoft::WRL::ComPtr;
    layout.start();
    layout.testScreen={x0,y0,x0+width,y0+height};layout.testDpi=dpi;
    HWND w=CreateWindowExW(WS_EX_NOACTIVATE,L"GW2VR.AspectTest",L"",WS_OVERLAPPEDWINDOW,
                           47,38,891,658,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    RECT original{},origOuter{};
    GetClientRect(w,&original);GetWindowRect(w,&origOuter);
    require(w && !IsWindowVisible(w),"hidden DXGI window");
    const int sw=width,sh=height;
    std::printf("Monitor %dx%d at %d,%d %u dpi\n",sw,sh,x0,y0,dpi);
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> swap;
    DXGI_SWAP_CHAIN_DESC d{};
    d.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count=1;d.BufferCount=2;d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.OutputWindow=w;d.Windowed=TRUE;d.SwapEffect=flip?DXGI_SWAP_EFFECT_FLIP_DISCARD:DXGI_SWAP_EFFECT_DISCARD;
    require(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr,driver,nullptr,0,nullptr,0,
         D3D11_SDK_VERSION,&d,&swap,&device,nullptr,&context)),"create swap chain");
    uint64_t now=1;
    for(unsigned n:{6u,4u,2u,3u,5u,1u,6u,0u}) {
        require(SUCCEEDED(swap->GetDesc(&d)),"old size");
        changes=0;
        layout.update(w,n,d.Windowed!=0,true,d.BufferDesc.Width,d.BufferDesc.Height,now++);
        drain();
        const auto b=n?Ratio::native(n,sw,sh):Ratio::Box{0,0,int(original.right),int(original.bottom)};
        if(n) {
            // Use the real metrics for this DPI, including invisible window
            // borders. One reply from the game should be absorbed by the
            // frame without a second change in simulated client size.
            RECT reply{0,0,b.width,b.height};
            require(AdjustWindowRectExForDpi(&reply,WS_OVERLAPPEDWINDOW,FALSE,WS_EX_NOACTIVATE,dpi)!=0,"frame margins");
            WINDOWPOS pos{w,nullptr,x0+b.x+reply.left,y0+b.y+reply.top,
                          int(reply.right-reply.left),int(reply.bottom-reply.top),SWP_NOZORDER|SWP_NOACTIVATE};
            layout.message(w,WM_WINDOWPOSCHANGING,0,reinterpret_cast<LPARAM>(&pos));
            if(pos.x!=x0 || pos.y!=y0 || pos.cx!=sw || pos.cy!=sh) {
                RECT out{},client{};GetWindowRect(w,&out);GetClientRect(w,&client);
                std::fprintf(stderr,"Layout %u %d,%d %dx%d state %u, outer %ld,%ld %ldx%ld client %ldx%ld. Reply %d,%d %dx%d\n",
                   n,x0,y0,sw,sh,unsigned(layout.state()),out.left,out.top,out.right-out.left,out.bottom-out.top,
                   client.right,client.bottom,pos.x,pos.y,pos.cx,pos.cy);
            }
            require(pos.x==x0 && pos.y==y0 && pos.cx==sw && pos.cy==sh,"DPI-specific title bar slipped through");
            for(int x:{0,b.width/2,b.width-1}) for(int y:{0,b.height/2,b.height-1}) {
                POINT p{x,y};
                require(ClientToScreen(w,&p) && p.x==x0+b.x+x && p.y==y0+b.y+y,"client origin");
                require(!layout.message(w,WM_NCHITTEST,0,MAKELPARAM(p.x,p.y)),"rejected content hit");
                require(ScreenToClient(w,&p) && p.x==x && p.y==y,"physical cursor");
            }
            if(b.x) for(int x:{-1,b.width})
                require(layout.message(w,WM_NCHITTEST,0,MAKELPARAM(x0+b.x+x,y0+b.y+10)),"pillarbox accepted input");
        } else {
            RECT after{};GetWindowRect(w,&after);
            require(EqualRect(&after,&origOuter),"restore changed the original window");
        }
        require(changes==1 && lastSizeX==unsigned(b.width) && lastSizeY==unsigned(b.height),"missing or extra WM_SIZE");
        require(SUCCEEDED(swap->ResizeBuffers(0,0,0,DXGI_FORMAT_UNKNOWN,0)),"resize DXGI to client");
        require(SUCCEEDED(swap->GetDesc(&d)),"new size");
        {
            ComPtr<ID3D11Texture2D> back;
            require(SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back))),"read buffer");
            D3D11_TEXTURE2D_DESC actual{};
            back->GetDesc(&actual);
            require(actual.Width==lastSizeX && actual.Height==lastSizeY && d.BufferDesc.Width==lastSizeX &&
                d.BufferDesc.Height==lastSizeY,"DXGI viewport mismatch");
            ComPtr<ID3D11RenderTargetView> rt;
            require(SUCCEEDED(device->CreateRenderTargetView(back.Get(),nullptr,&rt)),"create view");
            constexpr float ink[]={.13f,.25f,.7f,1.f};
            context->ClearRenderTargetView(rt.Get(),ink);
        }
        if(flip) {
            ComPtr<IDXGISwapChain1> model;
            DXGI_PRESENT_PARAMETERS p{};
            require(d.SwapEffect==DXGI_SWAP_EFFECT_FLIP_DISCARD && SUCCEEDED(swap.As(&model)) &&
                SUCCEEDED(model->Present1(0,0,&p)),"flip-model Present1");
        } else require(SUCCEEDED(swap->Present(0,0)),"present");
        const auto frames=changes;
        for(int i=0;i<240;++i)
            layout.update(w,n,d.Windowed!=0,true,d.BufferDesc.Width,d.BufferDesc.Height,now+=15);
        drain();
        require(changes==frames && layout.state()==(n?State::Applied:State::Original),"repeated a resize");
        std::printf("DXGI %s: %u x %u, offset %d, %d, requests %u\n",Ratio::labels[n],
                    d.BufferDesc.Width,d.BufferDesc.Height,b.x,b.y,changes);
    }
    require(!IsWindowVisible(w),"test showed window");
    swap.Reset();DestroyWindow(w);layout.stop();
    layout.testScreen={};layout.testDpi=96;
}
// A fullscreen borderless window can still have DXGI.Windowed set.
void fullscreen() {
    layout.start();
    MONITORINFO mon{sizeof mon};
    require(GetMonitorInfoW(MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY),&mon)!=0,"fullscreen monitor");
    const auto r=mon.rcMonitor;
    const int width=r.right-r.left,height=r.bottom-r.top;
    if(width<1100 || height<800)return;
    HWND w=CreateWindowExW(WS_EX_NOACTIVATE,L"GW2VR.AspectTest",L"",WS_POPUP,r.left,r.top,
                           width,height,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(w && !IsWindowVisible(w),"fullscreen fixture");
    const auto pick=Ratio::native(6,width,height).full(width,height)?4u:6u;
    changes=0;
    for(unsigned i=0;i<8;++i) {layout.update(w,pick,true,true,width,height,120*i);drain();}
    require(layout.state()==State::NeedsWindow && !changes,"stretched Full Screen");
    SetWindowLongPtrW(w,GWL_STYLE,WS_OVERLAPPEDWINDOW);
    require(SetWindowPos(w,nullptr,20,35,900,713,SWP_NOACTIVATE|SWP_NOZORDER|SWP_FRAMECHANGED)!=0,"choose Window");
    RECT before{};GetWindowRect(w,&before);
    layout.update(w,pick,true,true,lastSizeX,lastSizeY,1000);drain();
    layout.update(w,pick,true,true,lastSizeX,lastSizeY,1005);
    require(layout.state()==State::Applied,"did not pick up Window");
    layout.update(w,pick,false,true,lastSizeX,lastSizeY,1010);drain();
    RECT after{};GetWindowRect(w,&after);
    require(EqualRect(&before,&after),"entering exclusive left a custom frame");
    layout.stop();DestroyWindow(w);
}
} // namespace
int main(int argc, char** argv) try {
    if(argc==2 && !std::strcmp(argv[1],"--hardware")) {
        driver=D3D_DRIVER_TYPE_HARDWARE;
        Microsoft::WRL::ComPtr<ID3D11Device> probe;
        const auto hr=D3D11CreateDevice(nullptr,driver,nullptr,0,nullptr,0,
                                         D3D11_SDK_VERSION,&probe,nullptr,nullptr);
        if(hr==DXGI_ERROR_UNSUPPORTED) return 77;
        require(SUCCEEDED(hr),"create hardware device");
        puts("Client layout test on the hardware D3D11 device");
    } else require(argc==1,"expected no arguments or --hardware");
    fit();
    WNDCLASSW wc{};
    wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"GW2VR.AspectTest";wc.lpfnWndProc=callback;
    require(RegisterClassW(&wc)!=0,"window class");
    lifecycle(WS_OVERLAPPEDWINDOW);
    lifecycle(WS_POPUP);
    fullscreen();
    swapChain(1920,1080,96,0,0);
    swapChain(1920,1080,120,-1920,0,true);
    swapChain(2560,1440,144,0,0);
    swapChain(3840,2160,168,1920,0);
    swapChain(3840,2160,192,-3840,-2160,true);
    swapChain(3840,2160,240,0,0);
    swapChain(3840,2160,288,0,0,true);
    puts("PASS: original window, real square client, menus and pointer, stale swap rollback, unload, close");
    return 0;
} catch(const std::exception& e) {
    fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
