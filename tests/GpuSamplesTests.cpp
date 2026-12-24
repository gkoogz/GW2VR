// Isolated pair timing. The hardware fixture is paced and opt-in. No
// headset, window or game is opened. All waits are outside the meter.
#include "TestDevice.h"
#include "StereoGpuTime.h"
#include <array>
#include <cmath>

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

int main(int argc,char** argv) try {
    const bool warp=test::software(argc,argv);
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if(!test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&dev,&ctx))return 77;
    probe(dev.Get(),ctx.Get(),warp);
    if(warp)quietParts(dev.Get(),ctx.Get());
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"Timed sample: %s\n",error.what());return 1;
}
