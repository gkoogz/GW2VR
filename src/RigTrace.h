#pragma once
#ifdef GW2VR_RIG
#include "../tests/rig/LocalFiles.h"
#endif
// Test builds only: what the game receives around a skill key. Positions and
// message numbers, never which key.
#ifdef GW2VR_RIG
#include <windows.h>
#include <atomic>
#include <cstdio>
namespace vr::rigtrace {
struct Row {const char* what{};long long at{};int a{},b{},c{},d{};};
inline Row rows[4096]{};
inline std::atomic<unsigned> next{},from{};
inline std::atomic<unsigned long long> castAt{};
inline void add(const char* what,int a=0,int b=0,int c=0,int d=0) noexcept {
    if(!rigfiles::casts.on())return;
    LARGE_INTEGER t;QueryPerformanceCounter(&t);
    rows[next.fetch_add(1)&4095]={what,t.QuadPart,a,b,c,d};
}
inline void cast() noexcept {if(!rigfiles::casts.on())return;unsigned long long none=0;if(castAt.compare_exchange_strong(none,GetTickCount64()))from=next.load();}
// Once per frame. Writes the 150 rows before a cast and what followed.
inline void flush() noexcept {
    const auto at=castAt.load();
    if(!at || GetTickCount64()-at<350)return;
    LARGE_INTEGER f;QueryPerformanceFrequency(&f);
    FILE* out{};
    if(!rigfiles::open(&out,"trace.txt",L"a") && out) {
        const unsigned start=from.load(),end=next.load(),zero=start&4095;
        const auto t0=rows[zero].at;
        std::fprintf(out,"---- cast\n");
        for(unsigned i=start>150?start-150:0;i<end && i<start+2000;++i) {
            const auto& r=rows[i&4095];
            if(r.what)std::fprintf(out,"%8.2f %-9s %d %d %d %d\n",1000.*(r.at-t0)/f.QuadPart,r.what,r.a,r.b,r.c,r.d);
        }
        std::fclose(out);
    }
    castAt=0;
}
// How many frames the pixel goes ahead of its key, for measuring only.
inline std::atomic<unsigned> holdFrames{2};
inline int waitFrames() noexcept {
    int n=1,after=2;FILE* f{};
    if(!rigfiles::open(&f,"castframes.txt",L"r") && f) {if(fscanf_s(f,"%d %d",&n,&after)<1)n=1;std::fclose(f);}
    holdFrames=unsigned(after<1?1:after>60?60:after);
    return n<1?1:n>20?20:n;
}
}
#define RIG_TRACE(...) ::vr::rigtrace::add(__VA_ARGS__)
#else
#define RIG_TRACE(...) ((void)0)
#endif
