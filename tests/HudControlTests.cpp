// Structural tests for page ownership, slot proof and local control depth.
// The optional study input consists only of bounded integer sprite rectangles.
#include "PanelControls.h"
#include "HudGlobe.h"
#include "HudCompass.h"
#include <stdexcept>
#include <cstdio>
#include <iostream>
#include <string_view>
using namespace vr;
namespace {
void check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
struct Screen {
    HudFrame f;
    panels::Controls controls;
    HudGlobe health;
    std::vector<uint32_t> votes;
    unsigned pitch{};
    Screen(unsigned w,unsigned h) {
        f.width=w;f.height=h;f.extraRows=h;
        f.lowerWindow=f.separateWindows=f.tileStats=true;
        f.window={0,0,w,h};
        pitch=(w+3)/4;
        votes.assign(pitch*((h+3)/4),16u<<21);
    }
    void resolve(){
        controls.apply(f,votes.data(),pitch,true);
        health.apply(f);
    }
};
void scale(unsigned w,unsigned h,float s) {
    Screen trial(w,h);
    auto& f=trial.f;
    auto& c=trial.controls;
    const float x0=w*.12f,y0=h*.24f;
    const auto put=[&](float x,float y,float a,float b,unsigned width,unsigned height){
        c.record({x0+x*s,y0+y*s,x0+(x+a)*s,y0+(y+b)*s},
                  {0,0,float(w),float(h)},c.used+1,width,height);
    };
    put(0,-96,42,96,512,64);put(0,44,42,216,512,64);
    put(-40,0,82,44,1024,1024);
    for(int i=-2;i<=4;i++)put(5,6+44.f*i,32,32,32,32);
    for(int y=0;y<4;y++)for(int x=0;x<7;x++){
        put(float(70+47*x),float(14+47*y),44,44,128,128);
        put(float(72+47*x),float(16+47*y),40,40,64,64);
    }
    put(457,0,44,44,128,128);
    put(70+4*47.f,14+47.f,144,148,512,512); // over the bottom right nine
    const float cx=.5f*w,cy=h-65*s;
    for(float span:{64.f,74.f})for(unsigned k=0;k<3;++k){
        trial.health.offer(w,h,{cx-span*s,cy-span*s,cx+span*s,cy+span*s});
    }
    trial.resolve();
    auto& a=f.detail;
    check(a.count[HudDetail::Tab]==1,"Selected tab lost");
    check(a.count[HudDetail::Globe]==1,"Globe missed");
    check(a.count[HudDetail::Item]==19,"Incorrect slot grid or occlusion");
    check(f.contactScale(.5f,cy/h)<.985f,"Ring missed globe");
    check(f.contactScale((x0+21*s)/w,(y0+22*s)/h)<.99f,"Flat tab");
    check(f.contactScale((x0+21*s)/w,(y0+66*s)/h)==1,"Inactive tab raised");
    check(f.contactScale((x0+92*s)/w,(y0+36*s)/h)<.995f,"Flat item");
    check(f.contactScale((x0+92*s)/w,(y0+36*s+47*s)/h)<.995f,"Lost neighbour");
    check(f.contactScale((x0+92*s+47*s*5)/w,(y0+36*s+47*s)/h)==1,"Lifted cover");
    check(f.contactScale((x0+479*s)/w,(y0+22*s)/h)==1,"Raised random portrait");
    a.clear();f.modal=true;trial.resolve();
    check(!a.active(),"Controls projected through modal");
    f.modal=false;std::fill(trial.votes.begin(),trial.votes.end(),0);
    c.apply(f,trial.votes.data(),trial.pitch,true);
    check(!a.active(),"Unpainted control elevated");
    check(!a.add(w,h,HudDetail::Item,-2,0,5,5),"Negative control accepted");
    std::printf("Control scale %u x %u at %.2f passed.\n",w,h,s);
}
void symbols() {
    Screen s(960,540);
    HudFrame& f=s.f;
    HudCompass compass;
    const HudFrame::Area box{776,340,956,528};
    const unsigned n=45*47;
    f.compassTiles=n;
    std::vector<uint32_t> base(s.votes.size());
    for(unsigned y=85;y<132;++y)for(unsigned x=194;x<239;++x){
        base[y*s.pitch+x]=17u<<16;
        unsigned code=17;
        if(x>=199 && x<206 && y>=89 && y<96)code|=4;
        if(x>=200 && x<205 && y>=90 && y<95)code|=2;
        if(x>=210 && x<230 && y==102)code|=6; // road
        if(x>=212 && x<227 && y>=107 && y<122)code|=6; // bright field
        if(x>=212 && x<216 && y>=93 && y<97)code|=8; // no halo
        s.votes[y*s.pitch+x]=code<<16;
    }
    check(compass.apply(f,box,base.data(),s.pitch,s.votes.data())==1,"Separated background or missed a pin");
    check(f.contactScale(810.f/960,370.f/540)<.997f,"Pin not above map");
    check(f.contactScale(848.f/960,408.f/540)==1,"Lifted road");
    f.compass=box;f.window={880,350,956,465};
    f.detail.clear();
    check(compass.apply(f,box,base.data(),s.pitch,s.votes.data())==1,"Distant tooltip flattened visible marker");
    f.detail.clear();f.window.l=823;
    check(!compass.apply(f,box,base.data(),s.pitch,s.votes.data()),"Window clipped only half of a lifted icon");
    f.window=box;
    check(!compass.apply(f,box,base.data(),s.pitch,s.votes.data()),"Raised covered compass");
    f.compass={};
    f.detail.clear();base[91*s.pitch+201]=0;
    check(!compass.apply(f,box,base.data(),s.pitch,s.votes.data()),"Guessed torn map");
    f.modal=true;base[91*s.pitch+201]=17u<<16;
    check(!compass.apply(f,box,base.data(),s.pitch,s.votes.data()),"Map lifted under a dialog");
}
void survey(){
    int frames{};
    check(bool(std::cin>>frames) && frames>=1 && frames<=90,"Invalid study length");
    for(int i=0;i<frames;i++) {
        unsigned w,h,n;
        check(bool(std::cin>>w>>h>>n) && w>=64 && h>=64 && w<=4096 && h<=2304 && n<=4096,
              "Invalid study dimensions");
        Screen trial(w,h);
        for(unsigned j=0;j<n;++j) {
            panels::Box a{},clip{};
            unsigned u,v,stride,late;
            check(bool(std::cin>>a.l>>a.t>>a.r>>a.b>>clip.l>>clip.t>>clip.r>>clip.b
                                  >>u>>v>>stride>>late),"Study draw missing");
            if(late)trial.controls.record(a,clip,j,u,v);
            else if(stride==80 && u==128 && v==128)trial.health.offer(w,h,a);
        }
        trial.resolve();
        const auto& d=trial.f.detail;
        std::printf("%d %u %u %u\n",i+1,d.count[HudDetail::Globe],d.count[HudDetail::Tab],d.count[HudDetail::Item]);
    }
}
}
int main(int argc,char** argv) try {
    if(argc==2 && std::string_view(argv[1])=="--survey"){survey();return 0;}
    scale(1280,720,.75f);scale(1080,1080,1.f);scale(1920,1080,.9f);
    scale(2560,1440,1.11f);scale(3840,2160,1.5f);scale(3840,2160,2.f);
    symbols();
    return 0;
} catch(const std::exception& e){
    std::fprintf(stderr,"Control test failed: %s\n",e.what());
    return 1;
}
