#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>
#include "PoseStreams.h"
#ifdef GW2VR_FRAME_AUDIT
#include <functional>
#endif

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
        bool has(uint8_t tag) const noexcept {
            return tag && (words[tag>>5]&(uint32_t(1)<<(tag&31)))!=0;
        }
    };
    ID3D11ShaderResourceView *depth{},*labels{};
    Mask moved{};
    const PoseStreams* streams{};
#ifdef GW2VR_FRAME_AUDIT
    // Compare the exact same raster twice, separated only by the transport
    // pass. This switch and the displacement never reach the headset DLL.
    static bool motionControl() noexcept {
        static const bool run=GetFileAttributesA(GW2VR_AUDIT_DIR "motion-control")!=INVALID_FILE_ATTRIBUTES;
        return run;
    }
    std::function<void()> beforeTransport{};
    std::function<void()> directOnly{};
#endif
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
// A pass that draws nothing but the labelled draws of a scene, into labels
// and depth of its own. `only` narrows it to the models seen before; a model
// can stand in the scene several times, the label tells them apart.
struct DrawLabels {
    struct Model {
        UINT count{};
        const void* program{};
        bool operator==(const Model& o) const noexcept {return count==o.count && program==o.program;}
    };
    using Models=std::array<Model,256>;
    const PoseStencil& to;
    const std::vector<Model>* only{};
    bool includes(uint8_t tag,UINT count,const void* program) const noexcept {
        if(!tag) return false;
        return !only || std::find(only->begin(),only->end(),Model{count,program})!=only->end();
    }
};
} // namespace vr
