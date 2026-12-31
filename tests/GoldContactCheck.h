#pragma once
#include <cmath>
#include <cstdio>
#include <stdexcept>

// Compare actual gold pixels on an otherwise black eye. The expected
// centre comes from the target's geometry, never from the cursor shader.
namespace goldTest {
constexpr unsigned width=800,height=640;
constexpr float focus=1000;
constexpr float menu=2.2f;
constexpr float ranges[]{menu,6,24,0}; // panel, ordinary hit, far hit, empty
struct Ring {
    double dx{},dy{},radius{},weight{};
    void pixel(double x,double y,unsigned red) {
        const double d=std::hypot(x,y);
        if(d<2.3 || d>10 || red<=24)return; // omit the central dot
        const double k=double(red-24)/231.;
        dx+=k*x;dy+=k*y;radius+=k*d;weight+=k;
    }
    double measure()const {
        if(weight<12 || std::hypot(dx,dy)>.27*weight)
            throw std::runtime_error("Ring missing or off its known physical contact");
        return radius/weight;
    }
};
template<class Red> Ring sample(double x,Red red) {
    Ring r;
    for(int j=height/2-11;j<=int(height)/2+11;++j)
        for(int i=int(x)-11;i<=int(x)+11;++i)
            r.pixel(i+.5-x,j+.5-height/2,red(i,j));
    return r;
}
inline void check(const char* mode,float side,const double (&r)[4]) {
    std::printf("%s eye %+.3f menu %.2f px, 6 m %.2f, 24 m %.2f, no hit %.2f\n",mode,side,r[0],r[1],r[2],r[3]);
    if(!(r[0]>r[1]+.6 && r[1]>r[2]+.6 && r[2]>=r[3]-.15 &&
         r[0]<7.25 && std::abs(r[1]-5.8)<.23 && r[3]>4.3 && r[3]<4.85))
        throw std::runtime_error("Missing or excessive distance cue");
}
template<class Eye> Eye optics(float side) {
    Eye eye{};
    eye.position[0]=side;
    eye.right=.5f*width/focus;eye.left=-eye.right;
    eye.up=.5f*height/focus;eye.down=-eye.up;
    return eye;
}
// Rotate by atan(4/3) to put a 6 m hit at just 3.6 m forward Z.
// Read a narrow asymmetric crop of the eye around that same contact.
template<class Eye> Eye sideways() {
    auto eye=optics<Eye>(0);
    eye.orientation[1]=std::sqrt(.2f);
    eye.orientation[3]=std::sqrt(.8f);
    eye.left+=4.f/3;eye.right+=4.f/3;
    return eye;
}
}
