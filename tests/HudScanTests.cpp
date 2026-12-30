// Exercise the complete layout with padded input and moving previous labels.
#include "HudScanTrial.h"
#include "HudAhead.h"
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
using Clock=std::chrono::steady_clock;
void ready(hud::Ahead& queue) {
    // The render thread never waits. Test the finished slot on purpose.
    const auto start=Clock::now();
    while(!queue.available(nullptr,0)) {
        if(Clock::now()-start>std::chrono::seconds(3))throw std::runtime_error("HUD worker stuck");
        std::this_thread::yield();
    }
}
void exerciseAhead(){
    auto& t=hud::aheadTrial;
    hud::Ahead queue;
    std::shared_ptr<const HudFrame> prior;
    for(unsigned width:{193u,1920u,2560u,3840u})for(unsigned n=0;n<12;++n) {
        Sample s(width,width*9/16,(n*5)%16,n%4);
        const unsigned w=s.w,h=s.h,pitch=s.pitch;
        std::vector<uint32_t> maps(size_t(pitch)*h*(s.mask()?2u:1u));
        std::copy_n(s.cells.data()+1,pitch*h,maps.data());
        if(s.mask())std::copy_n(s.mask(),pitch*h,maps.data()+pitch*h);
        const auto* names=s.mask()?maps.data()+pitch*h:nullptr;
        auto copy=std::make_shared<HudFrame>(s.layout);
        copy->time+=n*29;copy->sequence=n+1;
        copy->camera.position[0]=.018f*n;
        copy->viewKnown=n%2!=0;
        if(!n)prior.reset();
        const bool verify=n%3==2;
        t.arm(true,verify);
        const auto mode=t.mode.load();
        require(!queue.offer(copy,prior,copy->camera,copy->viewKnown,maps.data(),w-1,s.labels,mode),"Short pitch accepted");
        auto next=*copy;
        const bool expected=HudLabels::separate(next,maps.data(),pitch,prior.get(),s.labels,names);
        auto raw=maps;
        auto quads=s.labels;
        require(queue.offer(copy,prior,copy->camera,copy->viewKnown,raw.data(),pitch,quads,mode),"No worker offer");
        // Both staging maps can be reused immediately. No worker may read them.
        std::fill(raw.begin(),raw.end(),~0u);
        quads.clear();quads.shrink_to_fit();
        ready(queue);
        require(!queue.available(copy.get(),mode),"Duplicate layout offer");
        bool ok=false;
        const auto consume=[&](const auto& ticket,const auto& previous,unsigned epoch) {
            return queue.take(ticket,previous,epoch,ok,maps.data(),pitch,s.labels,names);
        };
        auto other=std::make_shared<HudFrame>(*copy);
        require(!consume(other,prior,mode),"Reused slot with same sequence");
        require(!consume(copy,other,mode),"Reused different history");
        require(!consume(copy,prior,mode+4),"Reused across trial reset");
        copy->viewKnown=!copy->viewKnown;
        require(!consume(copy,prior,mode),"Reused unconfirmed camera");
        copy->viewKnown=!copy->viewKnown;
        const auto camera=copy->camera;
        copy->camera.front[0]+=.02f;
        require(!consume(copy,prior,mode),"Reused across camera change");
        copy->camera=camera;
        const auto cover=lab::nameCover.exchange(lab::eyeAllSubmitted);
        require(!consume(copy,prior,mode),"Reused across cover change");
        lab::nameCover.store(cover);
        require(consume(copy,prior,mode) && ok==expected && hud::equivalent(*copy,next),"Prepared layout mismatch");
        require(!consume(copy,prior,mode),"Reused collected result");
        if(ok)prior=copy;
    }
    require(t.used==32 && t.checked==16 && !t.wrong && t.queued==48,"Worker audit mismatch");
    // Reset and unload may occur in any phase. All inputs must be owned.
    for(unsigned n=0;n<10;++n) {
        hud::Ahead pending;
        Sample s(1080,720,1,2);
        auto f=std::make_shared<HudFrame>(s.layout);
        require(pending.offer(f,{},f->camera,false,s.cells.data()+1,s.pitch,s.labels,t.mode.load()),"Unloading offer");
    }
    t.arm();
}
void timing(unsigned w) {
    auto& t=hud::aheadTrial;t.arm(true);
    const auto mode=t.mode.load();
    hud::Ahead queue;
    Sample s(w,w*9/16,15,2);
    std::vector<uint32_t> maps(size_t(s.pitch)*s.h*2);
    std::copy_n(s.cells.data()+1,s.pitch*s.h,maps.data());
    std::copy_n(s.names.data()+3,s.pitch*s.h,maps.data()+s.pitch*s.h);
    const auto* names=maps.data()+size_t(s.pitch)*s.h;
    std::vector<double> base,fast,offer,lead,consume;
    const auto ms=[](auto start){return std::chrono::duration<double,std::milli>(Clock::now()-start).count();};
    const auto stats=[](const char* key,auto& v){
        std::sort(v.begin(),v.end());
        std::printf(" %s=%.3f/%.3f",key,v[v.size()/2],v[v.size()*95/100]);
    };
    std::shared_ptr<const HudFrame> prev;
    for(unsigned i=0;i<85;++i) {
        auto copy=std::make_shared<HudFrame>(s.layout);
        copy->time+=i*29;copy->sequence=i+1;copy->camera.position[0]=.01f*i;
        auto ref=*copy,alt=*copy;
        bool ok=false,okRef=false,okAlt=false;
        for(unsigned side=0;side<3;++side) {
            auto start=Clock::now();
            switch((side+i)%3) {
            case 0:
                okRef=HudLabels::separate(ref,maps.data(),s.pitch,prev.get(),s.labels,names);
                if(i>=5)base.push_back(ms(start));
                break;
            case 1:
                okAlt=hud::accelerated(alt,maps.data(),s.pitch,prev.get(),s.labels,names);
                if(i>=5)fast.push_back(ms(start));
                break;
            default:
                require(queue.offer(copy,prev,copy->camera,false,maps.data(),s.pitch,s.labels,mode),"Timing offer");
                if(i>=5)offer.push_back(ms(start));
                ready(queue);
                if(i>=5)lead.push_back(ms(start));
                start=Clock::now();
                require(queue.take(copy,prev,mode,ok,maps.data(),s.pitch,s.labels,names),"Timing not ready");
                if(i>=5)consume.push_back(ms(start));
            }
        }
        require(ok && okRef && okAlt && hud::equivalent(ref,*copy) && hud::equivalent(ref,alt),"Timing layout changed");
        prev=copy;
    }
    std::printf("Synthetic %u, median/p95 ms",w);
    stats("ordinary",base);stats("fast",fast);stats("offer",offer);stats("to_ready",lead);stats("take",consume);
    std::puts("");
    t.arm();
}
} // namespace
int main(int argc,char** argv){
    try {
        exerciseAhead();
        if(argc==2 && !std::strcmp(argv[1],"--timing"))
            for(unsigned w:{1920u,2560u,3840u})timing(w);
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
