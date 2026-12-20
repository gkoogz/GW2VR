#include "AngleSweep.h"
#include <cstdio>
#include <stdexcept>
namespace {
void expect(bool ok) { if(!ok) throw std::runtime_error("Camera sweep invariant"); }
good_render::Camera angle(float deg, float shift=0.f) {
    good_render::Camera c{};
    const auto a=deg*.01745329252f;
    c.front[0]=std::sin(a); c.front[2]=std::cos(a); c.up[1]=1;
    c.position[0]=shift;
    c.fov=1.2f; c.aspect=16.f/9.f;
    return c;
}
}
int main() try {
    vr::AngleSweep s;
    expect(!s.remember({}) && s.remember(angle(0)));
    expect(!s.observe(angle(34),10) && !s.observe(angle(34),300));
    expect(!s.observe(angle(45),400) && !s.observe(angle(60),500) && !s.observe(angle(60),650));
    expect(s.observe(angle(60),740) && s.remember(angle(60)));
    expect(!s.observe(angle(40),800) && !s.observe(angle(60),900));
    expect(!s.observe(angle(120,26),1000) && !s.observe(angle(120),1100));
    expect(!s.observe(angle(120,.5f),1250) && !s.observe(angle(120,.5f),1400));
    expect(s.observe(angle(120,.5f),1490) && s.remember(angle(120,.5f)));
    expect(!s.observe(angle(180),1500) && !s.observe(angle(180),2000));
    expect(!s.observe(angle(180),2140) && s.observe(angle(180),2250));
    expect(s.remember(angle(180)) && s.remember(angle(270)));
    expect(!s.observe(angle(310),2400) && !s.remember(angle(310)));
    std::puts("PASS: distinct, stable camera angles, motion rejection, gap reset and bounded storage.");
    return 0;
} catch(...) { return 1; }
