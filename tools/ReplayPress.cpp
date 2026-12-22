// Re-run brief holds on previously saved pointer-study + pointer-planes
// data. No window, device or input APIs. Motion between samples and the
// physical hand are simulated. Use one Fixed Mode series per recording.
#include "PointerAim.h"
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
    float heading{},pitch{};
    Vec seat{};
    PointerView::Bounds bounds{};
};
std::vector<Pose> poses(const Path& root) {
    const auto series=root/"series"/"01";
    auto samples=table(series/"pairs.tsv","ms tick seq yaw pitch desk ");
    auto frusta=table(series/"frusta.tsv","tick seq h v ");
    struct Eye {float left,right,up,down;};
    std::vector<Pose> out;
    std::string row,lens;
    while(std::getline(samples,row)) {
        require(out.size()<100000 && bool(std::getline(frusta,lens)),"Incomplete pose series");
        double p[13]{},q[32]{};
        std::istringstream a(row),b(lens);
        for(auto& n:p) require(bool(a>>n) && std::isfinite(n),"Invalid pose");
        for(auto& n:q) require(bool(b>>n) && std::isfinite(n),"Invalid frustum");
        require(p[1]==q[0] && p[2]==q[1] && p[1]>0 && p[1]<1.e15 &&
                (out.empty() || p[1]>=out.back().tick),"Mismatched pose clocks");
        const auto eye=[&](int i) {
            return Eye{float(std::atan(q[i])),float(std::atan(q[i+1])),
                       float(std::atan(q[i+3])),float(std::atan(q[i+2]))};
        };
        const auto bounds=PointerView::Bounds::common(eye(17),eye(28));
        require(bounds.left>0,"No common field of view");
        out.push_back({uint64_t(p[1]),float(p[3]+p[5]),float(p[4]),{p[10],p[11],p[12]},bounds});
    }
    require(!out.empty(),"No paired eyes");
    return out;
}

// A bounded ring keeps the depth surface that was available to the
// original readback. Lost or retired reads stay missing.
constexpr unsigned capacity=16;
struct Plane {
    unsigned id{},w{},h{};
    float farZ{};
    std::vector<float> buffer;
    bool next(std::ifstream& file) {
        uint32_t h5[5]{};
        file.read(reinterpret_cast<char*>(h5),sizeof h5);
        if(file.eof() && !file.gcount()) return false;
        require(file && h5[0]==0x31525047u && h5[1] && h5[1]<=4000 &&
                h5[2]<=4096 && h5[3]<=3072 && h5[4]>=2,"Invalid plane header");
        id=h5[1];w=h5[2]/h5[4];h=h5[3]/h5[4];
        require(w && h && w*h<=1024*1024,"Invalid plane extent");
        buffer.resize(w*h);
        file.read(reinterpret_cast<char*>(&farZ),sizeof farZ);
        file.read(reinterpret_cast<char*>(buffer.data()),buffer.size()*sizeof(float));
        require(file && std::isfinite(farZ) && farZ>.08f,"Truncated or invalid depth plane");
        return true;
    }
    PointerPatch patch(const PointerSample& read) const {
        const auto crop=PointerRect::around(int(w),int(h),int(read.u*w),int(read.v*h),true);
        return {crop,buffer.data()+crop.top*w+crop.left,int(w),farZ};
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
struct Track {
    PointerAim aim;
    std::array<PointerSample,capacity> history{};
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
        const float u=(x+.5f)/s.width,v=(y+.5f)/s.height;
        const auto& r=history[s.measured%capacity];
        const bool have=s.measured && r.serial==uint64_t(s.measured) && plane.id==r.serial;
        const auto patch=have ? plane.patch(r):PointerPatch{};
        const auto old=aim.field().at(u,v);
        const float inverse=have && std::abs(PointerField::apply(u,old.x)-r.u)<.12f &&
            std::abs(PointerField::apply(v,old.y)-r.v)<.14f ? patch.read(r.u,r.v) : -1.f;
        if(hold) aim.hidden(s.tick,s.camera,s.lens,s.feet,s.arm,&s.head,inverse,&r,s.serial,&patch);
        else aim.update(s.tick,s.camera,s.lens,s.feet,u,v,inverse,true,&r,s.arm,s.serial,&patch,&s.head);
        const auto field=aim.field();
        const int px=PointerField::pixel(x,s.width,field.x),py=PointerField::pixel(y,s.height,field.y);
        history[s.serial%capacity]=PointerSample::capture(s.camera,s.lens,s.feet,u,v,
            (px+.5f)/s.width,(py+.5f)/s.height,s.serial,s.arm);
        auto tip=aim.contact();
        if(x==0 || x==s.width-1) tip.x=u;
        if(y==0 || y==s.height-1) tip.y=v;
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
        auto d=s.direction(ref),p=s.direction(actual);
        const auto chord=std::hypot(d[0]-p[0],d[1]-p[1],d[2]-p[2]);
        const double degrees=std::asin(std::min(1.,chord*.5))*114.591559026;
        if(degrees>1) ++overOne;
        peak=std::max(peak,degrees);
    }
};
struct Probe {
    int last{};
    Track visible;
    std::array<std::array<Track,8>,Count> held;
};
void study(const Path& root,Result (&results)[Count]) {
    const auto views=poses(root);
    auto input=table(root/"mouse-rays.tsv","id tick ms k steer ");
    const auto path=root/"pointer-planes.bin";
    require(std::filesystem::file_size(path)<=2400000000ull,"Invalid depth file size");
    std::ifstream file(path,std::ios::binary);
    std::array<Plane,capacity> ring;
    Plane next;
    bool pending=next.next(file);
    require(pending,"No planes");
    std::vector<Probe> probes(18);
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
} // namespace

int main(int argc,char** argv) try {
    require(argc>=2,"Usage: ReplayPress <audit-root> [<audit-root> ...]");
    Result r[Count]{};
    for(int i=1;i<argc;++i) study(argv[i],r);
    const char* names[]{"clock only","camera only","camera + partial depth","camera + depth"};
    std::puts("path\tmatched reference\tmissing tip\tover 1 degree\tpeak degrees\treference unavailable\tstale or inactive");
    for(int i=0;i<Count;++i) {
        require(r[i].samples>r[i].missing,"No registered returns to compare");
        std::printf("%s\t%u\t%u\t%u\t%.6f\t%u\t%u\n",names[i],r[i].samples,r[i].missing,
                    r[i].overOne,r[i].peak,r[i].unavailable,r[i].stale);
    }
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"ReplayPress: %s\n",e.what());
    return 1;
}
