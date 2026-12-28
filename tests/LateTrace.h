#pragma once
#include "CaptureStorage.h"
#ifdef GW2VR_FRAME_AUDIT
#include "Material.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <sstream>

namespace vr::lab {
// Opt-in, simulated display only, one eye, one pose. Sample the actual
// target after each draw, so depth rejects, discards and blending are
// observed without replacing any shader or replaying a different scene.
// One bounded read at the end, with slice zero as a byte-exact control.
class LateTrace {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Texture2D> surface_,staging_;
    std::string path_;
    bool active_{};
    FILE* file_{};
    UINT rows=16;
    UINT width_{},height_{},limit_{},samples_{},seen_{};
    std::unordered_set<const PixelProgram*> inspected_;
    void sample(ID3D11DeviceContext* ctx) noexcept {
        for(UINT i=0;i<rows;i++) {
            const UINT y=(2*i+1)*height_/(2*rows);
            D3D11_BOX box{0,y,0,width_,y+1,1};
            ctx->CopySubresourceRegion(staging_.Get(),0,0,samples_*rows+i,0,surface_.Get(),0,&box);
        }
        ++samples_;
    }
public:
    ~LateTrace() {if(file_) std::fclose(file_);}
    // A control render must never touch the final image. Only the read-only
    // overlay pass can use this colour copy with the current eye depth.
    static Ptr<ID3D11RenderTargetView> copyTarget(ID3D11DeviceContext* ctx,
                                                   ID3D11RenderTargetView* rt) noexcept {
        Ptr<ID3D11Resource> source;
        Ptr<ID3D11Texture2D> image,storage;
        if(!ctx || !rt) return {};
        rt->GetResource(&source);
        if(!source || FAILED(source.As(&image))) return {};
        D3D11_TEXTURE2D_DESC d{};
        image->GetDesc(&d);
        if(d.MipLevels!=1 || d.SampleDesc.Count!=1 || d.ArraySize!=1) return {};
        d.Usage=D3D11_USAGE_DEFAULT;d.MiscFlags=d.CPUAccessFlags=0;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        D3D11_RENDER_TARGET_VIEW_DESC view{};rt->GetDesc(&view);
        Ptr<ID3D11Device> device;
        ctx->GetDevice(&device);
        Ptr<ID3D11RenderTargetView> copy;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&storage)) ||
           FAILED(device->CreateRenderTargetView(storage.Get(),&view,&copy))) return {};
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(storage.Get(),image.Get());
        return copy;
    }
    enum class Pass {Eye,Original,Control};
    void arm(const std::string& dir,unsigned pose,Pass pass) {
        // More rows fit in the original-camera replay's 384 x 216 target.
        rows=pass==Pass::Original?32u:16u;
        path_=dir+(pass==Pass::Original?"original-":pass==Pass::Control?"control-":"late-")+std::to_string(pose);
    }
    bool start(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target) {
        if(!ctx || !target || file_) return false;
        Ptr<ID3D11Device> device;
        ctx->GetDevice(&device);
        Ptr<ID3D11Resource> resource;
        target->GetResource(&resource);
        if(!resource || FAILED(resource.As(&surface_))) return false;
        D3D11_TEXTURE2D_DESC d{};
        surface_->GetDesc(&d);
        if(d.MipLevels!=1 || d.SampleDesc.Count!=1 || d.ArraySize!=1 ||
           !d.Width || d.Width>4096 || d.Height<rows ||
           !((d.Format>=DXGI_FORMAT_R8G8B8A8_TYPELESS && d.Format<=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) ||
             d.Format==DXGI_FORMAT_B8G8R8A8_UNORM || d.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS ||
             d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)) return false;
        width_=d.Width;height_=d.Height;
        limit_=std::min({512u,(64u<<20)/(width_*rows*4),16384u/rows});
        d.Height=limit_*rows;
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        d.BindFlags=d.MiscFlags=0;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&staging_))) return false;
        if(fopen_s(&file_,(path_+".tsv").c_str(),"wx") || !file_) return false;
        std::fprintf(file_,"start %u %u %u %u\n",width_,height_,rows,UINT(d.Format));
        sample(ctx);
        active_=true;
        return true;
    }
    template<class Call>
    void drawn(ID3D11DeviceContext* ctx,const Call& call) {
        if(!active_) return;
        ++seen_;
        if(samples_>=limit_) return;
        sample(ctx);
        auto p=call.origin.get();
        const auto label=p && p->original?p->original.get():p;
        D3D11_BLEND_DESC blend{};
        Ptr<ID3D11BlendState> state;
        ctx->OMGetBlendState(&state,nullptr,nullptr);
        if(state) state->GetDesc(&blend);
        auto& rt=blend.RenderTarget[0];
        std::fprintf(file_,"draw %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u",seen_,
            label?label->serial:0,call.count,call.stride,call.instanceCount,UINT(call.interval),
            UINT(call.overlay),UINT(rt.SrcBlend),UINT(rt.DestBlend),call.screenInputs,
            unsigned(bool(call.viewport)),p?p->textures:0,p?p->cubes:0,p?p->screenSamples:0,call.rasterIndex);
        if(call.backgroundVersion) std::fprintf(file_," version=%u",call.backgroundVersion);
        for(UINT i=0;i<16;i++) if(call.textures[i]) {
            Ptr<ID3D11Resource> r;
            Ptr<ID3D11Texture2D> t;
            call.textures[i]->GetResource(&r);
            if(r && SUCCEEDED(r.As(&t))) {
                D3D11_TEXTURE2D_DESC d{};
                t->GetDesc(&d);
                std::fprintf(file_," %u:%ux%u/%u",i,d.Width,d.Height,UINT(d.Format));
            }
        }
        std::fprintf(file_,"\n");
        if(!label || !inspected_.insert(label).second) return;
        const auto& code=label->needsDiffuse?label->diffuseSource:label->code;
        Ptr<ID3DBlob> blob;
        if(FAILED(D3DDisassemble(code.data(),code.size(),0,nullptr,&blob))) return;
        // Keep resource and position dependencies, never game bytecode.
        std::istringstream lines(std::string(static_cast<char*>(blob->GetBufferPointer()),blob->GetBufferSize()));
        for(std::string line;std::getline(lines,line);)
            if(line.rfind("dcl_",0)==0 || line.find("sample")!=std::string::npos ||
               line.find("ld_indexable")!=std::string::npos || line.find("o0.")!=std::string::npos)
                std::fprintf(file_,"# %u %s\n",label->serial,line.c_str());
    }
    void finish(ID3D11DeviceContext* ctx) {
        if(!active_) return;
        FILE* raw=nullptr;
        if(!vr::audit::storage::reserve(4096+4ull*width_*rows*samples_) ||
           fopen_s(&raw,(path_+".rgba").c_str(),"wbx") || !raw) return;
        D3D11_MAPPED_SUBRESOURCE m{};
        bool ok=false;
        if(SUCCEEDED(ctx->Map(staging_.Get(),0,D3D11_MAP_READ,0,&m))) {
            ok=true;
            for(UINT i=0;i<rows*samples_;i++)
                if(std::fwrite(static_cast<const char*>(m.pData)+size_t(m.RowPitch)*i,4,width_,raw)!=width_) {
                    ok=false;break;
                }
            ctx->Unmap(staging_.Get(),0);
        }
        if(std::fclose(raw)==0 && ok) std::fprintf(file_,"end %u %u\n",samples_,seen_);
    }
};
}
#endif
