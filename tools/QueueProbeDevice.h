#pragma once
// Fixture shared by the standalone queue probes. Each thread owns one device.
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
namespace queue_test {
inline double now() {
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline void nap(double ms) {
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
    HRESULT setResult{E_NOINTERFACE},getResult{E_NOINTERFACE};
    bool make(bool software,unsigned size,int wanted) {
        side=size;
        if(FAILED(D3D11CreateDevice(nullptr,software?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c)))return false;
        ComPtr<IDXGIDevice> dx;
        if(SUCCEEDED(d.As(&dx)) && SUCCEEDED(setResult=dx->SetGPUThreadPriority(wanted)))
            getResult=dx->GetGPUThreadPriority(&priority);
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
            initialize(z.Get()) &&
            SUCCEEDED(d->CreateRenderTargetView(a.Get(),nullptr,&rt)) && SUCCEEDED(d->CreateShaderResourceView(z.Get(),nullptr,&source)) &&
            query(D3D11_QUERY_EVENT,done) && query(D3D11_QUERY_TIMESTAMP_DISJOINT,span) &&
            query(D3D11_QUERY_TIMESTAMP,start) && query(D3D11_QUERY_TIMESTAMP,stop);
    }
    bool initialize(ID3D11Texture2D* tex) {
        ComPtr<ID3D11RenderTargetView> view;
        if(FAILED(d->CreateRenderTargetView(tex,nullptr,&view)))return false;
        const float seed[]{.375f,.625f,.875f,1.f};
        c->ClearRenderTargetView(view.Get(),seed);
        return true;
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
} // namespace queue_test
