// Loads the rig DLL (GW2VRDesk) as the game's loader would, in a hidden
// window that never takes the foreground, and steers it through the control
// file: start, a head yaw, two saved eye pairs. Needs no game and no headset.
//   RigHost <GW2VRDesk.dll> <empty work folder> [seconds] [manual]
// With "manual" it only starts VR and runs for the given time, steered by hand through <work>/rig/control.txt.
#include "host/Entry.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs=std::filesystem;
using Microsoft::WRL::ComPtr;
namespace {
constexpr UINT width=1280,height=720;
std::string slurp(const fs::path& file) {
    std::ifstream in(file,std::ios::binary);
    std::ostringstream text;
    text<<in.rdbuf();
    return text.str();
}
void control(const fs::path& rig,const char* text) {
    std::ofstream(rig/"control.tmp",std::ios::binary)<<text;
    std::error_code ec;
    fs::rename(rig/"control.tmp",rig/"control.txt",ec);
}
size_t pairs(const fs::path& out) {
    size_t n=0;
    std::error_code ec;
    for(const auto& entry:fs::directory_iterator(out,ec)) n+=entry.path().extension()==".jpg";
    return n;
}
}

int wmain(int argc,wchar_t** argv) {
    if(argc<3) {std::puts("RigHost <GW2VRDesk.dll> <work folder> [seconds]");return 2;}
    const fs::path dll=argv[1],work=argv[2],game=work/"game",files=game/"addons"/"GW2VR",rig=work/"rig";
    const int seconds=argc>3?_wtoi(argv[3]):20;
    const bool manual=argc>4;
    std::error_code ec;
    fs::remove_all(work,ec);
    fs::create_directories(files,ec);
    fs::create_directories(rig,ec);
    SetEnvironmentVariableW(L"GW2VR_RIG_DIR",rig.c_str());
    // The owner's kind of session: True VR, full size.
    std::ofstream(files/"settings.ini")<<"gw2vr 4\nmode=2\nautoStart=0\nimmersive=1\nrenderScale=1\nadaptiveWorld=0\nheadThread=0\n";

    WNDCLASSW wc{};
    wc.lpfnWndProc=DefWindowProcW;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"ArenaNet_Rig_Test"; // the host accepts this class without a visible window
    RegisterClassW(&wc);
    const HWND window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,wc.lpszClassName,L"rig",WS_POPUP,0,0,width,height,
                                      nullptr,nullptr,wc.hInstance,nullptr);
    DXGI_SWAP_CHAIN_DESC d{};
    d.BufferDesc.Width=width;d.BufferDesc.Height=height;d.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count=1;d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;d.BufferCount=2;
    d.OutputWindow=window;d.Windowed=TRUE;d.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> swap;
    if(!window || FAILED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                                                      &d,&swap,&device,nullptr,&context))) {
        std::puts("No hardware device. Skipped.");
        return 77;
    }
    // A picture that shows which way is up and which eye is which.
    ComPtr<ID3D11Texture2D> picture;
    {
        std::vector<uint32_t> pixels(size_t(width)*height);
        for(UINT y=0;y<height;++y) for(UINT x=0;x<width;++x) {
            const bool check=((x/80)+(y/80))&1;
            uint32_t c=check?0xff40a040u:0xff205020u;                  // green squares
            if(y<120) c=0xffd0a060u;                                    // sky band on top (BGR in memory: light blue)
            if(x<160 && y>height-160) c=0xff2020e0u;                    // red block bottom left
            if(x>width-160 && y>height-160) c=0xff20e0e0u;              // yellow block bottom right
            pixels[size_t(y)*width+x]=c;
        }
        D3D11_TEXTURE2D_DESC t{};
        t.Width=width;t.Height=height;t.MipLevels=t.ArraySize=t.SampleDesc.Count=1;t.Format=d.BufferDesc.Format;
        t.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA init{pixels.data(),width*4,0};
        if(FAILED(device->CreateTexture2D(&t,&init,&picture))) return 1;
    }

    const HMODULE module=LoadLibraryW(dll.c_str());
    const auto start=module?reinterpret_cast<gw2vr::HostStartFn>(GetProcAddress(module,gw2vr::hostStartName)):nullptr;
    if(!start) {std::printf("The rig DLL did not load, error %lu.\n",GetLastError());return 1;}
    control(rig,"scale 50\nstart now\n");
    const std::wstring gameText=game.wstring(),filesText=files.wstring();
    const gw2vr::HostStart info{sizeof(gw2vr::HostStart),gw2vr::hostAbi,swap.Get(),gameText.c_str(),filesText.c_str()};
    const int answer=start(&info);
    std::printf("GW2VR_Start answered %d.\n",answer);
    if(answer!=gw2vr::HostRunning) return 1;

    const auto began=GetTickCount64();
    bool turned=false,ok=false;
    while(GetTickCount64()-began<uint64_t(seconds)*1000) {
        MSG m;
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m);
        ComPtr<ID3D11Texture2D> back;
        if(SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back)))) context->CopyResource(back.Get(),picture.Get());
        swap->Present(0,0);
        Sleep(8);
        const auto elapsed=GetTickCount64()-began;
        if(manual) continue;
        if(!turned && elapsed>5000) {
            turned=true;
            control(rig,"head yaw 25 pitch -5\nsnap 2 every 400\nstats\n");
        }
        if(turned && elapsed>7000 && pairs(rig/"out")>=2 && slurp(rig/"status.txt").find("yaw 25.00 pitch -5.00")!=std::string::npos) {ok=true;break;}
    }
    std::puts("---- status.txt");
    std::fputs(slurp(rig/"status.txt").c_str(),stdout);
    std::puts("---- out/pairs.txt");
    std::fputs(slurp(rig/"out"/"pairs.txt").c_str(),stdout);
    std::puts("---- GW2VR.log");
    std::fputs(slurp(files/"GW2VR.log").c_str(),stdout);
    const bool said=slurp(files/"GW2VR.log").find("SIMULATED HEADSET (test rig)")!=std::string::npos;
    std::printf("---- eye pairs %zu, yaw applied %d, log says what it is %d\n",pairs(rig/"out"),int(ok),int(said));
    DestroyWindow(window); // the host stops VR and unloads the add-on here
    std::fflush(stdout);
    TerminateProcess(GetCurrentProcess(),(ok || manual) && said?0:1); // as the game ends: no orderly unload of the hooks
    return 1;
}
