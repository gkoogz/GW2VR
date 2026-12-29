// Real synchronous DrawSurvey -> CaptureRing -> DrawBatch -> MaterialCapture
// on synthetic inputs. No hooks, game window or display required.
#include "DrawSurvey.h"
#include "DrawFixture.h"
#include "TestDevice.h"
#include <cstring>

namespace {
using Microsoft::WRL::ComPtr;
using drawfixture::expect;
using drawfixture::width;
using drawfixture::height;
using drawfixture::fixtureCount;

ULONG references(IUnknown* p) {
    p->AddRef();
    return p->Release();
}

void exercise(ID3D11Device* gpu) {
    auto owner=std::make_unique<drawsurvey::Graphics>();
    auto& batch=owner->batch;
    auto& stats=vr::drawBindings;
    drawfixture::Fixture f(gpu);
    auto* c=f.ctx.Get();
    f.registerInputs(batch);
    for(unsigned i=0;i<2;++i)c->DrawIndexed(fixtureCount,3+i*fixtureCount,1);

    ComPtr<ID3D11PixelShader> ps[2];
    ComPtr<ID3DBlob> code[2];
    ComPtr<ID3D11DepthStencilView> depth[2];
    ComPtr<ID3D11RenderTargetView> color[2];
    DXGI_FORMAT formats[]{DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB};
    for(UINT i=0;i<2;++i) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;
        d.Format=formats[i];
        ComPtr<ID3D11Texture2D> tex,z;
        expect(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&tex)) &&
               SUCCEEDED(gpu->CreateRenderTargetView(tex.Get(),nullptr,&color[i])),"Color target");
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        d.Format=DXGI_FORMAT_D32_FLOAT;
        expect(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&z)) &&
               SUCCEEDED(gpu->CreateDepthStencilView(z.Get(),nullptr,&depth[i])),"Depth target");
        const char* source=i?
            "Texture2D<float4> t:register(t1);SamplerState s:register(s0);cbuffer Tint:register(b0){float4 k;};"
            "float4 main(float4 p:SV_Position):SV_Target{return t.Sample(s,p.xy/64)+k;}":
            "Texture2D<float4> t:register(t0);SamplerState s:register(s0);cbuffer Tint:register(b0){float4 k;};"
            "float4 main(float4 p:SV_Position):SV_Target{return t.Sample(s,p.xy/64)*k;}";
        code[i]=drawfixture::compile(source,"ps_5_0");
        expect(SUCCEEDED(gpu->CreatePixelShader(code[i]->GetBufferPointer(),code[i]->GetBufferSize(),
                                                nullptr,&ps[i])),"Pixel shader");
        batch.pixel(ps[i].Get(),code[i]->GetBufferPointer(),code[i]->GetBufferSize());
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    const UINT rgba=0xff887766;
    const D3D11_SUBRESOURCE_DATA initial{&rgba,4,0};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    expect(SUCCEEDED(gpu->CreateTexture2D(&d,&initial,&texture)) &&
           SUCCEEDED(gpu->CreateShaderResourceView(texture.Get(),nullptr,&view)),"Material view");
    ComPtr<ID3D11SamplerState> sampler;
    D3D11_SAMPLER_DESC sd{};
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxAnisotropy=1;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
    expect(SUCCEEDED(gpu->CreateSamplerState(&sd,&sampler)),"Material sampler");
    c->PSSetSamplers(0,1,sampler.GetAddressOf());
    c->PSSetConstantBuffers(0,1,f.constants.GetAddressOf());

    expect(batch.arm(gpu,true) && owner->probe.init(gpu,width,height),"Arm first capture");
    owner->probe.poll(c);
    drawsurvey::arming=c;
    drawsurvey::renderThread=GetCurrentThreadId();
    drawsurvey::phase=drawsurvey::Phase::Color;
    drawsurvey::width=width;drawsurvey::height=height;
    constexpr unsigned draws=32;
    for(unsigned i=0;i<draws;++i) {
        // First eight run the ordinary path without timing. Then force
        // reuse and finally randomize the two paths in the same pass.
        stats.enabled=i>=8 && i<16;stats.split=i>=16;
        vr::boundRuns.enabled=(i&4)!=0;
        auto& gate=batch.overlays();
        gate.enabled=(i&2)!=0;
        gate.color=gate.depth=0;
        const auto slot=i%2;
        const auto target=(i/2)%2;
        const auto z=(slot+target)%2;
        c->OMSetRenderTargets(1,color[target].GetAddressOf(),depth[z].Get());
        c->PSSetShader(ps[slot].Get(),nullptr,0);
        ID3D11ShaderResourceView* current[2]{};
        current[slot]=view.Get();
        c->PSSetShaderResources(0,2,current);
        const auto r=references(color[target].Get()),s=references(ps[slot].Get()),t=references(depth[z].Get());
        drawsurvey::inspect(c,fixtureCount,3+slot*fixtureCount,1);
        expect(references(color[target].Get())==r && references(ps[slot].Get())==s &&
               references(depth[z].Get())==t,"A checked binding escaped the draw");
        expect(gate.color==(gate.enabled?reinterpret_cast<uintptr_t>(color[target].Get()):0) &&
               gate.depth==(gate.enabled?reinterpret_cast<uintptr_t>(depth[z].Get()):0),"Overlay provenance");
        ComPtr<ID3D11RenderTargetView> rt;
        ComPtr<ID3D11DepthStencilView> ds;
        ComPtr<ID3D11PixelShader> pixel;
        c->OMGetRenderTargets(1,&rt,&ds);c->PSGetShader(&pixel,nullptr,nullptr);
        expect(rt==color[target] && ds==depth[z] && pixel==ps[slot],"Pipeline changed");
        if(i==7)expect(!stats.control.draws && !stats.pilot.draws && !stats.targets && !stats.pixels,
                       "Disabled observer collected data");
        if(i==15)expect(stats.pilot.draws==8 && stats.targets==16 && stats.pixels==8,
                        "Forced handoff did not reach the material");
    }
    expect(stats.control.draws>0 && stats.pilot.draws>8 && stats.control.draws+stats.pilot.draws==24 &&
           stats.pilot.admit==stats.pilot.draws && stats.control.admit==stats.control.draws &&
           stats.pilot.material==stats.pilot.draws && stats.control.material==stats.control.draws &&
           stats.targets==2*stats.pilot.draws && stats.pixels==stats.pilot.draws,"Split accounting");

    // Missing depth cannot reach the census callback. A missing PS or
    // unsupported RT must not recover the last accepted material.
    stats.enabled=true;stats.split=false;
    const auto before=stats.pilot.draws.load(),hits=stats.pixels.load(),queries=stats.targets.load();
    c->OMSetRenderTargets(1,color[0].GetAddressOf(),nullptr);
    drawsurvey::inspect(c,fixtureCount,3,1);
    c->OMSetRenderTargets(1,color[0].GetAddressOf(),depth[0].Get());
    c->PSSetShader(nullptr,nullptr,0);
    drawsurvey::inspect(c,fixtureCount,3,1);
    c->PSSetShader(ps[1].Get(),nullptr,0);
    c->OMSetRenderTargets(1,f.target.GetAddressOf(),depth[1].Get());
    drawsurvey::inspect(c,fixtureCount,3,1);
    expect(stats.pilot.draws==before+2 && stats.pilot.admit==before &&
           stats.pixels==hits && stats.targets==queries+2,"Rejected draws consumed old bindings");

    drawsurvey::arming=nullptr;drawsurvey::phase=drawsurvey::Phase::Off;
    c->PSSetShader(f.ps.Get(),nullptr,0);
    c->OMSetRenderTargets(1,f.target.GetAddressOf(),nullptr);
    batch.opaque(f.moment);batch.post(c);
    f.waitHost();
    for(int i=0;i<3;++i) batch.post(c);
    batch.join();
    const auto packet=vr::takeBatch();
    expect(packet && packet->draws.size()==draws,"Incomplete captured packet");
    for(unsigned i=0;i<draws;++i) {
        const auto& draw=packet->draws[i];
        const auto& material=draw.material;
        const auto slot=i%2;
        expect(draw.displayEncoded==((i/2)%2==0),"Wrong RT encoding");
        expect(material && material->program && material->program->code.size()==code[slot]->GetBufferSize() &&
               !std::memcmp(material->program->code.data(),code[slot]->GetBufferPointer(),code[slot]->GetBufferSize()) &&
               material->textures[slot] && !material->textures[1-slot] && material->constant(0)==draw.cb,
               "Wrong PS, texture slot or constant bytes");
    }
    f.unchanged();
    batch.cancelCapture();batch.finish();
    expect(SUCCEEDED(gpu->GetDeviceRemovedReason()),"Device removed");
    std::printf("PASS. %llu omitted OM queries, %llu reused material bindings.\n",stats.targets.load(),stats.pixels.load());
}
} // namespace

int main(int argc,char** argv) try {
    const bool warp=vr::test::software(argc,argv);
    ComPtr<ID3D11Device> gpu;
    if(!vr::test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&gpu,nullptr) ||
       (!warp && !vr::test::hardware(gpu.Get()))) return 77;
    exercise(gpu.Get());
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL. %s\n",e.what());
    return 1;
}
