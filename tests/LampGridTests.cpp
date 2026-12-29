#include "LampGrid.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>

namespace {
using Grid=vr::audit::LampGrid;
using Mode=Grid::Mode;
using Mask=Grid::Mask;
struct Lamp {
    float position[3]{},reach{},color[3]{},fall{},axis[3]{},open{};
};
static_assert(sizeof(Lamp)==48);
struct Scene {
    float camera[3]{};
    std::vector<Lamp> lamps;
};
void require(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}

// Baseline transcribed from LitStereo::loadTrueLight. No precomputed
// distances, incremental writes, validation or shape tests in this arm.
struct Original {
    std::vector<Mask> masks;
    float grid[2][4]{};
    Original():masks(2*Grid::cells){}
    void build(const Scene& s) noexcept {
        std::fill(masks.begin(),masks.end(),Mask{});
        for(int g=0;g<2;++g) {
            const float size=g?640.f:160.f,half[]{16*size,16*size,8*size};
            for(int i=0;i<3;++i) grid[g][i]=std::floor(s.camera[i]/size)*size-half[i];
            grid[g][3]=size;
            for(size_t l=0;l<s.lamps.size();++l) {
                const auto& lamp=s.lamps[l];
                int lo[3],hi[3];
                constexpr int sides[]{32,32,16};
                for(int i=0;i<3;++i) {
                    lo[i]=int(std::clamp(std::floor((lamp.position[i]-lamp.reach-grid[g][i])/size),0.f,float(sides[i])));
                    hi[i]=int(std::clamp(std::floor((lamp.position[i]+lamp.reach-grid[g][i])/size),-1.f,float(sides[i]-1)));
                }
                for(int z=lo[2];z<=hi[2];++z) for(int y=lo[1];y<=hi[1];++y) for(int x=lo[0];x<=hi[0];++x) {
                    const int at[]{x,y,z};
                    float away=0;
                    for(int i=0;i<3;++i) {
                        const float a=grid[g][i]+at[i]*size,d=std::max({a-lamp.position[i],lamp.position[i]-a-size,0.f});
                        away+=d*d;
                    }
                    if(away<lamp.reach*lamp.reach)
                        masks[g*Grid::cells+x+32*(y+32*z)][l>>5]|=1u<<(l&31);
                }
            }
        }
    }
};
struct Trial {
    Grid grid;
    float origins[2][4]{};
    std::vector<Mask> uploaded;
    Trial():uploaded(2*Grid::cells) {grid.prepare();}
    template<Mode mode>
    void check(const Scene& s,const Original& old,int expected) {
        std::memset(origins,0xcd,sizeof origins);
        const int changed=grid.update<mode>(s.camera,s.lamps,origins);
        require(changed>=0 && changed<=3,"invalid changed grid mask");
        if(expected>=0)require(changed==expected,"unexpected reuse decision");
        require(!std::memcmp(origins,old.grid,sizeof origins),"grid origins differ");
        for(unsigned g=0;g<2;++g)if(changed&(1<<g))
            std::copy_n(grid.data()+g*Grid::cells,Grid::cells,uploaded.data()+g*Grid::cells);
        require(!std::memcmp(grid.data(),old.masks.data(),old.masks.size()*sizeof(Mask)),"CPU cells differ");
        require(uploaded==old.masks,"changed mask left obsolete cells in upload");
    }
};
struct Check {
    Original original;
    Trial rebuild,whole,slots;
    unsigned count{};
    void test(const Scene& s,int expected=-1) {
        original.build(s);
        rebuild.check<Mode::Rebuild>(s,original,3);
        whole.check<Mode::Whole>(s,original,expected);
        slots.check<Mode::Slots>(s,original,expected);
        ++count;
    }
    void reject(const Scene& bad,const Scene& good) {
        for(auto* t:{&slots,&whole})require(t->grid.update(bad.camera,bad.lamps,t->origins)==-1,
            "bad shape accepted");
        test(good,3);
    }
};

Scene synthetic(unsigned count,unsigned seed=1) {
    std::mt19937 rng(seed);
    Scene scene;
    for(unsigned i=0;i<count;++i) {
        Lamp lamp;
        for(float& p:lamp.position)p=(float(rng()%50000)-25000.f)*.125f;
        lamp.reach=float(32+rng()%1500);
        lamp.fall=1;
        scene.lamps.push_back(lamp);
    }
    return scene;
}
void controls(Check& c) {
    Grid blank;
    Scene s;
    float origins[2][4]{};
    require(blank.update(s.camera,s.lamps,origins)==-1,"unallocated grid accepted");
    c.test(s,3);c.test(s,0);
    for(auto n:{1u,31u,32u,33u,63u,64u,65u,95u,96u,97u,127u,128u,64u,1u,0u}) {
        s=synthetic(n);
        c.test(s,3);
        for(auto& l:s.lamps){l.color[0]=-2;l.axis[1]=.5f;l.open=1;l.fall=2;}
        c.test(s,0);
        if(n>1) {
            std::swap(s.lamps.front(),s.lamps.back());
            c.test(s,3);
            s.lamps.back().reach=std::nextafter(s.lamps.back().reach,0.f);
            c.test(s,3);
        }
    }
    s=synthetic(64);
    s.lamps[0].position[0]=0;c.test(s);
    s.lamps[0].position[0]=-0.f;c.test(s,3);
    s.camera[1]=-0.f;c.test(s,0);
    s.camera[1]=std::nextafter(160.f,0.f);c.test(s,0);
    s.camera[1]=160.f;c.test(s,1);
    s.camera[1]=640.f;c.test(s,3);
    s.camera[1]=std::nextafter(640.f,0.f);c.test(s,3);
    s.camera[1]=-.01f;c.test(s,3);
    s.camera[1]=-160;c.test(s,0);
    s.camera[1]=std::nextafter(-160.f,-200.f);c.test(s,1);
    // Touch the outer faces, cross them by a single ULP and use exact
    // tangencies as well as spheres larger than the complete volume.
    s={};
    for(float edge:{1280.f,2560.f,5120.f,10240.f})for(float sign:{-1.f,1.f}) {
        for(float p:{edge-160.f,edge,edge+160.f})for(float r:{160.f,std::nextafter(160.f,0.f),
                std::nextafter(160.f,200.f)})s.lamps.push_back({{sign*p,0,0},r});
    }
    s.lamps.push_back({{3,4,0},5});
    s.lamps.push_back({{0,0,0},std::nextafter(1e5f,0.f)});
    s.lamps.push_back({{0,0,0},std::numeric_limits<float>::min()});
    for(int k=0;k<3;++k) {
        c.test(s);
        for(auto& l:s.lamps)std::rotate(l.position,l.position+1,l.position+3);
    }
    const unsigned saved=_mm_getcsr();
    _mm_setcsr(saved^0x8000u);c.test(s,3);
    _mm_setcsr(saved);c.test(s,3);
    c.whole.grid.reset();c.slots.grid.reset();c.test(s,3);
    Scene bad=s;
    bad.lamps.resize(129);c.reject(bad,s);
    const float infinity=std::numeric_limits<float>::infinity();
    for(float v:{std::numeric_limits<float>::quiet_NaN(),infinity,-infinity}) {
        for(int i=0;i<3;++i) {
            bad=s;bad.camera[i]=v;c.reject(bad,s);
            bad=s;bad.lamps[17].position[i]=v;c.reject(bad,s);
        }
        bad=s;bad.lamps[32].reach=v;c.reject(bad,s);
    }
    for(float r:{0.f,-0.f,-1.f,1e5f}) {
        bad=s;bad.lamps[1].reach=r;c.reject(bad,s);
    }
    bad=s;bad.lamps[3].position[0]=1e6f;c.reject(bad,s);
    for(unsigned i=0;i<96;++i) {
        if(i%9==0)s=synthetic((i*67)%128+1,37+i);
        auto& l=s.lamps[(i*13)%s.lamps.size()];
        l.position[i%3]+=i%2?.25f:-.125f;
        if(i%7==0)s.camera[i%3]+=160;
        if(i%4==0)l.reach*=1.25f;
        c.test(s);
    }
}

// The fixed VLI1 prefix from LightInputs.h. No image payload is read.
Scene recorded(const char* name) {
    struct Header {
        uint32_t version,width,height,flags;
        uint64_t scene,time;
        uint32_t shadowWidth,shadowHeight,count,columns;
        float field[36],sun[56][4],past[32];
        Lamp lamps[128];
    } h{};
    static_assert(sizeof(Header)==7360);
    std::ifstream input(name,std::ios::binary);
    require(input.read(reinterpret_cast<char*>(&h),sizeof h) && h.version==0x31494c56 && (h.flags&1) &&
            h.count<=Grid::limit,"expected a lit VLI1 file");
    Scene s;
    std::copy_n(h.sun[13],3,s.camera);
    s.lamps.assign(h.lamps,h.lamps+h.count);
    Grid guard;
    guard.prepare();
    float origins[2][4]{};
    require(guard.update(s.camera,s.lamps,origins)==3,"invalid recorded lamp domain");
    return s;
}

// Force observation of complete output across separate timed calls. No
// allocation, equality oracle, scene generation or GPU emulation in timings.
volatile uint32_t witness=0;
struct Runner {
    Original old;
    Grid grid;
    float origins[2][4]{};
    Runner(){grid.prepare();}
    __declspec(noinline) int run(int method,const Scene& scene,unsigned sample) {
        int mask=3;
        switch(method) {
        case 0:old.build(scene);break;
        case 1:mask=grid.update<Mode::Rebuild>(scene.camera,scene.lamps,origins);break;
        case 2:mask=grid.update<Mode::Whole>(scene.camera,scene.lamps,origins);break;
        default:mask=grid.update<Mode::Slots>(scene.camera,scene.lamps,origins);break;
        }
        const auto* out=method?grid.data():old.masks.data();
        witness^=out[sample%(2*Grid::cells)][(sample>>7)&3];
        return mask;
    }
};
void measure(Check& check,const char* label,const std::vector<Scene>& series) {
    using Clock=std::chrono::steady_clock;
    for(int i=0;i<2;++i)for(const auto& s:series)check.test(s);
    constexpr int rounds=9;
    double times[4][rounds]{};
    unsigned skip=0;
    const int loops=std::max(2,64/int(series.size()));
    Runner runner;
    for(int r=0;r<rounds;++r)for(int k=0;k<4;++k) {
        const int method=(r+k)%4;
        runner.grid.reset();
        for(const auto& s:series)runner.run(method,s,0);
        unsigned sample=0,changes=0;
        const auto start=Clock::now();
        for(int j=0;j<loops;++j)for(const auto& s:series) {
            const int bits=runner.run(method,s,sample+=977);
            changes+=(bits&1)+((bits>>1)&1);
        }
        const auto end=Clock::now();
        times[method][r]=std::chrono::duration<double,std::micro>(end-start).count()/(series.size()*loops);
        if(method==3)skip=unsigned(2*series.size()*loops)-changes;
    }
    for(auto& run:times)std::sort(std::begin(run),std::end(run));
    std::printf("%-20s %4zu %10.3f %10.3f %10.3f %10.3f %10.3f %8.1f\n",label,series.front().lamps.size(),
        times[0][rounds/2],times[1][rounds/2],times[2][rounds/2],times[3][rounds/2],
        times[0][rounds/2]-times[3][rounds/2],256.*skip/(series.size()*loops));
}
void benchmark(Check& c,const std::vector<Scene>& actual) {
    std::puts("Median CPU us/scene, 9 rotating batches. Saved KiB counts eligible upload bytes only.");
    std::puts("scene                 n0   original       axes      whole      slots  old-slots save_KiB");
    measure(c,"empty",{Scene{}});
    for(unsigned n:{16u,55u,128u}) {
        auto base=synthetic(n),one=base,shift=base,reorder=base;
        one.lamps[0].position[0]+=.25f;
        shift.camera[1]=160;
        std::rotate(reorder.lamps.begin(),reorder.lamps.begin()+1,reorder.lamps.end());
        measure(c,"synthetic-static",{base});
        measure(c,"synthetic-one",{base,one});
        measure(c,"synthetic-near-snap",{base,shift});
        measure(c,"synthetic-rotate",{base,reorder});
        measure(c,"synthetic-all",{base,synthetic(n,27)});
    }
    if(actual.empty())return;
    std::printf("VLI1 counts:");
    for(const auto& s:actual)std::printf(" %zu",s.lamps.size());
    std::puts("");
    measure(c,"VLI1-cycle",actual);
    for(size_t i=0;i+1<actual.size();i+=2)
        measure(c,("VLI1-pair"+std::to_string(1+i/2)).c_str(),{actual[i],actual[i+1]});
}
}
int main(int argc,char** argv) {
    try {
        Check c;
        controls(c);
        if(argc>1) {
            require(!std::strcmp(argv[1],"--bench"),"usage: LampGridTests [--bench [VLI1 files...]]");
            std::vector<Scene> records;
            for(int i=2;i<argc;++i)records.push_back(recorded(argv[i]));
            benchmark(c,records);
        }
        std::printf("lamp grid passed: %u scenes, 3 candidates x 32768 cells, origins and uploads\n",c.count);
        return 0;
    } catch(const std::exception& e) {
        std::fprintf(stderr,"lamp grid: %s\n",e.what());
        return 1;
    }
}
