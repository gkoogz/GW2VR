#pragma once
#include "CaptureStorage.h"
#include "LightArchive.h"
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <vector>

// Only the local simulator and standalone WARP replay include this file.
// A cold replay can hide a moving boundary left by an earlier camera.
// Freeze the exact transforms and *only* the visible low-resolution slices.
// Dense slice numbering avoids reading an unused or stale map layer.
namespace vr::audit {
class LightTape {
    using Transform=LightArchive::Transform;
    static constexpr uint32_t magic=0x31414c56; // VLA1
    struct alignas(16) Record {
        uint32_t format{magic},w{},h{},count{};
        uint64_t sequence{},time{};
        Transform camera[4]{};
    } r_{};
    static_assert(sizeof(Record)==288);
    static D3D11_TEXTURE2D_DESC make(UINT w,UINT h) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=4;
        d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        d.SampleDesc.Count=d.MipLevels=1;
        return d;
    }
#ifdef GW2VR_FRAME_AUDIT
    ComPtr<ID3D11Texture2D> stage_[2];
    std::string path_;
public:
    bool capture(ID3D11DeviceContext* ctx,const LightArchive& archive,const FrameInfo& f,
                 UINT w,UINT h,const std::string& path) {
        if(!path_.empty() || !ctx || !w || !h || w>4096 || h>4096) return false;
        ID3D11ShaderResourceView* v[2]{};
        r_.count=archive.views(f,r_.camera,v);
        r_.sequence=f.sequence;r_.time=f.capturedMs;r_.w=(w+7)/8;r_.h=(h+7)/8;
        auto d=make(r_.w,r_.h);
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Device> device;ctx->GetDevice(&device);
        for(unsigned layer=0;r_.count && layer<2;++layer) {
            ComPtr<ID3D11Resource> src;v[layer]->GetResource(&src);
            ComPtr<ID3D11Texture2D> tex;
            if(!src || FAILED(src.As(&tex))) return false;
            D3D11_TEXTURE2D_DESC info{};tex->GetDesc(&info);
            if(info.Format!=d.Format || info.Width!=d.Width || info.Height!=d.Height ||
               info.MipLevels!=1 || info.ArraySize!=4 || info.SampleDesc.Count!=1 ||
               FAILED(device->CreateTexture2D(&d,nullptr,&stage_[layer]))) return false;
            for(UINT i=0;i<r_.count;++i)
                ctx->CopySubresourceRegion(stage_[layer].Get(),i,0,0,0,src.Get(),
                                           UINT(r_.camera[i].projection[2]),nullptr);
        }
        for(UINT i=0;i<r_.count;++i) r_.camera[i].projection[2]=float(i);
        path_=path;
        return true;
    }
    bool save(ID3D11DeviceContext* ctx) const {
        if(path_.empty()) return true;
        if(!vr::audit::storage::reserve(4096+sizeof r_+16ull*r_.w*r_.h*r_.count)) return false;
        std::ofstream out(path_,std::ios::binary);
        out.write(reinterpret_cast<const char*>(&r_),sizeof r_);
        for(auto& texture:stage_) for(UINT i=0;i<r_.count;++i) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if(FAILED(ctx->Map(texture.Get(),i,D3D11_MAP_READ,0,&m))) return false;
            for(UINT y=0;y<r_.h;++y)
                out.write(static_cast<const char*>(m.pData)+size_t(m.RowPitch)*y,8*r_.w);
            ctx->Unmap(texture.Get(),i);
        }
        out.close();
        return bool(out);
    }
#endif
#ifdef GW2VR_TEST_MIRROR_INPUTS
private:
    ComPtr<ID3D11ShaderResourceView> layers_[2];
    bool ready_{};
public:
    bool load(ID3D11Device* device,const FrameInfo& f,UINT w,UINT h,const std::string& path) {
        if(ready_ || !device || !w || !h || w>4096 || h>4096) return false;
        std::ifstream in(path,std::ios::binary);
        if(!in.read(reinterpret_cast<char*>(&r_),sizeof r_) || r_.format!=magic ||
           r_.w!=(w+7)/8 || r_.h!=(h+7)/8 || r_.count>4 ||
           r_.sequence!=f.sequence || r_.time!=f.capturedMs) return false;
        for(UINT i=0;i<r_.count;++i) {
            auto& t=r_.camera[i];
            for(auto& col:t.columns) for(float v:col) if(!std::isfinite(v)) return false;
            for(float v:t.projection) if(!std::isfinite(v)) return false;
            if(t.projection[2]!=float(i) || t.projection[0]<=0 || t.projection[1]>=0 ||
               t.projection[3]<0 || t.projection[3]>=3200) return false;
        }
        auto d=make(r_.w,r_.h);
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Usage=D3D11_USAGE_IMMUTABLE;
        const size_t bytes=size_t(r_.w)*r_.h*8;
        std::vector<char> storage(4*bytes);
        D3D11_SUBRESOURCE_DATA initial[4]{};
        for(UINT i=0;i<4;++i) initial[i]={storage.data()+i*bytes,r_.w*8,0};
        for(auto& view:layers_) {
            if(!r_.count) break;
            ComPtr<ID3D11Texture2D> tex;
            if(!in.read(storage.data(),bytes*r_.count) ||
               FAILED(device->CreateTexture2D(&d,initial,&tex)) ||
               FAILED(device->CreateShaderResourceView(tex.Get(),nullptr,view.ReleaseAndGetAddressOf()))) return false;
        }
        ready_=in.peek()==std::char_traits<char>::eof();
        return ready_;
    }
    void restore(Transform (&camera)[4],ID3D11ShaderResourceView* (&views)[2],float& n) const {
        if(!ready_) return;
        for(unsigned i=0;i<4;++i) camera[i]=r_.camera[i];
        n=float(r_.count);
        views[0]=layers_[0].Get();views[1]=layers_[1].Get();
    }
#endif
};
}
