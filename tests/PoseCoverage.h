#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <utility>

namespace vr {
// A source texel can belong to the *old* position of a draw which was
// updated after the game image was captured. Depth alone cannot tell that
// texel from a genuinely missing surface. Track the winner in the existing
// neutral reference draw, then cross-check against the actual eye draws.
struct PoseCoverage {
    struct Mask {
        std::array<uint32_t,8> words{};
        void add(uint8_t tag) noexcept {
            if(tag) words[tag>>5]|=uint32_t(1)<<(tag&31);
        }
        bool any() const noexcept {
            for(auto word:words) if(word) return true;
            return false;
        }
    };
    ID3D11ShaderResourceView *depth{},*labels{};
    Mask moved{};
};

class PoseStencil {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11DepthStencilView> surface_;
    Ptr<ID3D11ShaderResourceView> z_,labels_;
    Ptr<ID3D11DepthStencilState> write_;
    UINT width_{},height_{};
public:
    // A 32-bit floating depth channel keeps the reference projection,
    // the light fit and scenery occlusion at their original precision.
    // Eye DSVs and all game-owned resources stay untouched.
    bool prepare(ID3D11Device* device,UINT w,UINT h) noexcept {
        if(!device || !w || !h) return false;
        if(width_==w && height_==h) return surface_!=nullptr;
        *this={};
        width_=w;height_=h;
        D3D11_DEPTH_STENCIL_DESC state{};
        state.DepthEnable=TRUE;
        state.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
        state.DepthFunc=D3D11_COMPARISON_GREATER;
        state.StencilEnable=TRUE;
        state.StencilReadMask=state.StencilWriteMask=0xff;
        state.FrontFace={D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,
                         D3D11_STENCIL_OP_REPLACE,D3D11_COMPARISON_ALWAYS};
        state.BackFace=state.FrontFace;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.SampleDesc.Count=d.MipLevels=1;
        d.Format=DXGI_FORMAT_R32G8X24_TYPELESS;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_DEPTH_STENCIL;
        D3D11_DEPTH_STENCIL_VIEW_DESC ds{};
        ds.Format=DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        ds.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
        srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels=1;
        Ptr<ID3D11Texture2D> image;
        Ptr<ID3D11ShaderResourceView> depth,ids;
        if(FAILED(device->CreateDepthStencilState(&state,&write_)) ||
           FAILED(device->CreateTexture2D(&d,nullptr,&image)) ||
           FAILED(device->CreateShaderResourceView(image.Get(),&srv,&depth))) return false;
        srv.Format=DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
        if(FAILED(device->CreateShaderResourceView(image.Get(),&srv,&ids)) ||
           FAILED(device->CreateDepthStencilView(image.Get(),&ds,&surface_))) return false;
        z_=std::move(depth);labels_=std::move(ids);
        return true;
    }
    ID3D11DepthStencilView* target() const noexcept {return surface_.Get();}
    ID3D11DepthStencilState* write() const noexcept {return write_.Get();}
    ID3D11ShaderResourceView* depth() const noexcept {return z_.Get();}
    ID3D11ShaderResourceView* labels() const noexcept {return labels_.Get();}
};
} // namespace vr
