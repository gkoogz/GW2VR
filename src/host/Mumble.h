#pragma once
// The game's own shared page with the camera and character position, and the
// two facts the add-on derives from it: in the world, and on the move.
#include <windows.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>
namespace gw2vr {
constexpr size_t mumbleBytes=5460;
// "-mumble name" picks another page, "-mumble 0" switches it off.
inline std::wstring mumbleName(const wchar_t* command) {
    std::wstring name=L"MumbleLink";
    if(!command) return name;
    const std::wstring all=command;
    for(size_t at=0;(at=all.find_first_of(L"-/",at))!=all.npos;++at) {
        if(at && all[at-1]!=L' ' && all[at-1]!=L'\t') continue;
        if(_wcsnicmp(all.c_str()+at+1,L"mumble",6)) continue;
        size_t from=at+7;
        if(from>=all.size() || (all[from]!=L' ' && all[from]!=L'\t')) continue;
        from=all.find_first_not_of(L" \t",from);
        if(from==all.npos) break;
        const bool quoted=all[from]==L'"';
        if(quoted) ++from;
        const size_t end=all.find_first_of(quoted?L"\"":L" \t",from);
        return all.substr(from,end==all.npos?end:end-from);
    }
    return name;
}
class Presence {
    uint32_t tick_{};
    float at_[3]{};
    uint64_t changed_{},moved_{};
    bool known_{};
public:
    bool gameplay{},moving{};
    // The page counts up while the player is in the world. Loading screens and
    // character selection leave it still. Another game copy may share the
    // page, then the process number is not ours.
    void sample(const void* page,uint32_t pid,uint64_t now) noexcept {
        const auto* p=static_cast<const std::byte*>(page);
        uint32_t tick{},owner{};
        float at[3]{};
        std::memcpy(&tick,p+4,4);
        std::memcpy(at,p+8,12);
        std::memcpy(&owner,p+1108+80,4);
        if(owner!=pid) { *this={}; return; }
        if(tick!=tick_) {
            if(known_) {
                const float x=at[0]-at_[0],y=at[1]-at_[1],z=at[2]-at_[2];
                if(std::sqrt(x*x+y*y+z*z)>.01f) moved_=now;
                changed_=now;
            }
            known_=true;
            tick_=tick;
            std::memcpy(at_,at,sizeof at);
        }
        gameplay=changed_ && now-changed_<250;
        moving=gameplay && moved_ && now-moved_<100;
    }
};
class MumblePage {
    HANDLE mapping_{};
    void* view_{};
    alignas(16) std::byte blank_[8192]{}; // a harmless page, because callers do not check
public:
    void open(const wchar_t* command) noexcept try {
        const auto name=mumbleName(command);
        if(view_ || name==L"0" || name.empty()) return;
        // Creates the page when we are first. The game writes to it either way.
        mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,DWORD(mumbleBytes),name.c_str());
        if(mapping_) view_=MapViewOfFile(mapping_,FILE_MAP_ALL_ACCESS,0,0,mumbleBytes);
    } catch(...) {}
    bool live() const noexcept { return view_!=nullptr; }
    void* data() noexcept { return view_?view_:blank_; }
};
}
