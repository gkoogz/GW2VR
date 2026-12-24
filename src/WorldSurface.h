#pragma once
#include "EyeResolution.h"
#include "PlainView.h"
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// Owned only by the private renderer. Equal-sized eyes draw sequentially
// into the same scratch surface. Never create a new OpenXR swapchain or
// scale an interface texture when the world changes size.
class WorldSurface {
    struct Layer {
        EyeExtent size{};
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> color;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        bool create(ID3D11Device* device,DXGI_FORMAT format,EyeExtent extent) noexcept {
            if(!extent.valid() || extent.width>maxEyeSide || extent.height>maxEyeSide)return false;
            D3D11_TEXTURE2D_DESC d{};
            // No fixed type, like a headset picture: materials that write
            // display values draw into it without a copy (PlainView.h).
            d.Width=extent.width;d.Height=extent.height;d.Format=withoutType(format);
            d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> image;
            D3D11_RENDER_TARGET_VIEW_DESC target{};
            target.Format=format;target.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
            D3D11_SHADER_RESOURCE_VIEW_DESC read{};
            read.Format=format;read.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;read.Texture2D.MipLevels=1;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&image)) ||
               FAILED(device->CreateRenderTargetView(image.Get(),&target,&color)) ||
               FAILED(device->CreateShaderResourceView(image.Get(),&read,&view)))return false;
            size=extent;
            return true;
        }
    } layer_[2];
    ID3D11Device* device_{};
    DXGI_FORMAT format_{};
    EyeSizePair sizes_{};
    bool valid_{};
public:
    bool prepare(ID3D11Device* device,DXGI_FORMAT format,const EyeSizePair& sizes) noexcept {
        if(!device || (format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB &&
                      format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB))return false;
        if(device_==device && format_==format && sizes_.sameSize(sizes))return valid_;
        // Release large allocations before changing either eye. Cache a
        // failed request as well. Rendering directly remains available.
        *this={};
        device_=device;format_=format;sizes_=sizes;
        if(!layer_[0].create(device,format,sizes.eye[0]) ||
           (sizes.eye[0]!=sizes.eye[1] && !layer_[1].create(device,format,sizes.eye[1]))) {
            layer_[0]={};layer_[1]={};
            return false;
        }
        valid_=true;
        return true;
    }
    struct Target {
        ID3D11RenderTargetView* color{};
        ID3D11ShaderResourceView* view{};
        EyeExtent size{};
    };
    Target get(unsigned index) const noexcept {
        if(!valid_ || index>=2)return {};
        const auto& t=layer_[index && layer_[1].view ? 1:0];
        return {t.color.Get(),t.view.Get(),t.size};
    }
};
} // namespace vr
