#pragma once
#ifdef GW2VR_RIG
#include "LiveSwitch.h"
#include <windows.h>
#include <filesystem>
#include <cstdio>
#include <share.h>
#include <string>

namespace vr::rigfiles {
namespace fs=std::filesystem;
inline LiveSwitch detail{"rig-detail",false};
inline LiveSwitch casts{"cast-trace",false};

// Keep the session in a directory we created ourselves. On a name
// collision never reuse an existing directory, even if it looks empty.
inline fs::path create(const fs::path& root,const std::wstring& stamp) noexcept {
    try {
        if(root.empty() || !root.is_absolute() || stamp.empty()) return {};
        if(stamp==L"." || stamp==L".." || fs::path(stamp).filename()!=stamp)return {};
        const auto dir=root/L"diagnostics";
        std::error_code ec;
        fs::create_directories(dir,ec);
        if(ec) return {};
        for(unsigned i=0;i<100;++i) {
            auto candidate=dir/(stamp+(i?L"-"+std::to_wstring(i):L""));
            if(!fs::create_directory(candidate,ec)) {if(ec)return {};continue;}
            for(const auto section:{L"outline",L"light",L"skydump"})
                if(!fs::create_directory(candidate/section,ec)) return {};
            return candidate;
        }
    } catch(...) {}
    return {};
}

struct Session {
    fs::path base,output;
    Session() noexcept {
        try {
            wchar_t path[MAX_PATH]{};
            auto n=GetEnvironmentVariableW(L"GW2VR_RIG_DIR",path,MAX_PATH);
            if(n && n<MAX_PATH)base=path;
            else {
                n=GetEnvironmentVariableW(L"LOCALAPPDATA",path,MAX_PATH);
                if(!n || n>=MAX_PATH) return;
                base=fs::path(path)/L"GW2VR"/L"DeskRig";
            }
            SYSTEMTIME t{};GetSystemTime(&t);
            wchar_t stamp[72]{};
            swprintf_s(stamp,L"%04u%02u%02u-%02u%02u%02u-%lu",unsigned(t.wYear),unsigned(t.wMonth),
                       unsigned(t.wDay),unsigned(t.wHour),unsigned(t.wMinute),unsigned(t.wSecond),GetCurrentProcessId());
            output=create(base,stamp);
        } catch(...) {}
    }
};
inline const Session& session() noexcept {
    static const Session current;
    return current;
}
inline fs::path local(const fs::path& base,const char* name) noexcept {
    try {
        if(base.empty() || !base.is_absolute() || !name || !*name) return {};
        const fs::path leaf(name);
        if(leaf.has_root_path())return {};
        for(const auto& part:leaf)if(part==L"..")return {};
        return base/leaf;
    } catch(...) {return {};}
}
inline bool directory(const std::string& name) noexcept {
    try {
        const auto path=local(session().output,name.c_str());
        std::error_code ec;
        return !path.empty() && fs::create_directory(path,ec);
    } catch(...) {return false;}
}
// All filenames and modes passed by the developer instrumentation are ASCII.
inline int open(FILE** file,const char* name,const wchar_t* mode) noexcept {
    *file=nullptr;
    const auto path=local(*mode==L'r'?session().base:session().output,name);
    if(path.empty())return -1;
    *file=_wfsopen(path.c_str(),mode,_SH_DENYNO);
    return *file?0:-1;
}
inline FILE* append(const char* name) noexcept {
    FILE* file=nullptr;
    if(detail.on())open(&file,name,L"a");
    return file;
}
}
#endif
