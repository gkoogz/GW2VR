// A tiny stand-in DLL. It has the exports and version texts setup looks at and
// does nothing else. Used by the tests and until the real files are built.
#include <windows.h>
#ifdef STUB_HOST
extern "C" __declspec(dllexport) int GW2VR_HostAbi() { return 1; }
extern "C" __declspec(dllexport) HRESULT CreateDXGIFactory1(REFIID,void**) { return E_NOTIMPL; }
#endif
#ifdef STUB_CORE
extern "C" __declspec(dllexport) int GW2VR_Start(const void*) { return 0; }
extern "C" __declspec(dllexport) void GW2VR_Stop() {}
#endif
#ifdef STUB_ADDON
extern "C" __declspec(dllexport) const void* GetAddonDef() { return STUB_ADDON; }
#endif
extern "C" BOOL WINAPI DllMain(HINSTANCE,DWORD,LPVOID) { return TRUE; }
