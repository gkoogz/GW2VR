#pragma once
// Input is an offline window-shapes-v2 stream. Read only the draw metadata
// that the player could see. Never use counts here to infer visibility,
// captured stereo, a live input match or a performance gain.
#include "PanelLocator.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace replay {
using namespace vr::panels;
struct Row {
    char bytes[1100]{};
    const char* p{};
    const char* end{};
    explicit Row(const char* tag){
        if(!std::fgets(bytes,sizeof(bytes),stdin))throw std::runtime_error("Missing window record");
        p=bytes;end=bytes+std::char_traits<char>::length(bytes);
        while(end>p && (end[-1]=='\r'||end[-1]=='\n'))--end;
        if(tag)take(tag);
    }
    void take(std::string_view tag){
        if(size_t(end-p)<tag.size() || std::string_view(p,tag.size())!=tag)
            throw std::runtime_error("Wrong window record");
        p+=tag.size();
    }
    template<class T=unsigned> T get(){
        if(p==end || *p++!=' ')throw std::runtime_error("Missing number");
        T x{};const auto r=std::from_chars(p,end,x);
        if(r.ec!=std::errc{} || !std::isfinite(double(x)))throw std::runtime_error("Invalid number");
        p=r.ptr;return x;
    }
    void finish() const {if(p!=end)throw std::runtime_error("Extra fields");}
};

inline void box(char kind,const Box& b){
    std::printf(" %c%.0f,%.0f,%.0f,%.0f",kind,b.l,b.t,b.r,b.b);
}
inline int windows(){
    Row("window-shapes-v2").finish();
    unsigned samples=0,good=0;
    for(;;){
        Row f(nullptr);
        if(*f.p=='e'){
            f.take("end");const auto last=f.get(),pending=f.get();f.finish();
            if(!good || pending>1 || last!=samples+pending || last>136 || std::fgetc(stdin)!=EOF)
                throw std::runtime_error("Missing or inconsistent end of take");
            std::printf("eligible=%u samples=%u pending=%u\n",good,samples,pending);
            return 0;
        }
        f.take("F");
        const auto seq=f.get(), tick=f.get(), n=f.get(), lost=f.get(), closed=f.get();
        f.finish();
        if(seq!=++samples || seq>136 || n>768 || closed>1)throw std::runtime_error("Invalid sample counts");
        Row m("M");
        unsigned targets[8]{};
        for(auto& x:targets)x=m.get();
        m.finish();
        const float w=float(targets[1]),h=float(targets[2]);
        const Box port{0,0,w,h};
        bool valid=!lost && closed && targets[0] && targets[0]<=2048 && w>=64 && h>=64 && w<=8192 && h<=8192 &&
                    std::equal(targets,targets+4,targets+4);
        Draw draws[768]{};
        unsigned used=0,reads=0;
        for(unsigned k=0;k<n;++k){
            Row row("D");
            unsigned u[16]{};for(auto& v:u)v=row.get();
            int rc[4]{};for(auto& v:rc)v=row.get<int>();
            float c[34]{};for(auto& v:c)v=row.get<float>();
            const auto first=row.get<int>(),base=row.get<int>();row.finish();
            if(u[12]!=targets[1] || u[13]!=targets[2])continue;
            if(u[11]!=targets[0] || u[14]>1){valid=false;continue;}
            Box a{c[30],c[31],c[30]+c[32],c[31]+c[33]};
            bool full=a.inside(port,.5f) && port.inside(a,.5f);
            if(u[14]){
                a.l=std::max(a.l,float(rc[0]));a.t=std::max(a.t,float(rc[1]));
                a.r=std::min(a.r,float(rc[2]));a.b=std::min(a.b,float(rc[3]));
            }
            a.l=std::max(a.l,0.f);a.t=std::max(a.t,0.f);a.r=std::min(a.r,w);a.b=std::min(a.b,h);
            if(a.empty() || !u[1])continue;
            auto& d=draws[used++];
            d.clip=a;d.indices=u[1];
            if(!full || !port.inside(a,.5f) || u[0]!=3 || d.indices!=6 || first || base<0)continue;
            d.stride=u[2];
            if(!u[3] || (d.stride!=56 && d.stride!=80))continue;
            d.inkW=u[7];d.inkH=u[8];
            if(u[4]<sizeof(d.vs) || u[4]>512)continue;
            ++reads;
            std::copy_n(c,24,d.vs);d.read=true;
        }
        Body bodies[16]{};Box dialog{};
        const unsigned count=valid && reads<=128 ? locate(draws,used,w,h,bodies) : refused;
        std::printf("%u %u",seq,tick);
        if(count==refused){std::puts(" incomplete");continue;}
        ++good;
        if(decision(draws,used,port,dialog))box('D',dialog);
        for(unsigned j=0;j<count;++j){
            const auto& b=bodies[j];
            if(b.field || b.proof==Proof::Frame)continue;
            bool obscured=false;
            for(unsigned l=j+1;l<count;++l)if(bodies[l].proof==Proof::Frame && bodies[l].at.meets(b.at))obscured=true;
            if(!obscured)box(b.context?'R':b.list?'L':'T',b.at);
        }
        std::puts("");
    }
}
}
