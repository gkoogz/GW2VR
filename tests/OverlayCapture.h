#pragma once
#include "Snapshot.h"
#include <d3d11_1.h>
#include <wrl/client.h>

namespace vr {
// The ordinary opaque color pass is the only source of an accepted target
// pair. Compare identities during this capture only, never dereference the
// stored addresses or hold game render targets over a frame boundary.
struct OverlayCapture {
    bool enabled{};
    uintptr_t color{},depth{};
    unsigned tested{},differentTarget{},stencil{},blend{},raster{},state{},original{},staged{},elements{};
    size_t geometry{};
    void observe(ID3D11RenderTargetView* rt,ID3D11DepthStencilView* z) {
        if(!enabled || !rt || !z) return;
        color=reinterpret_cast<uintptr_t>(rt);
        depth=reinterpret_cast<uintptr_t>(z);
    }
    static OverlayBlend mode(const D3D11_BLEND_DESC& b,UINT mask,SurfaceBlend* captured=nullptr) {
        const auto& target=b.RenderTarget[0];
        constexpr UINT rgb=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        if(!target.BlendEnable || b.AlphaToCoverageEnable || !(mask&1u) ||
           target.BlendOp!=D3D11_BLEND_OP_ADD || (target.RenderTargetWriteMask&rgb)!=rgb) return OverlayBlend::None;
        if(target.SrcBlend==D3D11_BLEND_SRC_ALPHA) {
            if(target.DestBlend==D3D11_BLEND_INV_SRC_ALPHA) return OverlayBlend::Alpha;
            if(target.DestBlend==D3D11_BLEND_ONE) return OverlayBlend::AddAlpha;
        }
        if(target.SrcBlend==D3D11_BLEND_ONE) {
            if(target.DestBlend==D3D11_BLEND_INV_SRC_ALPHA) return OverlayBlend::Premultiplied;
            if(target.DestBlend==D3D11_BLEND_ONE) return OverlayBlend::Add;
        }
        if(captured) {
            SurfaceBlend pair{target.SrcBlend,target.DestBlend};
            if(pair.valid()) {
                *captured=pair;
                return OverlayBlend::Captured;
            }
        }
        return OverlayBlend::None;
    }
    // A write with blending disabled still participates in ordered
    // composition. Only admit it once the original incident colour has
    // been measured, on the very same scene colour and depth targets.
    // The default D3D11 state writes RGBA. A D3D11.1 logic operation is
    // not a colour replacement, even when BlendEnable is false.
    static bool replacement(ID3D11BlendState* state,D3D11_BLEND_DESC& desc,UINT mask) {
        auto& rt=desc.RenderTarget[0];
        if(!(mask&1u) || rt.BlendEnable || desc.AlphaToCoverageEnable ||
           (state && (rt.RenderTargetWriteMask&7u)!=7u)) return false;
        if(state) {
            Microsoft::WRL::ComPtr<ID3D11BlendState1> newer;
            if(SUCCEEDED(state->QueryInterface(IID_PPV_ARGS(&newer)))) {
                D3D11_BLEND_DESC1 details{};
                newer->GetDesc1(&details);
                if(details.RenderTarget[0].LogicOpEnable) return false;
            }
        } else rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        rt.BlendEnable=TRUE;
        rt.BlendOp=D3D11_BLEND_OP_ADD;
        rt.SrcBlend=D3D11_BLEND_ONE;
        rt.DestBlend=D3D11_BLEND_ZERO;
        return true;
    }
    static bool independentStencil(const D3D11_DEPTH_STENCIL_DESC& d,D3D11_CULL_MODE cull) {
        if(!d.StencilEnable) return true;
        auto independent=[&](const D3D11_DEPTH_STENCILOP_DESC& op) {
            return op.StencilFunc==D3D11_COMPARISON_ALWAYS && (!d.StencilWriteMask ||
                   (op.StencilPassOp==D3D11_STENCIL_OP_KEEP && op.StencilDepthFailOp==D3D11_STENCIL_OP_KEEP));
        };
        return (cull==D3D11_CULL_FRONT || independent(d.FrontFace)) &&
               (cull==D3D11_CULL_BACK || independent(d.BackFace));
    }
    OverlayBlend inspect(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,ID3D11DepthStencilView* z,
                         const D3D11_DEPTH_STENCIL_DESC& d,UINT width,UINT height) {
        using Microsoft::WRL::ComPtr;
        if(!enabled || !d.DepthEnable || d.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO) return OverlayBlend::None;
        ++tested;
        if(!ctx || !rt || !z || color!=reinterpret_cast<uintptr_t>(rt) || depth!=reinterpret_cast<uintptr_t>(z)) {
            ++differentTarget;return OverlayBlend::None;
        }
        if(d.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL || d.StencilEnable) {
            ++stencil;return OverlayBlend::None;
        }
        ComPtr<ID3D11BlendState> bs;
        UINT mask{};
        ctx->OMGetBlendState(&bs,nullptr,&mask);
        D3D11_BLEND_DESC desc{};
        if(bs) bs->GetDesc(&desc);
        const auto result=mode(desc,mask);
        if(result==OverlayBlend::None) {++blend;return result;}
        ComPtr<ID3D11RasterizerState> rs;
        ctx->RSGetState(&rs);
        if(rs) {
            D3D11_RASTERIZER_DESC r{};
            rs->GetDesc(&r);
            if(r.FillMode!=D3D11_FILL_SOLID || !r.DepthClipEnable || r.DepthBias || r.SlopeScaledDepthBias!=0) {
                ++raster;return OverlayBlend::None;
            }
            if(r.ScissorEnable) {
                D3D11_RECT rect{};
                UINT count=1;
                ctx->RSGetScissorRects(&count,&rect);
                if(count!=1 || rect.left>0 || rect.top>0 || rect.right<LONG(width) || rect.bottom<LONG(height)) {
                    ++raster;return OverlayBlend::None;
                }
            }
        }
        ++state;
        return result;
    }
};
}
