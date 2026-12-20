#include "ViewWatch.h"
#include <cstdio>
#include <stdexcept>
namespace {
void expect(bool ok) { if(!ok) throw std::runtime_error("ViewWatch regression"); }
}
int main() try {
    vr::ViewWatch watch;
    good_render::Moment m{};
    good_render::Camera camera{};
    m.moment=good_render::MOMENT_WORLD_FINISHED;
    m.camera=&camera;
    camera.position[1]=12345;
    camera.front[2]=camera.up[1]=1;
    auto has=[&](const char* s){return watch.report().find(s)!=std::string::npos;};
    watch.start(100);
    watch.observe(m);
    watch.post(101);
    camera.position[0]=.064f;
    watch.observe(m);
    watch.post(15099);
    expect(watch.active() && watch.report().empty());
    watch.post(15100);
    expect(!watch.active() && has("No second view") && !has("12345"));
    watch.start(200);
    watch.observe(m);
    watch.observe(m);
    camera.position[0]=0;
    watch.observe(m);
    watch.post(220);
    camera.front[2]=0; camera.front[0]=1;
    camera.position[0]=4.064f;
    watch.observe(m);
    camera.up[1]=0;
    watch.observe(m);
    good_render::Map map{};
    m.map=&map;
    watch.observe(m);
    watch.post(15200);
    std::puts(watch.report().c_str());
    expect(has("4 valid world views in 2 posts, 2 excluded") && has("Most views per post 3") &&
           has("posts with multiple views 1") && has("extra views displaced over 1 mm 1") &&
           has("-64.00/0.00/0.00") && has("90.00 deg") && has("4.00 m") && !has("12345"));
    watch.start(400);
    watch.post(15400);
    expect(has("No valid world cameras.") && !has("64.00"));
    return 0;
} catch(...) { return 1; }
