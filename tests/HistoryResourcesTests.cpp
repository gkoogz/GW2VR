#include "HistoryResources.h"
#include "AngleOrder.h"
#include "../src/SceneryBudget.h"
#include <cstdio>
#include <stdexcept>

using vr::scenery::HistoryResources;
void expect(bool ok,const char* why) {if(!ok) throw std::runtime_error(why);}

static void orderTurns() {
    auto yaw=[](float degrees) {
        vr::CameraDelta d{};
        const float x=degrees*.01745329252f;
        d.rotation[6]=std::sin(x);
        d.rotation[8]=std::cos(x);
        return d;
    };
    for(float sign:{-1.f,1.f}) {
        const auto step=yaw(-10.f*sign);
        auto run=[&](unsigned refused) {
            vr::scenery::AngleOrder policy(step);
            policy.add(1,yaw(-85*sign),650);
            policy.add(2,yaw(80*sign),1050);
            policy.add(3,yaw(-48*sign),450);
            policy.add(4,step,0);
            std::array<size_t,4> order{};
            size_t n=0;
            policy.reserve([&](size_t id) {order.at(n++)=id;return id!=refused;});
            expect(n==4,"Skipped a candidate");
            return order;
        };
        const auto picked=run(0);
        expect(picked[0]==2 && picked[1]==1 && picked[2]==4,"Missed the leading side or the arc midpoint");
        const auto denied=run(2);
        expect(denied[0]==2 && denied[1]!=3 && denied[2]!=3 &&
               denied[3]==3,"Rejected direction counted as present");
    }
    vr::scenery::AngleOrder refresh(yaw(0));
    refresh.add(0,yaw(15),4200);
    refresh.add(1,yaw(15),0);
    refresh.add(2,yaw(15),1000);
    size_t first=99;
    refresh.reserve([&](size_t id){if(first==99) first=id;return true;});
    expect(first==1,"Preferred an older duplicate");
}

static void headroom() {
    using M=vr::scenery::SceneryBudget;
    static_assert(M::fits(500*M::unit,12*M::unit,512));
    static_assert(!M::fits(500*M::unit,12*M::unit+1,512));
    static_assert(M::fits(500*M::unit,268*M::unit,768));
    static_assert(!M::fits(500*M::unit,268*M::unit+1,768));
    static_assert(M::fits(500*M::unit,524*M::unit,1024));
    static_assert(!M::fits(500*M::unit,524*M::unit+1,1024));
    static_assert(!M::fits(SIZE_MAX,1,1024) && !M::fits(1,SIZE_MAX,1024));
    static_assert(!M::fits(513*M::unit,0,2048) && M::effective(512,1024)==512);
    static_assert(M::effective(768,1024)==768 && M::effective(1024,768)==768);
    // One real budget sample, followed by other work arriving on the card.
    unsigned cap=M::supply(512,19652,5223,155547,34047,20000);
    expect(cap==1024,"high budget");
    auto tick=[&](int64_t free) {
        return cap=M::supply(cap,12000,12000-free,30000,15000,20000);
    };
    expect(tick(3072)==1024 && tick(3071)==768 && tick(3200)==768 &&
           tick(2559)==512 && tick(2900)==512 && tick(3072)==768 && tick(3584)==1024,"headroom hysteresis");
    expect(M::supply(cap,-1,-1,10000,2000,20000)==512 &&
           M::supply(cap,10000,10001,10000,2000,20000)==512 &&
           M::supply(cap,10000,-1,10000,2000,20000)==512 &&
           M::supply(cap,10000,3000,10000,2000,1000)==512 &&
           M::supply(cap,10000,3000,10000,9500,20000)==512 &&
           M::supply(cap,10000,3000,-1,-1,20000)==512,"unknown or tight budget");
    vr::scenery::HistoryPressure a{},b{},sum{};
    a.begin(768);b.begin(512);
    expect(!a.admit(760*M::unit,10*M::unit,false,false) &&
           !a.admit(760*M::unit,10*M::unit,false,true) &&
           !a.admit(760*M::unit,10*M::unit,true,true) &&
           a.admit(760*M::unit,8*M::unit,false,false),"rejection classification");
    a.finish(768*M::unit,256*M::unit);b.finish(512*M::unit,200*M::unit);
    sum.add(a);sum.add(b);sum.add({});
    b.finish(520*M::unit,520*M::unit);
    expect(!b.extended,"primary alone reported as retained history");
    expect(sum.scenes==2 && sum.peak==768 && sum.low==512 && sum.high==768 &&
           sum.slots==1 && sum.memory==1 && sum.records==1 && sum.extended==1,"pressure accounting");
}

int main() try {
    headroom();
    using namespace vr::switches;
    expect(compactHistory.on() && shareHistory.on() && sharePages.on() &&
           shareAngles.on() && spanHistory.on() && !releaseViewLights.on(),
           "unexpected shipping scenery policy");
    orderTurns();
    int a{},b{},c{};
    HistoryResources first,live;
    first.begin(true);
    first.note(&a,160);
    first.note(&c,64);
    first.note(&a,160);
    first.note(&b,32);
    expect(first.seal(480),"Valid prices rejected");
    first.own(&a);first.own(&b);
    first.select(&a);first.select(&c);
    expect(first.standalone(480)==448 && first.unused(&b) && !first.unused(&a),
           "All surviving slots must keep their leases");
    first.resetSelection();
    first.select(&b);
    expect(first.standalone(480)==256 && first.unused(&a) && !first.unused(&b),
           "Aliased view refunded twice or rejected adoption reused");
    first.resetSelection();
    first.select(&a);first.select(&c);
    live.begin(true);
    live.note(&a,120);live.note(&b,32);live.note(&c,64);
    expect(live.seal(256),"Primary charges rejected");
    expect(first.marginal(448,live)==448,"Refunded a failed preparation");
    live.own(&a);live.own(&b);live.own(&c);
    expect(first.marginal(448,live)==328,"Shared marginal must use the lesser price and two live views");
    first.trim();
    expect(first.standalone(448)==448 && first.marginal(448,live)==328,
           "Returning an unused view changed the shared result");
    live.begin(true);
    live.note(&b,32);
    expect(live.seal(32),"Next primary charges");
    live.own(&b);
    expect(first.marginal(448,live)==448,"Stale rebate survived primary rotation");

    auto closed=[&] {
        expect(!first.seal(256) && !first.ready() && !first.unused(&a) &&
               first.standalone(256)==256 && first.marginal(256,live)==256,
               "Incomplete price data must give no discount or release");
    };
    // Sharing with another reserved view costs only the greatest
    // difference, even when two other views reference the same page.
    HistoryResources middle,wide;
    middle.begin(true);middle.note(&a,120);
    wide.begin(true);wide.note(&a,150);
    expect(middle.seal(200) && wide.seal(200),"Additional owners");
    middle.own(&a);middle.select(&a);middle.trim();
    wide.own(&a);wide.select(&a);wide.trim();
    expect(first.marginal(448,live,{&middle,&wide})==298 &&
           first.marginal(448,live,{&wide,&middle})==298 &&
           first.marginal(448,live,{&middle})==328,
           "Shared allocations not charged by maximum price");
    first.begin(false);first.note(&a,160);closed();
    first.begin(true);first.note(&a,160);first.note(nullptr,32);closed();
    first.begin(true);first.note(&a,SIZE_MAX);first.note(&b,32);closed();
    first.begin(true);first.note(&a,257);closed();
    first.begin(true);
    for(size_t i=0;i<=HistoryResources::limit;++i) first.note(&a,1);
    expect(!first.seal(HistoryResources::limit+1),"Partial table accepted after overflow");
    std::puts("PASS: retained image costs, aliases, changing owners and bounded fallback.");
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
