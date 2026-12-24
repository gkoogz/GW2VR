#pragma once
// One running GW2VR per game process, whichever way it was loaded. A second
// copy would hook the same functions and steer the same camera.
#include <windows.h>
#include <cwchar>
namespace gw2vr {
class Instance {
    HANDLE handle_{};
public:
    Instance()=default;
    Instance(const Instance&)=delete;
    Instance& operator=(const Instance&)=delete;
    // No destructor on purpose: the claim ends with release() or the process.
    bool claim() noexcept {
        if(handle_) return true;
        wchar_t name[48];
        swprintf_s(name,L"Local\\GW2VR.instance.%lu",GetCurrentProcessId());
        const HANDLE h=CreateMutexW(nullptr,FALSE,name);
        const bool taken=GetLastError()==ERROR_ALREADY_EXISTS;
        if(!h || taken) { if(h) CloseHandle(h); return false; }
        handle_=h;
        return true;
    }
    void release() noexcept { if(handle_) CloseHandle(handle_); handle_=nullptr; }
};
}
