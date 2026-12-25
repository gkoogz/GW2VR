// Window capture in a process where a d3d11.dll that is not Windows' own was
// loaded first, as in a game folder with an add-on loader.
#include "panes/SystemCapture.h"
#include "host/SystemD3D.h"
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
#include <string>
using Microsoft::WRL::ComPtr;
static HRESULT ask() {
    HSTRING_HEADER header;HSTRING h{};
    const wchar_t* name=RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureItem;
    ComPtr<IGraphicsCaptureItemInterop> items;
    const HRESULT hr=WindowsCreateStringReference(name,UINT32(wcslen(name)),&header,&h);
    return FAILED(hr)?hr:RoGetActivationFactory(h,IID_PPV_ARGS(&items));
}
int wmain(int argc,wchar_t** argv) {
    const bool cure=argc>1 && !wcscmp(argv[1],L"--cure");
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr,path,MAX_PATH);
    std::wstring folder(path);folder.resize(folder.rfind(L'\\')+1);
    if(!LoadLibraryW((folder+L"fakeloader\\d3d11.dll").c_str())) {std::puts("FAILED: the stand-in is missing");return 1;}
    gw2vr::systemModule(L"d3d11.dll");
    if(FAILED(RoInitialize(RO_INIT_MULTITHREADED)))return 1;
    if(cure)vr::pane::bindSystemCapture();
    const HRESULT hr=ask();
    std::printf("%s: %08lx\n",cure?"with the cure":"as it was",static_cast<unsigned long>(hr));
    return cure?(SUCCEEDED(hr)?0:1):(hr==HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND)?0:1);
}
