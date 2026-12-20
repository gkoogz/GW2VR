#pragma once
#include <d3d11.h>
#include <cstring>
#include <stdexcept>

// Standalone tests only. Never fall back from a requested software run to
// the physical adapter. Bound the process as well as the WARP device since
// a test can start a second device on the matching OpenXR adapter.
namespace vr::test {
inline bool software(int argc,char** argv) {
    if(argc==1) return false;
    if(argc!=2 || std::strcmp(argv[1],"--warp")!=0)
        throw std::runtime_error("Expected no arguments or --warp");
    DWORD_PTR process{},system{};
    if(!GetProcessAffinityMask(GetCurrentProcess(),&process,&system) || !process ||
       !SetProcessAffinityMask(GetCurrentProcess(),process&(~process+1)))
        throw std::runtime_error("Cannot limit the software test process to one core");
    return true;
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
