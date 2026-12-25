#pragma once
#include <windows.h>
#include <cstdio>
#include "../host/SystemD3D.h"

namespace vr::pane {
// Windows' capture library asks for d3d11.dll by name. With another add-on
// loader in the game folder that name already belongs to the loader's own
// file, which lacks the function wanted, and no capture ever starts (error
// 8007007f, seen in the game on 25 December). For this one load the name is
// tied to the file in the system folder. Nothing else in the process changes
// and nobody's file is touched. The library stays loaded.
inline HMODULE bindSystemCapture() noexcept {
    wchar_t system[MAX_PATH+1];
    const UINT n=GetSystemDirectoryW(system,MAX_PATH);
    if(!n || n>=MAX_PATH)return nullptr;
    wchar_t path[MAX_PATH+32];
    swprintf_s(path,L"%s\\GraphicsCapture.dll",system);
    if(!gw2vr::systemModule(L"d3d11.dll"))return nullptr;
    wchar_t folder[MAX_PATH+1],file[MAX_PATH+1];
    if(!GetTempPathW(MAX_PATH,folder) || !GetTempFileNameW(folder,L"gvr",0,file))return nullptr;
    char text[1200];
    const int length=sprintf_s(text,"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
        "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">\r\n"
        "<assemblyIdentity type=\"win32\" name=\"GW2VR.Capture\" version=\"1.0.0.0\"/>\r\n"
        "<file name=\"d3d11.dll\" loadFrom=\"%%SystemRoot%%\\system32\\d3d11.dll\"/>\r\n</assembly>");
    HMODULE result{};
    const HANDLE out=CreateFileW(file,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_TEMPORARY,nullptr);
    if(out!=INVALID_HANDLE_VALUE) {
        DWORD written{};
        const bool ok=WriteFile(out,text,DWORD(length),&written,nullptr) && written==DWORD(length);
        CloseHandle(out);
        ACTCTXW c{sizeof c};
        c.lpSource=file;
        const HANDLE context=ok?CreateActCtxW(&c):INVALID_HANDLE_VALUE;
        ULONG_PTR cookie{};
        if(context!=INVALID_HANDLE_VALUE) {
            if(ActivateActCtx(context,&cookie)) {
                result=LoadLibraryW(path);
                DeactivateActCtx(0,cookie);
            }
            ReleaseActCtx(context);
        }
    }
    DeleteFileW(file);
    return result;
}
}
