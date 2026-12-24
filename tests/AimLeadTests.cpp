// A mock game that resolves a cast with the camera one frame after the one
// it reported. How far does the ring's point move, with and without the
// prediction. The production predictor, no window and no game.
#include "AimLead.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <vector>

namespace {
using namespace vr;
using Camera=good_render::Camera;
#define REQUIRE(x) do {if(!(x)) {std::fprintf(stderr,"Aim lead check failed at line %d\n",__LINE__);std::exit(1);}} while(0)
constexpr float rad=.01745329252f;
// An orbit around a walking player, far from the map's origin.
Camera view(double yaw,double pitch,double x,double z) {
    Camera c{};
    const float sy=float(std::sin(yaw)),cy=float(std::cos(yaw)),sp=float(std::sin(pitch)),cp=float(std::cos(pitch));
    const float f[]{sy*cp,sp,cy*cp},u[]{-sy*sp,cp,-cy*sp};
    std::copy_n(f,3,c.front);std::copy_n(u,3,c.up);
    c.position[0]=float(x-12*f[0]);c.position[1]=float(3-12*f[1]);c.position[2]=float(z-12*f[2]);
    return c;
}
void ground(const Camera& c,float tx,float ty,double* p) {
    const float r[]{c.up[1]*c.front[2]-c.up[2]*c.front[1],c.up[2]*c.front[0]-c.up[0]*c.front[2],
                    c.up[0]*c.front[1]-c.up[1]*c.front[0]};
    double d[3];
    for(int i=0;i<3;++i)d[i]=double(c.front[i])+tx*r[i]+ty*c.up[i];
    const double range=-c.position[1]/d[1];
    REQUIRE(range>0);
    p[0]=c.position[0]+range*d[0];p[1]=c.position[2]+range*d[2];
}
double miss(const Camera& used,const Camera& actual) {
    double worst=0;
    for(float tx:{-.4f,0.f,.4f}) {
        double a[2],b[2];
        ground(used,tx,-.1f,a);ground(actual,tx,-.1f,b);
        worst=std::max(worst,std::hypot(a[0]-b[0],a[1]-b[1]));
    }
    return worst;
}
struct Path {double yawRate,walk,wobble;};
Camera along(const Path& p,double t) {
    return view(p.yawRate*rad*t+p.wobble*rad*std::sin(5*t),-.42+.3*p.wobble*rad*std::sin(4*t),
                2100+p.walk*std::sin(.6)*t,-1400+p.walk*std::cos(.6)*t);
}
void unchanged() {
    AimLead lead;
    for(int i=0;i<40;++i) {
        const auto c=along({90,7,5},i*.025);
        lead.sample(i*25.,c,3);
        REQUIRE(!lead.lead(0));
        const auto out=lead.at(lead.lead(0));
        REQUIRE(!std::memcmp(&out,&c,sizeof c));
    }
}
void accuracy() {
    double base=0,ahead=0,gain=0;
    unsigned n=0;
    for(const Path& p:{Path{60,0,0},Path{-150,0,0},Path{0,7,0},Path{45,7,0},Path{0,7,12},Path{0,0,20}})
    for(double frame:{16.7,25.,40.}) {
        AimLead lead;
        double off=0,on=0;
        for(int i=0;i<120;++i) {
            // Uneven frames, as in play.
            const auto at=[&](int k) {return k*frame+.12*frame*std::sin(1.7*k);};
            const auto now=along(p,at(i)*.001);
            lead.sample(at(i),now,3);
            if(i<8)continue;
            const auto game=along(p,at(i+1)*.001);
            off+=miss(now,game);on+=miss(lead.at(lead.lead(1)),game);
        }
        off/=112;on/=112;
        std::printf("Turn %4.0f deg/s, walk %.0f m/s, head %2.0f deg, %.1f ms: reported camera %.3f m, predicted %.3f m.\n",
                    p.yawRate,p.walk,p.wobble,frame,off,on);
        REQUIRE(on<off*.5);
        base+=off;ahead+=on;gain+=1-on/off;++n;
    }
    std::printf("Mean %.3f m without and %.3f m with one frame of prediction.\n",base/n,ahead/n);
}
// The game does not always move its camera between two reports.
void repeats() {
    AimLead lead;
    const Path p{70,5,0};
    double off=0,on=0;
    for(int i=0;i<150;++i) {
        const bool held=i%5==4;
        const auto now=along(p,(held?i-1:i)*.025),game=along(p,(i+1)*.025);
        lead.sample(i*25.,now,3);
        if(i<8)continue;
        off+=miss(now,game);on+=miss(lead.at(lead.lead(1)),game);
    }
    REQUIRE(on<off*.35);
}
void limits() {
    const auto moving=[](AimLead& lead) {
        for(int i=0;i<12;++i)lead.sample(i*25.,along({80,6,0},i*.025),3);
    };
    const auto idle=[](AimLead& lead,const Camera& c) {
        const auto out=lead.at(lead.lead(2));
        return !std::memcmp(&out,&c,sizeof c);
    };
    { // Stopped. One report may be a repeat, the next one is certain.
        AimLead lead;moving(lead);
        const auto rest=along({80,6,0},11*.025);
        REQUIRE(!idle(lead,rest));
        lead.sample(12*25.,rest,3);lead.sample(13*25.,rest,3);
        REQUIRE(idle(lead,rest));
        // And the first small step after a rest is no speed either.
        const auto step=view(.3,-.4,2100,-1400);
        lead.sample(20*25.,step,3);
        REQUIRE(idle(lead,step));
    }
    { // A cut, a teleport, another map and a hitch start over.
        for(int kind=0;kind<4;++kind) {
            AimLead lead;moving(lead);
            const auto next=kind==0?view(1.6,-.4,2100,-1400):kind==1?along({80,6,0},13):along({80,6,0},12*.025);
            lead.sample(kind==3?11*25.+400:12*25.,next,kind==2?4:3);
            REQUIRE(idle(lead,next));
        }
    }
    { // At rest with the noise of a float far from the origin.
        AimLead lead;
        Camera c{};
        for(int i=0;i<12;++i) {c=view(.2+(i&1)*1e-6,-.4,2100+(i&1)*.0002,-1400);lead.sample(i*25.,c,3);}
        REQUIRE(idle(lead,c));
    }
    { // Never further than 6 degrees and 1.5 m.
        AimLead lead;
        Camera c{};
        for(int i=0;i<12;++i) {c=view(i*10*rad,-.4,2100+i*.1,-1400);lead.sample(i*25.,c,3);}
        const auto out=lead.at(lead.lead(2));
        float d=0;
        for(int i=0;i<3;++i)d+=out.front[i]*c.front[i];
        const float turn=std::acos(std::min(1.f,d))/rad;
        const float step=std::hypot(out.position[0]-c.position[0],out.position[1]-c.position[1],out.position[2]-c.position[2]);
        REQUIRE(turn>3 && turn<6.05f && step>1 && step<1.51f);
        float up=0;
        for(int i=0;i<3;++i)up+=out.front[i]*out.up[i];
        REQUIRE(std::abs(up)<1e-5f);
    }
}
void drift() {
    CastDrift log;
    CastView cast{};
    const auto from=view(0,-.4,2100,-1400);
    log.sample(cast,from,0);
    REQUIRE(!log.lag[0].count);
    // A point 20 m ahead and one degree of turn per frame.
    for(unsigned id=1;id<=5;++id) {
        cast={id,PointerCamera::capture(from),{0,0,20}};
        for(int i=1;i<5;++i)log.sample(cast,view(i*rad*(id==5?3:1),-.4,2100,-1400),id*1000.+i*25);
    }
    const auto& a=log.lag[0];const auto& b=log.lag[1];
    REQUIRE(a.count==5 && b.count==5);
    REQUIRE(std::abs(a.median(a.degrees)-std::cos(.4f))<.02f && std::abs(b.median(b.degrees)/a.median(a.degrees)-2)<.01f);
    REQUIRE(a.peakMetres>2.9f*a.median(a.metres) && a.median(a.metres)>.05f && a.median(a.metres)<.5f);
    cast={6,PointerCamera::capture(from),{}}; // a panel has no ground
    log.sample(cast,from,9000);log.sample(cast,from,9025);
    REQUIRE(a.count==5);
    std::printf("Cast log: median %.3f m %.2f deg, peak %.3f m.\n",a.median(a.metres),a.median(a.degrees),a.peakMetres);
}
} // namespace
int main() {
    unchanged();accuracy();repeats();limits();drift();
    std::puts("PASS: 0 changes nothing, 1 follows a game that is one frame late, stops, cuts, noise, limits and the cast log.");
}
