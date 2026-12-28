#pragma once

// An offline control for changing visibility, independent of game animation.
// Move a virtual object in front of the SOURCE camera only. The inputs to the
// eye and its physical lights do not change. This is a counterfactual, not a
// replay of a particular occlusion in GW2. Hold the clean picture as a known
// answer, never as an input to history. Write only aggregate measurements.
#include "View.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace vr::audit {
class OcclusionTrial {
    // Eye and source depth are in reversed view units and distance/far,
    // respectively. Green is in the final eight-bit display scale.
    static float real(uint32_t word) {
        float f;std::memcpy(&f,&word,sizeof(f));return f;
    }
    static uint32_t bits(float f) {
        uint32_t word;std::memcpy(&word,&f,sizeof(word));return word;
    }
    struct Stat {
        uint64_t tested{},absError{},wrong{},triples{},pulse{},energy{};
        uint64_t steps{},motion{},jumps{},slowTriples{},slowPulse{},slowEnergy{};
        int peak{},peakStep{};
    };
    struct Probe {
        uint32_t at,source;
        uint8_t bin,clear,prev,last;
        bool touched{};
        std::array<uint8_t,6> history{};
    };
    std::vector<Probe> probes_;
    std::array<std::array<Stat,4>,4> stats_{};
    const unsigned side_,width_,height_;
    unsigned step_{};
    static int intensity(const std::vector<uint32_t>& image,size_t i,unsigned side) {
        int sum=0;
        for(size_t j=i-side;j<=i+side;j+=side)
            for(size_t k=j-1;k<=j+1;++k) sum+=int((image[k]>>8)&255u);
        return (sum+4)/9;
    }
    static constexpr int limit=8;
    static void count(Stat& b,Probe& p,int shown,bool triple) {
        const int error=std::abs(shown-int(p.clear));
        b.tested++;b.absError+=error;b.wrong+=error>limit;
        if(triple) {
            const int a=int(p.last)-int(p.prev),c=int(p.last)-shown;
            const int magnitude=a*c>0?std::min(std::abs(a),std::abs(c)):0;
            ++b.triples;b.pulse+=magnitude>limit;b.energy+=magnitude;b.peak=std::max(b.peak,magnitude);
        }
    }
public:
    OcclusionTrial(unsigned side,unsigned width,unsigned height):side_(side),width_(width),height_(height) {}
    void select(const Eye& eye,const Lens& lens,float farZ,
                const std::vector<uint32_t>& depths,const std::vector<uint32_t>& source,
                const std::vector<uint32_t>& picture) {
        if(!probes_.empty() || side_<8 || width_<8 || height_<8 ||
           picture.size()!=size_t(side_)*side_ || depths.size()!=picture.size() ||
           source.size()!=size_t(width_)*height_) throw std::runtime_error("test dimensions");
        const auto* q=eye.orientation;
        std::vector<uint8_t> bins(depths.size());
        std::vector<uint32_t> indices(depths.size());
        for(unsigned y=0;y<side_;++y) for(unsigned x=0;x<side_;++x) {
            const auto i=y*side_+x;
            const float d=real(depths[i]);
            if(!(d>0 && d<1))continue;
            const float a=eye.left+(eye.right-eye.left)*(x+.5f)/side_;
            const float b=eye.up+(eye.down-eye.up)*(y+.5f)/side_;
            const float u=-q[1]-q[2]*b+q[3]*a;
            const float v=q[2]*a+q[0]+q[3]*b;
            const float t=q[0]*b-q[1]*a-q[3];
            const float m=.08f/d;
            const float px=eye.position[0]+m*(a+2*(q[1]*t-q[2]*v));
            const float py=eye.position[1]+m*(b+2*(q[2]*u-q[0]*t));
            const float z=-eye.position[2]+m*(1-2*(q[0]*v-q[1]*u));
            if(!(z>2 && z<farZ*.998f))continue;
            const float X=(.5f+.5f*px/(z*lens.tanX))*width_-.5f;
            const float Y=(.5f-.5f*py/(z*lens.tanY))*height_-.5f;
            if(!(X>width_*.04f && Y>height_*.04f && X<width_*.96f-1 && Y<height_*.96f-1))continue;
            const auto p=unsigned(Y)*width_+unsigned(X);
            auto on=[&](unsigned at) {
                const float value=real(source[at]);
                return value>0 && value<.998f && std::abs(value*farZ-z)<.01f*z;
            };
            if(!on(p) || !on(p+1) || !on(p+width_) || !on(p+width_+1))continue;
            indices[i]=p;
            bins[i]=z<12?1:z<45?2:z<140?3:4;
        }
        // Require complete native support across the whole 3x3 reference.
        for(unsigned y=1;y+1<side_;++y) for(unsigned x=1;x+1<side_;++x) {
            const auto i=y*side_+x;
            if(!bins[i]) continue;
            bool full=true;
            for(unsigned j=i-side_;j<=i+side_;j+=side_)
                full&=bins[j-1]!=0 && bins[j]!=0 && bins[j+1]!=0;
            if(full) probes_.push_back({i,indices[i],uint8_t(bins[i]-1),uint8_t(intensity(picture,i,side_)),0,0});
        }
        if(probes_.size()<1000)throw std::runtime_error("too few fully observed samples in the original capture");
    }
    void mask(std::vector<uint32_t>& color,std::vector<uint32_t>& depth,float farZ,int delta) const {
        const float z=1.2f/farZ;
        for(unsigned y=0;y<height_;++y) for(unsigned x=0;x<width_;++x) {
            const auto p=y*width_+x;
            if(((x+(y>>1)+step_*unsigned(delta))&255)<86 && real(depth[p])>z) {
                color[p]=0xff102909;depth[p]=bits(z);
            }
        }
    }
    void observe(const std::vector<uint32_t>& picture,const std::vector<uint32_t>& source,float farZ) {
        for(auto& p:probes_) {
            const auto i=p.source;
            const bool obstructed=real(source[i])*farZ<1.6f;
            const int shown=intensity(picture,p.at,side_);
            auto& distance=stats_[p.bin];
            count(distance[0],p,shown,step_>=2);
            auto& b=distance[0];
            if(step_) {
                const int d=std::abs(shown-int(p.last));
                ++b.steps;b.motion+=d;b.jumps+=d>limit;b.peakStep=std::max(b.peakStep,d);
            }
            // Also compare triples spaced 96 ms apart so slowing down a blink
            // cannot make the regression disappear from the measurements.
            const auto i6=step_%6;
            if(step_>=6) {
                const int peak=p.history[(i6+3)%6];
                const int a=peak-int(p.history[i6]),c=peak-shown;
                const int magnitude=a*c>0?std::min(std::abs(a),std::abs(c)):0;
                ++b.slowTriples;b.slowPulse+=magnitude>limit;b.slowEnergy+=magnitude;
            }
            p.history[i6]=uint8_t(shown);
            count(distance[obstructed?1:2],p,shown,false);
            if(!obstructed && p.touched) count(distance[3],p,shown,false);
            p.prev=p.last;p.last=uint8_t(shown);p.touched=obstructed;
        }
        ++step_;
    }
    void report(unsigned id,int delta) const {
        const char* range[]={"2-12","12-45","45-140","140+"};
        for(int i=0;i<4;++i) {
            const auto& a=stats_[i][0];
            if(!a.tested)continue;
            const auto normalize=[](uint64_t n,uint64_t total){return total?double(n)/total:0.;};
            std::printf("%u,%d,%s,%llu,%llu,%.5f,%.5f,%d",id,delta,range[i],
                        static_cast<unsigned long long>(a.tested),static_cast<unsigned long long>(a.triples),
                        10000*normalize(a.pulse,a.triples),normalize(a.energy,a.triples),a.peak);
            for(auto& k:stats_[i])std::printf(",%llu,%.5f,%.5f",static_cast<unsigned long long>(k.tested),
                                             normalize(k.absError,k.tested),10000*normalize(k.wrong,k.tested));
            std::printf(",%llu,%.5f,%.5f,%d,%llu,%.5f,%.5f\n",static_cast<unsigned long long>(a.steps),
                        normalize(a.motion,a.steps),10000*normalize(a.jumps,a.steps),a.peakStep,
                        static_cast<unsigned long long>(a.slowTriples),10000*normalize(a.slowPulse,a.slowTriples),
                        normalize(a.slowEnergy,a.slowTriples));
        }
    }
};
}
