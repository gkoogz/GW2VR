#include "ScenePromise.h"
#include "SourceComparison.h"
#include <cstdio>
#include <stdexcept>

#define CHECK(x) do {if(!(x)) {std::fprintf(stderr,"Check failed at line %d: %s\n",__LINE__,#x);return 1;}} while(0)

namespace {
struct Item {
    unsigned& freed;
    explicit Item(unsigned& count):freed(count) {}
    ~Item(){++freed;}
};
}

int main() {
    using Promise=std::promise<std::unique_ptr<Item>>;
    const auto none=std::chrono::seconds(0);
    unsigned freed=0;
    vr::audit::ScenePromise<Item> slot;
    CHECK(!slot.peek() && !slot.valid());
    Promise first;
    slot=first.get_future();
    CHECK(slot.valid() && slot.wait_for(none)==std::future_status::timeout);
    CHECK(!slot.peek() && slot.valid());
    first.set_value(std::make_unique<Item>(freed));
    auto* id=slot.peek();
    CHECK(id && id==slot.peek() && slot.valid() && slot.wait_for(none)==std::future_status::ready);
    {
        auto result=slot.get();
        CHECK(result.get()==id && freed==0 && !slot.valid() && !slot.peek());
    }
    CHECK(freed==1);
    Promise missing;
    slot=missing.get_future();
    missing.set_value({});
    CHECK(!slot.peek() && slot.valid() && !slot.get() && !slot.valid());
    Promise failed;
    slot=failed.get_future();
    failed.set_exception(std::make_exception_ptr(std::runtime_error("failure")));
    CHECK(!slot.peek() && slot.valid() && slot.wait_for(none)==std::future_status::ready);
    bool caught=false;
    try {(void)slot.get();} catch(const std::runtime_error&){caught=true;}
    CHECK(caught && !slot.valid());
    Promise reset;
    slot=reset.get_future();
    reset.set_value(std::make_unique<Item>(freed));
    CHECK(slot.peek() && slot.valid());
    slot={};
    CHECK(!slot.valid() && freed==2);
    Promise regular;
    slot=regular.get_future();
    regular.set_value(std::make_unique<Item>(freed));
    CHECK(slot.get() && !slot.valid());
    CHECK(freed==3);
    using Check=vr::audit::SourceComparison;
    uint8_t a[64]{},b[64]{};
    D3D11_MAPPED_SUBRESOURCE x{a,20,0},y{b,24,0};
    b[22]=1; // padding after first row
    b[24+5]=20;
    auto cmp=[&]{return Check::compare(2,2,DXGI_FORMAT_R32G8X24_TYPELESS,x,y);};
    auto r=cmp();
    CHECK(!r.error && r.pixels==4 && !r.different && !r.tags);
    b[24+4]=2;
    a[20+8+3]=9;
    r=cmp();
    CHECK(!r.error && r.different==1 && r.tags==1);
    auto color=Check::compare(4,2,DXGI_FORMAT_B8G8R8A8_TYPELESS,x,y);
    CHECK(!color.error && color.pixels==8 && color.different==2 && !color.tags);
    y.RowPitch=15;
    CHECK(cmp().error);
    CHECK(!Check::supported(DXGI_FORMAT_R16_UINT));
    return 0;
}
