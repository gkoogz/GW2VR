#pragma once
#include "Core.h"
#include "Probe.h"
#include <cstdio>
#include <fstream>
#include <tuple>

// Synthetic game folders for the setup tests. Never point these at a real one.
namespace fixture {
namespace fs=std::filesystem;
inline int failures{};
#define CHECK(x) do { if(!(x)) { std::printf("%s:%d: %s\n",__FILE__,__LINE__,#x); ++fixture::failures; } } while(0)
inline fs::path fakeGame;

inline std::string bytes(const fs::path& p) {
    std::ifstream in(p,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),{}};
}
inline void put(const fs::path& p,const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p,std::ios::binary) << text;
}
inline std::string stub(const wchar_t* name) {
    const auto out=bytes(fs::path(STUBS)/name);
    if(out.empty()) { std::printf("missing stub %ls\n",name); std::exit(3); }
    return out;
}
// Only ever removes folders these tests made.
inline void wipe(const fs::path& root) {
    bool test{};
    for(const auto& part:root) test=test || part==L"games";
    if(!test) { std::printf("not a test folder\n"); std::exit(3); }
    std::error_code e;
    if(fs::file_size(root/L"Gw2.dat",e)>(1<<20) && !e) { std::printf("refusing a real game folder\n"); std::exit(3); }
    fs::remove_all(root);
}
struct Shape { bool nexus{},arcProxy{},reshade{},owner{},settings{}; };
inline void makeGame(const fs::path& root,const Shape& s) {
    wipe(root);
    fs::create_directories(root/L"bin64");
    fs::copy_file(fakeGame,root/L"Gw2-64.exe");
    put(root/L"Gw2.dat","not the real archive");
    put(root/L"bin64/library.dll","x");
    if(s.nexus) put(root/L"d3d11.dll",stub(L"FakeNexus.dll"));
    if(s.arcProxy) put(root/L"d3d11.dll",stub(L"FakeArc.dll"));
    if(s.reshade) put(root/L"dxgi.dll",stub(L"FakeReShade.dll"));
    if(s.settings) {
        put(root/L"addons/GW2VR/settings.txt","1 2 3");
        put(root/L"addons/GW2VR/settings.ini","gw2vr=1\nmode=2\n");
    }
    if(s.owner) {
        put(root/L"d3d11.dll",stub(L"FakeNexus.dll"));
        put(root/L"addons/ArcDPS.dll",stub(L"FakeArc.dll"));
        put(root/L"addons/ArcDPS.dll_0","older");
        put(root/L"addons/GoodRender.dll",stub(L"FakeArc.dll")+"render");
        put(root/L"addons/Fast_Load.dll",stub(L"FakeReShade.dll")+"fast");
        put(root/L"addons/Mouse_Highlight.dll",stub(L"FakeReShade.dll")+"mouse");
        put(root/L"addons/GW2VRLab.dll",stub(L"FakeOld.dll"));
        for(int i=0;i<33;++i) put(root/(L"addons/GW2VRLab."+std::to_wstring(4928+i)+L".previous"),stub(L"FakeOld.dll")+std::to_string(i));
        put(root/L"addons/GW2VRLab.503.disabled",stub(L"FakeOld.dll")+"503");
        put(root/L"addons/GW2VRLab.before5026",stub(L"FakeOld.dll")+"5026");
        put(root/L"addons/Nexus/Nexus.log","log");
        put(root/L"addons/arcdps/arcdps.ini","ini");
        fs::create_directories(root/L"addons/common");
        put(root/L"addons/GW2VR/settings.txt","1 2 3");
        put(root/L"addons/GW2VR/observe-world.txt","keep me");
    }
}
// Every name with its size, contents and time. Equal digests mean equal folders.
using Digest=std::map<std::wstring,std::tuple<bool,uint64_t,std::string,long long>>;
inline Digest digest(const fs::path& root) {
    Digest out;
    for(const auto& e:fs::recursive_directory_iterator(root)) {
        const auto name=e.path().lexically_relative(root).wstring();
        if(e.is_directory()) out[name]={true,0,"",0};
        else out[name]={false,e.file_size(),setup::hashFile(e.path()),e.last_write_time().time_since_epoch().count()};
    }
    return out;
}
inline bool equal(const Digest& a,const Digest& b,const char* what) {
    if(a==b) return true;
    for(const auto& [n,v]:a) { const auto it=b.find(n); if(it==b.end() || it->second!=v) std::printf("%s: %s %ls\n",what,it==b.end()?"lost":"changed",n.c_str()); }
    for(const auto& [n,v]:b) if(!a.count(n)) std::printf("%s: extra %ls\n",what,n.c_str());
    return false;
}
}
