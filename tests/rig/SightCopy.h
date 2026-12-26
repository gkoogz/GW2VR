#pragma once
#include "Sight.h"
#include <d3d11.h>
#include <wrl/client.h>

namespace rig {
struct SightCopy {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> rows;
    unsigned width{},height{};
    bool left{};

    bool collect(ID3D11DeviceContext* ctx,ID3D11Texture2D* raw,ID3D11Texture2D* from,unsigned side) {
        D3D11_TEXTURE2D_DESC d{},src{};
        raw->GetDesc(&d);
        from->GetDesc(&src);
        const bool match=left && width==d.Width && height==d.Height;
        left=false;
        if(side>1 || (side && !match) || (d.BindFlags&D3D11_BIND_DEPTH_STENCIL) ||
           d.Width!=src.Width || d.Height!=src.Height || d.Width<Sight::columns ||
           d.Height<2*Sight::rows || d.SampleDesc.Count!=1 || src.SampleDesc.Count!=1 ||
           src.ArraySize!=1 || d.ArraySize!=1 || d.MipLevels!=1 || src.MipLevels!=1 ||
           src.Format!=d.Format || (d.Format!=DXGI_FORMAT_R32_TYPELESS && d.Format!=DXGI_FORMAT_R32_FLOAT)) return false;
        if(!rows || width!=d.Width) {
            Microsoft::WRL::ComPtr<ID3D11Device> device;
            ctx->GetDevice(&device);
            auto t=d;
            t.Width=d.Width;t.Height=2*Sight::rows;
            t.Format=DXGI_FORMAT_R32_FLOAT;
            rows.Reset();
            if(FAILED(device->CreateTexture2D(&t,nullptr,&rows))) return false;
        }
        width=d.Width;height=d.Height;
        // CopySubresourceRegion cannot take part of a D3D11 depth-stencil
        // buffer. Use the existing full, shader-only recording copy first.
        ctx->CopyResource(raw,from);
        for(unsigned k=0;k<Sight::rows;++k) {
            const unsigned y=Sight::sourceY(height,k);
            const D3D11_BOX line{0,y,0,width,y+1,1};
            ctx->CopySubresourceRegion(rows.Get(),0,0,side*Sight::rows+k,0,raw,0,&line);
        }
        left=side==0;
        return true;
    }
};
} // namespace rig
