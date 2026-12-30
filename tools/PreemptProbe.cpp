// Can this graphics card show a head-following picture on time while another
// thread of the same program is busy drawing the world? Runs for about eight
// seconds, then stops by itself. Changes nothing on the PC.
//
//   PreemptProbe          the real measurement
//   PreemptProbe --warp   checks the program itself without the graphics card
#include "QueueProbeDevice.h"
using namespace queue_test;
namespace {
struct Result {double p50{},p95{},worst{};unsigned count{},lost{};};
Result summary(std::vector<double> v,unsigned lost) {
    Result r{};r.count=unsigned(v.size());r.lost=lost;
    if(v.empty())return r;
    std::sort(v.begin(),v.end());
    const auto at=[&](double q){return v[std::min(v.size()-1,size_t(q*v.size()))];};
    r.p50=at(.5);r.p95=at(.95);r.worst=v.back();
    return r;
}
enum class Verdict {Go,Half,No};
Verdict verdict(const Result& r) {
    // A finished picture is needed well inside one 12.5 ms refresh.
    if(r.count<20 || r.lost)return Verdict::No;
    return r.p95<6?Verdict::Go:r.p95<=15?Verdict::Half:Verdict::No;
}
constexpr const char* words[]{"GO","HALF RATE","NO"};
Result phase(Device& head,double seconds,double refresh) {
    std::vector<double> times;
    unsigned lost=0;
    const double end=now()+seconds*1000;
    double next=now();
    while(now()<end) {
        head.draw(head.warp.Get(),0);head.draw(head.warp.Get(),0);
        const auto from=now();
        head.c->End(head.done.Get());head.c->Flush();
        if(head.finish())times.push_back(now()-from);
        else if(++lost>=2)break;
        next=std::max(next+refresh,now());
        if(next>now())nap(next-now());
    }
    return summary(std::move(times),lost);
}
bool checks() {
    const auto of=[](double ms){return verdict(summary(std::vector<double>(100,ms),0));};
    std::vector<double> rare(100,2.);rare[50]=40;
    std::vector<double> often(100,2.);for(int i=0;i<10;++i)often[i]=40;
    return of(2)==Verdict::Go && of(9)==Verdict::Half && of(20)==Verdict::No && verdict({})==Verdict::No &&
        verdict(summary(rare,0))==Verdict::Go && verdict(summary(often,0))==Verdict::No && verdict(summary(rare,1))==Verdict::No;
}
} // namespace

int main(int argc,char** argv) {
    const bool software=argc==2 && !std::strcmp(argv[1],"--warp");
    if((argc>1 && !software) || !checks())return 2;
    if(software) {
        DWORD_PTR process{},system{};
        if(GetProcessAffinityMask(GetCurrentProcess(),&process,&system))SetProcessAffinityMask(GetCurrentProcess(),process&(~process+1));
    }
    Device world,head;
    if(!world.make(software,software?32:1024,software?0:2) || !head.make(software,software?32:2125,software?0:7)) {
        std::printf("Could not start on the graphics card.\n");
        return 2;
    }
    ComPtr<IDXGIDevice> dx;ComPtr<IDXGIAdapter> adapter;ComPtr<IDXGIAdapter2> second;
    if(SUCCEEDED(head.d.As(&dx)) && SUCCEEDED(dx->GetAdapter(&adapter)) && SUCCEEDED(adapter.As(&second))) {
        DXGI_ADAPTER_DESC2 d{};
        if(SUCCEEDED(second->GetDesc2(&d)))
            std::printf("%ls. The card says it can interrupt drawing at level %d of 4 (0 whole job, 1 draw, 2 triangle, 3 pixel, 4 instruction).\n",
                        d.Description,int(d.GraphicsPreemptionGranularity));
    }
    std::printf("Priorities given, picture %d, world %d. This takes about eight seconds.\n",head.priority,world.priority);
    // About twelve milliseconds of world in 48 draws.
    constexpr unsigned draws=48;
    float loops=4;
    double cost=0;
    for(int i=0;i<4;++i) {
        cost=world.cost(loops,draws);
        if(cost<=0) {std::printf("Could not measure the graphics card. Nothing decided.\n");return 2;}
        if(cost>10 && cost<14)break;
        loops=std::clamp(float(loops*std::clamp(12/cost,.1,8.)),1.f,1500.f);
    }
    const double refresh=12.5,seconds=software?.4:3.;
    const auto alone=phase(head,software?.2:.6,refresh);
    std::atomic<bool> stop{};
    std::atomic<unsigned> pairs{};
    const auto run=[&](bool split) {
        stop=false;
        std::thread busy([&]{
            // One pair at a time, then rest, like the real world thread.
            const double limit=now()+seconds*1000+1000;
            while(!stop && now()<limit) {
                const auto from=now();
                for(unsigned i=0;i<draws;++i) {
                    world.draw(world.world.Get(),loops);
                    if(split && i%8==7)world.c->Flush();
                }
                world.c->End(world.done.Get());world.c->Flush();
                if(!world.finish())return;
                ++pairs;
                const auto left=refresh*2-(now()-from);
                if(left>0)nap(left);
            }
        });
        const auto r=phase(head,seconds,refresh);
        stop=true;busy.join();
        return r;
    };
    const auto whole=run(false);
    const auto split=run(true);
    const auto line=[](const char* name,const Result& r) {
        std::printf("%-34s typical %5.1f ms, slowest of 20 %5.1f ms, worst %5.1f ms (%u pictures, %u lost)\n",name,r.p50,r.p95,r.worst,r.count,r.lost);
    };
    std::printf("World %.1f ms per pair, %u pairs.\n",cost,pairs.load());
    line("Picture alone",alone);
    line("With the world drawn in one piece",whole);
    line("With the world drawn in pieces",split);
    const auto a=verdict(whole),b=verdict(split);
    std::printf("\nRESULT %s\n",words[int(std::min(a,b))]);
    if(std::min(a,b)==Verdict::Go)std::printf("The headset picture can keep up at every refresh%s.\n",a==Verdict::Go?"":", if the world is drawn in pieces");
    else if(std::min(a,b)==Verdict::Half)std::printf("The headset picture can keep up at every second refresh.\n");
    else std::printf("This card does not let the headset picture pass in time.\n");
    if(software)return alone.count && whole.count && split.count && pairs?0:1;
    DWORD ids[2]{};
    if(GetConsoleProcessList(ids,2)<2) {std::printf("Press Enter to close.\n");(void)std::getchar();}
    return 0;
}
