#include "IconPlace.h"
#include <windows.h>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace vr {
namespace {
std::string text(const std::filesystem::path& file) {
    std::ifstream in(file,std::ios::binary);
    std::ostringstream out;
    if(in) out << in.rdbuf();
    return out.str();
}
}

IconRect iniWindow(const std::string& ini,const char* name) {
    const auto head=std::string("[Window][")+name+"]";
    auto at=ini.find(head);
    if(at==std::string::npos) return {};
    at+=head.size();
    const auto part=ini.substr(at,ini.find("\n[",at)-at);
    int x{},y{},w{},h{};
    const auto pos=part.find("Pos="),size=part.find("Size=");
    if(pos==std::string::npos || size==std::string::npos ||
       std::sscanf(part.c_str()+pos,"Pos=%d,%d",&x,&y)!=2 ||
       std::sscanf(part.c_str()+size,"Size=%d,%d",&w,&h)!=2 || w<=0 || h<=0 || w>4000 || h>4000) return {};
    return {float(x),float(y),float(w),float(h)};
}

void BarFinder::update(uint64_t now,const std::filesystem::path& addons) {
    if(now<next_) return;
    next_=now+5000;
    wchar_t name[48];
    swprintf_s(name,L"DL_NEXUS_LINK_%lu",GetCurrentProcessId());
    const HANDLE link=OpenFileMappingW(FILE_MAP_READ,FALSE,name);
    present_=link!=nullptr;
    if(!link) {bar_={};stamp_={};return;}
    CloseHandle(link);
    if(addons.empty()) return;
    std::error_code ec;
    const auto file=addons/L"Nexus"/L"imgui.ini";
    const auto stamp=std::filesystem::last_write_time(file,ec);
    if(ec || stamp==stamp_) return;
    stamp_=stamp;
    bar_=iniWindow(text(file),"QuickAccess");
}

void GameDpi::observe(const std::string& xml) noexcept {
    const auto at=xml.find("\"dpiScaling\"");
    if(at==std::string::npos)return;
    const auto end=xml.find('>',at);
    // A missing or partially rewritten option does not change the scale.
    if(end==std::string::npos || xml.find('<',at)<end)return;
    if(xml.find("Value=\"true\"",at)<end)follows_=true;
    else if(xml.find("Value=\"false\"",at)<end)follows_=false;
}
float GameDpi::sample(HWND__* window,uint64_t now) noexcept {
    const UINT dpi=window ? GetDpiForWindow(window) : 0;
    // Moving between monitors takes effect in this frame. Only reread
    // GW2's preference after a settings write, off the per-frame path.
    if(dpi>96 && now>=next_) {
        next_=now+5000;
        try {
            wchar_t base[MAX_PATH]{};
            const DWORD n=GetEnvironmentVariableW(L"APPDATA",base,MAX_PATH);
            if(n && n<MAX_PATH) {
                const auto file=std::filesystem::path(base)/L"Guild Wars 2"/L"GFXSettings.Gw2-64.exe.xml";
                std::error_code ec;
                const auto stamp=std::filesystem::last_write_time(file,ec);
                if(!ec && stamp!=stamp_) {
                    const auto xml=text(file);
                    if(!xml.empty()) {observe(xml);stamp_=stamp;}
                }
            }
        } catch(...) {} // Optional alignment only. Keep the previous size.
    }
    return scale(dpi);
}
} // namespace vr
