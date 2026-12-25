// Effects that leave out marked pixels of the scene, drawn over an eye picture.
#include "SceneMark.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdio>
#include <stdexcept>
#include <string>
using Microsoft::WRL::ComPtr;
using vr::SceneMark;
static void expect(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
static std::vector<uint8_t> build(const std::string& text,const char* entry,const char* target) {
    ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(text.data(),text.size(),nullptr,nullptr,nullptr,entry,target,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors)))
        throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"compile");
    const auto* p=static_cast<const uint8_t*>(code->GetBufferPointer());
    return {p,p+code->GetBufferSize()};
}
int main() try {
    // The digest against the compiler's own, for programs of every length
    // that ends a block differently.
    bool tail[16]{};
    for(int n=0;n<48;++n) {
        std::string s="float4 x;float4 main():SV_Target{float4 r=x;";
        for(int i=0;i<n;++i)s+="r=r*x.yzwx+"+std::to_string(i+2)+".5;";
        for(const char* model:{"ps_4_0","ps_5_0"}) {
            const auto code=build(s+"return r;}","main",model);
            expect(SceneMark::sound(code),"The digest differs from the compiler's");
            tail[((code.size()-20)%64)/4]=true;
        }
    }
    int tails=0;for(bool t:tail)tails+=t;
    expect(tails>=12 && tail[14] && tail[15],"Too few lengths were tried");
    auto broken=build("float4 main():SV_Target{return 1;}","main","ps_5_0");
    broken.back()^=1;
    expect(!SceneMark::sound(broken) && !SceneMark::ignore(broken),"A damaged program was accepted");
    const std::string text=R"(
cbuffer C:register(b0){float2 size;float strength;float pad;}
Texture2D scene:register(t14);SamplerState s14:register(s14);
float4 place(uint i:SV_VertexID):SV_Position{return float4(i==2?3:-1,i==1?3:-1,0,1);}
float4 ring(float4 p:SV_Position):SV_Target{
    if(frac(scene.Sample(s14,p.xy*size).w*127.811859)>.5)discard;
    return float4(.9,.1,.7,1);
}
float4 plain(float4 p:SV_Position):SV_Target{return scene.Sample(s14,p.xy*size)*1.5;}
float4 twice(float4 p:SV_Position):SV_Target{float w=scene.Sample(s14,p.xy*size).w;return float4(frac(w*127.811859),frac(w*127.811859+p.x),p.y*127.811859,1);}
)";
    auto ring=build(text,"ring","ps_5_0"),plain=build(text,"plain","ps_5_0");
    const auto before=ring,same=plain;
    expect(!SceneMark::ignore(plain) && plain==same,"A program without the test was changed");
    auto twice=build(text,"twice","ps_5_0");const auto two=twice;
    expect(!SceneMark::ignore(twice) && twice==two,"An unknown use of the value was changed");
    expect(SceneMark::ignore(ring) && ring!=before && ring.size()==before.size() && SceneMark::sound(ring),"The test is still there");
    expect(!SceneMark::ignore(ring),"Changed twice");
    // Windows takes the program, and it paints where it left everything out.
    ComPtr<ID3D11Device> d;ComPtr<ID3D11DeviceContext> c;
    expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c)),"Device");
    const auto vs=build(text,"place","vs_5_0");
    ComPtr<ID3D11VertexShader> v;expect(SUCCEEDED(d->CreateVertexShader(vs.data(),vs.size(),nullptr,&v)),"Vertices");
    const auto painted=[&](const std::vector<uint8_t>& code,uint8_t alpha) {
        ComPtr<ID3D11PixelShader> ps;
        expect(SUCCEEDED(d->CreatePixelShader(code.data(),code.size(),nullptr,&ps)),"Windows refuses the program");
        D3D11_TEXTURE2D_DESC t{4,4,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_SHADER_RESOURCE,0,0};
        uint32_t pixels[16];for(auto& p:pixels)p=0x203040u|uint32_t(alpha)<<24;
        D3D11_SUBRESOURCE_DATA init{pixels,16,0};
        ComPtr<ID3D11Texture2D> scene,out,read;
        ComPtr<ID3D11ShaderResourceView> srv;ComPtr<ID3D11RenderTargetView> rt;ComPtr<ID3D11SamplerState> sampler;ComPtr<ID3D11Buffer> cb;
        expect(SUCCEEDED(d->CreateTexture2D(&t,&init,&scene)) && SUCCEEDED(d->CreateShaderResourceView(scene.Get(),nullptr,&srv)),"Scene");
        t.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&out)) && SUCCEEDED(d->CreateRenderTargetView(out.Get(),nullptr,&rt)),"Target");
        t.BindFlags=0;t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&read)),"Copy");
        D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.MaxLOD=8;
        expect(SUCCEEDED(d->CreateSamplerState(&sd,&sampler)),"Sampler");
        const float values[4]{.25f,.25f,1,0};
        D3D11_BUFFER_DESC bd{16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER,0,0,0};D3D11_SUBRESOURCE_DATA vi{values,0,0};
        expect(SUCCEEDED(d->CreateBuffer(&bd,&vi,&cb)),"Values");
        const float none[4]{};c->ClearRenderTargetView(rt.Get(),none);
        D3D11_VIEWPORT vp{0,0,4,4,0,1};c->RSSetViewports(1,&vp);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(v.Get(),nullptr,0);c->PSSetShader(ps.Get(),nullptr,0);
        c->PSSetShaderResources(14,1,srv.GetAddressOf());c->PSSetSamplers(14,1,sampler.GetAddressOf());
        c->PSSetConstantBuffers(0,1,cb.GetAddressOf());c->OMSetRenderTargets(1,rt.GetAddressOf(),nullptr);
        c->Draw(3,0);c->CopyResource(read.Get(),out.Get());
        D3D11_MAPPED_SUBRESOURCE m{};expect(SUCCEEDED(c->Map(read.Get(),0,D3D11_MAP_READ,0,&m)),"Read");
        int n=0;for(int y=0;y<4;++y)for(int x=0;x<4;++x)n+=static_cast<const uint32_t*>(static_cast<const void*>(static_cast<const uint8_t*>(m.pData)+y*m.RowPitch))[x]!=0;
        c->Unmap(read.Get(),0);
        return n;
    };
    expect(painted(before,255)==0,"The fault is not reproduced: an eye picture should lose the whole ring");
    expect(painted(before,0)==16,"The game's own unmarked ground should keep the ring");
    expect(painted(ring,255)==16 && painted(ring,0)==16,"The ring is still left out");
    std::puts("An effect that skips marked pixels: 0 of 16 pixels over an eye picture before, 16 of 16 after.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAILED: %s\n",e.what());return 1;}
