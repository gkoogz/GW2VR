#pragma once
#ifdef GW2VR_EYE_AUDIT
#include "SurfaceMesh.h"
#include "SurfaceLineage.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
#include <vector>
#include <unordered_map>

namespace vr {
// Simulator only. Locate the draws responsible for a change at each
// scan line. Export scalar counts and pipeline classes, never shaders.
class SurfaceAudit {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Event {
        UINT n{},instances{},topology{},blend{},dst{},test{},write{},registered{},stride{},eligible{},staged{};
        INT base{};
    };
    std::vector<Event> events_;
    Ptr<ID3D11Texture2D> rows_;
    std::unordered_map<ID3D11VertexShader*,UINT> unsupported_;
    UINT w_{};
public:
#ifdef GW2VR_FRAME_AUDIT
    SurfaceLineage lineage;
#endif
    void reset() {
        events_.clear();
#ifdef GW2VR_FRAME_AUDIT
        lineage.reset();
#endif
    }
    void rejected(ID3D11VertexShader* vs,const void* code,SIZE_T length) {
        if(!code || length>256*1024 || unsupported_.size()>=4096) return;
        Ptr<ID3DBlob> b;
        if(FAILED(D3DDisassemble(code,length,0,nullptr,&b))) return;
        std::string s(static_cast<char*>(b->GetBufferPointer()),b->GetBufferSize());
        auto begin=s.find("\nvs_");if(begin==std::string::npos) return;
        s.erase(0,begin);
        UINT k=2;
        auto has=[&](const char* word){return s.find(word)!=std::string::npos;};
        if(!has("dcl_constantbuffer CB0[")) k|=4;
        if(has("dcl_resource") || has("dcl_sampler")) k|=8;
        if(has("dcl_input_sgv") || has("dcl_input_siv")) k|=16;
        if(has("\nloop")) k|=32;
        if(has("dcl_constantbuffer CB1[")) k|=64;
        unsupported_[vs]=k;
    }
    template<class Known>
    void record(ID3D11DeviceContext* ctx,uintptr_t id,UINT n,INT base,UINT copies,bool eligible,bool staged,Known known,
                unsigned sequence=0,bool sample=false) {
        if(events_.size()>=SurfaceLimits::draws) return;
        Ptr<ID3D11RenderTargetView> rt;
        ctx->OMGetRenderTargets(1,&rt,nullptr);
        if(!rt || reinterpret_cast<uintptr_t>(rt.Get())!=id) return;
        Ptr<ID3D11Resource> texture;
        Ptr<ID3D11Texture2D> t;
        rt->GetResource(&texture);
        if(FAILED(texture.As(&t))) return;
        D3D11_TEXTURE2D_DESC d{};
        t->GetDesc(&d);
        if(d.SampleDesc.Count!=1 || d.Width>4096 || d.ArraySize!=1 || d.MipLevels!=1 ||
           (d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && d.Format!=DXGI_FORMAT_B8G8R8A8_TYPELESS &&
            d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)) return;
        if(events_.empty()) {
            D3D11_TEXTURE2D_DESC dest=d;
            dest.Height=2*SurfaceLimits::draws;
            dest.Usage=D3D11_USAGE_STAGING;dest.BindFlags=dest.MiscFlags=0;dest.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            Ptr<ID3D11Device> dev;ctx->GetDevice(&dev);
            rows_.Reset();
            if(FAILED(dev->CreateTexture2D(&dest,nullptr,&rows_))) return;
            w_=d.Width;
        }
        if(d.Width!=w_) return;
#ifdef GW2VR_FRAME_AUDIT
        lineage.record(ctx,t.Get(),sequence,unsigned(events_.size()+1),n,sample);
#endif
        for(UINT k=0;k<2;++k) {
            UINT y=d.Height*(1+2*k)/4;
            D3D11_BOX rect{0,y,0,w_,y+1,1};
            ctx->CopySubresourceRegion(rows_.Get(),0,0,UINT(2*events_.size())+k,0,t.Get(),0,&rect);
        }
        Event e;
        e.n=n;e.base=base;e.instances=copies;e.staged=staged;e.eligible=eligible;
        D3D11_PRIMITIVE_TOPOLOGY tpe{};
        ctx->IAGetPrimitiveTopology(&tpe);e.topology=tpe;
        Ptr<ID3D11BlendState> blend;ctx->OMGetBlendState(&blend,nullptr,nullptr);
        if(blend) {D3D11_BLEND_DESC b{};blend->GetDesc(&b);e.blend=b.RenderTarget[0].SrcBlend;e.dst=b.RenderTarget[0].DestBlend;}
        Ptr<ID3D11DepthStencilState> test;ctx->OMGetDepthStencilState(&test,nullptr);
        if(test) {D3D11_DEPTH_STENCIL_DESC z{};test->GetDesc(&z);e.test=z.DepthEnable?z.DepthFunc:0;e.write=z.DepthWriteMask;}
        Ptr<ID3D11VertexShader> vs;ctx->VSGetShader(&vs,nullptr,nullptr);
        e.registered=known(vs.Get())?1u:unsupported_[vs.Get()];
        Ptr<ID3D11Buffer> vb;UINT offset{};ctx->IAGetVertexBuffers(0,1,&vb,&e.stride,&offset);
        events_.push_back(e);
    }
    void finish(ID3D11DeviceContext* ctx,UINT sequence) {
#ifdef GW2VR_FRAME_AUDIT
        lineage.finish(ctx,sequence);
#endif
        if(events_.size()<2 || !rows_) return;
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(ctx->Map(rows_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m))) return;
        FILE* fp=nullptr;
        if(!fopen_s(&fp,GW2VR_AUDIT_DIR "changes.tsv","a") && fp) {
            for(UINT i=0;i+1<events_.size();++i) {
                auto& e=events_[i];
                UINT count[2]{};
                for(UINT j=0;j<2;++j) {
                    auto a=static_cast<unsigned char*>(m.pData)+(i*2+j)*m.RowPitch;
                    auto b=a+2*m.RowPitch;
                    for(UINT x=0;x<w_*4;x+=4)
                        if(std::abs(a[x]-b[x])>5 || std::abs(a[x+1]-b[x+1])>5 || std::abs(a[x+2]-b[x+2])>5) ++count[j];
                }
                std::fprintf(fp,"%u %u %u %u %u %u %d %u %u %u %u %u %u %u %u %u\n",sequence,i,count[0],count[1],e.n,
                    e.instances,e.base,e.topology,e.blend,e.dst,e.test,e.write,e.registered,e.stride,e.eligible,e.staged);
            }
            std::fclose(fp);
        }
        ctx->Unmap(rows_.Get(),0);
    }
};
}
#endif
