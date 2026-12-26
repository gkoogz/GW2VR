// Loads the rig DLL (GW2VRDesk) as the game's loader would, in a hidden
// window that never takes the foreground, and steers it through the control
// file: start, a head yaw, two saved eye pairs. Needs no game and no headset.
//   RigHost <GW2VRDesk.dll> <empty work folder> [seconds] [manual]
// With "manual" it only starts VR and runs for the given time, steered by hand through <work>/rig/control.txt.
#include "host/Entry.h"
#include "DepthCrop.h"
#include "SightCopy.h"
#include "TakeFiles.h"
#include "Rig.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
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
bool testOrderBoundary() {
    rig::Order sample{};
    sample.ms=59990;
    if(sample.boundary()) return false;
    sample.eligible=true;
    if(!sample.boundary()) return false;
    sample.ms=5;
    if(sample.boundary())return false;
    ++sample.block;
    if(!sample.boundary())return false;
    sample.ms=175;
    if(sample.boundary())return false;
    sample.ms=59824;
    return !sample.boundary();
}
bool testSight(ID3D11Device* device,ID3D11DeviceContext* context) {
    using rig::Sight;
    rig::SightCopy scan;
    const auto value=[](unsigned e,unsigned x,unsigned y) {
        return float((e+1)*4000000u+y*2048u+x)/16777216.f;
    };
    for(unsigned w:{911u,1822u,911u}) {
        D3D11_TEXTURE2D_DESC t{};
        t.Width=w;t.Height=w-3;t.MipLevels=t.ArraySize=t.SampleDesc.Count=1;
        t.Format=DXGI_FORMAT_R32_TYPELESS;
        t.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> depth,copy;
        if(FAILED(device->CreateTexture2D(&t,nullptr,&depth))) return false;
        t.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        if(FAILED(device->CreateTexture2D(&t,nullptr,&copy))) return false;
        // Second eye cannot be carried over from the preceding size.
        if(scan.collect(context,copy.Get(),depth.Get(),1)) return false;
        std::vector<float> source(w*t.Height);
        for(unsigned e=0;e<2;++e) {
            for(unsigned y=0;y<t.Height;++y) for(unsigned x=0;x<w;++x)
                source[y*w+x]=value(e,x,y);
            context->UpdateSubresource(copy.Get(),0,nullptr,source.data(),4*w,0);
            context->CopyResource(depth.Get(),copy.Get());
            for(auto& v:source) v=0;
            context->UpdateSubresource(copy.Get(),0,nullptr,source.data(),4*w,0);
            if(!scan.collect(context,copy.Get(),depth.Get(),e)) return false;
        }
        if(scan.collect(context,copy.Get(),depth.Get(),1)) return false;
        D3D11_TEXTURE2D_DESC read{};
        scan.rows->GetDesc(&read);
        read.BindFlags=0;read.Usage=D3D11_USAGE_STAGING;read.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        if(FAILED(device->CreateTexture2D(&read,nullptr,&staging))) return false;
        context->CopyResource(staging.Get(),scan.rows.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        std::vector<float> samples(Sight::bytes/sizeof(float));
        if(FAILED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&map))) return false;
        Sight{w,t.Height}.sample(samples.data(),map.pData,map.RowPitch);
        context->Unmap(staging.Get(),0);
        for(unsigned e=0;e<2;++e) for(unsigned j=0;j<Sight::rows;++j)
            for(unsigned i=0;i<Sight::columns;++i) {
                const auto x=unsigned(w*(i+.5)/Sight::columns);
                const auto y=unsigned(t.Height*(.125+.625*(j+.5)/Sight::rows));
                if(samples[(e*Sight::rows+j)*Sight::columns+i]!=value(e,x,y)) return false;
            }
    }
    return true;
}
bool testDepthCrop() {
    rig::CropAxis a;
    if(a.set(0,1,0,1) || a.set(4,0,1,1) || a.set(4,2,2,3) || a.set(4,4,4,1) || a.set(4,4,1,0)) return false;
    for(unsigned size : {1822u,1440u,1073u,911u,487u,1u,2200u}) {
        for(unsigned x : {0u,373u,1396u,1821u}) {
            const unsigned w=1822-x;
            rig::DepthCrop crop;
            if(!crop.x.set(1822,size,x,w) || !crop.y.set(1822,size,1731,91)) return false;
            const unsigned pitch=crop.x.size+9;
            std::vector<unsigned> input(pitch*crop.y.size,~0u),output(w*91);
            for(unsigned j=0;j<crop.y.size;++j)
                for(unsigned i=0;i<crop.x.size;++i)
                    input[j*pitch+i]=(crop.y.begin+j)*size+crop.x.begin+i;
            crop.copy(output.data(),input.data(),pitch*4);
            for(unsigned j=0;j<91;++j)
                for(unsigned i=0;i<w;++i) {
                    const unsigned a0=unsigned((x+i+.5)*size/1822.);
                    const unsigned b0=unsigned((1731+j+.5)*size/1822.);
                    if(output[j*w+i]!=b0*size+a0 || a0>=size || b0>=size) return false;
                }
        }
    }
    return true;
}
std::string slurp(const fs::path& file) {
    std::ifstream in(file,std::ios::binary);
    std::ostringstream text;
    text<<in.rdbuf();
    return text.str();
}
bool testTakeFiles(const fs::path& root) {
    auto write=[](FILE* data,FILE* meta) {
        const char bytes[]={0,'\n',0x1a,'\r','\n'};
        return std::fwrite(bytes,1,sizeof bytes,data)==sizeof bytes && std::fprintf(meta,"ready\n")==6;
    };
    if(!rig::saveTake(root,"ok",write) || slurp(root/"ok.bin")!=std::string("\0\n\x1a\r\n",5) ||
       slurp(root/"ok.txt")!="ready\n" || fs::exists(root/"ok.part")) return false;
    if(rig::saveTake(root,"ok",write)) return false;
    if(rig::saveTake(root,"partial",[](FILE*,FILE*) {return false;}) || fs::exists(root/"partial.txt")) return false;
    if(rig::saveTake(root,"other",[&](FILE* data,FILE* meta) {
        std::ofstream(root/"other.txt",std::ios::binary)<<"another writer";
        return write(data,meta);
    })) return false;
    return slurp(root/"other.txt")=="another writer";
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
    if(!testOrderBoundary()) return 1;
    if(!testDepthCrop()) {std::puts("Depth did not follow the colour crop");return 1;}
    std::puts("PASS: off-centre adaptive depth crops with padded rows.");
    const fs::path dll=argv[1];
    fs::path work=argv[2];
    const int seconds=argc>3?_wtoi(argv[3]):20;
    const bool manual=argc>4;
    std::error_code ec;
    // Never recursively remove an arbitrary caller-supplied folder.
    if(fs::exists(work,ec) && !fs::is_empty(work,ec))
        work/=L"run-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(GetCurrentProcessId());
    const fs::path game=work/"game",files=game/"addons"/"GW2VR",rig=work/"rig";
    if(ec || !fs::create_directories(files,ec) || !fs::create_directories(rig,ec)) return 1;
    std::printf("RigHost working folder %s\n",work.u8string().c_str());
    if(!testTakeFiles(work/"write-check")) return 1;
    std::puts("PASS: binary takes without partial indexes or overwritten recordings.");
    SetEnvironmentVariableW(L"GW2VR_RIG_DIR",rig.c_str());
    // True VR with a simulated 1822-pixel recommendation at full render scale.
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
    if(!testSight(device.Get(),context.Get())) {std::puts("Wrong depth samples.");return 1;}
    std::puts("Paired D3D11 sight grids survived resolution changes.");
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
    control(rig,"size 1822\nscale 50\nstart now\n");
    const std::wstring gameText=game.wstring(),filesText=files.wstring();
    const gw2vr::HostStart info{sizeof(gw2vr::HostStart),gw2vr::hostAbi,swap.Get(),gameText.c_str(),filesText.c_str()};
    const int answer=start(&info);
    std::printf("GW2VR_Start answered %d.\n",answer);
    if(answer!=gw2vr::HostRunning) return 1;

    const auto began=GetTickCount64();
    bool turned=false,ok=false;
    unsigned limits=0;
    while(GetTickCount64()-began<uint64_t(seconds)*1000) {
        MSG m;
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m);
        ComPtr<ID3D11Texture2D> back;
        if(SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back)))) context->CopyResource(back.Get(),picture.Get());
        swap->Present(0,0);
        Sleep(8);
        const auto elapsed=GetTickCount64()-began;
        if(manual) continue;
        const auto status=slurp(rig/"status.txt");
        // Exercise the override through the actual command reader, render
        // thread and status report. The adapter may allow a smaller ceiling.
        auto shows=[&](unsigned wanted) {
            for(unsigned supply:{512u,768u,1024u})
                if(status.find("scenery MiB requested "+std::to_string(wanted)+", allowed "+
                       std::to_string(supply)+", active "+std::to_string(std::min(supply,wanted)))!=std::string::npos)
                    return true;
            return false;
        };
        if(limits==0 && shows(768)) {
            control(rig,"scenery-limit 512\nstats\n");
            ++limits;
        } else if(limits==1 && shows(512)) {
            control(rig,"scenery-limit 1024\nstats\n");
            ++limits;
        } else if(limits==2 && shows(1024)) {
            control(rig,"scenery-limit settings\nstats\n");
            ++limits;
        } else if(limits==3 && shows(768)) {
            const auto config=slurp(files/"settings.ini");
            if(config.empty() || config.find("sceneryMiB=512")!=std::string::npos ||
               config.find("sceneryMiB=1024")!=std::string::npos) return 1;
            ++limits;
            std::puts("PASS: both overrides honored the memory check and returned to the saved scenery setting.");
        }
        if(!turned && elapsed>5000 && limits==4) {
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
