#include "TestDevice.h"
#include "BoundRuns.h"
#include <array>

using Microsoft::WRL::ComPtr;
#define CHECK(x) do { if(!(x)) {std::fprintf(stderr,"line %d failed %s\n",__LINE__,#x);return 1;} } while(0)

static int exercise(bool warp) {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> c;
    if(!vr::test::create(warp,nullptr,0,&gpu,&c) || (!warp && !vr::test::hardware(gpu.Get())))return 77;
    ComPtr<ID3D11DeviceContext1> one;
    CHECK(SUCCEEDED(c.As(&one)));
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=8;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> v;
    CHECK(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&tex)));
    CHECK(SUCCEEDED(gpu->CreateShaderResourceView(tex.Get(),nullptr,&v)));
    ComPtr<ID3D11SamplerState> sampler;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
    sd.MaxAnisotropy=1;
    CHECK(SUCCEEDED(gpu->CreateSamplerState(&sd,&sampler)));
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth=2048;
    bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> cb;
    CHECK(SUCCEEDED(gpu->CreateBuffer(&bd,nullptr,&cb)));
    D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
    CHECK(SUCCEEDED(gpu->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof options)));
    auto refs=[](IUnknown* p) {p->AddRef();return p->Release();};
    vr::boundRuns.reset();
    for(unsigned k=0;k<64;++k) {
        // Alternate empty, sparse and dense masks. Duplicate bindings
        // deliberately return the same COM object from multiple slots.
        ID3D11ShaderResourceView* images[16]{};
        ID3D11SamplerState* samplers[16]{};
        for(UINT i=0;i<16;++i) {
            if((i+k)%4)images[i]=v.Get();
            if((i+k)%3)samplers[i]=sampler.Get();
        }
        c->PSSetShaderResources(0,16,images);
        c->PSSetSamplers(0,16,samplers);
        ID3D11Buffer* buffers[]{cb.Get(),k%2?nullptr:cb.Get(),cb.Get(),cb.Get()};
        const UINT start[]{0,16,32,48},count[]{16,16,48,32};
        if(options.ConstantBufferOffsetting)one->PSSetConstantBuffers1(0,4,buffers,start,count);
        else c->PSSetConstantBuffers(0,4,buffers);
        const auto before=refs(v.Get()),beforeSampler=refs(sampler.Get()),beforeCb=refs(cb.Get());
        {
            vr::BoundInputs inputs(c.Get());
            CHECK(!inputs.shader() && !inputs.shader() && inputs.device()==gpu);
            CHECK(inputs.context(15)==one);
            const UINT mask=k%2?0xffff:0x7b83;
            for(UINT slot:{14u,13u,14u,12u,0u,15u,2u,7u,1u,3u,8u,4u,6u,10u,5u,9u,11u}) {
                CHECK(inputs.view(slot,mask).Get()==images[slot]);
                CHECK(inputs.sampler(slot,mask).Get()==samplers[slot]);
            }
            for(UINT i:{2u,1u,0u,3u,2u}) {
                UINT first=0,n=0,a=0,b=0;
                ComPtr<ID3D11Buffer> ref;
                one->PSGetConstantBuffers1(i,1,&ref,&a,&b);
                CHECK(inputs.buffer(one.Get(),i,15,first,n)==ref && first==a && n==b);
            }
        }
        CHECK(refs(v.Get())==before && refs(sampler.Get())==beforeSampler && refs(cb.Get())==beforeCb);
        c->ClearState();
        {
            vr::BoundInputs empty(c.Get());
            UINT a=0,b=0;
            CHECK(!empty.buffer(nullptr,0,15,a,b) && !empty.view(14,0xffff) && !empty.sampler(0,0xffff));
        }
    }
    CHECK(vr::boundRuns.draws==128 && vr::boundRuns.calls<vr::boundRuns.requests);
    unsigned calls=0;
    for(unsigned i=0;i<4096;++i) {
        bool grouped=vr::BoundRuns::choose();
        vr::boundRuns.sample(grouped,grouped,[&](){++calls;return !grouped;});
    }
    const auto& a=vr::boundRuns.pilot;
    const auto& b=vr::boundRuns.control;
    CHECK(calls==4096 && a.draws+b.draws==calls && a.draws>1500 && b.draws>1500);
    CHECK(a.draws.load()==a.surface.load() && !a.good && b.draws.load()==b.good.load() && !b.surface);
    CHECK(SUCCEEDED(gpu->GetDeviceRemovedReason()));
    std::printf("Binding snapshots: %llu requests, %llu calls. All slots, ranges and lifetimes matched.\n",
                vr::boundRuns.requests.load(),vr::boundRuns.calls.load());
    return 0;
}
int main(int argc,char** argv){return exercise(vr::test::software(argc,argv));}
