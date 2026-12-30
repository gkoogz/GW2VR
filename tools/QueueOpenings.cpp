// Isolated D3D11 occupancy test. No game, swap chain or presentation.
// The mixed mode adds an independent arithmetic burst at priority zero.
#include "QueueProbeDevice.h"
#include "CardTime.h"
#include <d3d11_4.h>
#include <array>
#include <utility>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <charconv>
#include <memory>

using namespace queue_test;
namespace {
constexpr unsigned groups = 12, perGroup=4;
constexpr int absolute16=(1<<30)|16;
void need(bool good,const char* why) {
    if(!good) throw std::runtime_error(why);
}
double clockMs() {
    LARGE_INTEGER t{},f{};
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return 1000.*double(t.QuadPart)/double(f.QuadPart);
}

struct Event {
    HANDLE h=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    Event(){need(h!=nullptr,"cannot create completion event");}
    Event(const Event&)=delete;
    Event& operator=(const Event&)=delete;
    ~Event(){CloseHandle(h);}
    bool wake(){return SetEvent(h)!=0;}
    bool ready(DWORD ms=600){return WaitForSingleObject(h,ms)==WAIT_OBJECT_0;}
};

template<class T>
void read(Device& d, ID3D11Query* q,T& value){
    const auto end=clockMs()+300;
    while(true) {
        const auto result=d.c->GetData(q,&value,sizeof(T),D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(result==S_OK) return;
        need(result==S_FALSE && clockMs()<end,"stamp failure");
        nap(.1);
    }
}

struct Ticks {
    ComPtr<ID3D11Query> from,to;
    double begin{},end{};
    void setup(Device& d){
        const D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP,0};
        need(SUCCEEDED(d.d->CreateQuery(&q,&from)) && SUCCEEDED(d.d->CreateQuery(&q,&to)),
             "timestamp creation failed");
    }
    void take(Device& d,UINT64 hz,double shift){
        UINT64 t{},u{};
        read(d,from.Get(),t); read(d,to.Get(),u);
        need(t && u>=t,"reversed clocks");
        begin=1000.*double(t)/double(hz)-shift;
        end=1000.*double(u)/double(hz)-shift;
    }
};

UINT64 complete(Device& d) {
    need(d.finish(),"GPU timeout");
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT f{};
    read(d,d.span.Get(),f);
    need(!f.Disjoint && f.Frequency,"clock changed");
    return f.Frequency;
}

LUID adapter(Device& d) {
    ComPtr<IDXGIDevice> dx;
    ComPtr<IDXGIAdapter> a;
    DXGI_ADAPTER_DESC desc{};
    need(SUCCEEDED(d.d.As(&dx)) && SUCCEEDED(dx->GetAdapter(&a)) &&
         SUCCEEDED(a->GetDesc(&desc)),"adapter unavailable");
    return desc.AdapterLuid;
}

struct Queue {
    ComPtr<ID3D11DeviceContext4> ctx;
    ComPtr<ID3D11Fence> fence;
    Event changed;
    UINT64 sent{};
    unsigned waits{},peak{};
    double slept{};
    double blockedAt{},releasedAt{};
    void setup(Device& d){
        ComPtr<ID3D11Device5> dev;
        need(SUCCEEDED(d.c.As(&ctx)) && SUCCEEDED(d.d.As(&dev)) &&
             SUCCEEDED(dev->CreateFence(0,D3D11_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"no D3D11 fences");
    }
    UINT64 done() const {
        auto n=fence->GetCompletedValue();
        need(n<=sent,"fence invalid or device lost");
        return n;
    }
    // Completion of the timestamp/event query does not guarantee that the
    // CPU has observed the final signal. Drain outside both timed spans.
    bool drain() {
        if(done()==sent)return false;
        need(fence->SetEventOnCompletion(sent,changed.h)==S_OK &&
             changed.ready(80) && done()==sent,"final signal not retired");
        return true;
    }
    void room(unsigned depth) {
        if(!depth || sent<depth || done()>sent-depth) return;
        auto t=clockMs();
        auto target=sent-(depth-1);
        need(fence->SetEventOnCompletion(target,changed.h)==S_OK && changed.ready(80) &&
             done()>=target,"worker fence timeout");
        auto end=clockMs();
        if(!waits){blockedAt=t;releasedAt=end;}
        slept+=end-t;
        ++waits;
    }
    void push(bool flush,unsigned depth){
        auto n=sent-done()+1;
        need(n<=groups && (!depth || n<=depth),"overflow");
        peak=std::max(peak,unsigned(n));
        need(ctx->Signal(fence.Get(),sent+1)==S_OK,"failed signal");
        ++sent;
        if(flush)ctx->Flush();
    }
};

struct Urgent {
    Device& d;
    Event start,finished;
    std::atomic<bool> exit{};
    std::atomic<unsigned> ticket{};
    double due{},issued{},handed{},seen{};
    unsigned count{};
    Ticks stamp{};
    std::thread thread;
    void run() noexcept {
        for(;;) {
            if(!start.ready(INFINITE) || exit.load()) return;
            const auto serial=ticket.load(std::memory_order_acquire);
            const auto target=due;
            while(true){
                const auto remaining=target-clockMs();
                if(remaining<=0)break;
                if(remaining>1.5)nap(remaining-1.25);
                else YieldProcessor();
            }
            issued=clockMs();
            d.c->Begin(d.span.Get());d.c->End(stamp.from.Get());
            for(unsigned i=0;i<count;++i)d.draw(d.warp.Get(),0);
            d.c->End(stamp.to.Get());d.c->End(d.span.Get());d.c->End(d.done.Get());
            d.c->Flush();
            handed=clockMs();
            seen=d.finish()?clockMs():0;
            ticket.store(serial+1,std::memory_order_release);
            if(!finished.wake()) return;
        }
    }
    Urgent(Device& device,unsigned n): d(device),count(n) {
        stamp.setup(d);
        thread=std::thread([this]{run();});
    }
    void begin(double target) {
        due=target;
        ticket.fetch_add(1,std::memory_order_release);
        need(start.wake(),"cannot start display");
    }
    void join(){
        need(finished.ready() && !(ticket.load(std::memory_order_acquire)&1) && seen>0,
             "urgent draw timeout");
    }
    ~Urgent(){
        exit=true;
        start.wake();
        thread.join();
    }
};

// Independent priority-zero work. Two equal groups, one final flush.
// The two loads vary draws per group with the same fixed loop count.
struct Other {
    Device& d;
    float loops;
    Event start,finished;
    std::atomic<bool> exit{};
    std::atomic<unsigned> ticket{};
    unsigned count{};
    double due{},issued{},handed{},seen{},error{};
    std::array<Ticks,2> stamps{};
    std::thread thread;
    void run() noexcept {
        for(;;) {
            if(!start.ready(INFINITE) || exit.load())return;
            const auto serial=ticket.load(std::memory_order_acquire);
            for(;;){
                const auto left=due-clockMs();
                if(left<=0)break;
                if(left>1.5)nap(left-1.25);
                else YieldProcessor();
            }
            issued=clockMs();
            d.c->Begin(d.span.Get());
            for(auto& x:stamps){
                d.c->End(x.from.Get());
                for(unsigned i=0;i<count;++i)d.draw(d.world.Get(),loops);
                d.c->End(x.to.Get());
            }
            d.c->End(d.span.Get());d.c->End(d.done.Get());d.c->Flush();
            handed=clockMs();
            seen=d.finish()?clockMs():0;
            ticket.store(serial+1,std::memory_order_release);
            if(!finished.wake())return;
        }
    }
    Other(Device& device,float n): d(device),loops(n) {
        for(auto& x:stamps)x.setup(d);
        thread=std::thread([this]{run();});
    }
    void begin(double target,unsigned draws) {
        due=target;count=draws;
        ticket.fetch_add(1,std::memory_order_release);
        need(start.wake(),"cannot start third worker");
    }
    void join(bool software,double shift){
        need(finished.ready() && !(ticket.load(std::memory_order_acquire)&1) && seen>=handed,
             "third worker timeout");
        const auto hz=complete(d);
        for(auto& x:stamps)x.take(d,hz,shift);
        const auto& a=stamps[0];const auto& b=stamps[1];
        need(a.end<=b.begin,"nonmonotone third clock");
        error=std::max({issued-a.begin,b.end-seen,0.});
        need(software || (a.begin<a.end && b.begin<b.end && error<.3 && seen-issued<150),
             "third calibration, reset or service anomaly");
    }
    void emit(double first,double shift) const {
        std::printf(" %u %.5f %.5f %.5f %.5f %.6f %.5f",count,due-first,
                    issued-first,handed-first,seen-first,shift,error);
        for(const auto& x:stamps)std::printf(" %.5f %.5f",x.begin-first,x.end-first);
    }
    ~Other(){
        exit=true;
        start.wake();
        thread.join();
    }
};

// WARP tests lifecycle and signal ordering only. The absolute setting is
// opt-in for a tiny, finite local picture on this probe's device, never
// the desktop, game process or a long-running world draw.
int test(bool software,bool soft,unsigned fixedLoops,bool mixed){
    Device world,head,other;
    need(world.make(software,software?32:1024,software?0:2) &&
         head.make(software,software?32:1620,software?0:(soft?absolute16:7)),"D3D11 creation failed");
    auto a=adapter(world),b=adapter(head);
    need(a.LowPart==b.LowPart && a.HighPart==b.HighPart,"different adapters");
    std::printf("priorities world 0x%08lx %d urgent 0x%08lx 0x%08lx %d\n",
        world.setResult,world.priority,head.setResult,head.getResult,head.priority);
    if(!software && (world.setResult!=S_OK || world.priority!=2 || head.setResult!=S_OK ||
        head.getResult!=S_OK || (soft?(head.priority!=absolute16 && head.priority!=16):head.priority!=7))){
        std::printf("priority unavailable\n");
        return 77;
    }
    if(mixed) {
        need(other.make(software,software?32:1024,0),"cannot create third device");
        const auto c=adapter(other);
        need(a.LowPart==c.LowPart && a.HighPart==c.HighPart,"different third adapter");
        if(!software && (world.getResult!=S_OK || other.setResult!=S_OK ||
                         other.getResult!=S_OK || other.priority!=0)){
            std::printf("third priority unavailable\n");
            return 77;
        }
    }
    Queue queue;
    queue.setup(world);
    vr::CardClock wc,hc,oc;
    if(mixed)oc.attach(other.d.Get());
    wc.attach(world.d.Get());hc.attach(head.d.Get());
    std::array<Ticks,groups> draws{};
    for(auto& x:draws)x.setup(world);
    // Fixed loops across arms. The ratio alone chooses the setting.
    float loops=software?1.f:(fixedLoops?float(fixedLoops):4.f);
    double cost{};
    // Establish the same initial compute state before taking calibration.
    if(!software){
        const double warm=world.cost(4.f,groups*perGroup);
        need(warm>0 && warm<90,"world warmup failed");
        if(!fixedLoops)loops=std::clamp(std::round(float(48./warm)),1.f,300.f);
    }
    for(unsigned step=0;step<(software?1u:6u);++step){
        cost=world.cost(loops,groups*perGroup);
        need(cost>0 && cost<90,"world calibration failed");
        if(software || (((cost>=10 && cost<=14) || fixedLoops) && step>=1) || step==5) break;
        if(fixedLoops)continue;
        loops=std::clamp(std::round(float(loops*std::clamp(12./cost,.125,8.))),1.f,300.f);
    }
    need(software || (cost>=6 && cost<=20),"unmatched world service");
    const unsigned pictures=software?2u:20u;
    for(unsigned i=0;i<pictures;++i)head.draw(head.warp.Get(),0);
    head.c->End(head.done.Get());head.c->Flush();need(head.finish(),"urgent warmup failed");
    std::printf("calibration groups %u draws %u loops %.0f pictureDraws %u worldMs %.6f\n",
                groups,perGroup,loops,pictures,cost);
    const double lead=.35*(software?.06:1.);
    if(mixed){
        const auto isolated=[&](unsigned n){
            std::array<double,3> result{};
            for(auto& t:result){
                t=other.cost(loops,2*n);
                need(t>0 && t<90,"third calibration failed");
            }
            std::sort(result.begin(),result.end());
            return result[1];
        };
        const double low=isolated(perGroup),high=isolated(perGroup*2);
        need(software || (low>=.5 && low<=4 && high>=1 && high<=8 &&
                          high>=1.3*low && high<=2.8*low),"unmatched third service");
        std::printf("mixed groups 2 draws 4 8 loops %.0f leadMs %.6f priority 0x%08lx 0x%08lx %d isolatedMs %.6f %.6f\n",
                    loops,lead,other.setResult,other.getResult,other.priority,low,high);
    }
    std::printf("sweep index offset policy waits peak waitMs slipMs issueMs handMs gpuMs finishMs retiredMs pairMs elapsedMs holesMs reached open gapMs errorMs issued seen shiftW shiftH");
    std::printf(" blocked released drain");
    for(unsigned i=0;i<groups;++i)std::printf(" a%u b%u",i,i);
    for(unsigned i=0;i<groups;++i)std::printf(" sent%u",i);
    if(mixed)std::printf(" thirdDraws thirdDue thirdIssued thirdHanded thirdSeen shiftT thirdError tA0 tB0 tA1 tB1");
    std::puts("");
    Urgent u(head,pictures);
    std::unique_ptr<Other> third;
    if(mixed)third=std::make_unique<Other>(other,loops);
    const auto wallStart=clockMs();
    const unsigned passes=software?2u:4u;
    const unsigned steps=software?3u:24u;
    // Same timestamps. U end only, W signal each, F flush each, S signal
    // and flush each, B signal and flush with two outstanding groups.
    constexpr char modes[]="UWFSB";
    constexpr char mixModes[]="FSB";
    const unsigned policies=mixed?3u:unsigned(sizeof modes-1);
    for(unsigned sweep=0;sweep<passes;++sweep){
        for(unsigned block=0;block<(mixed?steps:policies);++block){
            for(unsigned j=0;j<(mixed?2*policies:steps);++j){
                const unsigned index=((mixed?block:j)*11u+sweep*7u)%steps;
                // Adjacent low/high load pair per policy. Rotate first
                // policy by offset, reverse both orders on odd sweeps.
                const char mode=mixed?
                    mixModes[(index+sweep/2+((sweep&1)?policies-1-j/2:j/2))%policies]:
                    modes[(sweep&1)?policies-1-block:block];
                const unsigned depth=mode=='B'?2:0;
                const double offset=(.45+index/3.)*(software?.06:1.);
                need(clockMs()-wallStart<26000,"probe budget");
                need(queue.done()==queue.sent,"unfinished warmup");
                queue.peak=queue.waits=0;queue.slept=0;
                std::array<double,groups> issue{};
                const double wshift=wc.shift(),hshift=hc.shift();
                need(software || (wshift && hshift && std::abs(wshift-hshift)<.3),
                     "mismatched or unavailable clock calibration");
                const auto oshift=mixed?oc.shift():0.;
                need(!mixed || software || (oshift && std::abs(oshift-wshift)<.3 &&
                     std::abs(oshift-hshift)<.3),"mismatched third clock");
                const auto first=clockMs();
                u.begin(first+offset);
                if(third)third->begin(first+offset-lead,perGroup*(1+((index+sweep+j)&1)));
                world.c->Begin(world.span.Get());
                for(unsigned g=0;g<groups;++g) {
                    auto& x=draws[g];
                    queue.room(depth);
                    world.c->End(x.from.Get());
                    for(unsigned m=0;m<perGroup;++m)world.draw(world.world.Get(),loops);
                    world.c->End(x.to.Get());
                    if(mode=='F')world.c->Flush();
                    else if(mode!='U')queue.push(mode!='W',depth);
                    issue[g]=clockMs()-first;
                }
                world.c->End(world.span.Get());
                world.c->End(world.done.Get());world.c->Flush();
                const auto wf=complete(world);
                u.join();
                const auto hf=complete(head);
                if(third)third->join(software,oshift);
                const bool lateSignal=queue.drain();
                u.stamp.take(head,hf,hshift);
                double gaps=0;
                for(unsigned i=0;i<groups;++i){
                    auto& x=draws[i];x.take(world,wf,wshift);
                    if(i) {
                        need(x.begin>=draws[i-1].end,"nonmonotone world time");
                        gaps+=x.begin-draws[i-1].end;
                    }
                }
                unsigned reached=0,opened=0;
                double distance=1000;
                for(auto& x:draws){
                    reached+=unsigned(x.end<=u.handed);
                    opened+=unsigned(x.end<=u.stamp.begin);
                    distance=std::min(distance,std::abs(u.stamp.begin-x.end));
                }
                const auto earliest=draws.front().begin;
                const auto last=draws.back().end;
                const double error=std::max({first-earliest,u.issued-u.stamp.begin,u.stamp.end-u.seen,0.});
                need(software || (error<.3 && last-first<150 && u.seen-u.issued<150),
                     "calibration, reset or service anomaly");
                std::printf("%u %u %.5f %c %u %u %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %u %u %.5f %.5f %.5f %.5f %.6f %.6f",
                    sweep,index,offset,mode,queue.waits,queue.peak,queue.slept,u.issued-u.due,
                    u.handed-u.issued,u.stamp.begin-u.handed,u.stamp.end-u.stamp.begin,
                    u.stamp.end-u.issued,u.seen-u.issued,last-earliest,last-first,gaps,reached,opened,
                    distance,error,u.issued-first,u.seen-first,wshift,hshift);
                std::printf(" %.5f %.5f %u",queue.waits?queue.blockedAt-first:0.,queue.waits?queue.releasedAt-first:0.,unsigned(lateSignal));
                for(auto& x:draws)std::printf(" %.5f %.5f",x.begin-first,x.end-first);
                for(auto value:issue)std::printf(" %.5f",value);
                if(third)third->emit(first,oshift);
                std::puts("");
                if(!software)nap(2.);
            }
        }
    }
    std::printf("complete %u %llu\n",passes*policies*steps*(mixed?2:1),static_cast<unsigned long long>(queue.sent));
    return 0;
}
}
int main(int argc,char** argv){
    if(argc!=2 && argc!=3)return 2;
    const bool soft=!std::strcmp(argv[1],"--soft");
    const bool mixed=!std::strcmp(argv[1],"--mixed") || !std::strcmp(argv[1],"--warp-mixed");
    const bool software=!std::strcmp(argv[1],"--warp") || !std::strcmp(argv[1],"--warp-mixed");
    if(!software && !mixed && !soft && std::strcmp(argv[1],"--relative"))return 2;
    unsigned loops{};
    if(argc==3) {
        const auto end=argv[2]+std::strlen(argv[2]);
        const auto [ptr,ec]=std::from_chars(argv[2],end,loops);
        if(ec!=std::errc{} || ptr!=end || !loops || loops>300 || software)return 2;
    }
    if((soft || (mixed && !software)) && !loops)return 2;
    try{
        return test(software,soft,loops,mixed);
    } catch(const std::exception& e){
        std::fflush(stdout);
        std::fprintf(stderr,"Stopped: %s\n",e.what());
        return 1;
    }
}
