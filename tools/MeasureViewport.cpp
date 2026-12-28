// Counterfactual source-camera lenses on the same recorded stereo pairs.
// Frustum overlap only. Neither observed geometry nor an estimate of FPS.
#include "ConeOverlap.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
using namespace vr;
using Reading=ConeOverlap::Reading;
struct Sample {
    float h,v;
    Eye left,right;
    Reading measure(float tx,float ty) const {
        return ConeOverlap::both(ConeOverlap::measure(left,tx,ty),ConeOverlap::measure(right,tx,ty));
    }
};
struct Stats {
    const char* name;
    double nearSum{},farSum{},centerSum{},badCenter{},width{},height{};
    void count(const Reading& r,float h,float v) {
        if(!r.central()) throw std::runtime_error("Invalid pose or lens");
        nearSum+=r.close;
        farSum+=r.distant;
        centerSum+=r.centre;
        badCenter+=r.centre<.95f;
        width+=std::atan(double(h))*114.591559;
        height+=std::atan(double(v))*114.591559;
    }
    void print(unsigned n) const {
        const double unit=100./n;
        std::printf("%-25s %6.2f %6.2f  %6.2f %6.2f %6.2f %6.2f\n",name,width/n,height/n,
                    unit*nearSum,unit*farSum,unit*centerSum,unit*badCenter);
    }
};

void report(const std::filesystem::path& path) {
    std::ifstream frusta(path/"frusta.tsv"),pairs(path/"pairs.tsv");
    std::string a,b;
    if(!std::getline(frusta,a) || !std::getline(pairs,b) ||
       a.find("tick seq h v camX")!=0 || b.find("sourceAge close far")==std::string::npos)
        throw std::runtime_error("Expected a stereo recording folder with matching pairs and frusta");
    const bool withUp=a.find(" cUpX cUpY cUpZ")!=std::string::npos;
    std::array<Stats,4> stats{Stats{"recorded"},Stats{"square, hold vertical"},
                              Stats{"square, hold diagonal"},Stats{"square, hold horizontal"}};
    unsigned n=0;
    while(std::getline(frusta,a)) {
        if(!std::getline(pairs,b)) throw std::runtime_error("Missing pair");
        Sample sample{};
        uint64_t tick{},id{},other{},sequence{};
        double ignore{};
        std::istringstream f(a),p(b);
        f>>tick>>id>>sample.h>>sample.v;
        for(int k=0;k<6;++k) f>>ignore;
        for(auto* eye:{&sample.left,&sample.right}) {
            for(auto& x:eye->orientation) f>>x;
            for(auto& x:eye->position) f>>x;
            f>>eye->left>>eye->right>>eye->down>>eye->up;
        }
        if(withUp) {
            for(unsigned i=0;i<3;++i) if(!(f>>ignore) || !std::isfinite(ignore))
                throw std::runtime_error("Missing captured up vector");
        }
        p>>ignore>>other>>sequence;
        for(int k=3;k<20;++k) p>>ignore;
        double close{},farValue{};
        p>>close>>farValue;
        std::string extra;
        if(!f || !p || tick!=other || id!=sequence || (f>>extra) || (p>>extra))
            throw std::runtime_error("Mismatched pose or invalid columns");
        const float h=sample.h,v=sample.v;
        const auto recorded=sample.measure(h,v);
        if(!(std::abs(close-recorded.close)<.0001 && std::abs(farValue-recorded.distant)<.0001))
            throw std::runtime_error("Control does not reproduce recorded coverage");
        stats[0].count(recorded,h,v);
        const float d=std::sqrt(.5f*(h*h+v*v));
        stats[1].count(sample.measure(v,v),v,v);
        stats[2].count(sample.measure(d,d),d,d);
        stats[3].count(sample.measure(h,h),h,h);
        ++n;
    }
    if(!n || std::getline(pairs,b)) throw std::runtime_error("Incomplete stereo recording");
    std::printf("%s, %u pairs. Mean FOV in degrees and image-plane percentages for the weaker eye.\n",
                path.string().c_str(),n);
    std::puts("Source                         H      V      5m   100m centre  <95%");
    for(const auto& s:stats) s.print(n);
}
}
int main(int argc,char** argv) try {
    if(argc<2) throw std::runtime_error("Usage: MeasureViewport path/to/eyes/series/01 ...");
    for(int i=1;i<argc;++i) report(argv[i]);
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
