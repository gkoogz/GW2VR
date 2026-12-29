// Offline control experiment. How much of the independent eye geometry can
// the desktop depth reconstruct by itself? It cannot use eye data to fill
// holes or to choose a triangle. All depths in the rasterizer are in metres
// or reciprocal metres. The reference is read only after rasterization.
// --eye-camera is a separate lens-only count with no rasterization.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
constexpr float nearZ = .08f;
constexpr int limit = 4096;
using Depth = std::vector<float>;

struct Lens {
    int w{}, h{};
    float left{}, right{}, down{}, up{};
    float rayX(int x) const {return left + (x+.5f)*(right-left)/float(w);}
    float rayY(int y) const {return up + (y+.5f)*(down-up)/float(h);}
};
struct V3 {float x,y,z;};
V3 cross(V3 a,V3 b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
V3 operator+(V3 a,V3 b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
V3 operator*(V3 a,float k) {return {a.x*k,a.y*k,a.z*k};}
struct Camera {
    Lens game{},eye{};
    float farZ{};
    V3 axis{}; float scalar{};
    V3 origin{};
    V3 intoEye(V3 p) const {
        V3 v=p+origin*(-1.f);
        return v+cross(axis,cross(axis,v)+v*(-scalar))*2.f;
    }
};

struct Vertex {
    float x{},y{},inverse{},sourceZ{};
};
Vertex project(const Camera& c,int x,int y,float d) {
    float z=d*c.farZ;
    if(!(z>=nearZ && d<.998f)) return {};
    V3 v=c.intoEye({c.game.rayX(x)*z,c.game.rayY(y)*z,-z});
    if(!(-v.z>=nearZ)) return {};
    float inv=-1/v.z;
    const auto& eye=c.eye;
    return {(v.x*inv-eye.left)*eye.w/(eye.right-eye.left)-.5f,
            (v.y*inv-eye.up)*eye.h/(eye.down-eye.up)-.5f,inv,z};
}

// Integer coordinates are pixel centres. Drawn clockwise in a y-down image.
// Do not interpolate across an uncovered surface in the guarded variant.
// Limit giant boxes across the near plane in both variants. These are
// conservative omissions, not extrapolations of the field of view.
void triangle(Lens eye,Vertex a,Vertex b,Vertex c,bool guard,Depth& out) {
    if(!a.inverse || !b.inverse || !c.inverse) return;
    const float lo=std::min({a.sourceZ,b.sourceZ,c.sourceZ});
    const float hi=std::max({a.sourceZ,b.sourceZ,c.sourceZ});
    if(guard && hi-lo>std::max(.055f,.085f*lo)) return;
    const float x1=b.x-a.x,y1=b.y-a.y,x2=c.x-a.x,y2=c.y-a.y;
    const float area=x1*y2-y1*x2;
    if(!(area>1.e-8f)) return;
    const float l=std::max(0.f,std::min({a.x,b.x,c.x}));
    const float r=std::min(float(eye.w-1),std::max({a.x,b.x,c.x}));
    const float u=std::max(0.f,std::min({a.y,b.y,c.y}));
    const float v=std::min(float(eye.h-1),std::max({a.y,b.y,c.y}));
    if(r<l || v<u || r-l>2048 || v-u>2048) return;
    const int xl=int(std::ceil(l)),xr=int(r),yt=int(std::ceil(u)),yb=int(v);
    if(xl>xr || yt>yb) return;
    float inv=1/area;
    for(int y=yt;y<=yb;++y) {
        float* z=out.data()+y*eye.w;
        float dy=y-a.y;
        for(int x=xl;x<=xr;++x) {
            float dx=x-a.x,w1=dx*y2-dy*x2,w2=dy*x1-dx*y1;
            if(w1>=-area*.000001f && w2>=-area*.000001f && w1+w2<=area*1.000001f) {
                float q=a.inverse+(w1*(b.inverse-a.inverse)+w2*(c.inverse-a.inverse))*inv;
                z[x]=std::max(z[x],q);
            }
        }
    }
}

Depth draw(const Camera& c,const Depth& input,bool guard) {
    const auto& g=c.game;
    if(input.size()!=size_t(g.w*g.h)) throw std::runtime_error("Source size mismatch");
    Depth out(c.eye.w*c.eye.h);
    std::vector<Vertex> first(g.w),next(g.w);
    for(int y=0;y<g.h;++y) {
        for(int x=0;x<g.w;++x) {
            next[x]=project(c,x,y,input[y*g.w+x]);
            if(x && y) {
                triangle(c.eye,first[x-1],first[x],next[x],guard,out);
                triangle(c.eye,first[x-1],next[x],next[x-1],guard,out);
            }
        }
        first.swap(next);
    }
    return out;
}

struct Scores {
    int valid{},match{},center{},centerMatch{},edge{},edgeMatch{},missing{},tooNear{},tooFar{},empty{},overEmpty{};
    void print() const {
        for(int value:{valid,match,center,centerMatch,edge,edgeMatch,missing,tooNear,tooFar,empty,overEmpty})
            std::cout<<' '<<value;
        std::cout<<'\n';
    }
};
bool depthEdge(const Depth& reference,Lens lens,int x,int y) {
    const int i=y*lens.w+x;
    const float d=reference[i];
    auto cut=[&](int at) {
        float f=reference[at];
        return std::abs(f-d)>.1f*std::min(f,d)+1.e-7f;
    };
    return (x && cut(i-1)) || (x+1<lens.w && cut(i+1)) ||
           (y && cut(i-lens.w)) || (y+1<lens.h && cut(i+lens.w));
}
bool central(float x,float y) {return std::abs(x)<=.57735027f && std::abs(y)<=.57735027f;}

Scores score(Lens lens,const Depth& test,const Depth& reference) {
    if(test.size()!=reference.size() || test.size()!=size_t(lens.w*lens.h))
        throw std::runtime_error("Eye size mismatch");
    Scores s;
    for(int y=0;y<lens.h;++y) for(int x=0;x<lens.w;++x) {
        int i=y*lens.w+x;
        float d=reference[i],r=test[i];
        if(!(d>=0 && d<=1 && std::isfinite(r) && r>=0)) throw std::runtime_error("Invalid eye depth");
        if(d==0) {++s.empty;s.overEmpty+=r>0;continue;}
        bool edge=depthEdge(reference,lens,x,y);
        bool center=central(lens.rayX(x),lens.rayY(y));
        ++s.valid;s.edge+=edge;s.center+=center;
        if(!r) {++s.missing;continue;}
        float ref=nearZ/d,error=1/r-ref;
        bool good=std::abs(error)<=std::max(.04f,.0075f*ref);
        s.match+=good;
        s.centerMatch+=good && center;
        s.edgeMatch+=good && edge;
        s.tooNear+=error < -std::max(.14f,.06f*ref);
        s.tooFar+=error > std::max(.14f,.06f*ref);
    }
    return s;
}

int dimension(double x) {
    if(!(x>=2 && x<=limit) || x!=std::floor(x)) throw std::runtime_error("Unsupported dimensions");
    return int(x);
}

Camera readCamera(std::istream& poses,int frame,int side,int w,int h) {
    std::string line;
    Camera c{};
    bool found=false;
    while(std::getline(poses,line)) {
        std::istringstream row(line);
        int n,i;
        if(!(row>>n>>i) || n!=frame || i!=side) continue;
        if(found) throw std::runtime_error("Ambiguous camera");
        found=true;
        std::array<float,21> e{};
        for(unsigned j=2;j<e.size();++j) {
            if(!(row>>e[j]) || !std::isfinite(e[j])) throw std::runtime_error("Invalid camera row");
        }
        c.game={dimension(e[3]),dimension(e[4]),-e[6],e[6],-e[7],e[7]};
        c.eye={w,h,e[17],e[18],e[19],e[20]};
        c.farZ=e[5];c.axis={e[10],e[11],e[12]};c.scalar=e[13];c.origin={e[14],e[15],e[16]};
        float norm=e[10]*e[10]+e[11]*e[11]+e[12]*e[12]+e[13]*e[13];
        if(!(c.farZ>nearZ && c.farZ<1e6f && e[6]>.001f && e[7]>.001f && e[6]<100 && e[7]<100 &&
             e[18]-e[17]>.001f && e[20]-e[19]>.001f && std::abs(norm-1)<.004f &&
             std::abs(e[14])<1e4f && std::abs(e[15])<1e4f && std::abs(e[16])<1e4f))
            throw std::runtime_error("Out of range camera");
        for(unsigned j=17;j<=20;++j) if(std::abs(e[j])>100) throw std::runtime_error("Bad tangents");
    }
    if(!found) throw std::runtime_error("Missing camera");
    return c;
}

Depth readDepth(const fs::path& path,Lens lens) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    auto bytes=std::streamsize(sizeof(float)*lens.w*lens.h);
    if(!input || input.tellg()!=bytes) throw std::runtime_error("Missing or truncated depth");
    Depth out(lens.w*lens.h);
    if(!input.seekg(0).read(reinterpret_cast<char*>(out.data()),bytes))
        throw std::runtime_error("Depth read failed");
    return out;
}

// Test a decision made from the reprojected desktop alone. A gap anywhere
// in the square disqualifies its centre. Sliding extrema keep work linear
// in the number of pixels, even for a large guard band. Transpose each
// pass so both read complete rows. Discard incomplete border windows.
template<bool minimum>
Depth rowExtrema(const Depth& in,int w,int h,int radius) {
    Depth out(in.size());
    std::array<int,limit> queue;
    for(int y=0;y<h;++y) {
        const auto* row=in.data()+y*w;
        int first=0,end=0;
        for(int x=0;x<w;++x) {
            if(first<end && queue[first]<x-2*radius) ++first;
            while(first<end) {
                const float last=row[queue[end-1]];
                if(minimum ? last<row[x] : last>row[x]) break;
                --end;
            }
            queue[end++]=x;
            if(x>=2*radius) out[(x-radius)*h+y]=row[queue[first]];
        }
    }
    return out;
}
Depth smoothPatches(Lens lens,const Depth& mesh,int radius) {
    const int w=lens.w,h=lens.h;
    if(w<1 || h<1 || w>limit || h>limit || radius<0 || radius>limit || mesh.size()!=size_t(w)*h)
        throw std::runtime_error("Invalid patch extent");
    auto lo=rowExtrema<true>(rowExtrema<true>(mesh,w,h,radius),h,w,radius);
    auto hi=rowExtrema<false>(rowExtrema<false>(mesh,w,h,radius),h,w,radius);
    for(size_t i=0;i<mesh.size();++i)
        lo[i]=lo[i]>0 && hi[i]<=lo[i]*1.05f ? mesh[i] : 0;
    return lo;
}

// Idealized pre-cull control. Same optical center and orientation as one
// requested eye, original GW2 lens. Count which reference samples *could*
// fall on the desktop. No synthesis or depth agreement is implied.
struct RegionCounts {int valid{},inView{},edge{},edgeInView{},center{},centerInView{};};
RegionCounts eyeCamera(const Camera& camera,const Depth& reference) {
    const auto& e=camera.eye;
    const auto& g=camera.game;
    if(reference.size()!=size_t(e.w*e.h))throw std::runtime_error("Eye size mismatch");
    RegionCounts s;
    for(int y=0;y<e.h;++y) for(int x=0;x<e.w;++x) {
        const float depth=reference[y*e.w+x];
        if(!(depth>=0 && depth<=1))throw std::runtime_error("Invalid eye depth");
        if(depth==0)continue;
        const float u=e.rayX(x),v=e.rayY(y);
        const bool inside=u>=g.left && u<=g.right && v>=g.down && v<=g.up;
        const bool edge=depthEdge(reference,e,x,y),center=central(u,v);
        ++s.valid;s.edge+=edge;s.center+=center;
        if(inside) {++s.inView;s.edgeInView+=edge;s.centerInView+=center;}
    }
    return s;
}

enum class Study { Projection, Patches, EyeCamera };
void inspect(const fs::path& input,int index,Study study) {
    std::string name=input.filename().string();
    if(name.size()!=std::string("00-0-native-depth.f32").size() || name.substr(4)!="-native-depth.f32" ||
       name[2]!='-' || name[0]<'0' || name[0]>'9' || name[1]<'0' || name[1]>'9' ||
       (name[3]!='0' && name[3]!='1')) throw std::runtime_error("Expected NN-E-native-depth.f32");
    const auto dir=input.parent_path();
    auto prefix=name.substr(0,5);
    auto color=dir/(prefix+"native.ppm");
    if(!fs::exists(color)) color=dir/(prefix+"final.ppm");
    // Dimensions only. Never read color or supply the reference depth to draw().
    std::ifstream header(color,std::ios::binary);
    int w,h,maxval;
    std::string magic;
    if(!(header>>magic>>w>>h>>maxval) || magic!="P6" || maxval!=255)
        throw std::runtime_error("Missing or invalid reference dimensions");
    int frame=(name[0]-'0')*10+name[1]-'0',side=name[3]-'0';
    std::ifstream stream(dir/"eyes.tsv");
    Camera camera=readCamera(stream,frame,side,dimension(w),dimension(h));
    if(study==Study::EyeCamera) {
        auto s=eyeCamera(camera,readDepth(input,camera.eye));
        std::cout<<index<<' '<<side<<' '<<s.valid<<' '<<s.inView<<' '
                 <<s.edge<<' '<<s.edgeInView<<' '<<s.center<<' '<<s.centerInView<<'\n';
        return;
    }
    auto game=readDepth(dir/(name.substr(0,3)+"0-depth.f32"),camera.game);
    auto mesh=draw(camera,game,true);
    auto reference=readDepth(input,camera.eye);
    if(study==Study::Patches) {
        for(int radius:{0,8,16}) {
            auto s=score(camera.eye,radius?smoothPatches(camera.eye,mesh,radius):mesh,reference);
            std::cout<<index<<' '<<side<<' '<<radius<<' '<<s.valid<<' '<<s.valid-s.missing<<' '
                     <<s.match<<' '<<s.tooNear<<' '<<s.tooFar<<' '<<s.overEmpty<<'\n';
        }
        return;
    }
    for(bool guard:{true,false}) {
        if(!guard) mesh=draw(camera,game,false);
        auto scores=score(camera.eye,mesh,reference);
        std::cout<<index<<' '<<side<<' '<<int(guard);
        scores.print();
    }
}

void selfTest() {
    auto check=[](bool pass){if(!pass) throw std::runtime_error("Projection self-test failed");};
    // Compare every pixel with a direct square scan, including the border,
    // an incomplete window, small slopes, an uncovered pixel and a near edge.
    {
        Lens tile{51,43};
        Depth plane(tile.w*tile.h);
        for(int y=0;y<tile.h;++y) for(int x=0;x<tile.w;++x)
            plane[y*tile.w+x]=.5f+.0001f*float((x*17+y*9)%23);
        plane[15*tile.w+18]=0;
        plane[27*tile.w+34]=1;
        for(int r:{0,1,8,16,26}) {
            auto mask=smoothPatches(tile,plane,r);
            for(int y=0;y<tile.h;++y) for(int x=0;x<tile.w;++x) {
                float lo=2,hi=0;
                if(y>=r && x>=r && y+r<tile.h && x+r<tile.w) {
                    for(int j=y-r;j<=y+r;++j) for(int i=x-r;i<=x+r;++i) {
                        const float d=plane[j*tile.w+i];
                        lo=std::min(lo,d);hi=std::max(hi,d);
                    }
                } else lo=0;
                int k=y*tile.w+x;
                check(mask[k]==(lo>0 && hi<=lo*1.05f ? plane[k] : 0));
            }
        }
    }
    constexpr int w=256,h=192;
    Lens lens{w,h,-1,1,-.75f,.75f};
    Camera c{lens,lens,500,{},1,{}};
    Depth depth(w*h,20.f/c.farZ);
    auto output=draw(c,depth,true);
    Depth ref(w*h,nearZ/20);
    auto scores=score(lens,output,ref);
    check(scores.valid==w*h && scores.match==scores.valid && scores.center>0 &&
          scores.center==scores.centerMatch && !scores.edge && !scores.empty);
    for(int y=0;y<h;++y) for(int x=w/2;x<w;++x) depth[y*w+x]=5.f/c.farZ;
    c.origin.x=-3;
    output=draw(c,depth,true);
    auto naive=draw(c,depth,false);
    int mid=w*(h/2);
    check(output[mid+150]==0 && naive[mid+150]>.05f && naive[mid+150]<.2f);
    check(std::abs(output[mid+80]-.05f)<1e-6f && std::abs(output[mid+240]-.2f)<1e-6f);
    c.origin.x=3;
    output=draw(c,depth,true);
    check(std::abs(output[mid+80]-.2f)<1e-6f && output[mid+w-1]==0);
    c.eye.left=-.5f;c.eye.right=1.5f;c.origin={};
    output=draw(c,depth,true);
    check(std::abs(output[mid+85]-.2f)<1e-6f && output[mid+199]==0);
    c.axis={0,1,0};c.scalar=0;
    output=draw(c,depth,true);
    check(score(c.eye,output,ref).missing==w*h);
    c.axis={};c.scalar=1;
    std::fill(depth.begin(),depth.end(),1.f);
    output=draw(c,depth,true);
    check(score(c.eye,output,ref).missing==w*h);
    ref[mid]=0;
    output[mid]=1;
    scores=score(c.eye,output,ref);
    check(scores.empty==1 && scores.overEmpty==1 && scores.valid==w*h-1 && scores.edge==3);
    {
        Camera rig{};
        rig.eye={4,2,-2,2,-1,1};
        rig.game={48,24,-1,1,-1,1};
        rig.origin.x=9; // Position is overridden in this separate thought experiment.
        const Depth samples={1,1,.5f,.5f, 1,1,.5f,.5f};
        auto result=eyeCamera(rig,samples);
        check(result.valid==8 && result.inView==4 && result.edge==4 && result.edgeInView==4);
        rig.game=rig.eye;
        check(eyeCamera(rig,samples).inView==8);
        rig.game.left=1.6f;
        check(eyeCamera(rig,samples).inView==0);
    }
    std::istringstream pose("7 0 2 256 192 500 1 .75 1 -.08 0 0 0 1 -3 0 0 -1 1 -.75 .75 6");
    check(readCamera(pose,7,0,w,h).origin.x==-3);
    for(auto line:{"","7 0 2 256", "7 0 2 256 192 500 1 .75 1 -.08 0 0 0 1 -3 0 0 1 -1 -.75 .75",
                   "7 0 2 256 192 500 1 .75 1 -.08 0 0 0 0 -3 0 0 -1 1 -.75 .75"}) {
        std::istringstream bad(line);
        bool rejected=false;
        try {readCamera(bad,7,0,w,h);} catch(const std::runtime_error&) {rejected=true;}
        check(rejected);
    }
}
} // namespace

int wmain(int argc,wchar_t** argv) {
    try {
        if(argc==2 && std::wstring(argv[1])==L"--test") {selfTest();std::cout<<"PASS\n";return 0;}
        const std::wstring option=argc>=2?argv[1]:L"";
        const auto study=option==L"--patches"?Study::Patches:
                         option==L"--eye-camera"?Study::EyeCamera:Study::Projection;
        const int first=study==Study::Projection?1:2;
        if(argc<=first) throw std::runtime_error("Pass --test or [--patches | --eye-camera] NN-E-native-depth.f32 ...");
        if(study==Study::EyeCamera) std::cout<<"sample eye valid inView edge edgeInView center centerInView\n";
        else if(study==Study::Patches) std::cout<<"sample eye radius valid retained match tooNear tooFar overEmpty\n";
        else std::cout<<"sample eye guard valid match center centerMatch edge edgeMatch missing tooNear tooFar empty overEmpty\n";
        for(int i=first;i<argc;++i) inspect(argv[i],i-first+1,study);
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
