// Re-run brief holds on previously saved pointer-study + pointer-planes
// data. No window, device or input APIs. Motion between samples and the
// physical hand are simulated. Use one Fixed Mode series per recording
// for depth tests. --motion takes individual Fixed or Orbit series.
#include "PointerAim.h"
#include "PointerPresentation.h"
#include "Bridge.h"
#include "ReferenceAim.h"
#include <type_traits>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace vr;
using Path=std::filesystem::path;
using Vec=std::array<double,3>;
void require(bool ok,const char* error) {
    if(!ok) throw std::runtime_error(error);
}
std::ifstream table(const Path& file,const char* prefix) {
    std::ifstream stream(file);
    std::string line;
    require(bool(std::getline(stream,line)) && line.rfind(prefix,0)==0,"Missing or invalid table");
    return stream;
}
struct Pose {
    uint64_t tick{};
    float heading{},pitch{},desk{};
    Vec seat{};
    PointerView::Bounds bounds{};
    double ms{},age{};
    PointerRig rig{};
    good_render::Camera game{};
    Lens lens{};
};
std::vector<Pose> poses(const Path& root,bool direct=false) {
    const auto series=direct ? root:root/"series"/"01";
    const bool orbit=std::filesystem::is_regular_file(series/"orbit.tsv");
    auto samples=table(series/"pairs.tsv","ms tick seq yaw pitch desk ");
    auto frusta=table(series/"frusta.tsv","tick seq h v ");
    std::vector<Pose> out;
    std::string row,lens;
    while(std::getline(samples,row)) {
        require(out.size()<100000 && bool(std::getline(frusta,lens)),"Incomplete pose series");
        double p[20]{},q[32]{};
        std::istringstream a(row),b(lens);
        for(auto& n:p) require(bool(a>>n) && std::isfinite(n),"Invalid pose");
        for(auto& n:q) require(bool(b>>n) && std::isfinite(n),"Invalid frustum");
        require(p[1]==q[0] && p[2]==q[1] && p[1]>0 && p[1]<1.e15 &&
                (out.empty() || p[1]>=out.back().tick),"Mismatched pose clocks");
        const auto eye=[&](int i) {
            Eye e;
            e.left=float(q[i]);e.right=float(q[i+1]);e.down=float(q[i+2]);e.up=float(q[i+3]);
            return e;
        };
        HeadPoseSample head{true,uint64_t(p[1]),1};
        head.yaw=float(p[3]);head.pitch=float(p[4]);
        const float u=std::sin(head.yaw*.5f),v=std::cos(head.yaw*.5f);
        const float s=std::sin(head.pitch*.5f),c=std::cos(head.pitch*.5f);
        head.orientation[0]=v*s;head.orientation[1]=u*c;
        head.orientation[2]=-u*s;head.orientation[3]=v*c;
        const float seat[]{float(p[10]),float(p[11]),float(p[12])};
        const float feet[]{float(q[7]),float(q[8]),float(q[9])};
        auto rig=PointerRig::locate(head,eye(17),eye(28),float(p[5]),seat,feet,orbit,1);
        require(rig.time && (out.empty() || p[0]>=out.back().ms),"No common field or unordered pairs");
        auto game=PointerView::direction(float(p[8]),float(p[9])).head;
        for(int k=0;k<3;++k) game.position[k]=float(p[10+k]-p[13+k]);
        out.push_back({head.stamp,float(p[3]+p[5]),head.pitch,rig.desk,{p[10],p[11],p[12]},
                       rig.bounds,p[0],p[19],rig,game,{float(q[2]),float(q[3])}});
    }
    require(!out.empty(),"No paired eyes");
    return out;
}

// A bounded ring keeps the depth surface that was available to the
// original readback. Lost or retired reads stay missing.
constexpr unsigned capacity=16;
struct Plane {
    unsigned id{},w{},h{},step{};
    float farZ{};
    std::vector<float> buffer;
    bool next(std::ifstream& file) {
        uint32_t h5[5]{};
        file.read(reinterpret_cast<char*>(h5),sizeof h5);
        if(file.eof() && !file.gcount()) return false;
        require(file && h5[0]==0x31525047u && h5[1] && h5[1]<=4000 &&
                h5[2]<=4096 && h5[3]<=3072 && h5[4]>=2,"Invalid plane header");
        id=h5[1];step=h5[4];w=h5[2]/step;h=h5[3]/step;
        require(w && h && w*h<=1024*1024,"Invalid plane extent");
        buffer.resize(w*h);
        file.read(reinterpret_cast<char*>(&farZ),sizeof farZ);
        file.read(reinterpret_cast<char*>(buffer.data()),buffer.size()*sizeof(float));
        require(file && std::isfinite(farZ) && farZ>.08f,"Truncated or invalid depth plane");
        return true;
    }
    // Audit files sample the top left pixel of each step x step block,
    // not the block centre. Convert only continuous neighbourhoods into
    // centred inverse-depth samples for the simulated late GPU patch.
    // Key scoring uses the independent original samples below.
    std::vector<float> centred;
    float value(float x,float y) const {
        const auto nearest=buffer[std::clamp(int(y+.5f),0,int(h)-1)*w+std::clamp(int(x+.5f),0,int(w)-1)];
        if(!(x>=0 && x<w-1 && y>=0 && y<h-1))return nearest;
        const auto* a=buffer.data()+int(y)*w+int(x);
        const auto* b=a+w;
        const auto hi=std::max({a[0],a[1],b[0],b[1]});
        const auto lo=std::min({a[0],a[1],b[0],b[1]});
        if(!(hi<.998f && lo>0 && hi<=1.04f*lo))return nearest;
        const float s=x-int(x),t=y-int(y);
        return 1.f/((1-t)*((1-s)/a[0]+s/a[1])+t*((1-s)/b[0]+s/b[1]));
    }
    void centre() {
        centred.resize(w*h);
        const float phase=.5f-.5f/step;
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)
            centred[y*w+x]=value(x+phase,y+phase);
    }
    PointerPatch patch(const PointerSample& read) const {
        const auto crop=read.area(int(w),int(h));
        const auto& data=centred.empty()?buffer:centred;
        return {crop,data.data()+crop.top*w+crop.left,int(w),farZ};
    }
};
struct Sample {
    uint64_t tick{};
    int serial{},k{},measured{},width{},height{};
    bool current{};
    float feet[3]{},arm[3]{};
    good_render::Camera camera{};
    Lens lens{};
    PointerView head{};
    bool parse(const std::string& line,const std::vector<Pose>& poses,size_t& index) {
        std::istringstream in(line);
        double f[32]{};
        for(auto& n:f) require(bool(in>>n) && std::isfinite(n),"Invalid pointer sample");
        require(f[0]>=1 && f[0]<=4000 && f[1]>=1 && f[1]<1.e15 &&
                f[3]>=0 && f[3]<27 && f[12]>=0 && f[12]<f[0] &&
                f[30]>=320 && f[30]<=16384 && f[31]>=160 && f[31]<=16384,"Invalid source dimensions or timing");
        serial=int(f[0]);tick=uint64_t(f[1]);k=int(f[3]);measured=int(f[12]);
        require(f[0]==serial && f[1]==tick && f[3]==k && f[12]==measured &&
                std::floor(f[30])==f[30] && std::floor(f[31])==f[31],"Fractional index");
        if(k>=18) return false;
        width=int(f[30]);height=int(f[31]);lens={float(f[9]),float(f[10])};
        while(index+1<poses.size() && poses[index+1].tick<=tick) ++index;
        const auto& p=poses[index];
        require(tick>=p.tick && lens.valid(),"Camera timeline mismatch");
        current=f[4]!=0 && tick-p.tick<=120;
        head=PointerView::direction(p.heading,p.pitch);head.bounds=p.bounds;
        head.recentered=true;head.deskYaw=p.desk;
        for(int i=0;i<3;++i) {
            feet[i]=float(f[i+15]);arm[i]=float(p.seat[i])-feet[i];
            camera.position[i]=float(f[i+18]);
            camera.front[i]=float(f[i+21]);camera.up[i]=float(f[i+24]);
        }
        return true;
    }
    Vec direction(PointerContact tip) const {
        const double x=(2*tip.x-1)*lens.tanX,y=(1-2*tip.y)*lens.tanY;
        Vec ray{};
        for(int i=0;i<3;++i) {
            const int j=(i+1)%3,k2=(i+2)%3;
            const auto* up=camera.up;
            const auto* front=camera.front;
            ray[i]=front[i]+up[i]*y+x*(up[j]*front[k2]-up[k2]*front[j]);
            if(tip.z>0) ray[i]+=(camera.position[i]-feet[i]-arm[i])/tip.z;
        }
        const double r=std::hypot(ray[0],ray[1],ray[2]);
        require(r>1.e-6 && std::isfinite(r),"Invalid contact");
        for(auto& n:ray) n/=r;
        return ray;
    }
};
enum Policy { Gap,PoseOnly,Partial,Full,Count };
double degrees(Vec a,Vec b) {
    const auto chord=std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    return std::asin(std::min(1.,chord*.5))*114.591559026;
}
template<class Aim> struct Track {
    Aim aim;
    std::array<PointerSample,capacity> history{};
    std::array<uint64_t,capacity> times{};
    PointerContact advance(const Sample& s,const Plane& plane,int phase,int count,Policy policy) {
        const bool hold=phase>=16-count && phase<16;
        if(hold && policy==Gap) {aim.hidden(s.tick);return {};}
        if(hold && (policy==PoseOnly || (policy==Partial && s.serial%3==0))) {
            aim.hidden(s.tick,s.camera,s.lens,s.feet,s.arm,&s.head);
            return {};
        }
        // Move to another part of the window between gestures. At the
        // release introduce two pixels of movement in either direction.
        constexpr float grid[]{.006f,.1f,.2f,.3f,.5f,.7f,.8f,.9f,.994f};
        const int gesture=s.serial/31,place=(gesture+7*s.k)%27;
        const int x=std::clamp(int(grid[(place*7+s.k)%9]*s.width)+
                                (phase>=16 ? 2*((gesture+s.k)%3-1):0),0,s.width-1);
        const int y=std::clamp(int(grid[(place/3+5*s.k)%9]*s.height)+
                                (phase>=16 ? 2*((s.k+1)%3-1):0),0,s.height-1);
        return point(s,plane,x,y,hold);
    }
    PointerContact point(const Sample& s,const Plane& plane,int x,int y,bool hold,const Plane* early=nullptr) {
        const float u=(x+.5f)/s.width,v=(y+.5f)/s.height;
        const auto* depth=&plane;
        int id=s.measured;
        if constexpr(std::is_same_v<Aim,PointerAim>) {
            // An explicitly requested timing experiment, never the
            // default. Simulate an early copy completed before Present.
            if(early && early->id==unsigned(s.serial)) {
                const auto guess=aim.preview(s.tick,s.camera,s.lens,s.feet,s.arm,s.head);
                if(guess.projection) {
                    id=s.serial;depth=early;
                    const auto pixel=guess.pixel(x,y,s.width,s.height);
                    history[id%capacity]=PointerSample::capture(s.camera,s.lens,s.feet,u,v,
                        (pixel.x+.5f)/s.width,(pixel.y+.5f)/s.height,id,s.arm);
                    times[id%capacity]=s.tick;
                }
            }
        }
        const auto& r=history[id%capacity];
        const auto when=times[id%capacity];
        const bool have=id && r.serial==uint64_t(id) && depth->id==r.serial &&
                        s.tick>=when && s.tick-when<=90;
        const auto patch=have ? depth->patch(r):PointerPatch{};
        const auto old=aim.mapping().pixel(x,y,s.width,s.height);
        const float inverse=have && std::abs((old.x+.5f)/s.width-r.u)<.12f &&
            std::abs((old.y+.5f)/s.height-r.v)<.14f ? patch.read(r.u,r.v) : -1.f;
        if(hold) aim.hidden(s.tick,s.camera,s.lens,s.feet,s.arm,&s.head,inverse,&r,s.serial,&patch);
        else aim.update(s.tick,s.camera,s.lens,s.feet,u,v,inverse,true,&r,s.arm,s.serial,&patch,&s.head);
        const auto [px,py]=aim.mapping().pixel(x,y,s.width,s.height);
        history[s.serial%capacity]=PointerSample::capture(s.camera,s.lens,s.feet,u,v,
            (px+.5f)/s.width,(py+.5f)/s.height,s.serial,s.arm);
        times[s.serial%capacity]=s.tick;
        auto tip=aim.contact();
        return tip.at(px,py,s.width,s.height) ? tip:PointerContact{};
    }
};
struct Result {
    unsigned samples{},missing{},unavailable{},overOne{},stale{};
    double peak{};
    void compare(const Sample& s,PointerContact ref,PointerContact actual) {
        if(!ref.z) {++unavailable;return;}
        ++samples;
        if(!actual.z) {++missing;return;}
        const double step=degrees(s.direction(ref),s.direction(actual));
        if(step>1) ++overOne;
        peak=std::max(peak,step);
    }
};
template<class Aim> struct Probe {
    int last{};
    Track<Aim> visible;
    std::array<std::array<Track<Aim>,8>,Count> held;
};
// A returning tip can agree exactly with the uninterrupted tip even
// when both are off target. Compare them separately with the surface
// at the actual game pixel in the current (not the delayed) depth plane.
// Independent check against the current complete plane, including
// surfaces well outside the readback. Scan the entire line twice per
// depth texel. The renderer never obtains this reference image.
struct Foreground {
    unsigned supported{},miss15{},miss100{},close{},closeMiss{};
    unsigned largeDepth{},reversals{},sourceSteps{};
    void check(const Plane& scene,const PointerProjection& map,float u,float v,const PointerSample& hover,double* error=nullptr) {
        const auto ray=map.direction(u,v);
        if(!(ray.v[2]>.07 && scene.w>2 && scene.h>2)) return;
        const auto* t=map.seat.translation;
        const int w=int(scene.w),h=int(scene.h);
        const double x=ray.v[0]/double(ray.v[2]),y=ray.v[1]/double(ray.v[2]);
        const double sx=w*.5/map.game.tanX,sy=-h*.5/map.game.tanY;
        const double x0=w*.5+x*sx,y0=h*.5+y*sy;
        const double dx=(t[0]-x*t[2])*sx,dy=(t[1]-y*t[2])*sy;
        const double length=std::max(std::abs(dx),std::abs(dy));
        // Ignore near-plane intersections, behind either observer.
        const double start=std::max(.3,t[2]+.35*ray.v[2]/ray.length);
        double lo=0,hi=1/start;
        auto cut=[&](double base,double step,int limit) {
            if(!step) return base>=0 && base<limit;
            double a=-base/step,b=(limit-base)/step;
            if(b<a) std::swap(a,b);
            lo=std::max(lo,a);hi=std::min(hi,b);
            return hi>=lo;
        };
        if(!cut(x0,dx,w) || !cut(y0,dy,h)) return;
        const int steps=std::clamp(int(std::ceil((hi-lo)*length*2)),1,4096);
        const double step=(hi-lo)/steps;
        int last=-1;
        double best=0,offset=0;
        for(int i=0;i<=steps;++i) {
            const double q=hi-step*i;
            const int a=int(x0+dx*q),b=int(y0+dy*q);
            if(a<=0 || a>=w-1 || b<=0 || b>=h-1) continue;
            const int index=b*w+a;
            if(index==last) continue;
            last=index;
            const float value=scene.buffer[index],z=value*scene.farZ;
            if(!(value>0 && value<.998f && z>start) || (best && z>=best)) continue;
            const double px=x0+dx/z,py=y0+dy/z;
            if(std::max(std::abs(px-(a+.5)),std::abs(py-(b+.5)))>.80) continue;
            int votes=0;
            for(int j=-1;j<=1;++j) for(int k=-1;k<=1;++k) {
                const auto f=scene.buffer[index+j*w+k];
                votes+=(f>0 && f<.998 && std::abs(f-value)<.037f*value);
            }
            if(votes<6) continue;
            best=z;
            offset=std::hypot(px-hover.u*w,py-hover.v*h);
        }
        if(!best) return;
        if(error)*error=offset;
        ++supported;miss15+=offset>15;miss100+=offset>100;
        if((best-t[2])*ray.length/ray.v[2]<20) {++close;closeMiss+=offset>15;}
    }
    void print() const {
        std::printf("Foreground on current depth plane: %u supported, %u over 15 texels, %u over 100, "
                    "%u of %u over 15 within 20 m.\n",supported,miss15,miss100,closeMiss,close);
        std::printf("Modeled 64 mm convergence: %u changes over 0.1 deg, %u immediate reversals. "
                    "Normalized game hover steps over 0.1: %u.\n",largeDepth,reversals,sourceSteps);
    }
};
Foreground foreground;
// Between two game frames, displace the hand by 24 client pixels in
// each direction. Compare the previous constant range and the fitted
// tangent against the same independent, current, full-depth scan.
// Report only the picks for which the game would receive a different
// pixel. Identical pixels cannot improve or regress.
struct LateAim {
    unsigned trials{},changed{},compared{},better{},worse{},lost{},won{},overThree{},savedThree{};
    double sum{},adjusted{},worst{};
    void check(const Plane& scene,const PointerMap& input,int x,int y,int w,int h) {
        auto baseline=input;
        baseline.surface={};
        for(int k=0;k<4;++k) {
            const int dx=x+(k==0?-24:k==1?24:0),dy=y+(k==2?-24:k==3?24:0);
            if(dx<0 || dy<0 || dx>=w || dy>=h)continue;
            ++trials;
            const auto p=baseline.pixel(dx,dy,w,h),q=input.pixel(dx,dy,w,h);
            if(p.x==q.x && p.y==q.y)continue;
            ++changed;
            auto error=[&](PointerMap::Pixel at) {
                double e=-1;
                PointerSample pick{};
                pick.u=(at.x+.5f)/w;pick.v=(at.y+.5f)/h;
                Foreground{}.check(scene,input.projection,(dx+.5f)/w,(dy+.5f)/h,pick,&e);
                return e;
            };
            const double old=error(p),now=error(q);
            if(old<0 || now<0)continue;
            ++compared;
            better+=old>now;worse+=old<now;
            overThree+=now-old>3;savedThree+=old-now>3;
            lost+=old<=15 && now>15;won+=old>15 && now<=15;
            sum+=old;adjusted+=now;
            worst=std::max(worst,now-old);
        }
    }
    void print() const {
        const double n=std::max(compared,1u);
        std::printf("Over three texels difference: %u better, %u worse.\n",savedThree,overThree);
        std::printf("Late 24 px: %u trials, %u changed, %u supported. Mean error %.3f to %.3f texels, "
                    "%u improved, %u worse, largest increase %.2f, 15 texel crossings %u recovered / %u lost.\n",
                    trials,changed,compared,sum/n,adjusted/n,better,worse,worst,won,lost);
    }
};
LateAim lateAim;
struct SweepResult {
    unsigned count{},missing{},outside{},step5{},step8{},miss1{},miss5{},lostDepth{};
    double peak{};
    void report(const char* kind) const {
        std::printf("%s\t%u\t%u\t%u\t%u\t%u\t%.4f\t%u\t%u\t%u\n",
                    kind,count,missing,outside,step5,step8,peak,miss1,miss5,lostDepth);
    }
};
template<class Aim> struct Sweep {
    Track<Aim> track;
    Vec previous{};
    double vergence{},lastChange{};
    float lastX{},lastY{};
    bool valid{};
    static bool visible(Vec ray,const PointerView& view) {
        const auto& up=view.head.up;
        const auto& f=view.head.front;
        double x=0,y=0,z=0;
        for(int i=0;i<3;++i) {
            const int j=(i+1)%3,k=(i+2)%3;
            x+=ray[i]*(up[j]*f[k]-up[k]*f[j]);
            y+=ray[i]*up[i];z+=ray[i]*f[i];
        }
        const auto& b=view.bounds;
        // Remove the inset that the controller leaves for the heel.
        auto limit=[](float t){return std::tan(std::atan(t)+.025);};
        return z>0 && x>=-z*limit(b.left) && x<=z*limit(b.right) &&
               y>=-z*limit(b.down) && y<=z*limit(b.up);
    }
    void run(const Sample& s,const Plane& old,const Plane& current,int kind,int k,SweepResult& result,bool early) {
        if(!s.current) {*this={};return;}
        constexpr float grid[]={.075f,.20f,.35f,.5f,.65f,.8f,.925f};
        float u=grid[k%7],v=grid[k/7];
        if(kind==1) {
            const float a=.052f*s.serial+.13f*k;
            u+=.058f*std::sin(a);v+=.045f*std::cos(.97f*a);
        } else if(kind==2) {
            const float a=.081f*s.serial+.55f*k;
            u=.5f+.25f*std::sin(a)+.21f*(2*u-1);v+=.055f*std::cos(a);
        }
        const int x=std::clamp(int(u*s.width),0,s.width-1);
        const int y=std::clamp(int(v*s.height),0,s.height-1);
        const auto contact=track.point(s,old,x,y,false,early?&current:nullptr);
        if(!contact.z) {++result.missing;valid=false;return;}
        const auto& hover=track.history[s.serial%capacity];
        const float inv=current.id==unsigned(s.serial)?current.patch(hover).read(hover.u,hover.v):-1.f;
        if(inv<0) {++result.lostDepth;valid=false;return;}
        const auto ray=s.direction(contact);
        if(valid && s.serial>31) {
            ++result.count;
            const double step=degrees(previous,ray);
            const double error=degrees(ray,s.direction({hover.u,hover.v,inv>0 ? 1.f/inv:-1.f}));
            result.peak=std::max(result.peak,step);
            result.step5+=step>5;result.step8+=step>8;
            result.outside+=!visible(ray,s.head);
            result.miss1+=error>1;result.miss5+=error>5;
        }
        if constexpr(std::is_same_v<Aim,PointerAim>) {
            const auto map=track.aim.mapping().projection;
            const auto* t=map.seat.translation;
            // Nominal vergence for a centered 64 mm eye pair at this
            // distance. The recordings do not supply a real user's IPD.
            const double z=contact.z;
            const double range=std::hypot((2*hover.u-1)*s.lens.tanX*z-t[0],
                                          (1-2*hover.v)*s.lens.tanY*z-t[1],z-t[2]);
            const double angle=z>0 ? 114.591559026*std::atan2(.032,range):0;
            const double change=angle-vergence;
            if(valid && s.serial>31) {
                foreground.check(current,map,(x+.5f)/s.width,(y+.5f)/s.height,hover);
                lateAim.check(current,track.aim.mapping(),x,y,s.width,s.height);
                foreground.largeDepth+=std::abs(change)>.1;
                foreground.reversals+=change*lastChange<0 && std::min(std::abs(change),std::abs(lastChange))>.1;
                foreground.sourceSteps+=std::hypot(hover.u-lastX,hover.v-lastY)>.1f;
            }
            lastChange=valid && s.serial>31 ? change:0;
            vergence=angle;lastX=hover.u;lastY=hover.v;
        }
        previous=ray;valid=true;
    }
};
template<class Aim> void study(const Path& root,Result (&results)[Count],SweepResult* scores,bool early=false) {
    const auto views=poses(root);
    auto input=table(root/"mouse-rays.tsv","id tick ms k steer ");
    const auto path=root/"pointer-planes.bin";
    require(std::filesystem::file_size(path)<=2400000000ull,"Invalid depth file size");
    std::ifstream file(path,std::ios::binary);
    std::array<Plane,capacity> ring;
    Plane next;
    bool pending=next.next(file);
    require(pending,"No planes");
    std::vector<Probe<Aim>> probes(18);
    std::vector<Sweep<Aim>> hand(scores ? 3*49:0);
    size_t pos{};
    std::string line;
    unsigned lastPlane=0;
    uint64_t lastTick=0;
    while(std::getline(input,line)) {
        Sample s;
        if(!s.parse(line,views,pos)) continue;
        auto& probe=probes[s.k];
        require(++probe.last==s.serial && s.tick>=lastTick,"Incomplete or unordered samples");
        lastTick=s.tick;
        while(pending && next.id<=unsigned(s.serial)) {
            require(lastPlane<next.id,"Unordered depth planes");
            lastPlane=next.id;
            std::swap(next,ring[next.id%capacity]);
            pending=next.next(file);
        }
        const auto& depth=ring[s.measured%capacity];
        if(scores && !s.k) {
            const auto& surface=ring[s.serial%capacity];
            for(int kind=0;kind<3;++kind) for(int k=0;k<49;++k)
                hand[kind*49+k].run(s,depth,surface,kind,k,scores[kind],early);
        }
        const int phase=s.serial%31;
        if(!s.current) {
            probe.visible.aim.reset();
            for(auto& policy:probe.held) for(auto& t:policy) t.aim.reset();
            if(s.serial>31 && phase==16) for(auto& r:results) r.stale+=8;
            continue;
        }
        const auto ref=probe.visible.advance(s,depth,phase,0,Full);
        for(int test=0;test<Count;++test) for(int i=0;i<8;++i) {
            auto actual=probe.held[test][i].advance(s,depth,phase,i+1,Policy(test));
            if(s.serial>31 && phase==16) results[test].compare(s,ref,actual);
        }
    }
    const int count=probes[0].last;
    require(count>=47 && count<=int(lastPlane)+5,"Missing depth or too few samples");
    for(int k=0;k<18;++k) require(probes[k].last==(k<9 || probes[9].last?count:0),"Incomplete grid");
}
// Reconstruct feedback timing with the last recorded eye pose at or
// before game capture. Windows tick resolution and unrecorded intra-frame
// motion limit this comparison. The distances and hand are synthetic.
struct MotionScore {
    uint64_t steps{},two{},five{},outsideTile{};
    double worst{};
    void record(Vec a,Vec b,bool sampled) {
        const auto change=degrees(a,b);
        worst=std::max(worst,change);++steps;
        two+=change>2;five+=change>5;outsideTile+=!sampled;
    }
    void print(const char* path) const {
        std::printf("%s\t%llu\t%llu\t%llu\t%.4f\t%llu\n",path,
                    steps,two,five,worst,outsideTile);
    }
};

void motion(const Path& path,MotionScore& old,MotionScore& fresh) {
    const auto views=poses(path,true);
    constexpr int width=2560,height=1440;
    constexpr float ranges[]{.5f,.25f,.1f,.05f,0.f};
    constexpr float columns[]{.06f,.28f,.5f,.72f,.94f},rows[]{.12f,.5f,.88f};
    struct Pair {Vec before,after;};
    std::array<Pair,75> last{};
    bool continuous=false;
    for(size_t i=1;i<views.size();++i) {
        const auto& v=views[i];
        const auto& prev=views[i-1];
        size_t j=i;
        while(j && views[j].ms>v.ms-v.age) --j;
        const auto& earlier=views[j];
        const auto close=[](float a,float b) {return std::abs(std::remainder(a-b,6.283185307f))<.15f;};
        if(!(v.ms>600 && v.age>=0 && v.age<=100 && v.ms-prev.ms<60 &&
             v.ms-earlier.ms<=120 && close(v.desk,earlier.desk) && close(v.desk,prev.desk) &&
             close(v.rig.yaw,prev.rig.yaw) && close(v.pitch,prev.pitch))) {
            continuous=false;continue;
        }
        Sample eye;
        eye.camera=v.game;eye.lens=v.lens;
        std::copy_n(v.rig.origin,3,eye.arm);
        // Express each tip in desk axes. A real mouse turn should move
        // the world under the cursor, not count as pointer instability.
        auto local=[&](PointerContact p) {
            const auto ray=eye.direction(p);
            const double s=std::sin(double(v.desk)),c=std::cos(double(v.desk));
            return Vec{c*ray[0]+s*ray[2],ray[1],-s*ray[0]+c*ray[2]};
        };
        size_t slot=0;
        for(float inverse:ranges) {
            const auto map=earlier.rig.projection(v.game,v.lens,inverse);
            const auto hover=PointerInput::bind({{},map},v.game,earlier.rig).updated(v.rig,v.tick);
            for(float h:columns) for(float k:rows) {
                const int x=int(width*h),y=int(height*k);
                const float u=(x+.5f)/width,t=(y+.5f)/height;
                FrameInfo f{};
                f.camera=v.game;f.lens=v.lens;f.mapped=true;f.generation=1;
                f.cursorContact=map.contact(u,t);
                f.grid=map.grid(f.cursorContact,u,t,width,height);
                f.grid.inverseMetres=inverse;f.grid.orbit=v.rig.orbit;f.grid.epoch=1;
                f.cursorX=f.cursorContact.x;f.cursorY=f.cursorContact.y;
                const auto tile=PointerRect::tile(width,height,int(f.cursorX*width),int(f.cursorY*height));
                const auto before=local(f.cursorContact);
                require(locatePointer(f,v.rig,v.tick),"Failed to register a test ray");
                const auto after=local(f.cursorContact);
                const auto q=hover.pixel(x,y,width,height);
                require(hover.projection && f.cursorContact.at(q.x,q.y,width,height),
                        "The queue and the stereo tip addressed different pixels");
                auto& prior=last[slot++];
                if(continuous) {
                    old.record(before,prior.before,true);
                    fresh.record(after,prior.after,tile.local(f.cursorX,f.cursorY));
                }
                prior={before,after};
            }
        }
        continuous=true;
    }
}
} // namespace

#include "ReplayCasts.inl"
int main(int argc,char** argv) try {
    if(argc>1 && std::string(argv[1])=="--casts") {
        const bool early=argc>2 && std::string(argv[2])=="--early";
        const int root=early?3:2;
        require(argc>=root+2,"Usage: ReplayPress --casts [--early] <audit-root> <take> [<take> ...]");
        cast_replay::run(argv[root],std::vector<std::string>(argv+root+1,argv+argc),early);
        return 0;
    }
    if(argc>1 && std::string(argv[1])=="--motion") {
        require(argc>2,"Usage: ReplayPress --motion <series-directory> [<series-directory> ...]");
        MotionScore old{},current{};
        for(int i=2;i<argc;++i) motion(argv[i],old,current);
        require(old.steps && current.steps==old.steps,"No continuous pairs");
        std::puts("Stationary hand, modeled delay and range, recorded camera path");
        std::puts("pose\tsteps\tover 2\tover 5\tpeak degrees\toutside test crop");
        old.print("earlier");current.print("paired");
        return 0;
    }
    bool sweep=false,reference=false,early=false;
    int first=1;
    for(;first<argc;++first) {
        const std::string option=argv[first];
        if(option=="--sweep") sweep=true;
        else if(option=="--reference") reference=true;
        else if(option=="--early") early=true;
        else break;
    }
    require(argc>first && (!early || (sweep && !reference)),
            "Usage: ReplayPress [--reference] [--sweep [--early]] <audit-root> [<audit-root> ...]");
    Result r[Count]{};
    SweepResult scores[3]{};
    for(int i=first;i<argc;++i) {
        if(reference) study<ReferenceAim>(argv[i],r,sweep?scores:nullptr);
        else study<PointerAim>(argv[i],r,sweep?scores:nullptr,early);
    }
    std::puts(reference ? "Reference controller 0.9.49.33":"Current controller");
    const char* names[]{"clock only","camera only","camera + partial depth","camera + depth"};
    std::puts("path\tmatched reference\tmissing tip\tover 1 degree\tpeak degrees\treference unavailable\tstale or inactive");
    for(int i=0;i<Count;++i) {
        require(r[i].samples>r[i].missing,"No registered returns to compare");
        std::printf("%s\t%u\t%u\t%u\t%.6f\t%u\t%u\n",names[i],r[i].samples,r[i].missing,
                    r[i].overOne,r[i].peak,r[i].unavailable,r[i].stale);
    }
    if(sweep) {
        std::puts(early?"Sweep assumes same-frame depth is ready":"Sweep uses recorded readback timing");
        std::puts("hand\tcompared\tmissing tip\toutside\tstep>5\tstep>8\tpeak\tsurface>1\tsurface>5\tno current depth");
        scores[0].report("still");scores[1].report("fine");scores[2].report("wide");
        if(!reference) {foreground.print();lateAim.print();}
    }
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"ReplayPress: %s\n",e.what());
    return 1;
}
