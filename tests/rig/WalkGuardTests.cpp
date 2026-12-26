#include "WalkGuard.h"
#include "WalkPan.h"
#include <cstdio>
#include <initializer_list>
using namespace trial;
#define CHECK(expr) do {if(!(expr)) {std::printf("Line %d: %s\n",__LINE__,#expr);return 1;}} while(false)
namespace {
int calls=0,duration{};
EGameBinds bound{};
bool enabled=true;
void invoke(EGameBinds key,int32_t ms){++calls;bound=key;duration=ms;}
bool available(EGameBinds){return enabled;}
std::byte link[1200]{};
void* data(const char*){return link;}
template<typename T> void field(int offset,T value) {std::memcpy(&link[offset],&value,sizeof(value));}
}
int main(){
    for(int hz:{24,40,90,165}) {
        rig::WalkPan pan;
        float total=0,minimum=0,maximum=0;
        for(int i=0;i<2*hz;++i) {
            const double sec=4.+i/double(hz);
            auto step=pan.update(4.,sec,false);
            total+=step.delta;
            minimum=std::min(minimum,total);maximum=std::max(maximum,total);
            CHECK(std::abs(step.delta)<.105f && std::isfinite(step.rate));
            CHECK(!pan.follow.down && !pan.update(4.,sec,false).active);
        }
        CHECK(minimum<-.26f && maximum>.26f && std::abs(total)<1.e-5f && pan.finished);
        CHECK(!pan.update(7.,7.02,true).active && !pan.update(7.,7.1,false).active);
        CHECK(!pan.update(8.,8.4,false).active);
        CHECK(pan.update(9.,9.1,false).active && !pan.update(9.,9.4,false).active);
        CHECK(!pan.update(9.,9.41,false).active && !pan.update(0.,9.42,false).active);
    }
    AddonAPI_t host{};
    host.GameBinds_InvokeAsync=invoke;
    host.GameBinds_IsBound=available;
    Avatar a;
    CHECK(!a.read(&host));
    host.DataLink_Get=data;
    field(4,1u);field(1108+80,GetCurrentProcessId());field(1108+48,8u);
    CHECK(!a.read(&host));
    field(1108+28,50u);
    CHECK(a.read(&host) && a.onFoot());
    field(1108+80,0u);
    CHECK(!a.read(&host));
    field(1108+80,GetCurrentProcessId());
    field(1108+84,uint8_t{1});
    CHECK(a.read(&host) && !a.onFoot());
    field(1108+84,uint8_t{0});
    CHECK(a.read(&host));
    for(auto ui:{0u,9u,24u,40u,72u}) {a.ui=ui; CHECK(!a.onFoot());}
    a.ui=8;
    WalkGuard g;
    auto update=[&](uint64_t now,int left){++a.tick;return g.ready(now,a,true,left);};
    auto click=[&](int left){return g.click(&host,1500,a,true,left,GB_MoveForward,1200);};
    for(int i=1000;i<1400;i+=100) CHECK(!update(i,0));
    CHECK(update(1400,0));CHECK(!click(0));
    CHECK(!click(127));CHECK(!g.click(&host,1500,a,true,200,GB_MapToggle,500));
    CHECK(!g.click(&host,1500,a,true,250,GB_MoveForward,3000));
    enabled=false;CHECK(!click(225));enabled=true;
    CHECK(!calls && click(225));
    CHECK(!click(224) && calls==1 && bound==GB_MoveForward && duration==1200);
    for(int i=1600;i<3700;i+=100) CHECK(!update(i,0));
    CHECK(update(3700,0));
    CHECK(update(3800,160));
    CHECK(!g.click(&host,4000,a,true,160,GB_MoveLeft,500)); // stale tick
    CHECK(!update(4100,160));
    CHECK(!g.ready(4150,a,false,160)); // focus loss or player input
    for(int i=4200;i<4600;i+=100) CHECK(!update(i,160));
    CHECK(update(4600,160));
    CHECK(g.click(&host,4600,a,true,160,GB_MoveLeft,500));
    CHECK(calls==2 && bound==GB_MoveLeft && duration==500);
    for(int i=4700;i<=6600;i+=100) CHECK(!update(i,80));
    CHECK(!g.click(&host,6600,a,true,80,GB_MoveLeft,500) && calls==2);
    std::puts("One press per exact take. Timing, focus, movement, UI state and game binding guards passed.");
}
