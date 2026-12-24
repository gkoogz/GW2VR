#pragma once
// The one contract between the small loader DLL (dxgi.dll or d3d11.dll in the
// game folder) and addons\GW2VR\GW2VR.dll. Raise the number on any change.
#include <windows.h>
struct IDXGISwapChain;
namespace gw2vr {
constexpr int hostAbi=1;
struct HostStart {
    UINT size;               // sizeof(HostStart)
    int abi;                 // hostAbi of the loader
    IDXGISwapChain* swap;    // borrowed. Any real swap chain of this process will do
    const wchar_t* game;     // folder of the loader, no trailing slash
    const wchar_t* files;    // <game>\addons\GW2VR
};
enum HostResult : int { HostRefused=-1, HostRetry=0, HostRunning=1 };
using HostStartFn=int(__cdecl*)(const HostStart*);
constexpr char hostStartName[]="GW2VR_Start";
constexpr char hostAbiName[]="GW2VR_HostAbi"; // int(), exported by the loader
}
