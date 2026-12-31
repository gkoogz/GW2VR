// Desktop-independent contract test. Run with or without NDEBUG.
#include "HudModalBounds.h"
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
using Word=std::uint32_t;
using vr::hud::modalBounds;
void expect(bool ok,const char* why) { if(!ok)throw std::runtime_error(why); }

// Recreate the dark fill and the three text stamps in Scene::confirmation
// over its textured scene. Only the dimmer fit, in byte units, is needed.
// This fixture changes every sample in and around the prompt on its pass.
unsigned fit(int x,int y) {
    double xx=0,yy=0,xy=0;
    for(int j=y*4;j<y*4+4;++j)for(int i=x*4;i<x*4+4;++i) {
        const int bg=((i%101+80)<<16)|((j%105+60)<<8)|(i%103+92);
        int fg=(bg&0xfefefe)>>1;
        if(i>=300 && i<660 && j>=211 && j<321) {
            fg=0x1c1b19;
            auto stamp=[&](int u,int v,int color) {
                const int a=i-u+33,b=j-v;
                if(a<0 || a>=66 || b< -9 || b>8 || a%8==7)return;
                const int c=a%8;
                const bool lit=b>=-7 && b<7 &&
                    (c==1 || c==2 || (c<6 && (b==-6 || b==0 || b==5)));
                fg=lit?color:0x020202;
            };
            stamp(447,235,0xffffff);stamp(405,286,0x38d3fc);stamp(530,286,0x38d3fc);
        }
        for(int s=0;s<24;s+=8) {
            const int p=(bg>>s)&255,q=(fg>>s)&255;
            xx+=p*p;yy+=q*q;xy+=p*q;
        }
    }
    const double k=xy/xx;
    if(k<.04 || k>.975 || yy-k*xy>.00052*65025+.00015*xx)return 0;
    return unsigned(k*31+.5);
}

void check(bool late) {
    constexpr unsigned w=240,h=135,pitch=247;
    const unsigned tag=late?32u:0u,peak=tag+14;
    auto vote=[&](unsigned n,unsigned code=0u) {
        return (n<<(late?21:16))|((code?code+tag:0u)<<26)|0xa559u;
    };
    const Word dim=vote(16,15),solid=vote(16),other=16u<<(late?16:21);
    // Host row padding and glyph bits must not be mistaken for cells.
    std::vector<Word> grid(pitch*h,solid);
    auto box=[&](unsigned l,unsigned t,unsigned r,unsigned b,Word v) {
        for(unsigned y=t;y<b;++y)for(unsigned x=l;x<r;++x)grid[y*pitch+x]=v;
    };
    auto read=[&] { return modalBounds(grid.data(),pitch,960,540,peak); };
    auto location=[&](unsigned t,unsigned b) {
        const auto a=read();
        expect(a && a.l==300 && a.r==660 && a.t==t && a.b==b,"wrong prompt bounds");
    };
    box(0,0,w,h,dim);
    expect(!read(),"uniform dimmer lifted");
    for(int y=52;y<81;++y)for(int x=75;x<165;++x)
        grid[unsigned(y)*pitch+unsigned(x)]=vote(16,fit(x,y));
    box(102,123,119,128,other);
    location(208,324);
    expect(!modalBounds(grid.data(),pitch,960,540,peak^32u),"picked wrong pass");
    expect(!modalBounds(grid.data(),w-1,960,540,peak),"invalid pitch");
    expect(!modalBounds(nullptr,pitch,960,540,peak),"missing tile plane");

    // Black gaps around a prompt, a thin attached trim, a dark inset and
    // independent hotbar, side window and obsolete controls in the other pass.
    box(0,0,w,h,dim);box(68,46,172,87,0);
    box(75,53,165,80,vote(12));box(78,55,87,61,0);
    box(165,63,186,65,solid);box(65,111,176,124,solid);
    box(7,42,55,90,solid);box(55,50,75,86,other);box(165,65,201,86,other);
    location(212,320);
    const auto odd=modalBounds(grid.data(),pitch,959,539,peak);
    expect(odd && odd.l==300 && odd.b==320,"partial last tile");

    box(75,53,165,80,other);
    expect(!read(),"unrelated controls lifted");
    box(75,53,165,80,vote(11));
    expect(!read(),"sparse coverage lifted");
    box(75,53,165,80,vote(17));
    expect(!read(),"invalid coverage lifted");
    box(75,53,165,80,vote(16,6));
    expect(!read(),"second dimmer lifted");
    box(0,0,w,h,solid);
    expect(!read(),"full-screen foreground lifted");
    box(0,0,w,h,0);
    expect(!read(),"empty frame lifted");
    box(43,65,205,68,solid);
    expect(!read(),"thin bar lifted");
    box(0,0,w,h,dim);box(77,50,119,82,solid);box(121,50,163,82,solid);
    expect(!read(),"disconnected controls bridged");
}
} // namespace

int main() {
    try { check(false);check(true); }
    catch(const std::exception& e) { std::fprintf(stderr,"%s\n",e.what());return 1; }
    std::puts("Modal bounds contract passed");
}
