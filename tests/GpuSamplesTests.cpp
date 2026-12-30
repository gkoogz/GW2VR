// Isolated pair timing. The hardware fixture is paced and opt-in. No
// headset, window or game is opened. All waits are outside the meter.
#include "TestDevice.h"
#include "StereoGpuTime.h"
#include "PairWake.h"
#ifndef GW2VR_RIG
#define GW2VR_RIG // only for this one tool of the test rig
#include "SolidCount.h"
#undef GW2VR_RIG
#endif
#include "GamePicture.h"
#include "LateImage.h"
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <string>
#include <thread>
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
    {
        PairWake wake(ctx);
        auto end=query(D3D11_QUERY_EVENT);
        unsigned armed=0,woken=0;
        for(unsigned i=0;i<24;++i) {
            const bool enable=i%3!=0;
            ctx->CopyResource(copy.Get(),target.Get());
            ctx->End(end.Get());
            const bool active=wake.flush(ctx,enable);
            expect(enable || !active,"Forced polling armed the GPU wake");
            armed+=active;
            if(active && (i&1))woken+=wake.wait();
            BOOL ready=FALSE;
            for(unsigned n=0;n<1000;++n) {
                const auto hr=ctx->GetData(end.Get(),&ready,sizeof ready,D3D11_ASYNC_GETDATA_DONOTFLUSH);
                if(hr==S_OK)break;
                expect(hr==S_FALSE,"Completion query failed");
                if(wake.armed())woken+=wake.wait();
                else Sleep(1);
            }
            expect(ready!=FALSE,"Completion query timed out after flush");
        }
        std::printf("Pair notification available on %u flushes, woke %u waits. All 24 queries completed.\n",armed,woken);
    }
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
    unsigned lightReports=0;
    for(unsigned i=0;i<9;++i) {
        meter.start(ctx,1,1,1000ull*(i+1));
        auto timing=StereoGpuTime::takeLightTiming();
        if(timing.trial) {
            expect(i>=3 && timing.trial==i && timing.ms>0 && std::isfinite(timing.ms),"wrong pair tagged for lighting cost");
            ++lightReports;
        }
        expect(!StereoGpuTime::takeLightTiming().trial,"lighting timer collected twice");
        StereoGpuTime::timeLighting(i+1);
        for(unsigned k=0;k<(i%2?40u:1u);++k) ctx->CopyResource(copy.Get(),target.Get());
        StereoGpuTime::mark(busy);
        ctx->CopyResource(copy.Get(),target.Get());
        // A stage that sits out the first pair keeps its own minimum.
        if(i) StereoGpuTime::mark(steady);
        if(i>=2) {
            ctx->CopyResource(copy.Get(),target.Get());
            StereoGpuTime::mark(steady);
        }
        meter.finish(ctx);
        ctx->End(done.Get());ctx->Flush();
        BOOL ready=FALSE;
        for(unsigned k=0;k<2000 && !ready;++k) {
            if(ctx->GetData(done.Get(),&ready,sizeof ready,0)!=S_OK) {ready=FALSE;Sleep(1);}
        }
        expect(ready!=FALSE,"Quiet stage timeout");
    }
    meter.start(ctx,1,1,60000);meter.finish(ctx);
    expect(lightReports>=3,"stereo cost did not reach the scheduler");
    const auto parts=meter.takeParts();
    std::printf("Stage with foreign work: mean %.3f, quiet %.3f ms over %u pairs.\n",parts.ms[busy],parts.quiet[busy],parts.pairs);
    expect(parts.pairs>=6 && parts.quiet[busy]>0 && parts.ms[busy]>3*parts.quiet[busy],"Quiet value followed the foreign work");
    expect(parts.quiet[steady]>0 && parts.quiet[steady]<=parts.ms[steady]*float(parts.pairs)/float(parts.pairs-1)+.001f,
           "A skipped stage lost its minimum");
    expect(!parts.quiet[never] && !parts.ms[never],"A stage that never ran has a time");
    expect(parts.runs[busy]==parts.pairs && parts.runs[steady]==parts.pairs-1 && !parts.runs[never],"The runs of a stage are miscounted");
    // A stage of 2 ms in every fourth pair costs a pair half a millisecond.
    GpuParts share;
    share.pairs=8;share.quiet[1]=5;share.runs[1]=8;share.quiet[2]=2;share.runs[2]=2;
    expect(std::abs(share.perPair()-5.5f)<.001f && !GpuParts{}.perPair(),"A rare stage counts in full");
    expect(!meter.takeParts().pairs,"Stage window did not restart");
}

// Two triangles over the whole target, then two behind them: one pixel program
// per pixel if the near ones come first, two if they come last.
static void solids(ID3D11Device* device,ID3D11DeviceContext* ctx) {
    constexpr UINT side=128;
    D3D11_TEXTURE2D_DESC d{side,side,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
    ComPtr<ID3D11Texture2D> colour,depth;ComPtr<ID3D11RenderTargetView> rt;ComPtr<ID3D11DepthStencilView> z;
    expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&colour)) && SUCCEEDED(device->CreateRenderTargetView(colour.Get(),nullptr,&rt)),"Count target");
    d.Format=DXGI_FORMAT_D32_FLOAT;d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&depth)) && SUCCEEDED(device->CreateDepthStencilView(depth.Get(),nullptr,&z)),"Count depth");
    static constexpr char text[]="float4 v(uint i:SV_VertexID):SV_Position{float2 u=float2((i<<1)&2,i&2);return float4(u.x*2-1,1-u.y*2,.2,1);}"
        "float4 far_(uint i:SV_VertexID):SV_Position{float2 u=float2((i<<1)&2,i&2);return float4(u.x*2-1,1-u.y*2,.6,1);}"
        "float4 p():SV_Target{return 1;}";
    const auto build=[&](const char* entry,const char* profile) {
        ComPtr<ID3DBlob> code;
        expect(SUCCEEDED(D3DCompile(text,sizeof text-1,nullptr,nullptr,nullptr,entry,profile,0,0,&code,nullptr)),"Count program");
        return code;
    };
    ComPtr<ID3D11VertexShader> front,back;ComPtr<ID3D11PixelShader> ps;
    auto code=build("v","vs_4_0");expect(SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&front)),"Count vertex");
    code=build("far_","vs_4_0");expect(SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&back)),"Count vertex");
    code=build("p","ps_4_0");expect(SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),"Count pixel");
    const D3D11_VIEWPORT vp{0,0,float(side),float(side),0,1};
    const auto count=[&](bool nearFirst) {
        SolidCount solid;
        ctx->ClearDepthStencilView(z.Get(),D3D11_CLEAR_DEPTH,1,0);
        ctx->OMSetRenderTargets(1,rt.GetAddressOf(),z.Get());ctx->RSSetViewports(1,&vp);
        ctx->IASetInputLayout(nullptr);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->PSSetShader(ps.Get(),nullptr,0);
        solid.begin(ctx,1,side,side,5000);solid.end(ctx); // the right eye is never counted
        solid.begin(ctx,0,side,side,5000);
        for(int i=0;i<2;++i) {ctx->VSSetShader((i==0)==nearFirst?front.Get():back.Get(),nullptr,0);ctx->Draw(3,0);}
        solid.end(ctx);ctx->Flush();
        std::string text_;
        for(int i=0;i<2000 && text_.empty();++i) {solid.begin(ctx,0,side,side,5001);text_=SolidCount::report();if(text_.empty()) Sleep(1);}
        expect(!text_.empty() && text_.find("Left eyes 1.")!=std::string::npos,"The solid pass was not counted once");
        const auto at=text_.find("depth test ");
        std::printf("%s\n",text_.c_str());
        return std::stof(text_.substr(at+11));
    };
    expect(std::abs(count(true)-1)<.02f && std::abs(count(false)-2)<.02f,"Pixels painted over are not seen");
    ctx->ClearState();
}

// Pictures of the game as one total: from the first shadow map on, whatever an
// overlay drew before, and nothing at all where there is none.
static void gamePictures(ID3D11Device* device,ID3D11DeviceContext* ctx,bool warp) {
    cardLedger.clear();
    const auto scene=[](ID3D11Device* d,ID3D11DeviceContext* c,GamePicture& game,bool shadows,bool wanted) {
        D3D11_TEXTURE2D_DESC t{256,256,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
        ComPtr<ID3D11Texture2D> a,b,z;ComPtr<ID3D11RenderTargetView> rt;ComPtr<ID3D11DepthStencilView> depth;
        expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&a)) && SUCCEEDED(d->CreateTexture2D(&t,nullptr,&b)) &&
               SUCCEEDED(d->CreateRenderTargetView(a.Get(),nullptr,&rt)),"Game picture");
        t.Format=DXGI_FORMAT_D32_FLOAT;t.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&z)) && SUCCEEDED(d->CreateDepthStencilView(z.Get(),nullptr,&depth)),"Shadow map");
        for(int i=0;i<12;++i) {
            game.next(wanted);
            c->OMSetRenderTargets(1,rt.GetAddressOf(),nullptr);            // an overlay
            for(int k=0;k<3;++k) game.draw(c);
            if(shadows) c->OMSetRenderTargets(0,nullptr,depth.Get());
            for(int k=0;k<200;++k) game.draw(c);
            ComPtr<ID3D11RenderTargetView> had;ComPtr<ID3D11DepthStencilView> hadZ;
            c->OMGetRenderTargets(1,&had,&hadZ);
            expect(shadows?!had && hadZ==depth:had==rt && !hadZ,"Looking changed what is bound");
            for(int k=0;k<30;++k) c->CopyResource(b.Get(),a.Get());
            c->Flush();Sleep(6);
        }
        game.next(false);
        c->OMSetRenderTargets(0,nullptr,nullptr);c->Flush();Sleep(20);
    };
    const auto text=[] {
        const auto s=cardLedger.take();
        char line[960];s.describe(line,sizeof line,9);std::printf("%s\n",line);
        return s;
    };
    GamePicture game;
    scene(device,ctx,game,true,true);
    scene(device,ctx,game,true,true); // the second round reads what the first left behind
    const auto seen=text();
    {   // On the game's thread, for as many draws as one of its pictures has.
        LARGE_INTEGER f,from,to;QueryPerformanceFrequency(&f);QueryPerformanceCounter(&from);
        constexpr int pictures=200;
        for(int i=0;i<pictures;++i) {
            game.next(true);
            for(int k=0;k<2756;++k) {if(k<2) ctx->OMSetRenderTargets(0,nullptr,nullptr);game.draw(ctx);}
        }
        QueryPerformanceCounter(&to);
        std::printf("Looking for the start in a picture of 2756 draws, without finding it: %.1f microseconds.\n",
                    1e6*double(to.QuadPart-from.QuadPart)/double(f.QuadPart)/pictures);
        cardLedger.clear();
    }
    expect(seen.pictures>=12 && seen.plain && !seen.missed && seen.picture>0,"The game's pictures were not timed");
    scene(device,ctx,game,false,true);
    const auto none=text();
    expect(none.missed>=11,"Pictures without a shadow map do not say so");
    LiveSwitch::set("card-time",false);
    scene(device,ctx,game,true,true);
    LiveSwitch::set("card-time",true);
    expect(!cardLedger.take().missed,"Switched off, it still looked");
    scene(device,ctx,game,true,false);
    expect(cardLedger.take().pictures==0,"A picture outside play was timed");
    // A map or a loading screen ends in the middle, and the game makes a new device.
    game.next(true);
    ComPtr<ID3D11Device> other;ComPtr<ID3D11DeviceContext> otherCtx;
    expect(test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&other,&otherCtx),"The game's new device");
    scene(other.Get(),otherCtx.Get(),game,true,true);
    scene(other.Get(),otherCtx.Get(),game,true,true);
    expect(cardLedger.take().pictures>=12 && SUCCEEDED(other->GetDeviceRemovedReason()) && SUCCEEDED(device->GetDeviceRemovedReason()),
           "A new device of the game was not timed");
    cardLedger.clear();
}

// The headset software gives a picture back late, and the card holds every
// command behind that point (a fence of another device). Old order: the whole
// world waits, and its own time stamps wait with it and show nothing. New order:
// the world is done meanwhile, and the stamps show the wait.
static void heldImage(ID3D11Device* device,ID3D11DeviceContext* ctx,bool warp) {
    ComPtr<ID3D11Device5> five;ComPtr<ID3D11DeviceContext4> four;ComPtr<ID3D11Fence> fence;
    if(FAILED(device->QueryInterface(IID_PPV_ARGS(&five))) || FAILED(ctx->QueryInterface(IID_PPV_ARGS(&four))) ||
       FAILED(five->CreateFence(0,D3D11_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence)))) {std::puts("No fences here, the held picture is not tested.");return;}
    HANDLE shared{};
    expect(SUCCEEDED(fence->CreateSharedHandle(nullptr,GENERIC_ALL,nullptr,&shared)),"Fence handle");
    ComPtr<IDXGIDevice> dx;ComPtr<IDXGIAdapter> adapter;
    expect(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dx))) && SUCCEEDED(dx->GetAdapter(&adapter)),"Adapter");
    ComPtr<ID3D11Device> other;ComPtr<ID3D11DeviceContext> otherCtx;
    expect(SUCCEEDED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&other,nullptr,&otherCtx)),"Headset software's device");
    ComPtr<ID3D11Device5> otherFive;ComPtr<ID3D11DeviceContext4> otherFour;ComPtr<ID3D11Fence> its;
    expect(SUCCEEDED(other.As(&otherFive)) && SUCCEEDED(otherCtx.As(&otherFour)) &&
           SUCCEEDED(otherFive->OpenSharedFence(shared,IID_PPV_ARGS(&its))),"Shared fence");
    CloseHandle(shared);
    D3D11_TEXTURE2D_DESC d{2048,2048,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
    ComPtr<ID3D11Texture2D> a,b;
    expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&a)) && SUCCEEDED(device->CreateTexture2D(&d,nullptr,&b)),"World pictures");
    const auto query=[&](D3D11_QUERY kind) {
        ComPtr<ID3D11Query> q;const D3D11_QUERY_DESC of{kind,0};
        expect(SUCCEEDED(device->CreateQuery(&of,&q)),"Held picture query");
        return q;
    };
    const auto clock=[] {LARGE_INTEGER t,f;QueryPerformanceCounter(&t);QueryPerformanceFrequency(&f);return 1000.*double(t.QuadPart)/double(f.QuadPart);};
    const auto finished=[&](ID3D11Query* q) {
        BOOL yes=FALSE;const double end=clock()+4000;
        while(ctx->GetData(q,&yes,sizeof yes,0)!=S_OK) {expect(clock()<end,"The held picture never came");Sleep(0);}
    };
    UINT64 value=0;
    // How many copies make a world of about 60 ms here? Long enough that a busy
    // PC does not decide the test.
    unsigned copies=8;
    for(;copies<20000;copies*=2) {
        const auto done=query(D3D11_QUERY_EVENT);
        const double from=clock();
        for(unsigned i=0;i<copies;++i) ctx->CopyResource(b.Get(),a.Get());
        ctx->End(done.Get());ctx->Flush();finished(done.Get());
        if(clock()-from>60) break;
    }
    struct Result {double whole{},world{},image{};};
    const auto eye=[&](bool late,unsigned holdMs) {
        const auto rate=query(D3D11_QUERY_TIMESTAMP_DISJOINT),start=query(D3D11_QUERY_TIMESTAMP),end=query(D3D11_QUERY_TIMESTAMP),
            got=query(D3D11_QUERY_TIMESTAMP),done=query(D3D11_QUERY_EVENT);
        const double from=clock();
        ++value;
        // A failed GPU wait can throw before the normal join. Keep the
        // original error instead of terminating during stack unwinding.
        struct Sender {
            std::thread thread;
            ~Sender() { if(thread.joinable())thread.join(); }
        };
        HRESULT signalled=E_PENDING;
        Sender software{std::thread([&,v=value] {
            Sleep(holdMs);
            signalled=otherFour->Signal(its.Get(),v);
            otherCtx->Flush();
        })};
        const auto take=[&] {expect(SUCCEEDED(four->Wait(fence.Get(),value)),"Queue headset wait");return true;};
        if(!late) take();
        ctx->Begin(rate.Get());ctx->End(start.Get());
        for(unsigned i=0;i<copies;++i) ctx->CopyResource(b.Get(),a.Get());
        ctx->End(end.Get());
        if(late) LateImage::handOver(ctx,take);
        ctx->End(got.Get());
        ctx->CopyResource(a.Get(),b.Get());
        ctx->End(rate.Get());ctx->End(done.Get());ctx->Flush();
        finished(done.Get());
        Result r;r.whole=clock()-from;
        software.thread.join();
        expect(SUCCEEDED(signalled),"Signal headset fence");
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT hz{};UINT64 t[3]{};
        while(ctx->GetData(rate.Get(),&hz,sizeof hz,0)!=S_OK) Sleep(0);
        ID3D11Query* const at[]{start.Get(),end.Get(),got.Get()};
        for(int i=0;i<3;++i) while(ctx->GetData(at[i],t+i,sizeof t[i],0)!=S_OK) Sleep(0);
        r.world=1000.*double(t[1]-t[0])/double(hz.Frequency);r.image=1000.*double(t[2]-t[1])/double(hz.Frequency);
        return r;
    };
    const auto middle=[&](bool late,unsigned hold) {
        std::array<Result,5> all;
        for(auto& r:all) r=eye(late,hold);
        if(hold) {
            std::printf("  %s order, five eyes, done after / world / image:",late?"new":"old");
            for(auto& r:all) std::printf(" %.0f/%.0f/%.0f",r.whole,r.world,r.image);
            std::puts("");
        }
        std::sort(all.begin(),all.end(),[](auto& x,auto& y){return x.whole<y.whole;});
        return all[2];
    };
    const auto free_=middle(false,0);
    const unsigned hold=unsigned(1.5*free_.whole)+20;
    const auto old=middle(false,hold),now=middle(true,hold);
    std::printf("A headset picture held for %u ms, a world of %.1f ms. Old order: done after %.1f, stamps show %.1f for the image. "
                "New order: done after %.1f, stamps show %.1f.\n",hold,free_.world,old.whole,old.image,now.whole,now.image);
    expect(old.image<.2*hold,"The old order's time stamps show a wait");
    // The software device works through both devices' commands with the same
    // threads, so there the world gains nothing.
    // Another program on the card (the game) changes how long a world takes, so
    // compare with the shorter one of these very rounds.
    if(!warp) expect(old.whole-now.whole>.5*std::min(old.world,now.world),"The world still waits for the headset picture");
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
    ledger.display(1.e9,11);ledger.display(50,0);ledger.display(-3,11);ledger.display(0,11);
    ledger.display(int64_t(0),int64_t(5),int64_t(11'000'000));ledger.display(int64_t(5),int64_t(0),int64_t(11'000'000));
    ledger.display(int64_t(5),int64_t(9),int64_t(11'000'000));ledger.display(INT64_MAX,INT64_MIN,int64_t(11'000'000));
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

// Opt-in isolated meter cost. Keep the command stream and explicit flush
// locations fixed. No game, OpenXR, loader, files or adaptive feedback.
// N no ordinary meter, A CardStamps only, B actual every-fourth stage meter.
// One block includes four submissions and (in B) one previous sample read.
static int sampleCost(int argc,char** argv) {
    const bool warp=test::software(argc-1,argv+1); // --sample-cost [--warp]
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if(!test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&dev,&ctx) ||
       (!warp && !test::hardware(dev.Get())))return 77;
    const UINT side=warp?96u:512u;
    D3D11_TEXTURE2D_DESC d{side,side,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},
                          D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
    ComPtr<ID3D11Texture2D> src,dst;
    ComPtr<ID3D11RenderTargetView> rt;
    ComPtr<ID3D11Query> done;
    D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
    expect(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&src)) && SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&dst)) &&
           SUCCEEDED(dev->CreateRenderTargetView(src.Get(),nullptr,&rt)) &&
           SUCCEEDED(dev->CreateQuery(&q,&done)),"Meter cost resources");
    expect(switches::cardTime.on(),"Production card ledger disabled");
    // A single concrete 35-close path. This is a count-matched synthetic
    // stream. A prior count by itself cannot identify the actual path.
    constexpr unsigned parts[]{1,2,3,4,5,6,7,8,9,10,11,12,13,16,17,18,19,20,23,21,
                               1,7,8,9,10,11,12,13,16,17,18,19,20,23,21};
    static_assert(sizeof parts/sizeof parts[0]==35);
    enum {Issue,Wall,FirstIssue,FourthIssue,OuterGpu,Metrics};
    using Values=std::array<double,Metrics>;
    constexpr unsigned rounds=12,arms=3;
    constexpr char tags[]="NAB";
    constexpr const char* names[]{"issue","wall","firstIssue","fourthIssue","outerGPU"};
    const auto clockStart=CardStamps::now();
    std::printf("SampleCost-v1 %s side=%u rounds=%u work=clear-copy-35 period=4\n",
                warp?"WARP-CHECK":"hardware",side,rounds);
    for(bool grouped:{false,true}) {
        StereoGpuTime meter;
        CardStamps outer(true);
        cardLedger.clear();
        StereoGpuTime::split(nullptr); // handoffs follow the frozen schedule below
        auto block=[&](unsigned arm,bool warm) {
            Values v{};
            const auto before=meter.counts();
            for(unsigned k=0;k<4;++k) {
                expect(CardStamps::now()-clockStart<20000.,"Meter fixture exceeded twenty seconds");
                const double t=CardStamps::now();
                if(arm==2)meter.start(ctx.Get(),1,1,0);
                if(arm==1)outer.begin(ctx.Get());
                unsigned handoffs=0;
                for(auto part:parts) {
                    const float rgba[]{.125f,.25f,float(32*k+part)/128.f,1.f};
                    ctx->ClearRenderTargetView(rt.Get(),rgba);
                    ctx->CopyResource(dst.Get(),src.Get());
                    StereoGpuTime::mark(part);
                    if(!grouped || WorldHandoff::boundary(part)) {
                        ctx->Flush();
                        CardStamps::handed();
                        ++handoffs;
                    }
                }
                if(arm==1)outer.end();
                if(arm==2)meter.finish(ctx.Get());
                const double issue=CardStamps::now()-t;
                ctx->End(done.Get());
                ctx->Flush();
                for(;;) {
                    BOOL ready=FALSE;
                    const auto hr=ctx->GetData(done.Get(),&ready,sizeof ready,D3D11_ASYNC_GETDATA_DONOTFLUSH);
                    if(hr==S_OK && ready)break;
                    expect(SUCCEEDED(hr) && CardStamps::now()-t<500.,"Meter completion failed or expired");
                    SwitchToThread();
                }
                const double wall=CardStamps::now()-t;
                expect(handoffs==(grouped?7u:35u) && wall>=issue && issue>=0,"Meter fixture schedule");
                v[Issue]+=issue/4.;
                v[Wall]+=wall/4.;
                if(k==0)v[FirstIssue]=issue;
                if(k==3)v[FourthIssue]=issue;
                if(arm==2) {
                    const auto& counts=meter.counts();
                    expect(counts.submitted==before.submitted+unsigned(k==3),"Changed fourth-worker cadence");
                    const auto received=meter.take();
                    expect((received>0)==(k==0 && before.submitted>0),"Delayed or missing collection");
                }
            }
            // Both production paths collect a prior span on begin. A measured
            // block therefore contains the previous same-arm fourth span and
            // its own first three. Warm rounds provide the leading span.
            const auto spans=cardLedger.take();
            if(!warm) {
                expect(!spans.missedPairs && spans.pairs==(arm?4u:0u),"Lost outer timestamps");
                if(arm) {
                    expect(spans.seconds>0 && spans.eyes>0,"Empty outer clock");
                    v[OuterGpu]=double(spans.seconds)*spans.eyes/4.;
                }
            }
            if(arm==2) {
                const auto trace=meter.takeParts();
                const auto& counts=meter.counts();
                expect(!counts.disjoint && !counts.invalid && !counts.failed && !counts.old &&
                       !counts.waitingClock && !counts.waitingStamp && counts.submitted==counts.delivered+1 &&
                       trace.pairs==unsigned(before.submitted>0),"Incomplete inner sample");
                if(trace.pairs) {
                    std::array<unsigned,GpuParts::limit> runs{};
                    for(auto part:parts)++runs[part];
                    // GpuParts counts timed pairs containing the stage, not occurrences.
                    for(unsigned i=0;i<GpuParts::limit;++i)
                        expect(trace.runs[i]==unsigned(runs[i]!=0),"Missing stage class");
                }
            }
            return v;
        };
        using Round=std::array<std::array<Values,2>,arms>;
        std::array<Round,rounds> data{};
        for(unsigned r=0;r<rounds+2;++r) {
            for(unsigned j=0;j<6;++j) {
                const unsigned arm=(r+(j<3?j:5-j))%arms;
                const auto result=block(arm,r<2);
                if(r>=2)data[r-2][arm][unsigned(j>=3)]=result;
                Sleep(1); // outside measurement
            }
        }
        std::printf("flushes=%u groups=%u measuredWorkers=%u measuredStageSets=%u\n",
                    grouped?7u:35u,rounds,rounds*24,rounds*2);
        if(warp)continue; // software checks mechanics only
        for(unsigned a=0;a<arms;++a)for(unsigned b=a+1;b<arms;++b) {
            for(unsigned m=0;m<Metrics;++m) {
                if(!a && m==OuterGpu)continue; // N has no GPU clock
                double x=0,y=0,peak=0,repeat=0;
                std::array<double,rounds> delta{};
                unsigned positive=0;
                for(unsigned r=0;r<rounds;++r) {
                    const auto& t=data[r];
                    const double left=.5*(t[a][0][m]+t[a][1][m]);
                    const double right=.5*(t[b][0][m]+t[b][1][m]);
                    x+=left/rounds;y+=right/rounds;
                    delta[r]=right-left;
                    positive+=unsigned(delta[r]>0);
                    peak=std::max(peak,delta[r]);
                    repeat=std::max({repeat,std::abs(t[a][0][m]-t[a][1][m]),
                                     std::abs(t[b][0][m]-t[b][1][m])});
                }
                std::sort(delta.begin(),delta.end());
                std::printf("  %c-%c %s ms control=%.6f observed=%.6f diff=%.6f median=%.6f "
                            "maxPositive=%.6f maxRepeat=%.6f positive=%u/%u\n",
                            tags[b],tags[a],names[m],x,y,y-x,.5*(delta[5]+delta[6]),peak,repeat,positive,rounds);
            }
        }
    }
    std::printf("SampleCost-v1 complete, diagnostic only.\n");
    return 0;
}

int main(int argc,char** argv) try {
    if(argc>=2 && !std::strcmp(argv[1],"--sample-cost"))return sampleCost(argc,argv);
    std::setvbuf(stdout,nullptr,_IONBF,0);
    // On the real card, but without the paced ten seconds of work.
    const bool clocks=argc==2 && !std::strcmp(argv[1],"--clocks"),held=argc==2 && !std::strcmp(argv[1],"--held");
    const bool warp=!clocks && !held && test::software(argc,argv);
    if(held) {
        ComPtr<ID3D11Device> card;ComPtr<ID3D11DeviceContext> c;
        if(!test::create(false,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&card,&c) || !test::hardware(card.Get()))return 77;
        heldImage(card.Get(),c.Get(),false);
        return 0;
    }
    shares();
    between();
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if(!test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&dev,&ctx))return 77;
    twoDevices(warp);
    if(clocks) return 0;
    probe(dev.Get(),ctx.Get(),warp);
    if(warp)quietParts(dev.Get(),ctx.Get());
    solids(dev.Get(),ctx.Get());
    gamePictures(dev.Get(),ctx.Get(),warp);
    heldImage(dev.Get(),ctx.Get(),warp);
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"Timed sample: %s\n",error.what());return 1;
}
