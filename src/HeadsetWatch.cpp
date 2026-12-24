#include "HeadsetWatch.h"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <chrono>
#include <cwctype>
#include <vector>

namespace vr {
RuntimeKind HeadsetWatch::classify(const std::wstring& manifest) {
    if(manifest.empty()) return RuntimeKind::None;
    const auto slash=manifest.find_last_of(L"\\/");
    auto name=manifest.substr(slash==std::wstring::npos ? 0 : slash+1);
    std::transform(name.begin(),name.end(),name.begin(),[](wchar_t c){return wchar_t(std::towlower(c));});
    if(name.find(L"steamxr")!=name.npos) return RuntimeKind::SteamVR;
    if(name.find(L"oculus")!=name.npos) return RuntimeKind::Oculus;
    if(name.find(L"virtualdesktop")!=name.npos) return RuntimeKind::VirtualDesktop;
    return RuntimeKind::Other;
}

std::wstring HeadsetWatch::activeRuntime() {
    wchar_t text[1024]{};
    if(const auto n=GetEnvironmentVariableW(L"XR_RUNTIME_JSON",text,1024);n && n<1024) return text;
    DWORD bytes=sizeof text;
    if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Khronos\\OpenXR\\1",L"ActiveRuntime",
                    RRF_RT_REG_SZ,nullptr,text,&bytes)!=ERROR_SUCCESS) return {};
    return text;
}

HeadsetSign HeadsetWatch::judge(RuntimeKind kind,const Running& running) {
    const auto either=[&](const wchar_t* name) {return running(name)?HeadsetSign::Present:HeadsetSign::Unknown;};
    switch(kind) {
    case RuntimeKind::None: return HeadsetSign::Absent;
    // Measured: vrserver can run alone, vrcompositor follows the headset.
    case RuntimeKind::SteamVR: return running(L"vrcompositor.exe")?HeadsetSign::Present:HeadsetSign::Absent;
    // Not measured, so a missing program is no proof of a missing headset.
    case RuntimeKind::Oculus: return either(L"OculusDash.exe");
    case RuntimeKind::VirtualDesktop: return either(L"VirtualDesktop.Server.exe");
    default: return HeadsetSign::Unknown;
    }
}

void HeadsetWatch::want(bool on) {
    std::lock_guard guard(lock_);
    if(on==wanted_) return;
    wanted_=on;
    // An answer from before the pause may be hours old.
    sign_=HeadsetSign::Checking;
    if(on && !worker_.joinable()) {
        quit_=false;
        worker_=std::thread(&HeadsetWatch::run,this);
    }
    wake_.notify_all();
}

void HeadsetWatch::stop() noexcept {
    {
        std::lock_guard guard(lock_);
        quit_=true;
        wanted_=false;
    }
    wake_.notify_all();
    if(worker_.joinable()) worker_.join();
    sign_=HeadsetSign::Checking;
}

void HeadsetWatch::run() {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    std::unique_lock hold(lock_);
    while(!quit_) {
        if(!wanted_) {wake_.wait(hold);continue;}
        hold.unlock();
        auto sign=HeadsetSign::Unknown;
        try {
            std::vector<std::wstring> names;
            const HANDLE all=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
            if(all!=INVALID_HANDLE_VALUE) {
                PROCESSENTRY32W entry{sizeof(PROCESSENTRY32W)};
                for(BOOL more=Process32FirstW(all,&entry);more;more=Process32NextW(all,&entry)) names.emplace_back(entry.szExeFile);
                CloseHandle(all);
            }
            sign=judge(classify(activeRuntime()),[&](const wchar_t* name) {
                return std::any_of(names.begin(),names.end(),[&](const auto& n){return !_wcsicmp(n.c_str(),name);});
            });
        } catch(...) {}
        hold.lock();
        if(wanted_ && !quit_) sign_=sign;
        wake_.wait_for(hold,std::chrono::seconds(3));
    }
}
} // namespace vr
