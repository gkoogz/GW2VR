#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <cmath>
#include <algorithm>
namespace vr {
// Full size supports integer texel loads by the original pixel shader.
// Only material lighting is replaced. Depth-verified color follows later.
class NeutralLight {
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;
    ID3D11Device* device_{}; // cached SRV holds the device alive
    UINT width_{},height_{};
    float intensity_{.15f},applied_{};
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target_;
    void update(ID3D11DeviceContext* ctx) {
        if(applied_==intensity_) return;
        const float color[]={intensity_,intensity_,intensity_,0.f};
        ctx->ClearRenderTargetView(target_.Get(),color);
        applied_=intensity_;
    }
public:
    float value() const noexcept {return std::round(intensity_*255)/255;}
    void intensity(float value) noexcept {
        if(std::isfinite(value)) intensity_=std::clamp(value,.03f,.5f);
    }
    ID3D11ShaderResourceView* get(ID3D11DeviceContext* ctx,UINT w,UINT h) {
        using Microsoft::WRL::ComPtr;
        if(!ctx || w>4096 || h>4096 || w*h<512u*512u ||
           ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return nullptr;
        ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        if(view_ && device.Get()==device_ && w==width_ && h==height_) {
            update(ctx);
            return view_.Get();
        }
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w; d.Height=h; d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11RenderTargetView> rt;
        ComPtr<ID3D11ShaderResourceView> srv;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&tex)) ||
           FAILED(device->CreateRenderTargetView(tex.Get(),nullptr,&rt)) ||
           FAILED(device->CreateShaderResourceView(tex.Get(),nullptr,&srv))) return nullptr;
        target_=rt;
        applied_=0;
        update(ctx);
        width_=w; height_=h; device_=device.Get(); view_=srv;
        return view_.Get();
    }
};
}
