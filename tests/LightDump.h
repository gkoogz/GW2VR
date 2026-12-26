#pragma once
#ifdef GW2VR_RIG
#include "rig/LocalFiles.h"
#endif
// Rig only: writes down once how the game lights a frame. Every draw into the
// light picture with its inputs, for tools outside the game to read.
#ifdef GW2VR_RIG
#include "../src/LiveSwitch.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace vr {
namespace switches { inline LiveSwitch lightDump{"light-dump"}; } // off: one dump
class LightDump {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr const char* folder="light/";
    FILE* out_{};
    Ptr<ID3D11Resource> target_;
    unsigned draws_{},others_{};
    std::vector<Ptr<ID3D11Resource>> seen_;
    std::mutex guard_;
    std::unordered_map<ID3D11DeviceChild*,std::vector<uint8_t>> code_;
    static bool save(const std::string& name,const void* data,size_t size) {
        FILE* f=nullptr;
        if(::vr::rigfiles::open(&f,(folder+name).c_str(),L"wb") || !f) return false;
        std::fwrite(data,1,size,f);std::fclose(f);
        return true;
    }
    static std::string describe(ID3D11View* view,DXGI_FORMAT format) {
        Ptr<ID3D11Resource> r;view->GetResource(&r);
        Ptr<ID3D11Texture2D> t;
        char text[160];
        if(FAILED(r.As(&t))) return "not a 2D texture";
        D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
        std::snprintf(text,sizeof text,"%p %ux%u mips %u layers %u samples %u texture format %d view %d bind %x",
            static_cast<void*>(r.Get()),d.Width,d.Height,d.MipLevels,d.ArraySize,d.SampleDesc.Count,int(d.Format),int(format),d.BindFlags);
        return text;
    }
    static void buffer(ID3D11DeviceContext* c,ID3D11Buffer* b,const std::string& name) {
        Ptr<ID3D11Device> device;c->GetDevice(&device);
        D3D11_BUFFER_DESC d{};b->GetDesc(&d);
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=d.StructureByteStride=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Ptr<ID3D11Buffer> copy;
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(device->CreateBuffer(&d,nullptr,&copy))) return;
        c->CopyResource(copy.Get(),b);
        if(FAILED(c->Map(copy.Get(),0,D3D11_MAP_READ,0,&m))) return;
        save(name,m.pData,d.ByteWidth);
        c->Unmap(copy.Get(),0);
    }
    void picture(ID3D11DeviceContext* c,ID3D11Resource* r,const std::string& name) {
        Ptr<ID3D11Device> device;c->GetDevice(&device);
        Ptr<ID3D11Texture2D> t,copy;
        if(!r || FAILED(r->QueryInterface(IID_PPV_ARGS(&t)))) return;
        D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
        if(d.SampleDesc.Count!=1 || d.Width>8192) return;
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&copy))) return;
        c->CopyResource(copy.Get(),t.Get());
        for(UINT layer=0;layer<d.ArraySize && layer<8;++layer) {
            D3D11_MAPPED_SUBRESOURCE m{};
            const UINT sub=layer*d.MipLevels;
            if(FAILED(c->Map(copy.Get(),sub,D3D11_MAP_READ,0,&m))) return;
            char head[200];
            std::snprintf(head,sizeof head,"%s-l%u.f%d.%ux%u.p%u.raw",name.c_str(),layer,int(d.Format),d.Width,d.Height,m.RowPitch);
            const bool blocks=(d.Format>=DXGI_FORMAT_BC1_TYPELESS && d.Format<=DXGI_FORMAT_BC5_SNORM) ||
                (d.Format>=DXGI_FORMAT_BC6H_TYPELESS && d.Format<=DXGI_FORMAT_BC7_UNORM_SRGB);
            save(head,m.pData,size_t(m.RowPitch)*(blocks?(d.Height+3)/4:d.Height));
            c->Unmap(copy.Get(),sub);
        }
    }
    void finish(ID3D11DeviceContext* c) {
        picture(c,target_.Get(),"light-after");
        std::fprintf(out_,"draws into the light picture %u, others between %u\n",draws_,others_);
        std::fclose(out_);out_=nullptr;target_.Reset();seen_.clear();
        LiveSwitch::set("light-dump",true);
    }
public:
    std::vector<uint8_t> code(ID3D11DeviceChild* program) {
        std::lock_guard lock(guard_);
        const auto it=code_.find(program);
        return it==code_.end()?std::vector<uint8_t>{}:it->second;
    }
    void program(ID3D11DeviceChild* p,const void* src,size_t size) {
        const auto* b=static_cast<const uint8_t*>(src);
        std::lock_guard lock(guard_);
        code_[p].assign(b,b+size);
    }
    void draw(ID3D11DeviceContext* c,UINT n,UINT first,INT base,UINT copies) {
        if(switches::lightDump.on() && !out_) return;
        Ptr<ID3D11RenderTargetView> rt;Ptr<ID3D11DepthStencilView> dsv;
        c->OMGetRenderTargets(1,&rt,&dsv);
        Ptr<ID3D11Resource> to;
        if(rt) rt->GetResource(&to);
        Ptr<ID3D11Buffer> ps0;c->PSGetConstantBuffers(0,1,&ps0);
        D3D11_BUFFER_DESC bd{};if(ps0) ps0->GetDesc(&bd);
        if(!out_) {
            if(n!=3 || bd.ByteWidth!=896 || !to) return;
            if(::vr::rigfiles::open(&out_,(std::string(folder)+"draws.txt").c_str(),L"w") || !out_) {out_=nullptr;LiveSwitch::set("light-dump",true);return;}
            target_=to;draws_=others_=0;
            picture(c,to.Get(),"light-before");
        }
        if(to!=target_) {
            // The light is finished when a material reads it.
            ID3D11ShaderResourceView* v[16]{};
            c->PSGetShaderResources(0,16,v);
            bool read=false;
            for(auto* x:v) if(x) {Ptr<ID3D11Resource> r;x->GetResource(&r);read|=r==target_;x->Release();}
            if(read || ++others_>600) finish(c);
            return;
        }
        const unsigned i=draws_++;
        if(i>=300) return finish(c);
        const std::string id="d"+std::to_string(i);
        D3D11_PRIMITIVE_TOPOLOGY top{};c->IAGetPrimitiveTopology(&top);
        Ptr<ID3D11Buffer> vb;UINT stride{},offset{};c->IAGetVertexBuffers(0,1,&vb,&stride,&offset);
        Ptr<ID3D11BlendState> blend;FLOAT factor[4];UINT mask;c->OMGetBlendState(&blend,factor,&mask);
        D3D11_BLEND_DESC b{};if(blend) blend->GetDesc(&b);
        Ptr<ID3D11DepthStencilState> state;UINT ref{};c->OMGetDepthStencilState(&state,&ref);
        D3D11_DEPTH_STENCIL_DESC z{};if(state) state->GetDesc(&z);
        Ptr<ID3D11PixelShader> ps;Ptr<ID3D11VertexShader> vs;c->PSGetShader(&ps,nullptr,nullptr);c->VSGetShader(&vs,nullptr,nullptr);
        const auto pc=code(ps.Get()),vc=code(vs.Get());
        if(!pc.empty()) save(id+".ps.dxbc",pc.data(),pc.size());
        if(!vc.empty()) save(id+".vs.dxbc",vc.data(),vc.size());
        std::fprintf(out_,"%s n %u first %u base %d copies %u topology %d stride %u ps %p %zu vs %p %zu blend %d %d %d %d/%d %d %d mask %x depth %d write %d func %d stencil %d ref %u\n",
            id.c_str(),n,first,base,copies,int(top),stride,static_cast<void*>(ps.Get()),pc.size(),static_cast<void*>(vs.Get()),vc.size(),
            b.RenderTarget[0].BlendEnable,int(b.RenderTarget[0].SrcBlend),int(b.RenderTarget[0].DestBlend),int(b.RenderTarget[0].BlendOp),
            int(b.RenderTarget[0].SrcBlendAlpha),int(b.RenderTarget[0].DestBlendAlpha),int(b.RenderTarget[0].BlendOpAlpha),
            unsigned(b.RenderTarget[0].RenderTargetWriteMask),z.DepthEnable,int(z.DepthWriteMask),int(z.DepthFunc),z.StencilEnable,ref);
        D3D11_RENDER_TARGET_VIEW_DESC rd{};rt->GetDesc(&rd);
        std::fprintf(out_,"  target %s\n",describe(rt.Get(),rd.Format).c_str());
        if(dsv) {D3D11_DEPTH_STENCIL_VIEW_DESC dd{};dsv->GetDesc(&dd);std::fprintf(out_,"  depth %s\n",describe(dsv.Get(),dd.Format).c_str());}
        ID3D11ShaderResourceView* v[16]{};ID3D11SamplerState* s[16]{};ID3D11Buffer* pb[6]{};ID3D11Buffer* vbuf[6]{};
        c->PSGetShaderResources(0,16,v);c->PSGetSamplers(0,16,s);c->PSGetConstantBuffers(0,6,pb);c->VSGetConstantBuffers(0,6,vbuf);
        for(int k=0;k<16;++k) {
            if(v[k]) {
                D3D11_SHADER_RESOURCE_VIEW_DESC d{};v[k]->GetDesc(&d);
                std::fprintf(out_,"  t%d %s\n",k,describe(v[k],d.Format).c_str());
                Ptr<ID3D11Resource> r;v[k]->GetResource(&r);
                if(seen_.size()<24 && std::find(seen_.begin(),seen_.end(),r)==seen_.end()) {seen_.push_back(r);picture(c,r.Get(),id+".t"+std::to_string(k));}
                v[k]->Release();
            }
            if(s[k]) {
                D3D11_SAMPLER_DESC d{};s[k]->GetDesc(&d);
                std::fprintf(out_,"  s%d filter %x address %d %d compare %d border %g\n",k,int(d.Filter),int(d.AddressU),int(d.AddressV),int(d.ComparisonFunc),d.BorderColor[0]);
                s[k]->Release();
            }
        }
        for(int k=0;k<6;++k) {
            if(pb[k]) {pb[k]->GetDesc(&bd);std::fprintf(out_,"  pb%d %u\n",k,bd.ByteWidth);buffer(c,pb[k],id+".pb"+std::to_string(k));pb[k]->Release();}
            if(vbuf[k]) {vbuf[k]->GetDesc(&bd);std::fprintf(out_,"  vb%d %u\n",k,bd.ByteWidth);buffer(c,vbuf[k],id+".vb"+std::to_string(k));vbuf[k]->Release();}
        }
        std::fflush(out_);
    }
};
} // namespace vr
#endif
