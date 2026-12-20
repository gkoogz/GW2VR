#pragma once
#include "Bridge.h"
#include <cmath>
#include <utility>

namespace vr {
// Bridge::Reader reuses its local surfaces. Take a private snapshot on
// that same immediate context before the next update can overwrite them.
// No HUD texture, staging resource, asynchronous task or history queue.
struct ViewReserve {
    static bool save(ID3D11Device* device,ID3D11DeviceContext* ctx,
                     const Sample& input,Sample& result) {
        Sample next;
        next.info=input.info;
        const auto world=input.world,depth=input.depth;
        result={}; // also safe when input and result refer to the same Sample
        const auto& f=next.info;
        if(!device || !ctx || !world || !depth || !f.width || !f.height ||
           uint64_t(f.width)*f.height>32000000 || !f.lens.valid() ||
           !std::isfinite(f.lens.tanX) || !std::isfinite(f.lens.tanY) ||
           !(f.zFar>.08f && std::isfinite(f.zFar)) || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)
            return false;
        ComPtr<ID3D11Device> owner;
        ctx->GetDevice(&owner);
        if(owner.Get()!=device) return false;
        struct Plane {
            ComPtr<ID3D11Texture2D> src,dst;
        } image,z;
        auto prepare=[&](ID3D11ShaderResourceView* source,bool isDepth,Plane& plane,
                         ComPtr<ID3D11ShaderResourceView>& out) {
            ComPtr<ID3D11Device> origin;
            source->GetDevice(&origin);
            if(origin.Get()!=device) return false;
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            source->GetDesc(&view);
            if(view.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || view.Texture2D.MostDetailedMip!=0)
                return false;
            ComPtr<ID3D11Resource> resource;
            source->GetResource(&resource);
            if(!resource || FAILED(resource.As(&plane.src))) return false;
            D3D11_TEXTURE2D_DESC d{};
            plane.src->GetDesc(&d);
            if(d.Width!=f.width || d.Height!=f.height || d.MipLevels!=1 || d.ArraySize!=1 ||
               d.SampleDesc.Count!=1 || d.SampleDesc.Quality!=0) return false;
            // CopyResource preserves bytes. PanoramaStereo performs SDR
            // decoding explicitly, so expose even typed sRGB input as UNORM.
            if(isDepth) {
                if(view.Format!=DXGI_FORMAT_R32_FLOAT) return false;
                d.Format=DXGI_FORMAT_R32_FLOAT;
            } else switch(view.Format) {
            case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
                d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;break;
            case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
                d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;break;
            default:return false;
            }
            d.Usage=D3D11_USAGE_DEFAULT;
            d.CPUAccessFlags=d.MiscFlags=0;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            return SUCCEEDED(device->CreateTexture2D(&d,nullptr,&plane.dst)) &&
                   SUCCEEDED(device->CreateShaderResourceView(plane.dst.Get(),nullptr,&out));
        };
        if(!prepare(world.Get(),false,image,next.world) || !prepare(depth.Get(),true,z,next.depth))
            return false;
        ctx->CopyResource(image.dst.Get(),image.src.Get());
        ctx->CopyResource(z.dst.Get(),z.src.Get());
        result=std::move(next);
        return true;
    }
};
} // namespace vr
