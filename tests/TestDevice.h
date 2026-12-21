#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
#include <stdexcept>

// Standalone tests only. Never fall back from a requested software run to
// the physical adapter. Bound the process as well as the WARP device since
// a test can start a second device on the matching OpenXR adapter.
namespace vr::test {
inline bool software(int argc,char** argv,bool pairedDevices=false) {
    if(argc==1) return false;
    if(argc!=2 || std::strcmp(argv[1],"--warp")!=0)
        throw std::runtime_error("Expected no arguments or --warp");
    DWORD_PTR process{},system{};
    if(!GetProcessAffinityMask(GetCurrentProcess(),&process,&system) || !process)
        throw std::runtime_error("Cannot read software test affinity");
    // In the end-to-end test both WARP devices submit work continuously.
    // Give the host and the XR worker one logical processor each where
    // available. Never expand the process's original affinity mask.
    DWORD_PTR mask=process&(~process+1);
    const auto other=process^mask;
    if(pairedDevices && other) mask|=other&(~other+1);
    if(!SetProcessAffinityMask(GetCurrentProcess(),mask))
        throw std::runtime_error("Cannot limit the software test process");
    return true;
}
inline bool hardware(ID3D11Device* gpu) {
    if(!gpu || gpu->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0) return false;
    // A sandbox can expose a software adapter even when vGPU was requested.
    Microsoft::WRL::ComPtr<IDXGIDevice> dx;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> details;
    DXGI_ADAPTER_DESC1 d{};
    if(FAILED(gpu->QueryInterface(IID_PPV_ARGS(&dx))) || FAILED(dx->GetAdapter(&adapter)) ||
       FAILED(adapter.As(&details)) || FAILED(details->GetDesc1(&d))) return false;
    std::printf("D3D11 adapter %ls, feature level 0x%04X, software %u.\n",
                d.Description,UINT(gpu->GetFeatureLevel()),unsigned(bool(d.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)));
    return !(d.Flags&DXGI_ADAPTER_FLAG_SOFTWARE);
}
inline bool create(bool warp,IDXGIAdapter* adapter,UINT flags,ID3D11Device** gpu,
                   ID3D11DeviceContext** ctx) {
    auto type=adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;
    if(warp) {
        adapter=nullptr;
        type=D3D_DRIVER_TYPE_WARP;
        flags|=D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
    }
    return SUCCEEDED(D3D11CreateDevice(adapter,type,nullptr,flags,nullptr,0,D3D11_SDK_VERSION,gpu,nullptr,ctx));
}
}
