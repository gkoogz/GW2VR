#include "Spans.h"
#include "Sight.h"
#include "../../tools/MaterialLayouts.h"
#include <vector>
#include <cstdio>
#include <thread>

using namespace vr::spans;
#define CHECK(e) do {if(!(e)){std::printf("Failed at line %d\n",__LINE__);return 1;}} while(false)
int main(){
    CHECK(!enabled.on() && !active);
    CHECK(!watchDrive.on());
    Steering aDrive{},seen{};
    aDrive.seq=935122;aDrive.sample=58;aDrive.camera=-.17;aDrive.lead=.4;aDrive.pending=-.1;
    CHECK(!steered.pop(seen));
    steered.push(aDrive);
    CHECK(steered.pop(seen) && seen.seq==aDrive.seq && seen.sample==58 &&
          seen.camera==aDrive.camera && seen.lead==aDrive.lead && seen.pending==aDrive.pending);
    CHECK(!steered.pop(seen) && !steered.lost());
    for(auto side:{512u,1458u,1640u,1822u,3036u}) {
        const rig::Sight sight{side,side-7};
        const auto pitch=side+11; // padding must not enter the right eye
        std::vector<float> in(2*rig::Sight::rows*pitch,-1);
        std::vector<float> out(rig::Sight::bytes/sizeof(float));
        for(unsigned y=0;y<2*rig::Sight::rows;++y) for(unsigned x=0;x<side;++x)
            in[y*pitch+x]=float(y*side+x);
        sight.sample(out.data(),in.data(),unsigned(sizeof(float)*pitch));
        for(unsigned row=0;row<2*rig::Sight::rows;++row) {
            const auto i=row%rig::Sight::rows;
            const double fraction=.125+.625*(i+.5)/rig::Sight::rows;
            CHECK(rig::Sight::sourceY(sight.h,i)==unsigned(sight.h*fraction));
            for(unsigned x=0;x<rig::Sight::columns;++x) {
                const auto src=unsigned((x+.5)*side/rig::Sight::columns);
                CHECK(out[row*rig::Sight::columns+x]==float(row*side+src));
            }
        }
    }
    Queue<unsigned,4> bounded;
    unsigned n{};
    CHECK(!bounded.pop(n));
    for(unsigned i=0;i<5;++i) bounded.push(i);
    CHECK(bounded.lost()==1);
    for(unsigned i=0;i<4;++i)CHECK(bounded.pop(n) && n==i);
    CHECK(!bounded.pop(n));
    for(unsigned i=0;i<10;++i) {bounded.push(i);CHECK(bounded.pop(n) && n==i);}
    struct Msg {int k;int copy;};
    Queue<Msg,8> concurrent;
    std::atomic<int> finished{};
    auto worker=[&](int count){for(int i=1;i<=count;++i) concurrent.push({i,-i});++finished;};
    std::thread a(worker,100000),b(worker,100000);
    uint32_t got=0;
    bool good=true;
    Msg m{};
    auto collect=[&]{while(concurrent.pop(m)) {++got;good&=m.k>0 && m.k==-m.copy;}};
    while(finished!=2)collect();
    a.join();b.join();collect();
    CHECK(good && got+concurrent.lost()==200000);
    struct Scene {
        unsigned count() const{return 12;}
        double programMs() const{return 3;}
        double bufferMs() const{return 5;}
        double imageMs() const{return 7;}
        double blockMs() const{return 9;}
    };
    Builder row;
    {Scope scope(1,10.);scope.finish(Scene{},13.);}
    CHECK(!built.pop(row) && !active);
    Adoption event;
    AdoptionTrace idle(1);
    idle.finish();
    CHECK(!adopted.pop(event));
    CHECK(vr::LiveSwitch::set("scene-times",true));
    AdoptionTrace timeline(2);
    timeline.split(&Adoption::surface);
    timeline.split(&Adoption::outline);
    timeline.finish();
    timeline.finish();
    CHECK(adopted.pop(event) && event.scene==2 && event.surface>=0 && event.readers==0 &&
          event.outline>=0 && event.swap>=0 && !adopted.pop(event));
    {
        Scope scope(2,11.);
        auto x=measure(&Builder::prepare,[]{return 123;});
        measure(&Builder::vs,[]{});
        CHECK(active && x==123);
        scope.finish(Scene{},13.);
    }
    CHECK(!active && built.pop(row) && row.scene==2 && row.draws==12 && row.image==7 &&
          row.prepare.count==1 && row.vs.count==1 && row.gs.count==0 && row.begin==11. && row.end==13.);
    try {
        Scope scope(3,12.);
        measure(&Builder::lookup,[]{throw 2;});
    } catch(int){}
    CHECK(!active && !built.pop(row));
    auto blob=samples::makeVertex("44");
    CHECK(blob);
    const auto* first=static_cast<const uint8_t*>(blob->GetBufferPointer());
    auto code=std::make_shared<const std::vector<uint8_t>>(first,first+blob->GetBufferSize());
    auto sources=std::make_shared<vr::MaterialSources>();
    const auto key=vr::MaterialLinkCache::interfaceOf(code->data(),code->size());
    CHECK(!key.empty());
    for(unsigned i=0;i<6;++i) CHECK(sources->offer(code));
    Layout item;
    {Scope scope(4,13.);observeRegistrations(sources);}
    CHECK(!registrations.pop(item));
    CHECK(vr::LiveSwitch::set("registered-layouts",true));
    observeRegistrations(sources); // no scope
    for(unsigned id:{5u,6u}) {
        Scope scope(id,14.);
        observeRegistrations(sources);
        for(unsigned i=0;i<(id==5?4u:2u);++i)
            CHECK(registrations.pop(item) && item.scene==id && item.name==key);
        CHECK(!registrations.pop(item));
    }
    std::puts("Bounded queue, concurrent producers, defaults, counters and exception cleanup passed.");
}
