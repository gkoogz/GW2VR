// Synthetic WARP only. Exercise real shader discovery, binding and staging.
#ifndef GW2VR_TEST_MAT_CACHE
#define GW2VR_TEST_MAT_CACHE
#endif
#include "MaterialCapture.h"
#include "TestDevice.h"
#include <cstdio>
#include <stdexcept>

namespace vr {
struct MatCacheFixture {
    static void stale(MaterialCapture& owner) {
        // Deliberately corrupt t14 eligibility. The verifier must still emit
        // the actual result, report a mismatch and disable the pilot.
        owner.matLights_[1].desc.Width=1;
    }
};
}
namespace {
using namespace vr;
using Microsoft::WRL::ComPtr;
void expect(bool ok,const char* failure) {if(!ok)throw std::runtime_error(failure);}
using View=ComPtr<ID3D11ShaderResourceView>;
View makeView(ID3D11Device* gpu,DXGI_FORMAT format,UINT side,bool rt) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=side;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=format;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    if(rt)d.BindFlags|=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> texture;
    View view;
    expect(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&texture)) &&
           SUCCEEDED(gpu->CreateShaderResourceView(texture.Get(),nullptr,&view)),"texture fixture");
    return view;
}
void fixture() {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    expect(test::create(true,nullptr,0,&gpu,&ctx),"WARP fixture");
    auto owner=std::make_unique<MaterialCapture>();
    auto& material=*owner;
    const char source[]=R"(
        Texture2D<float4> a:register(t13);
        Texture2D<float4> b:register(t14);
        Texture2D<float2> atlas:register(t15);
        float4 main(float2 uv:TEXCOORD0):SV_Target {
            int3 p=int3(uv,0);
            return a.Load(p)+b.Load(p)+float4(atlas.Load(p),0,1);
        }
    )";
    ComPtr<ID3DBlob> code;
    ComPtr<ID3D11PixelShader> ps;
    expect(SUCCEEDED(D3DCompile(source,sizeof(source)-1,"fixture",nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) &&
           SUCCEEDED(gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),
           "shader fixture");
    material.program(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
    ctx->PSSetShader(ps.Get(),nullptr,0);
    auto light=makeView(gpu.Get(),DXGI_FORMAT_B8G8R8A8_UNORM,512,true);
    auto tile=makeView(gpu.Get(),DXGI_FORMAT_B8G8R8A8_UNORM,16,false);
    auto atlas=makeView(gpu.Get(),DXGI_FORMAT_R32G32_FLOAT,16,false);
    auto other=makeView(gpu.Get(),DXGI_FORMAT_R32G32_FLOAT,16,false);
    const auto refs=[](const View& v){v->AddRef();return v->Release();};
    const auto beforeLight=refs(light),beforeAtlas=refs(atlas);
    auto capture=[&](const View& a,const View& b,const View& t,bool overlay=false) {
        ID3D11ShaderResourceView* views[]={a.Get(),b.Get(),t.Get()};
        ctx->PSSetShaderResources(13,3,views);
        MaterialCapture::Pending pending;
        material.sample(ctx.Get(),pending,overlay);
        return pending.data;
    };
    matCache.arm(false);
    const auto first=capture(light,light,atlas);
    expect(first && first->viewLight13 && first->viewLight14 && first->textures[13] &&
           first->textures[13]==first->textures[14] && first->textures[15],"alias roles");
    expect(!matCache.control.draws && !matCache.pilot.draws,"disabled arm was counted");

    matCache.arm(false,false,true);
    for(unsigned i=0;i<8;++i) {
        const auto m=capture(light,light,atlas);
        expect(m && m->textures==first->textures && m->viewLight13 && m->viewLight14,"verified alias");
    }
    expect(matCache.pilot.draws==8 && matCache.pilot.good==8 && matCache.probes==24 &&
           matCache.light13==7 && matCache.light14==7 && matCache.atlas==8 &&
           matCache.checked==22 && !matCache.wrong,"verified coverage");
    material.restartSurface();
    expect(capture(light,light,atlas)!=nullptr && matCache.light13==7 && matCache.light14==7,
           "stale light index at pass restart");
    matCache.arm(true);
    const auto changed=capture(tile,light,atlas);
    expect(changed && !changed->viewLight13 && changed->viewLight14 &&
           changed->textures[13]!=first->textures[13] && changed->textures[14]==first->textures[14],
           "replacement t13 provenance");
    for(int i=0;i<4;++i) {
        auto m=capture(tile,tile,atlas);
        expect(m && !m->viewLight13 && !m->viewLight14 &&
               m->textures[13]==changed->textures[13] && m->textures[14]==changed->textures[13],
               "ordinary single-level image became a screen light");
    }
    expect(!capture(light,light,other),"second distinct atlas accepted");
    expect(!capture({},light,atlas),"missing SRV accepted");
    const auto attempts=matCache.pilot.draws.load();
    expect(!capture(light,light,atlas,true) && matCache.pilot.draws==attempts,"overlay shortcut");
    matCache.arm(false,true);
    for(unsigned j=0;j<512;++j) {
        const auto m=capture(light,light,atlas);
        expect(m && m->viewLight13 && m->viewLight14 && m->textures==first->textures,"split changed image");
    }
    expect(matCache.control.draws>160 && matCache.pilot.draws>attempts+160 &&
           matCache.control.draws+matCache.pilot.draws==attempts+512 && !matCache.wrong,"split arms");

    ctx->ClearState();
    material.nextFrame();
    expect(refs(light)==beforeLight && refs(atlas)==beforeAtlas,"view leases outlived capture");
    ctx->PSSetShader(ps.Get(),nullptr,0);
    matCache.arm(false,false,true);
    const auto next=capture(light,light,atlas);
    expect(next && next->textures[13]!=first->textures[13] && next->textures[15]!=first->textures[15],
           "cross-packet alias");
    expect(capture(light,light,atlas)!=nullptr && !matCache.wrong,"new packet seed");
    MatCacheFixture::stale(material);
    auto verified=capture(light,light,atlas);
    expect(verified && verified->viewLight14 && verified->textures==next->textures &&
           matCache.wrong==1 && !matCache.mode,"bad t14 proof was not rejected");
    ctx->ClearState();
    expect(SUCCEEDED(gpu->GetDeviceRemovedReason()),"WARP device lost");
}
} // namespace

int main() try {
    fixture();
    std::puts("Material role checks passed, including a deliberately stale t14 descriptor.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"MatCacheTests: %s\n",e.what());
    return 1;
}
