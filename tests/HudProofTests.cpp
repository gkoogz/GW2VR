// Standalone. The game path never waits or flushes for this check.
#include "TestDevice.h"
#include "HudProof.h"
#include "HudBlankProgram.h"
#include "../src/ComputeBindings.h"
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
using vr::audit::HudProof;
using vr::audit::HudProofGpu;
using Run=vr::audit::HudProofRun;
using vr::audit::hudBlank;
using Tex=ComPtr<ID3D11Texture2D>;
namespace prog=vr::hudProgram;
void require(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
Tex make(ID3D11Device* d,UINT w,UINT h,DXGI_FORMAT format,UINT bind=D3D11_BIND_UNORDERED_ACCESS) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=w;desc.Height=h;desc.Format=format;desc.BindFlags=bind;
    desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    Tex result;
    require(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&result)),"texture");
    return result;
}
void run(ID3D11Device* d,ID3D11DeviceContext1* c) {
    // Odd dimensions, full statistics, full extra and name planes.
    constexpr UINT w=65,h=67,gw=(w+3)/4,gh=(h+3)/4;
    auto ink=make(d,w,3*h,DXGI_FORMAT_R8G8B8A8_UNORM);
    auto grid=make(d,gw,2*gh,DXGI_FORMAT_R32_UINT);
    auto proof=make(d,3*gw,gh,DXGI_FORMAT_R16G16B16A16_FLOAT,D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_SHADER_RESOURCE);
    auto base=make(d,w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_SHADER_RESOURCE);
    auto z=make(d,w,h,DXGI_FORMAT_R32_FLOAT,D3D11_BIND_SHADER_RESOURCE);
    ComPtr<ID3D11ShaderResourceView> bg,depth;
    ComPtr<ID3D11UnorderedAccessView> cellView;
    ComPtr<ID3D11ComputeShader> blank,witness;
    require(SUCCEEDED(d->CreateShaderResourceView(base.Get(),nullptr,&bg)) &&
            SUCCEEDED(d->CreateShaderResourceView(z.Get(),nullptr,&depth)) &&
            SUCCEEDED(d->CreateUnorderedAccessView(grid.Get(),nullptr,&cellView)) &&
            SUCCEEDED(d->CreateComputeShader(prog::csBlank,sizeof(prog::csBlank),nullptr,&blank)) &&
            SUCCEEDED(d->CreateComputeShader(prog::csWitness,sizeof(prog::csWitness),nullptr,&witness)),"views");
    struct Params {UINT w,h;float farPlane;UINT flags;};
    constexpr Params params{w,h,2000.f,1|64|128};
    D3D11_BUFFER_DESC desc{};desc.ByteWidth=sizeof(params);desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    const D3D11_SUBRESOURCE_DATA constants{&params,0,0};
    ComPtr<ID3D11Buffer> cb;
    require(SUCCEEDED(d->CreateBuffer(&desc,&constants,&cb)),"parameters");
    require(!hudBlank.arm(true,true) && !hudBlank.current(),"combined treatment accepted");
    require(hudBlank.arm(false,true),"arm");
    auto result=hudBlank.current();
    require(result && !result->collect && !hudBlank.enabled,"uncontrolled trial");
    HudProof session;
    auto prepare=[&](uint64_t generation) {
        return session.prepare(result,d,c,generation,w,h,ink.Get(),grid.Get(),proof.Get(),blank.Get(),
                               prog::csHudProof,sizeof(prog::csHudProof));
    };
    require(!prepare(1),"premature proof");
    result->collect=true;
    auto* g=prepare(1);
    require(g && !result->failed && result->width==w && result->height==h,"prepare");

    // First two comparisons run the baked trial shader on a known empty
    // picture. Subsequent comparisons deliberately damage a single texel.
    std::vector<UINT> rgba(w*3*h),cells(gw*2*gh);
    std::vector<uint64_t> memory(3*gw*gh);
    c->UpdateSubresource(base.Get(),0,nullptr,rgba.data(),4*w,0);
    c->UpdateSubresource(z.Get(),0,nullptr,rgba.data(),4*w,0);
    constexpr UINT n=8;
    static_assert(n==HudProofGpu::depth);
    for(UINT i=0;i<n;++i) {
        const UINT side=i&1u;
        if(i==2) {rgba[0]=0xff;cells[gw*gh]=1u|(1u<<21)|(1u<<26);}
        memory[0]=i>=2?0x3c00000000000000ull:0; // active history count = half(1)
        c->UpdateSubresource(ink.Get(),0,nullptr,rgba.data(),4*w,0);
        c->UpdateSubresource(grid.Get(),0,nullptr,cells.data(),4*gw,0);
        c->UpdateSubresource(proof.Get(),0,nullptr,memory.data(),8*3*gw,0);
        c->CSSetShaderResources(10,1,bg.GetAddressOf());
        c->CSSetUnorderedAccessViews(2,1,cellView.GetAddressOf(),nullptr);
        {
            vr::ComputeBindings save(c);
            if(i<2) {
                ID3D11ShaderResourceView* input[]{bg.Get(),bg.Get(),depth.Get()};
                c->CSSetShaderResources(0,3,input);
                c->CSSetConstantBuffers(0,1,cb.GetAddressOf());
                g->trial(c,blank.Get(),side,i!=0,i?nullptr:witness.Get());
                ComPtr<ID3D11ShaderResourceView> prior;
                c->CSGetShaderResources(10,1,&prior);
                require(prior.Get()==(i?g->proof[0].prior.Get():nullptr),"wrong proof input");
            } else {
                auto pixels=rgba;auto words=cells;auto lanes=memory;
                if(i==3)pixels.back()^=1;           // last ink pixel
                if(i==4)words.back()^=0x80000000u;  // statistics
                if(i==5)lanes[0]^=1;               // smallest raw half-bit
                if(i==6)lanes[2*gw]^=0x8000;       // signed zero, valid mean
                if(i==7)lanes[gw+1]^=1;            // ignored, inactive mean
                c->UpdateSubresource(g->ink.tex.Get(),0,nullptr,pixels.data(),4*w,0);
                c->UpdateSubresource(g->cells.tex.Get(),0,nullptr,words.data(),4*gw,0);
                c->UpdateSubresource(g->proof[side].tex.Get(),0,nullptr,lanes.data(),8*3*gw,0);
            }
            g->issue(c,ink.Get(),grid.Get(),proof.Get(),side,params.flags,i!=0);
        }
        ComPtr<ID3D11ShaderResourceView> restored;
        ComPtr<ID3D11UnorderedAccessView> output;
        c->CSGetShaderResources(10,1,&restored);
        c->CSGetUnorderedAccessViews(2,1,&output);
        require(restored.Get()==bg.Get() && output.Get()==cellView.Get(),"state leak");
        HudProofGpu::unbind(c);
    }
    // Test-only drain. Exercise the very same nonblocking FIFO poll.
    c->Flush();
    const auto end=GetTickCount64()+15000;
    while(g->pending) {
        require(GetTickCount64()<end && g->poll(c),"readback");
        if(g->pending)Sleep(1);
    }
    require(result->issued==n && result->done==n && !result->failed,"missing comparisons");
    for(UINT i=0;i<n;++i) {
        const auto& t=result->prefix[i];
        const UINT active=i<2?0:i-1;
        require(t[Run::InkBad]==unsigned(i>=3) && t[Run::CellBad]==unsigned(i>=4) &&
                t[Run::ProofBad]==unsigned(i>=5)+unsigned(i>=6),"corruption missed or stale lane compared");
        require(t[Run::InkSeen]==(i+1)*w*3*h && t[Run::CellsSeen]==(i+1)*gw*2*gh &&
                t[Run::ProofSeen]==(i+1)*gw*gh+2*active && t[Run::Active]==active &&
                t[Run::History]==i,"wrong comparison extent");
        require(t[Run::InkNonzero]==active && t[Run::Witness]==1 && !t[Run::Contradictions] &&
                t[Run::NameCells]==active && t[Run::WindowCells]==active && t[Run::VeilCells]==active &&
                t[Run::Skipped]==gw*gh,"blank branch or artwork control missing");
    }
    // Skip all candidate stores on a genuinely empty frame. Leaving a
    // zero from the previous frame must fail both metadata comparisons.
    std::fill(memory.begin(),memory.end(),0);
    c->UpdateSubresource(proof.Get(),0,nullptr,memory.data(),8*3*gw,0);
    g->initialize(c,g->cells,0);
    g->marked=true; // reuse the previous all-blank witness against poisoned metadata
    g->issue(c,ink.Get(),grid.Get(),proof.Get(),0,params.flags,false);
    c->Flush();
    const auto until=GetTickCount64()+15000;
    while(g->pending) {
        require(GetTickCount64()<until && g->poll(c),"missing-store readback");
        if(g->pending)Sleep(1);
    }
    const auto& miss=result->prefix[n];
    require(miss[Run::CellBad]==gw*2*gh+1 && miss[Run::ProofBad]>=gw*gh+2 &&
            miss[Run::Contradictions]==gw*gh,"missing stores accepted");
    require(!prepare(2) && (result->failed.load()&Run::Invalid),"generation change accepted");
    require(hudBlank.arm(false,true),"rearm");
    auto next=hudBlank.current();
    require(next && next!=result && !next->claimed && !next->issued && !next->done &&
            !next->failed && !next->collect,"counter leakage");
    hudBlank.stop();
    require(!hudBlank.current() && !hudBlank.enabled,"shutdown");
    c->ClearState();
}
}
int main(int argc,char** argv) try {
    const bool warp=vr::test::software(argc,argv);
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> c;
    ComPtr<ID3D11DeviceContext1> context;
    require(vr::test::create(warp,nullptr,0,&d,&c) && d->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_0 &&
            SUCCEEDED(c.As(&context)),"D3D11.1 context");
    if(!warp)require(vr::test::hardware(d.Get()),"hardware");
    run(d.Get(),context.Get());
    std::puts("HUD proof verified frame, corruption, history, state and reset controls");
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"HudProofTests %s\n",error.what());
    return 1;
}
