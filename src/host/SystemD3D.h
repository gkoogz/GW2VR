#pragma once
// Private devices must come from Windows itself. Importing d3d11.dll by name
// inside the game would call whatever loader sits in the game folder again.
#include <d3d11.h>
#include <cwchar>
namespace gw2vr {
inline HMODULE systemModule(const wchar_t* name) noexcept {
    wchar_t path[MAX_PATH+32];
    const UINT n=GetSystemDirectoryW(path,MAX_PATH);
    if(!n || n>=MAX_PATH || wcslen(name)>30) return nullptr;
    path[n]=L'\\';
    wcscpy_s(path+n+1,MAX_PATH+31-n,name);
    return LoadLibraryExW(path,nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);
}
inline HRESULT createSystemDevice(IDXGIAdapter* adapter,D3D_DRIVER_TYPE type,UINT flags,const D3D_FEATURE_LEVEL* levels,
                                  UINT count,ID3D11Device** device,D3D_FEATURE_LEVEL* level,ID3D11DeviceContext** context) noexcept {
    static const auto create=[]{
        const auto module=systemModule(L"d3d11.dll");
        return reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(module?reinterpret_cast<void*>(GetProcAddress(module,"D3D11CreateDevice")):nullptr);
    }();
    return create?create(adapter,type,nullptr,flags,levels,count,D3D11_SDK_VERSION,device,level,context):E_NOINTERFACE;
}
}
