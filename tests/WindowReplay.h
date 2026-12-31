#pragma once
// Closed study, geometry only. No screen data, interaction or device.
// Compatibility v2 lacked a way to mark rejected constants or an enabled
// scissor with no rectangle. It cannot prove these cases did not occur.
#include "PanelLocator.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <stdexcept>
#include <string>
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
        // fgets cannot return a complete record with an interior NUL
        // before the LF. Also reject a truncated final row or an overrun.
        if(end==p || end[-1]!='\n')throw std::runtime_error("Incomplete window line");
        --end;
        if(end>p && end[-1]=='\r')--end;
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

inline void box(std::string& report,const char* kind,const Box& b){
    char part[96];
    int n=std::snprintf(part,sizeof(part)," %s%.0f,%.0f,%.0f,%.0f",kind,b.l,b.t,b.r,b.b);
    if(n<=0 || n>=int(sizeof(part)))throw std::runtime_error("Invalid panel coordinates");
    report.append(part,size_t(n));
}
inline int windows(){
    if(_setmode(_fileno(stdin),_O_BINARY)==-1)throw std::runtime_error("Expected binary standard input");
    Row version("window-shapes-v");
    if(version.p+1!=version.end || (*version.p!='2' && *version.p!='3'))
        throw std::runtime_error("Unknown shape format");
    const bool revised=*version.p=='3';
    unsigned samples=0,previous=0;
    std::string report;
    for(;;){
        Row f(nullptr);
        if(*f.p=='e'){
            f.take("end");const auto last=f.get(),pending=f.get();f.finish();
            if(!samples || pending>1 || last!=samples+pending || last>136 ||
               std::fgetc(stdin)!=EOF || std::ferror(stdin))
                throw std::runtime_error("Missing or inconsistent end of take");
            std::printf("%ssamples=%u pending=%u version=%c\n",report.c_str(),samples,pending,*version.p);
            return 0;
        }
        f.take("F");
        const auto seq=f.get(), tick=f.get(), n=f.get(), lost=f.get(), closed=f.get();
        f.finish();
        if(seq!=++samples || seq>136 || n>768 || closed>1 || (lost && n!=768))
            throw std::runtime_error("Invalid sample counts");
        // GetTickCount is unsigned and can wrap once. A take is short.
        const auto delta=tick-previous;
        if(seq>1 && (delta<260 || delta>=0x80000000u))throw std::runtime_error("Invalid sample interval");
        previous=tick;
        Row m("M");
        unsigned targets[8]{};
        for(auto& x:targets)x=m.get();
        m.finish();
        const auto owner=targets[4];
        const float w=float(targets[5]),h=float(targets[6]);
        const Box port{0,0,w,h};
        // BEFORE_WINDOWS can precede the target bind. Only an actual
        // draw on a competing same-size target invalidates the owner.
        bool invalid=lost || !closed || !owner || owner>2048 ||
                     w<64 || h<64 || w>8192 || h>8192;
        bool ownerChanged=false;
        bool dimmer=false,limit=false;
        Draw draws[768]{};
        unsigned used=0,reads=0,other=0;
        for(unsigned k=0;k<n;++k){
            Row row("D");
            unsigned u[16]{};for(auto& v:u)v=row.get();
            int rc[4]{};for(auto& v:rc)v=row.get<int>();
            float c[34]{};for(auto& v:c)v=row.get<float>();
            const auto first=row.get<int>(),base=row.get<int>();row.finish();
            if(u[0]>3 || u[14]>(revised?2u:1u) || (u[0]!=3 && (first!=-1 || base!=-1)))
                throw std::runtime_error("Invalid draw kind, indices or scissor");
            if(u[12]!=targets[5] || u[13]!=targets[6]){++other;continue;}
            if(!u[1])continue;
            if(!u[11] || u[11]>2048){invalid=true;continue;}
            if(u[11]!=owner){ownerChanged=true;continue;}
            if(u[14]==2 || !(c[32]>0 && c[33]>0))continue;
            Box a{c[30],c[31],c[30]+c[32],c[31]+c[33]};
            const bool full=std::abs(a.l)<.5f && std::abs(a.t)<.5f &&
                            std::abs(a.r-w)<.5f && std::abs(a.b-h)<.5f;
            if(u[14]){
                a.l=std::max(a.l,float(rc[0]));a.t=std::max(a.t,float(rc[1]));
                a.r=std::min(a.r,float(rc[2]));a.b=std::min(a.b,float(rc[3]));
            }
            a.l=std::max(a.l,0.f);a.t=std::max(a.t,0.f);a.r=std::min(a.r,w);a.b=std::min(a.b,h);
            if(a.empty())continue;
            auto& d=draws[used++];
            d.clip=a;d.indices=u[1];
            if(!full || a.l>=.5f || a.t>=.5f || a.r<=w-.5f || a.b<=h-.5f ||
               u[0]!=3 || d.indices!=6 || first || base<0)continue;
            d.stride=u[2];
            dimmer|=u[3] && d.stride==32 && u[7]==4 && u[8]==4;
            if(!u[3] || (d.stride!=56 && d.stride!=80))continue;
            d.inkW=u[7];d.inkH=u[8];
            // The player checks the limit before VSGetConstantBuffers.
            // Keep counting demand after a refusal without claiming copies.
            if(reads>=128)limit=true;
            if(u[4]<sizeof(d.vs) || u[4]>512)continue;
            ++reads;
            std::copy_n(c,24,d.vs);d.read=true;
        }
        std::string shapes;
        const char* status=invalid?"invalid":ownerChanged?"refused":!used?"empty":limit?"limit":"ok";
        if(!invalid && !ownerChanged && used && !limit){
            Body bodies[16]{};Box dialog{};
            // Tile evidence is unavailable. With a dimmer and a matching
            // decision body, show only the modal interpretation. Otherwise
            // label an unconfirmed decision separately from ordinary lists.
            const bool panel=decision(draws,used,port,dialog);
            if(panel)box(shapes,dimmer?"D":"D?",dialog);
            if(dimmer && !panel)status="unresolved";
            if(!dimmer){
                const auto count=locate(draws,used,w,h,bodies);
                if(count==refused)status="refused";
                else for(unsigned j=0;j<count;++j){
                    const auto& b=bodies[j];
                    if(b.field || b.proof==Proof::Frame)continue;
                    bool hidden=false;
                    for(unsigned l=j+1;l<count;++l)if(bodies[l].proof==Proof::Frame && bodies[l].at.meets(b.at))hidden=true;
                    if(!hidden)box(shapes,b.context?"R":b.list?"L":"T",b.at);
                }
            }
        }
        char info[144];
        int len=std::snprintf(info,sizeof(info),"%u %u %s %u %u %u %u %u",seq,tick,status,used,reads,other,n,unsigned(dimmer));
        if(len<=0 || len>=int(sizeof(info)))throw std::runtime_error("Frame summary overflow");
        report.append(info,size_t(len));report+=shapes;report+='\n';
    }
}
}
