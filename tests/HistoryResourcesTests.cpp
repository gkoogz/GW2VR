#include "HistoryResources.h"
#include <cstdio>
#include <stdexcept>

using vr::scenery::HistoryResources;
void expect(bool ok,const char* why) {if(!ok) throw std::runtime_error(why);}

int main() try {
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
