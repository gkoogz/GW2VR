// The small loader that sits in the game folder as dxgi.dll, d3d11.dll or
// d3d11_chainload.dll. It passes every call on to Windows, or first to an
// add-on that was there before us, and starts GW2VR when the game creates its
// first swap chain. Nothing here may stop the game from running: when GW2VR is
// missing, switched off or fails, only the forwarding remains.
//
// Imports KERNEL32 only. DllMain does nothing but remember the module, and the
// forwarding code takes no lock, because Windows may call an export while it
// holds its own loader lock.
#include "Entry.h"
#include <d3d11.h>
#include <dxgi1_3.h>
#include <cstdio>
#include <cwchar>
#include <cstring>

namespace {
using namespace gw2vr;
enum Owner : BYTE { Dxgi, D3d11 };
struct Name { const char* text; Owner owner; };
#define GW2VR_NAME(index,text,owner) {#text,owner},
constexpr Name names[]={
#include "ProxyNames.inl"
};
#undef GW2VR_NAME
constexpr int count=int(sizeof(names)/sizeof(*names));
constexpr unsigned nativeCount(Owner owner) {
    unsigned n=0;
    for(const auto& id:names)if(id.owner==owner)++n;
    return n;
}
constexpr unsigned reserved=nativeCount(D3d11);
static_assert(reserved>=nativeCount(Dxgi));
#define GW2VR_NAME(index,text,owner) constexpr int at_##text=index;
#include "ProxyNames.inl"
#undef GW2VR_NAME

HMODULE self{};
__declspec(thread) int depth{}; // inside another add-on's version of the same call

HRESULT WINAPI missing() { return E_NOTIMPL; }

struct Place {
    wchar_t folder[MAX_PATH]{},stem[64]{};
    Owner role=D3d11;
    bool valid{};
};
// Depends on nothing but our own file name, so two threads may both do it.
Place find() {
    Place p;
    wchar_t path[MAX_PATH];
    const DWORD n=GetModuleFileNameW(self,path,MAX_PATH);
    if(!n || n>=MAX_PATH) return p;
    wchar_t* slash=wcsrchr(path,L'\\');
    if(!slash) return p;
    *slash=0;
    wcscpy_s(p.folder,path);
    if(wcslen(slash+1)>=64) return p;
    wcscpy_s(p.stem,slash+1);
    if(auto* dot=wcsrchr(p.stem,L'.')) *dot=0;
    if(!_wcsnicmp(p.stem,L"dxgi",4)) p.role=Dxgi;
    p.valid=true;
    return p;
}
const Place& place() {
    static Place known;
    static volatile LONG ready=0; // 1 writing, 2 done. Losers work on their own copy.
    __declspec(thread) static Place mine;
    if(ready==2) return known;
    mine=find();
    if(InterlockedCompareExchange(&ready,1,0)==0) { known=mine; InterlockedExchange(&ready,2); return known; }
    return mine;
}

HMODULE systemOriginal() {
    static HMODULE module=nullptr;
    if(module) return module;
    wchar_t path[MAX_PATH+16];
    const UINT n=GetSystemDirectoryW(path,MAX_PATH);
    if(!n || n>=MAX_PATH) return nullptr;
    wcscpy_s(path+n,16,place().role==Dxgi?L"\\dxgi.dll":L"\\d3d11.dll");
    const HMODULE found=LoadLibraryExW(path,nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);
    if(found!=self) module=found;
    return module;
}
// The add-on that used our file name before the installer moved it aside.
HMODULE next() {
    static volatile LONG state=0; // 0 unknown, 1 loading, 2 known
    static HMODULE module=nullptr;
    if(state==2) return module;
    if(InterlockedCompareExchange(&state,1,0)!=0) return nullptr; // someone else is loading it
    const auto& p=place();
    wchar_t path[MAX_PATH+96];
    swprintf_s(path,L"%ls\\%ls_gw2vr_next.dll",p.folder,p.stem);
    if(p.valid && GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES) {
        ++depth;
        const HMODULE found=LoadLibraryExW(path,nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);
        --depth;
        if(found && found!=self && !GetProcAddress(found,hostAbiName)) module=found; // never chain to ourselves
    }
    InterlockedExchange(&state,2);
    return module;
}
void* fromSystem(int index) {
    if(names[index].owner!=place().role) return nullptr;
    const HMODULE module=systemOriginal();
    return module?reinterpret_cast<void*>(GetProcAddress(module,names[index].text)):nullptr;
}
void* target(int index) {
    if(names[index].owner!=place().role) return nullptr;
    if(!depth) if(const HMODULE module=next())
        if(auto* f=GetProcAddress(module,names[index].text)) return reinterpret_cast<void*>(f);
    return fromSystem(index);
}

// A named export cannot have two ordinals. On Windows 10 DXGI number
// 18 is GetDebugInterface1. On newer Windows 11 it is DisableVBlank-
// Virtualization. d3d11 has a completely different table. Resolve numbers
// against the Windows library actually in use, then call the exact same
// named entry as an ordinary import, including the normal add-on chain.
// Only the already-loaded system image supplies the table. Never infer
// a name by address (several Windows functions can share one address).
void* byNumber(unsigned number) noexcept {
    const auto owner=place().role;
    if(!number || number>nativeCount(owner))return nullptr;
    const auto module=systemOriginal();
    if(!module)return nullptr;
    const auto base=reinterpret_cast<const BYTE*>(module);
    const auto& nt=*reinterpret_cast<const IMAGE_NT_HEADERS*>(base+
        reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto& dir=nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if(!dir.VirtualAddress || dir.Size<sizeof(IMAGE_EXPORT_DIRECTORY))return nullptr;
    const auto& ex=*reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base+dir.VirtualAddress);
    if(number<ex.Base || number-ex.Base>=ex.NumberOfFunctions || !ex.AddressOfNameOrdinals || !ex.AddressOfNames)
        return nullptr;
    const auto indices=reinterpret_cast<const WORD*>(base+ex.AddressOfNameOrdinals);
    const auto strings=reinterpret_cast<const DWORD*>(base+ex.AddressOfNames);
    for(DWORD j=0;j<ex.NumberOfNames;++j) {
        if(indices[j]!=number-ex.Base)continue;
        const auto label=reinterpret_cast<const char*>(base+strings[j]);
        for(const auto& id:names)if(id.owner==owner && std::strcmp(id.text,label)==0)
            return reinterpret_cast<void*>(GetProcAddress(self,id.text));
        return nullptr;
    }
    return nullptr;
}

// ---- Starting GW2VR

bool rightProgram() {
#ifdef GW2VR_ANY_PROGRAM // the test build of this loader, never shipped
    return true;
#else
    wchar_t path[MAX_PATH];
    const DWORD n=GetModuleFileNameW(nullptr,path,MAX_PATH);
    const wchar_t* name=n && n<MAX_PATH?wcsrchr(path,L'\\'):nullptr;
    return name && !_wcsicmp(name+1,L"Gw2-64.exe");
#endif
}
void note(const char* text) {
    wchar_t path[MAX_PATH+48];
    swprintf_s(path,L"%ls\\addons\\GW2VR\\GW2VR.log",place().folder);
    const HANDLE file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,0,nullptr);
    if(file==INVALID_HANDLE_VALUE) return; // no GW2VR folder, nothing to report to
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[300];
    const int n=sprintf_s(line,"%04u-%02u-%02u %02u:%02u:%02u.%03u  [Loader]           [WARNING]   %s\r\n",
        t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,text);
    DWORD written;
    if(n>0) WriteFile(file,line,DWORD(n),&written,nullptr);
    CloseHandle(file);
}
bool wanted() {
    static volatile LONG state=0; // 0 unknown, 1 no, 2 yes
    if(state) return state==2;
    bool yes=false;
    const auto& p=place();
    if(p.valid && rightProgram()) {
        wchar_t path[MAX_PATH+48];
        swprintf_s(path,L"%ls\\addons\\GW2VR\\disabled",p.folder);
        const bool off=GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES;
        swprintf_s(path,L"%ls\\addons\\GW2VR\\GW2VR.dll",p.folder);
        yes=!off && GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES;
        if(!off && !yes) {
            swprintf_s(path,L"%ls\\addons\\GW2VR",p.folder);
            if(GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES)
                note("GW2VR.dll is missing. The game runs without VR. Run the GW2VR installer again.");
        }
    }
    InterlockedExchange(&state,yes?2:1);
    return yes;
}
int guarded(HostStartFn start,const HostStart* info) {
    __try { return start(info); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return HostRefused; }
}
HMODULE guardedLoad(const wchar_t* path) {
    __try { return LoadLibraryExW(path,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
// The game has just created a swap chain. This is an ordinary call from the
// game, so libraries may be loaded, and every d3d11.dll it uses is in place.
void onSwapChain(IDXGISwapChain* swap) {
    static volatile LONG state=0; // 0 waiting, 1 busy, 2 finished
    static HostStartFn start=nullptr;
    static int tries=0;
    if(!swap || !wanted() || InterlockedCompareExchange(&state,1,0)!=0) return;
    const DWORD error=GetLastError();
    const auto& p=place();
    wchar_t files[MAX_PATH+32],path[MAX_PATH+48];
    swprintf_s(files,L"%ls\\addons\\GW2VR",p.folder);
    LONG after=2;
    if(!start) {
        swprintf_s(path,L"%ls\\GW2VR.dll",files);
        DWORD mode=0;
        SetThreadErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX,&mode);
        const HMODULE module=guardedLoad(path);
        const DWORD why=module?0:GetLastError();
        SetThreadErrorMode(mode,nullptr);
        if(module) start=reinterpret_cast<HostStartFn>(GetProcAddress(module,hostStartName));
        if(!start) {
            char text[120];
            sprintf_s(text,"GW2VR.dll could not be loaded (error %lu). The game runs without VR.",why);
            note(text);
        }
    }
    if(start) {
        const HostStart info{sizeof(HostStart),hostAbi,swap,p.folder,files};
        const int result=guarded(start,&info);
        if(result==HostRetry && ++tries<20) after=0;
        else if(result!=HostRunning) note("GW2VR did not start. The game runs without VR.");
    }
    InterlockedExchange(&state,after);
    SetLastError(error);
}

// ---- Seeing the first swap chain
//
// Every DXGI factory shares its method table with the others of its kind. Two
// entries point here until the process ends. The previous entries are always
// called, so another add-on's patch keeps working.

using CreateSwap=HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*,IUnknown*,DXGI_SWAP_CHAIN_DESC*,IDXGISwapChain**);
using CreateForWindow=HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*,IUnknown*,HWND,const DXGI_SWAP_CHAIN_DESC1*,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*,IDXGIOutput*,IDXGISwapChain1**);
struct Patch { void** slot; void* before; };
Patch swaps[8]{},windows[8]{};
volatile LONG patching=0;

void* previous(const Patch (&list)[8],void** slot) {
    void* any=nullptr;
    for(const auto& p:list) {
        if(p.slot==slot) return p.before;
        if(!any) any=p.before;
    }
    return any;
}
void patch(Patch (&list)[8],void** slot,void* ours) {
    if(*slot==ours) return;
    for(auto& p:list) {
        if(p.slot==slot) return; // someone replaced our entry. Theirs calls ours.
        if(p.slot) continue;
        DWORD protect;
        if(!VirtualProtect(slot,sizeof(void*),PAGE_READWRITE,&protect)) return;
        p.before=*slot;
        MemoryBarrier();
        p.slot=slot;
        InterlockedExchangePointer(slot,ours);
        VirtualProtect(slot,sizeof(void*),protect,&protect);
        return;
    }
}
HRESULT STDMETHODCALLTYPE createSwap(IDXGIFactory* f,IUnknown* device,DXGI_SWAP_CHAIN_DESC* d,IDXGISwapChain** out) {
    const auto before=reinterpret_cast<CreateSwap>(previous(swaps,*reinterpret_cast<void***>(f)+10));
    if(!before) return E_FAIL;
    const HRESULT hr=before(f,device,d,out);
    if(SUCCEEDED(hr) && out) onSwapChain(*out);
    return hr;
}
HRESULT STDMETHODCALLTYPE createForWindow(IDXGIFactory2* f,IUnknown* device,HWND w,const DXGI_SWAP_CHAIN_DESC1* d,
                                          const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* full,IDXGIOutput* output,IDXGISwapChain1** out) {
    const auto before=reinterpret_cast<CreateForWindow>(previous(windows,*reinterpret_cast<void***>(f)+15));
    if(!before) return E_FAIL;
    const HRESULT hr=before(f,device,w,d,full,output,out);
    if(SUCCEEDED(hr) && out) onSwapChain(*out);
    return hr;
}
void watchFactory(IUnknown* any) {
    if(!any || !wanted() || InterlockedCompareExchange(&patching,1,0)!=0) return;
    // The table outlives a caller that loads us, looks around and lets us go.
    static bool pinned=false;
    HMODULE module;
    if(!pinned) pinned=GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN|GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
        reinterpret_cast<const wchar_t*>(&createSwap),&module)!=FALSE;
    if(!pinned) { InterlockedExchange(&patching,0); return; }
    IDXGIFactory* one=nullptr;
    if(SUCCEEDED(any->QueryInterface(__uuidof(IDXGIFactory),reinterpret_cast<void**>(&one))) && one) {
        patch(swaps,*reinterpret_cast<void***>(one)+10,reinterpret_cast<void*>(&createSwap));
        one->Release();
    }
    IDXGIFactory2* two=nullptr;
    if(SUCCEEDED(any->QueryInterface(__uuidof(IDXGIFactory2),reinterpret_cast<void**>(&two))) && two) {
        // The same object can answer with a second table. Watch both.
        patch(swaps,*reinterpret_cast<void***>(two)+10,reinterpret_cast<void*>(&createSwap));
        patch(windows,*reinterpret_cast<void***>(two)+15,reinterpret_cast<void*>(&createForWindow));
        two->Release();
    }
    InterlockedExchange(&patching,0);
}
void watchDevice(ID3D11Device* device) {
    if(!device || !wanted()) return;
    IDXGIDevice* dxgi=nullptr;
    if(FAILED(device->QueryInterface(__uuidof(IDXGIDevice),reinterpret_cast<void**>(&dxgi))) || !dxgi) return;
    IDXGIAdapter* adapter=nullptr;
    IDXGIFactory* factory=nullptr;
    if(SUCCEEDED(dxgi->GetAdapter(&adapter)) && adapter) {
        if(SUCCEEDED(adapter->GetParent(__uuidof(IDXGIFactory),reinterpret_cast<void**>(&factory))) && factory) {
            watchFactory(factory);
            factory->Release();
        }
        adapter->Release();
    }
    dxgi->Release();
}
struct Inside { Inside() {++depth;} ~Inside() {--depth;} };
template<class F,class... A> HRESULT forward(int index,A... args) {
    const auto call=reinterpret_cast<F>(target(index));
    if(!call) return E_NOTIMPL;
    const Inside scope;
    return call(args...);
}
} // namespace

// Called by the small stubs in ProxyStubs.asm the first time a name is used.
extern "C" void* gw2vrSlots[count+reserved]{};
extern "C" void* gw2vrResolve(unsigned index) {
    const DWORD error=GetLastError();
    if(index>=count+reserved)return reinterpret_cast<void*>(&missing);
    void* f=index<unsigned(count)?fromSystem(int(index)):byNumber(index-count+1);
    if(!f) f=reinterpret_cast<void*>(&missing);
    InterlockedExchangePointer(&gw2vrSlots[index],f);
    SetLastError(error);
    return f;
}

extern "C" int __cdecl GW2VR_HostAbi() { return hostAbi; }

extern "C" HRESULT WINAPI proxy_CreateDXGIFactory(REFIID id,void** out) {
    const HRESULT hr=forward<HRESULT(WINAPI*)(REFIID,void**)>(at_CreateDXGIFactory,id,out);
    if(SUCCEEDED(hr) && out && !depth) watchFactory(static_cast<IUnknown*>(*out));
    return hr;
}
extern "C" HRESULT WINAPI proxy_CreateDXGIFactory1(REFIID id,void** out) {
    const HRESULT hr=forward<HRESULT(WINAPI*)(REFIID,void**)>(at_CreateDXGIFactory1,id,out);
    if(SUCCEEDED(hr) && out && !depth) watchFactory(static_cast<IUnknown*>(*out));
    return hr;
}
extern "C" HRESULT WINAPI proxy_CreateDXGIFactory2(UINT flags,REFIID id,void** out) {
    const HRESULT hr=forward<HRESULT(WINAPI*)(UINT,REFIID,void**)>(at_CreateDXGIFactory2,flags,id,out);
    if(SUCCEEDED(hr) && out && !depth) watchFactory(static_cast<IUnknown*>(*out));
    return hr;
}
extern "C" HRESULT WINAPI proxy_DXGIGetDebugInterface1(UINT flags,REFIID id,void** out) {
    return forward<HRESULT(WINAPI*)(UINT,REFIID,void**)>(at_DXGIGetDebugInterface1,flags,id,out);
}
extern "C" HRESULT WINAPI proxy_DXGIDeclareAdapterRemovalSupport() {
    return forward<HRESULT(WINAPI*)()>(at_DXGIDeclareAdapterRemovalSupport);
}
extern "C" HRESULT WINAPI proxy_D3D11CreateDevice(IDXGIAdapter* adapter,D3D_DRIVER_TYPE type,HMODULE software,UINT flags,
        const D3D_FEATURE_LEVEL* levels,UINT n,UINT sdk,ID3D11Device** device,D3D_FEATURE_LEVEL* level,ID3D11DeviceContext** context) {
    const HRESULT hr=forward<PFN_D3D11_CREATE_DEVICE>(at_D3D11CreateDevice,adapter,type,software,flags,levels,n,sdk,device,level,context);
    if(SUCCEEDED(hr) && device && !depth) watchDevice(*device);
    return hr;
}
extern "C" HRESULT WINAPI proxy_D3D11CreateDeviceAndSwapChain(IDXGIAdapter* adapter,D3D_DRIVER_TYPE type,HMODULE software,UINT flags,
        const D3D_FEATURE_LEVEL* levels,UINT n,UINT sdk,const DXGI_SWAP_CHAIN_DESC* desc,IDXGISwapChain** swap,
        ID3D11Device** device,D3D_FEATURE_LEVEL* level,ID3D11DeviceContext** context) {
    const HRESULT hr=forward<PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN>(at_D3D11CreateDeviceAndSwapChain,
        adapter,type,software,flags,levels,n,sdk,desc,swap,device,level,context);
    if(SUCCEEDED(hr) && !depth) {
        if(device) watchDevice(*device);
        if(swap) onSwapChain(*swap);
    }
    return hr;
}

// DisableThreadLibraryCalls stays out: the static runtime wants the calls.
BOOL WINAPI DllMain(HINSTANCE module,DWORD reason,void*) {
    if(reason==DLL_PROCESS_ATTACH) self=module;
    return TRUE;
}
