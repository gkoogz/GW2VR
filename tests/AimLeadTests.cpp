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
// A cast while the head turns. The add-on's own drag turned the camera at a
// steady rate and is let go with the key, so the game's smoothing carries
// the camera on by a shrinking step per frame. Nobody knows yet whether the
// pixel's camera is the newest or one frame old, nor whether the game takes
// the key in its next frame or the one after: all four, at two measured
// smoothings and the three rates asked for. Miss on the ground, 12 m boom.
void released() {
    constexpr double frame=28;
    double sum[4]{},worstGain=0;
    unsigned cases=0;
    for(double rate:{15.,60.,120.}) {
        std::printf("Head turn %3.0f deg/s, drag let go at the key. Miss in m with 0 / 1 / 2 frames ahead:",rate);
        for(double blend:{.335,.46}) for(int stale:{0,1}) for(int resolve:{1,2}) {
            constexpr int key=40;
            const double step=rate*rad*frame*.001;
            const auto yawAt=[&](int i) {
                if(i<=key)return i*step;
                double yaw=key*step,glide=step;
                for(int j=key;j<i;++j) {glide*=1-blend;yaw+=glide;}
                return yaw;
            };
            AimLead lead;
            for(int i=0;i<=key-stale;++i)lead.sample(i*frame,view(yawAt(i),-.42,2100,-1400),3);
            const auto game=view(yawAt(key+resolve),-.42,2100,-1400);
            double m[3];
            for(unsigned n=0;n<3;++n) {m[n]=miss(lead.at(lead.lead(n)),game);sum[n]+=m[n];}
            std::printf("  %.2f/%.2f/%.2f",m[0],m[1],m[2]);
            // One frame ahead is not worse than none, whatever is true. It
            // only draws level where the newest camera made the pixel, the
            // game takes the key at once and the camera brakes hardest.
            REQUIRE(m[1]<m[0]*1.03);
            worstGain=std::max(worstGain,m[1]/m[0]);
            ++cases;
        }
        std::puts("");
    }
    std::printf("Mean of %u cases: %.3f m with none, %.3f m with one frame, %.3f m with two. One frame leaves at most %.0f%% of the miss.\n",
                cases,sum[0]/cases,sum[1]/cases,sum[2]/cases,100*worstGain);
    REQUIRE(sum[1]<.5*sum[0]);
    // The menu: Automatic is one frame unless the rig switches it off.
    REQUIRE(AimLead::frames(0,true)==1 && AimLead::frames(0,false)==0 && AimLead::frames(1,false)==1 &&
            AimLead::frames(2,true)==2 && AimLead::frames(3,true)==0);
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
// A camera that stops dead from a steady turn: how far from it is the
// pixel's camera in the frames after. One step in the first, none after.
void stopped() {
    constexpr double frame=28;
    const auto off=[](const Camera& a,const Camera& b) {
        float d=0;
        for(int i=0;i<3;++i)d+=(a.front[i]-b.front[i])*(a.front[i]-b.front[i]);
        return 2*std::asin(.5f*std::sqrt(d))/rad/std::cos(.42f);
    };
    for(unsigned frames:{1u,2u}) {
        AimLead lead;
        const double step=60*frame*.001;
        for(int i=0;i<=20;++i)lead.sample(i*frame,view(i*step*rad,-.42,2100,-1400),3);
        const auto rest=view(20*step*rad,-.42,2100,-1400);
        REQUIRE(std::abs(off(lead.at(lead.lead(frames)),rest)-frames*step)<.02);
        lead.sample(21*frame,rest,3);
        const double first=off(lead.at(lead.lead(frames)),rest);
        lead.sample(22*frame,rest,3);
        const double second=off(lead.at(lead.lead(frames)),rest);
        std::printf("Stop from 60 deg/s with %u frame%s ahead: %.2f deg past the camera in the first frame it stands, %.2f in the next.\n",
                    frames,frames>1?"s":"",first,second);
        REQUIRE(std::abs(first-step)<.03 && second<.03);
    }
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
    // The first came from a camera at rest. The other four were made while
    // it turned: its step before the key, then the same two distances.
    const auto& t=log.before;
    REQUIRE(t.count==4 && log.turn[0].count==4 && log.turn[1].count==4);
    REQUIRE(std::abs(t.median(t.degrees)-std::cos(.4f))<.02f && t.peakDegrees<1);
    REQUIRE(std::abs(log.turn[0].median(log.turn[0].degrees)-a.median(a.degrees))<.001f &&
            log.turn[0].peakMetres==a.peakMetres);
    // A cast from a camera at rest is not among them, and a repeated report
    // is no rest.
    CastDrift still;
    for(int i=0;i<4;++i)still.sample({},from,i*25.);
    still.sample({1,PointerCamera::capture(from),{0,0,20}},from,100);
    still.sample({1,PointerCamera::capture(from),{0,0,20}},view(rad,-.4,2100,-1400),125);
    REQUIRE(still.lag[0].count==1 && !still.before.count && !still.turn[0].count);
    CastDrift repeat;
    for(int i=0;i<6;++i)repeat.sample({},view((i/2)*rad,-.4,2100,-1400),i*12.);
    repeat.sample({1,PointerCamera::capture(from),{0,0,20}},view(3*rad,-.4,2100,-1400),72);
    REQUIRE(repeat.before.count==1 && repeat.turn[0].count==1);
    // The rig's switch starts the figures over without counting the last
    // cast a second time against a camera it was never made for.
    repeat.restart();
    repeat.sample({1,PointerCamera::capture(from),{0,0,20}},view(40*rad,-.4,2100,-1400),84);
    REQUIRE(!repeat.lag[0].count && !repeat.lag[1].count && !repeat.before.count);
    repeat.sample({1,PointerCamera::capture(from),{0,0,20}},view(41*rad,-.4,2100,-1400),96);
    repeat.sample({2,PointerCamera::capture(from),{0,0,20}},view(42*rad,-.4,2100,-1400),108);
    REQUIRE(repeat.lag[0].count==1 && repeat.before.count==1 && repeat.before.peakDegrees<1);
    // In time: the four turning casts above met the next camera 25 ms of
    // turn on and the one after 50 ms on (the fifth 75 and 150), with no
    // lead in use.
    const auto& q=log.need[0];const auto& r=log.need[1];
    REQUIRE(q.count==4 && r.count==4 && log.made.count==4 && !log.made.median(log.made.metres));
    REQUIRE(std::abs(q.median(q.metres)-25)<.2f && std::abs(r.median(r.metres)-50)<.4f);
    // A pixel made 50 ms ahead for a camera that turned on for one frame of
    // 25 ms and then stood: 25 ms too far, twice. After a rest no figure.
    CastDrift past;
    for(int i=0;i<6;++i)past.sample({},view(i*rad,-.4,2100,-1400),i*25.,50);
    const CastView led{1,PointerCamera::capture(view(7*rad,-.4,2100,-1400)),{0,0,20}};
    past.sample(led,view(6*rad,-.4,2100,-1400),150,50);past.sample(led,view(6*rad,-.4,2100,-1400),175,0);
    REQUIRE(past.need[0].count==1 && std::abs(past.need[0].median(past.need[0].metres)+25)<.2f &&
            std::abs(past.need[1].median(past.need[1].metres)+25)<.2f && past.made.median(past.made.metres)==50);
    CastDrift slow;
    for(int i=0;i<3;++i)slow.sample({},view(i*rad,-.4,2100,-1400),i*200.);
    slow.sample({1,PointerCamera::capture(from),{0,0,20}},view(3*rad,-.4,2100,-1400),600);
    REQUIRE(slow.before.count==1 && !slow.need[0].count);
}
} // namespace
int main() {
    unchanged();accuracy();released();repeats();stopped();limits();drift();
    std::puts("PASS: 0 changes nothing, 1 follows a game that is one frame late, stops, cuts, noise, limits and the cast log.");
}
