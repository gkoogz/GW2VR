// Another add-on's DLL in the game folder. It counts calls, passes d3d11 on to
// a d3d11_chainload.dll beside it or to Windows, and as a chained dxgi.dll it
// asks for "dxgi.dll" by name again, which must not go round in circles. It
// also brings a MinHook of its own, as other add-ons do.
#include <MinHook.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <cwchar>
namespace {
HMODULE self{};
volatile LONG calls{};
HMODULE system(const wchar_t* name) {
    wchar_t p[MAX_PATH];
    GetSystemDirectoryW(p,MAX_PATH);
    wcscat_s(p,L"\\");
    wcscat_s(p,name);
    return LoadLibraryW(p);
}
HMODULE below() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(self,p,MAX_PATH);
    *(wcsrchr(p,L'\\')+1)=0;
    wcscat_s(p,L"d3d11_chainload.dll");
    if(GetFileAttributesW(p)!=INVALID_FILE_ATTRIBUTES) if(auto* m=LoadLibraryW(p)) return m;
    return system(L"d3d11.dll");
}
}
#pragma comment(linker,"/EXPORT:D3D11CreateDevice=OtherCreateDevice")
#pragma comment(linker,"/EXPORT:D3D11CreateDeviceAndSwapChain=OtherCreateDeviceAndSwapChain")
#pragma comment(linker,"/EXPORT:CreateDXGIFactory1=OtherCreateDXGIFactory1")
extern "C" HRESULT WINAPI OtherCreateDevice(IDXGIAdapter* a,D3D_DRIVER_TYPE t,HMODULE m,UINT f,const D3D_FEATURE_LEVEL* l,UINT n,UINT v,
        ID3D11Device** d,D3D_FEATURE_LEVEL* o,ID3D11DeviceContext** c) {
    InterlockedIncrement(&calls);
    return reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(below(),"D3D11CreateDevice"))(a,t,m,f,l,n,v,d,o,c);
}
extern "C" HRESULT WINAPI OtherCreateDeviceAndSwapChain(IDXGIAdapter* a,D3D_DRIVER_TYPE t,HMODULE m,UINT f,const D3D_FEATURE_LEVEL* l,UINT n,
        UINT v,const DXGI_SWAP_CHAIN_DESC* s,IDXGISwapChain** w,ID3D11Device** d,D3D_FEATURE_LEVEL* o,ID3D11DeviceContext** c) {
    InterlockedIncrement(&calls);
    return reinterpret_cast<PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN>(GetProcAddress(below(),"D3D11CreateDeviceAndSwapChain"))(a,t,m,f,l,n,v,s,w,d,o,c);
}
extern "C" HRESULT WINAPI OtherCreateDXGIFactory1(REFIID id,void** out) {
    if(InterlockedIncrement(&calls)>50) return E_FAIL; // going round in circles
    const HMODULE again=LoadLibraryA("dxgi.dll");
    return reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(GetProcAddress(again,"CreateDXGIFactory1"))(id,out);
}
extern "C" __declspec(dllexport) int OtherCalls() { return int(calls); }
extern "C" __declspec(dllexport) int OtherHook(void* target,void* detour,void** original) {
    MH_Initialize();
    return MH_CreateHook(target,detour,original);
}
extern "C" __declspec(dllexport) int OtherSwitch(void* target,bool on) { return on?MH_EnableHook(target):MH_DisableHook(target); }
extern "C" __declspec(dllexport) int OtherUnhook(void* target) { return MH_RemoveHook(target); }
BOOL WINAPI DllMain(HINSTANCE m,DWORD why,void*) { if(why==DLL_PROCESS_ATTACH) self=m; return TRUE; }
