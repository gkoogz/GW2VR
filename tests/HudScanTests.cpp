// Exercise the complete layout with padded input and moving previous labels.
#include "HudScanTrial.h"
#include "../src/HudCells.h"
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace {
using namespace vr;
unsigned state=48434321u;
unsigned randomWord(){state^=state<<13;state^=state>>17;state^=state<<5;return state;}
void require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
struct Sample {
    HudFrame layout;
    std::vector<uint32_t> cells,names;
    std::vector<WorldCaption> labels;
    unsigned pitch{},w{},h{};
    Sample(unsigned width,unsigned height,unsigned mode,unsigned pattern) {
        layout.width=width;layout.height=height;
        layout.time=500;layout.generation=12;layout.lens={1.f,.78f};
        layout.camera.front[2]=1;layout.camera.up[1]=1;
        layout.extraRows=(mode&1)?height/2:0;
        layout.namePass=(mode&2)!=0;
        layout.tileStats=(mode&4)!=0;
        layout.separateWindows=(mode&8)!=0;
        w=(width+3)/4;h=(height+3)/4;
        pitch=w+(mode%9);
        cells.assign(pitch*h+1,0x7fffffffu);
        names.assign(pitch*h+3,0xffffffffu);
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){
            auto& a=cells[1+pitch*y+x];
            auto& b=names[3+pitch*y+x];
            a=0x4800u;b=0;
            if(pattern==0 || (pattern==1 && randomWord()%6==0)) {
                a=randomWord();b=randomWord();
            } else if(pattern==2) {
                if(y<4 || y>h-9 || (x>3*w/4 && y>h*2/3)) {
                    a|=(x>3*w/4 && y>h*2/3?18u:16u)<<16;
                    if(y>h-5)a|=1u<<30;
                    b=0x021c0000u;
                }
                if(x%29<11 && y%29<3)a|=(1u<<31)|(3u<<26)|(6u<<21)|(7u<<16);
                if((x%57)<2 && (y%59)<2)b|=0x8001;
            } else if(pattern>=3 && x<53 && y<48 && x>8 && y>10) {
                a|=((x^y)&1?1u:8u)<<16;
                b=0x00208000u;
            }
        }
        if(w<50 || h<44)return;
        for(unsigned y=13;y+9<h && labels.size()<62;y+=24) {
            WorldCaption q{36,4*y,164,4*y+13,7.f,3,500};
            q.contact={100.f,4*y+32.f,0,0};
            q.isolated=layout.namePass;q.region=100+y;q.ink={10,10,.75f};
            labels.push_back(q);
            for(unsigned j=y;j<=y+3;++j)for(unsigned i=9;i<41;++i)
                names[3+j*pitch+i]|=0xff00u;
        }
    }
    const uint32_t* mask() const {return layout.namePass||layout.tileStats?names.data()+3:nullptr;}
    void verify() const {
        auto f=layout;
        f.coverage.resize(size_t(w)*h);
        f.sparse=layout.tileStats;
        hud::Cells index;
        index.scan(f,cells.data()+1,pitch,mask());
        for(unsigned y=0;y<h;++y) {
            const auto check=[&](hud::Cells::Selector use,auto allowed){
                unsigned next=w;
                for(int x=int(w)-1;x>=0;--x) {
                    if(allowed(cells[1+pitch*y+x],names[3+pitch*y+x]))next=unsigned(x);
                    require(unsigned(index.next(x,y,use))==next,"candidate skipped or padding read");
                }
            };
            check(&hud::Cells::Candidates::pigment,[](unsigned a,unsigned){return ((a>>21)&31) && !(a&(1u<<30));});
            check(&hud::Cells::Candidates::card,[](unsigned a,unsigned){const auto n=(a>>16)&31;return n>=2 && n<=16;});
            check(&hud::Cells::Candidates::loose,[&](unsigned,unsigned b){return layout.namePass && (b&65535);});
        }
    }
    void compare() const {
        HudFrame previous;
        for(int turn=0;turn<2;++turn) {
            HudFrame f=layout;
            f.time+=33*turn;f.camera.position[0]=.02f*turn;
            HudFrame a=f;
            const auto* prior=turn?&previous:nullptr;
            const bool old=HudLabels::separate(f,cells.data()+1,pitch,prior,labels,mask());
            const bool now=hud::accelerated(a,cells.data()+1,pitch,prior,labels,mask());
            require(old==now && hud::equivalent(f,a),"full HUD extraction result changed");
            if(!old)break;
            previous=std::move(f);
        }
    }
};
} // namespace
int main(){
    try {
        for(unsigned x=0;x<64;++x) {
            for(unsigned i=0;i<8;++i) {
                Sample s(192+x,191+(randomWord()&31),randomWord()%16,i%4);
                s.verify();s.compare();
            }
        }
        for(unsigned w:{1920u,2560u,3840u,8191u}) {
            Sample s(w,w==8191?77:w*9/16,15,2);
            s.verify();s.compare();
        }
        std::puts("HUD cell lanes, mask ownership and full layout matched.");
        return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
