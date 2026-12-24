// Can this graphics card show a head-following picture on time while another
// thread of the same program is busy drawing the world? Runs for about eight
// seconds, then stops by itself. Changes nothing on the PC.
//
//   PreemptProbe          the real measurement
//   PreemptProbe --warp   checks the program itself without the graphics card
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <windows.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace {
double now() {
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void nap(double ms) {
    // Windows sleeps are too coarse for a millisecond measurement.
    thread_local HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,0x2,TIMER_ALL_ACCESS);
    LARGE_INTEGER due{};due.QuadPart=-LONGLONG(ms*10000);
    if(timer && SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))WaitForSingleObject(timer,100);
    else Sleep(1);
}
constexpr char shader[]=R"(
cbuffer C:register(b0){float4 work;}
Texture2D<float4> t:register(t0);SamplerState s:register(s0);
float4 vs(uint i:SV_VertexID):SV_Position{float2 u=float2((i<<1)&2,i&2);return float4(u.x*2-1,1-u.y*2,0,1);}
float4 world(float4 p:SV_Position):SV_Target{float3 v=p.xyz*.001+work.y;for(int i=0;i<int(work.x);++i)v=frac(sin(v.yzx*12.9898)*43.758+v);return float4(v,1);}
float4 warp(float4 p:SV_Position):SV_Target{float2 u=p.xy*work.zw;float4 c=0;for(int i=0;i<9;++i)c+=t.SampleLevel(s,u+(c.xy*.01+i)*work.zw,0);return c/9;}
)";
struct Device {
    ComPtr<ID3D11Device> d;ComPtr<ID3D11DeviceContext> c;
    ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> world,warp;
    ComPtr<ID3D11Buffer> cb;ComPtr<ID3D11SamplerState> smp;
    ComPtr<ID3D11RenderTargetView> rt;ComPtr<ID3D11ShaderResourceView> source;
    ComPtr<ID3D11Query> done,span,start,stop;
    unsigned side{};
    int priority=-99;
    bool make(bool software,unsigned size,int wanted) {
        side=size;
        if(FAILED(D3D11CreateDevice(nullptr,software?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c)))return false;
        ComPtr<IDXGIDevice> dx;
        if(SUCCEEDED(d.As(&dx)) && SUCCEEDED(dx->SetGPUThreadPriority(wanted)))dx->GetGPUThreadPriority(&priority);
        ComPtr<ID3DBlob> v,w,p;
        const auto build=[](const char* e,const char* profile,ComPtr<ID3DBlob>& out){
            return SUCCEEDED(D3DCompile(shader,sizeof shader-1,"probe",nullptr,nullptr,e,profile,0,0,&out,nullptr));
        };
        if(!build("vs","vs_5_0",v) || !build("world","ps_5_0",w) || !build("warp","ps_5_0",p))return false;
        D3D11_BUFFER_DESC b{16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
        D3D11_SAMPLER_DESC s{};s.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;s.ComparisonFunc=D3D11_COMPARISON_NEVER;
        D3D11_TEXTURE2D_DESC t{};t.Width=t.Height=side;t.MipLevels=t.ArraySize=t.SampleDesc.Count=1;
        t.Format=DXGI_FORMAT_R8G8B8A8_UNORM;t.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> a,z;
        const auto query=[&](D3D11_QUERY kind,ComPtr<ID3D11Query>& out){D3D11_QUERY_DESC q{kind,0};return SUCCEEDED(d->CreateQuery(&q,&out));};
        return SUCCEEDED(d->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs)) &&
            SUCCEEDED(d->CreatePixelShader(w->GetBufferPointer(),w->GetBufferSize(),nullptr,&world)) &&
            SUCCEEDED(d->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&warp)) &&
            SUCCEEDED(d->CreateBuffer(&b,nullptr,&cb)) && SUCCEEDED(d->CreateSamplerState(&s,&smp)) &&
            SUCCEEDED(d->CreateTexture2D(&t,nullptr,&a)) && SUCCEEDED(d->CreateTexture2D(&t,nullptr,&z)) &&
            SUCCEEDED(d->CreateRenderTargetView(a.Get(),nullptr,&rt)) && SUCCEEDED(d->CreateShaderResourceView(z.Get(),nullptr,&source)) &&
            query(D3D11_QUERY_EVENT,done) && query(D3D11_QUERY_TIMESTAMP_DISJOINT,span) &&
            query(D3D11_QUERY_TIMESTAMP,start) && query(D3D11_QUERY_TIMESTAMP,stop);
    }
    void draw(ID3D11PixelShader* ps,float loops) {
        const float k[]{loops,float(now()*.001),1.f/side,1.f/side};
        c->UpdateSubresource(cb.Get(),0,nullptr,k,0,0);
        const D3D11_VIEWPORT view{0,0,float(side),float(side),0,1};
        c->RSSetViewports(1,&view);c->OMSetRenderTargets(1,rt.GetAddressOf(),nullptr);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(vs.Get(),nullptr,0);c->PSSetShader(ps,nullptr,0);
        c->PSSetConstantBuffers(0,1,cb.GetAddressOf());c->PSSetSamplers(0,1,smp.GetAddressOf());
        c->PSSetShaderResources(0,1,source.GetAddressOf());c->Draw(3,0);
    }
    // Poll, never spin hard. False after 400 ms.
    bool finish(double until=400) {
        const auto from=now();
        BOOL yes{};
        HRESULT hr;
        while((hr=c->GetData(done.Get(),&yes,sizeof yes,D3D11_ASYNC_GETDATA_DONOTFLUSH))==S_FALSE) {
            if(now()-from>until)return false;
            nap(.2);
        }
        return hr==S_OK;
    }
    // GPU milliseconds of a number of world draws.
    double cost(float loops,unsigned draws) {
        c->Begin(span.Get());c->End(start.Get());
        for(unsigned i=0;i<draws;++i)draw(world.Get(),loops);
        c->End(stop.Get());c->End(span.Get());c->End(done.Get());c->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT f{};UINT64 a{},b{};
        if(!finish() || c->GetData(span.Get(),&f,sizeof f,0)!=S_OK || f.Disjoint || !f.Frequency ||
           c->GetData(start.Get(),&a,sizeof a,0)!=S_OK || c->GetData(stop.Get(),&b,sizeof b,0)!=S_OK)return 0;
        return double(b-a)*1000/f.Frequency;
    }
};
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
