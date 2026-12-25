// Isolated pair timing. The hardware fixture is paced and opt-in. No
// headset, window or game is opened. All waits are outside the meter.
#include "TestDevice.h"
#include "StereoGpuTime.h"
#include <array>
#include <cmath>
#include <cstring>

using namespace vr;
using Microsoft::WRL::ComPtr;

static void expect(bool ok,const char* why) {if(!ok) throw std::runtime_error(why);}

static void probe(ID3D11Device* device,ID3D11DeviceContext* ctx,bool warp) {
    const unsigned size=warp ? 160u : 1821u;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=desc.Height=size;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=desc.ArraySize=desc.MipLevels=1;
    desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target,copy;
    ComPtr<ID3D11RenderTargetView> view;
    expect(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&target)) &&
           SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&copy)) &&
           SUCCEEDED(device->CreateRenderTargetView(target.Get(),nullptr,&view)),"Timing test targets");
    auto query=[&](D3D11_QUERY type) {
        D3D11_QUERY_DESC q{type,0};ComPtr<ID3D11Query> obj;
        expect(SUCCEEDED(device->CreateQuery(&q,&obj)),"Timing query");
        return obj;
    };
    auto clock=query(D3D11_QUERY_TIMESTAMP_DISJOINT);
    auto a=query(D3D11_QUERY_TIMESTAMP),b=query(D3D11_QUERY_TIMESTAMP);
    const auto n=warp?8u:32u;
    unsigned clockLater=0,stampLater=0,normal=0,ready=0,disjoint=0;
    const UINT flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
    auto work=[&](UINT i) {
        for(unsigned k=0;k<4;++k) {
            const float c[]={.3f,.4f,float(i*4+k)/(4*n),1.f};
            ctx->ClearRenderTargetView(view.Get(),c);
            ctx->CopyResource(copy.Get(),target.Get());
        }
    };
    for(UINT i=0;i<n;++i) {
        if(!warp) Sleep(100);
        ctx->Begin(clock.Get());ctx->End(a.Get());
        work(i);
        ctx->End(b.Get());ctx->End(clock.Get());ctx->Flush();
        bool sawStamp=false;
        for(unsigned attempt=0;attempt<501;++attempt) {
            if(attempt) Sleep(1);
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT f{};
            const HRESULT frequency=ctx->GetData(clock.Get(),&f,sizeof f,flags);
            expect(SUCCEEDED(frequency),"Frequency read");
            if(frequency==S_FALSE) {
                clockLater+=!attempt;
                continue;
            }
            if(f.Disjoint || !f.Frequency) {++disjoint;break;}
            UINT64 first=0,last=0;
            const HRESULT r1=ctx->GetData(a.Get(),&first,sizeof first,flags);
            const HRESULT r2=ctx->GetData(b.Get(),&last,sizeof last,flags);
            expect(SUCCEEDED(r1) && SUCCEEDED(r2),"Timestamp read");
            if(r1==S_FALSE || r2==S_FALSE) {sawStamp=true;continue;}
            expect(last>=first,"Clock ran backwards");
            if(sawStamp) ++stampLater;
            else ++normal;
            ready+=first<last;
            break;
        }
    }
    std::printf("Clock experiment: %u intervals, %u clock pending at first read, %u stamps ready with first valid clock, %u stamps later, %u disjoint, %u positive.\n",
                n,clockLater,normal,stampLater,disjoint,ready);
    expect(normal+stampLater+disjoint==n && (warp || ready>0),"Incomplete clock results");

    // Repeat using the production meter. The first interval straddles
    // a map change. Only the original tag of a live sample can surface.
    auto done=query(D3D11_QUERY_EVENT);
    StereoGpuTime meter;
    unsigned delivered=0;
    for(UINT i=0;i<n;++i) {
        if(!warp) Sleep(100);
        const uint64_t tick=1000ull*(1+i),tag=1000+i;
        meter.start(ctx,i==0?1:2,tag,tick);
        work(i);
        meter.finish(ctx);
        ctx->End(done.Get());
        ctx->Flush();
        meter.start(ctx,2,tag+500,tick+1);
        const float early=meter.take();
        BOOL readyNow=FALSE;
        for(unsigned k=0;k<501;++k) {
            const auto r=ctx->GetData(done.Get(),&readyNow,sizeof readyNow,flags);
            expect(SUCCEEDED(r),"Completion read");
            if(r==S_OK && readyNow) break;
            Sleep(1);
        }
        expect(readyNow!=FALSE,"Completion timeout");
        meter.start(ctx,2,tag+1000,tick+2);
        const float late=meter.take();
        expect(!(early && late) && !meter.take(),"Duplicate result");
        if(early || late) {
            expect(i && meter.tag()==tag && std::isfinite(early+late) && early+late>0,"Stale or unusable result");
            ++delivered;
        }
    }
    const auto& stats=meter.counts();
    std::printf("Pair meter: %u submitted, %u delivered, %u pending clocks, %u pending stamps, "
                "%u old, %u disjoint, %u invalid, %u failed.\n",stats.submitted,stats.delivered,
                stats.waitingClock,stats.waitingStamp,stats.old,stats.disjoint,stats.invalid,stats.failed);
    expect(stats.submitted==n && !stats.failed && stats.delivered==delivered &&
           stats.old<=1 && stats.old+stats.disjoint>=1 &&
           stats.delivered+stats.old+stats.disjoint+stats.invalid==n &&
           (warp || stats.delivered>0),"Lost or misattributed timing samples");
}

// One stage gets far more work in every other pair, as if another program
// had used the GPU inside it. The mean follows, the quiet value does not.
static void quietParts(ID3D11Device* device,ID3D11DeviceContext* ctx) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=desc.Height=512;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=desc.ArraySize=desc.MipLevels=1;
    desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target,copy;
    expect(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&target)) &&
           SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&copy)),"Quiet stage targets");
    D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
    ComPtr<ID3D11Query> done;
    expect(SUCCEEDED(device->CreateQuery(&q,&done)),"Quiet stage query");
    StereoGpuTime meter;
    constexpr unsigned busy=9,steady=13,never=16;
    for(unsigned i=0;i<9;++i) {
        meter.start(ctx,1,1,1000ull*(i+1));
        for(unsigned k=0;k<(i%2?40u:1u);++k) ctx->CopyResource(copy.Get(),target.Get());
        StereoGpuTime::mark(busy);
        ctx->CopyResource(copy.Get(),target.Get());
        // A stage that sits out the first pair keeps its own minimum.
        if(i) StereoGpuTime::mark(steady);
        meter.finish(ctx);
        ctx->End(done.Get());ctx->Flush();
        BOOL ready=FALSE;
        for(unsigned k=0;k<2000 && !ready;++k) {
            if(ctx->GetData(done.Get(),&ready,sizeof ready,0)!=S_OK) {ready=FALSE;Sleep(1);}
        }
        expect(ready!=FALSE,"Quiet stage timeout");
    }
    meter.start(ctx,1,1,60000);meter.finish(ctx);
    const auto parts=meter.takeParts();
    std::printf("Stage with foreign work: mean %.3f, quiet %.3f ms over %u pairs.\n",parts.ms[busy],parts.quiet[busy],parts.pairs);
    expect(parts.pairs>=6 && parts.quiet[busy]>0 && parts.ms[busy]>3*parts.quiet[busy],"Quiet value followed the foreign work");
    expect(parts.quiet[steady]>0 && parts.quiet[steady]<=parts.ms[steady]*float(parts.pairs)/float(parts.pairs-1)+.001f,
           "A skipped stage lost its minimum");
    expect(!parts.quiet[never] && !parts.ms[never],"A stage that never ran has a time");
    expect(!meter.takeParts().pairs,"Stage window did not restart");
}

// Known times. The game draws 30 pictures a second of 20 ms each, and our eyes
// go in between: 8 ms inside every picture and 4 ms after it.
static void shares() {
    const auto close=[](float a,float b){return std::abs(a-b)<.01f*std::max(1.f,std::abs(b));};
    CardLedger ledger;
    constexpr double period=1000./30,start=7.e8; // a card that runs since eight days
    for(unsigned i=0;i<150;++i) {
        const double t=start+period*i;
        CardLedger::Span g;
        g.from=t;g.to=t+20;g.issued=t-500;g.kind=i%3==0?CardShare::World:CardShare::Full;
        if(!g.kind) g.to+=2;
        if(i%8==0) {g.marks=15;g.mark={t+6,t+15,t+18,g.to};}
        ledger.add(false,g);
        CardLedger::Span e;
        e.from=t+5;e.to=t+13;e.issued=t-495;ledger.add(true,e);
        e.from=t+25;e.to=t+29;e.issued=t-480;ledger.add(true,e);
        // The windows are drawn on a second thread, partly at the same time.
        e.from=t+26;e.to=t+28;ledger.add(true,e);
    }
    const auto r=ledger.take();
    char line[960];r.describe(line,sizeof line,1);std::puts(line);
    expect(r.shared && r.pictures==150 && r.count[0]==50 && r.count[1]==100 && !r.count[2],"Pictures were lost");
    expect(close(r.each[1],12) && close(r.each[0],14) && close(r.picture,12+2/3.f) && close(r.longest,14),"The eyes count as the game's time");
    expect(std::abs(r.eyes-360)<3 && std::abs(r.game-380)<3 && std::abs(r.neither-260)<4,"A second is divided wrongly");
    // The eyes take 1 ms of the first part and 7 of the second.
    expect(close(r.part[0],5) && close(r.part[1],2) && close(r.part[2],3),"The parts do not leave out the eyes");
    expect(ledger.take().pictures==0,"The window did not restart");
    // Devices with clocks of their own can't be laid over each other.
    for(unsigned i=0;i<20;++i) {
        CardLedger::Span g;g.from=start+30*i;g.to=g.from+20;g.issued=30*i;ledger.add(false,g);
        g.from=30*i+5;g.to=g.from+8;g.issued=30*i;ledger.add(true,g);
    }
    const auto apart=ledger.take();
    expect(!apart.shared && close(apart.picture,20) && !apart.eyes,"Two clocks were mixed");
    // Neighbouring ticks stay apart after months of running.
    expect(CardLedger::ms(90000000000001ull,10000000)>CardLedger::ms(90000000000000ull,10000000),"Ticks were rounded away");
}
// Between two pairs: 3 ms until the next was handed over, 5 more until the card
// began it. The card's clock is 1000 s ahead of the processor's.
static void between() {
    const int device=0;
    const auto fill=[&](CardLedger& ledger,double shift,unsigned missed) {
        for(unsigned i=0;i<60;++i) {
            if(i%20==7 && missed) {ledger.miss(true);continue;}
            CardLedger::Span e;
            const double t=24.*i;
            e.issued=t-3;e.handed=t+3;e.from=1.e6+t+8;e.to=1.e6+t+24;e.seen=t+30;e.shift=shift;e.number=i;e.device=&device;
            ledger.add(true,e);
        }
        return ledger.take();
    };
    CardLedger ledger;
    char line[960];
    const auto r=fill(ledger,1.e6,0);
    r.describe(line,sizeof line,3);std::puts(line);
    expect(r.gaps==59 && r.clocks && std::abs(r.idle-3)<.01f && std::abs(r.held-5)<.01f,"The time between two pairs is divided wrongly");
    // A pair that never came back is no gap of two pairs.
    const auto holes=fill(ledger,1.e6,1);
    expect(holes.gaps==59-6 && std::abs(holes.idle-3)<.01f && std::abs(holes.held-5)<.01f,"A missing pair was taken for a wait");
    // The card would have begun before it was asked to.
    const auto wrong=fill(ledger,1.e6+20,0);
    wrong.describe(line,sizeof line,4);
    expect(!wrong.clocks && std::strstr(line,"clocks do not fit"),"Clocks that contradict themselves gave numbers");
    // Another window has the focus: every tenth pair waits 100 ms. Then the map
    // is open for eight seconds, and nothing is stamped meanwhile.
    double t=0;
    for(unsigned i=0;i<60;++i) {
        CardLedger::Span e;
        const double wait=i%10==5?100:5;
        if(i==30) t+=8000;
        e.issued=t-3;e.handed=t+3;e.from=1.e6+t+3+wait;e.to=e.from+16;e.seen=e.to-1.e6+4;e.shift=1.e6;e.number=i;e.device=&device;
        t=e.to-1.e6;ledger.add(true,e);
    }
    const auto away=ledger.take();
    away.describe(line,sizeof line,6);std::puts(line);
    expect(away.pauses==1 && away.gaps==58 && std::abs(away.held-5)<.01f && std::abs(away.longestHeld-100)<.01f && std::abs(away.idle-3)<.01f && away.longestIdle<3.1f,
           "A stall or a pause hides the usual time between two pairs");
    // Both orders of taking the headset's image, and what it holds up.
    const auto order=[&](unsigned from,unsigned to) {
        for(unsigned i=0;i<40;++i) {
            CardLedger::Span e;
            const double t=24.*i;
            e.issued=t-3;e.handed=t+3;e.from=1.e6+t+8;e.to=1.e6+t+24;e.seen=t+30;e.shift=1.e6;e.number=i;e.device=&device;
            e.late=i>=from && i<to;
            if(e.late) e.image=i%10?2:40;
            ledger.add(true,e);
        }
        return ledger.take();
    };
    const auto early=order(0,0),late=order(0,40),changed=order(20,40);
    early.describe(line,sizeof line,8);
    expect(early.order==CardShare::Early && !early.images && std::strstr(line,"Order early") && !std::strstr(line,"headset image"),"The early order is told wrongly");
    late.describe(line,sizeof line,9);std::puts(line);
    expect(late.order==CardShare::Late && late.images==40 && std::abs(late.image-2)<.01f && std::abs(late.longestImage-40)<.01f && std::strstr(line,"Order late"),
           "The wait at the headset image is told wrongly");
    changed.describe(line,sizeof line,10);
    expect(changed.order==CardShare::Mixed && !changed.gaps && std::strstr(line,"Order changed") && !std::strstr(line,"waited for us"),"A window with both orders gave numbers");
    // Seven refreshes ahead, at another rate than the owner's.
    for(unsigned i=0;i<100;++i) ledger.display(7*1000./72+(i%2?.4:-.4),1000./72);
    ledger.display(1.e9,11);ledger.display(50,0);
    const auto told=fill(ledger,1.e6,0);
    told.describe(line,sizeof line,11);std::puts(line);
    expect(told.told==100 && std::abs(told.ahead/told.period-7)<.05f && std::strstr(line,"refreshes of 13.89 ms"),"The display time is told wrongly");
    // Windows can't tell both clocks: say so instead of nothing.
    const auto blind=fill(ledger,0,0);
    blind.describe(line,sizeof line,7);
    expect(!blind.gaps && std::strstr(line,"no common clock"),"A missing clock is passed over in silence");
    for(unsigned i=0;i<30;++i) ledger.miss(true);
    const auto torn=fill(ledger,1.e6,0);
    torn.describe(line,sizeof line,5);
    expect(!torn.complete() && std::strstr(line,"No shares") && !std::strstr(line,"waited for us"),"Too many missing pairs still gave numbers");
}
// The game's device and ours, by turns, each waiting for the other to be done.
static void twoDevices(bool warp) {
    struct One {ComPtr<ID3D11Device> dev;ComPtr<ID3D11DeviceContext> ctx;ComPtr<ID3D11Texture2D> a,b;ComPtr<ID3D11Query> done;} one[2];
    for(auto& o:one) {
        expect(test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&o.dev,&o.ctx),"Second device");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=512;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.SampleDesc.Count=d.ArraySize=d.MipLevels=1;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        const D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        expect(SUCCEEDED(o.dev->CreateTexture2D(&d,nullptr,&o.a)) && SUCCEEDED(o.dev->CreateTexture2D(&d,nullptr,&o.b)) &&
               SUCCEEDED(o.dev->CreateQuery(&q,&o.done)),"Second device targets");
    }
    // Switched off nothing is asked of the card.
    LiveSwitch::set("card-time",false);
    {CardStamps off(true);off.begin(one[1].ctx.Get());expect(!off.open(),"Card time does not switch off");}
    LiveSwitch::set("card-time",true);
    cardLedger.clear();
    CardStamps::lateOrder=[]{return true;};
    CardStamps stamps[2]{CardStamps(false),CardStamps(true)};
    const double began=CardStamps::now();
    constexpr unsigned n=24;
    for(unsigned i=0;i<n;++i) for(unsigned k=0;k<2;++k) {
        auto& o=one[k];
        stamps[k].begin(o.ctx.Get());
        for(unsigned j=0;j<12;++j) {
            // Two eyes, each with its stamps around the image. Only for ours.
            if(k && j%6==5) {CardStamps::beforeImage();o.ctx->Flush();CardStamps::handed();CardStamps::afterImage();}
            o.ctx->CopyResource(o.b.Get(),o.a.Get());
        }
        stamps[k].end();
        o.ctx->End(o.done.Get());o.ctx->Flush();
        BOOL ready=FALSE;
        for(unsigned w=0;w<2000 && !ready;++w) if(o.ctx->GetData(o.done.Get(),&ready,sizeof ready,0)!=S_OK) {ready=FALSE;Sleep(1);}
        expect(ready!=FALSE,"Two devices timeout");
    }
    const double real=CardStamps::now()-began;
    for(unsigned k=0;k<2;++k) {stamps[k].begin(one[k].ctx.Get());stamps[k].end();}
    CardStamps::lateOrder=nullptr;
    const auto r=cardLedger.take();
    char line[960];r.describe(line,sizeof line,2);std::puts(line);
    expect(r.order==CardShare::Late || r.order==CardShare::Mixed,"The order of a pair was lost");
    if(!warp) expect(r.images>=n/2,"The stamps around the image were lost");
    // How soon the card begins depends on who else uses it right now (0.6 ms
    // alone, 3.8 beside a game). Whether both clocks agree does not.
    if(!warp) expect(r.gaps && r.clocks,"The card's clock and the processor's do not fit");
    std::printf("Two devices by turns: %u and %u of %u measured, %s clock, %.1f ms on it in %.1f ms.\n",r.pictures,r.pairs,n,r.shared?"one":"no common",1000*r.seconds,real);
    expect(r.pictures+r.pairs+r.missed>=2*n-2 && r.pictures>=n/2 && r.pairs>=n/2,"Stretches were lost");
    expect(r.shared,"The two devices have no common clock");
    // Each waited for the other, so nothing can overlap, and all of it fits.
    expect(1000*r.seconds<real+5 && r.game+r.eyes<=1001,"The common clock runs wrong");
}

int main(int argc,char** argv) try {
    // On the real card, but without the paced ten seconds of work.
    const bool clocks=argc==2 && !std::strcmp(argv[1],"--clocks");
    const bool warp=!clocks && test::software(argc,argv);
    shares();
    between();
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if(!test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&dev,&ctx))return 77;
    twoDevices(warp);
    if(clocks) return 0;
    probe(dev.Get(),ctx.Get(),warp);
    if(warp)quietParts(dev.Get(),ctx.Get());
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"Timed sample: %s\n",error.what());return 1;
}
