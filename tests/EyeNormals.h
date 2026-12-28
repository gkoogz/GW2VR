#pragma once
#include "EyeResolution.h"
#include "NormalMatch.h"
#include "ProjectionRows.h"
#include "VertexMap.h"
#include <array>
#include <cstring>
#include <memory>
#include <wrl/client.h>

namespace vr {
// One private, reusable render target for the current eye. The original
// colour pass already determined which samples survived clipping, masking,
// instancing, history and occlusion. Re-evaluate the matching normal pass
// only at *that* eye's visible depth. A clear (0,0,0) is not an encoded
// unit normal. No old view or other eye is ever a substitute.
class EyeNormals {
    static constexpr UINT slots=NormalDraw::slots;
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11RenderTargetView> target_;
    Ptr<ID3D11ShaderResourceView> view_;
    Ptr<ID3D11DepthStencilState> equal_;
    UINT width_{},height_{};
    bool reserve(ID3D11Device* device,UINT w,UINT h) noexcept {
        if(!device || !w || !h || w>maxEyeSide || h>maxEyeSide) return false;
        if(w==width_ && h==height_ && target_ && view_ && equal_) return true;
        width_=height_=0;
        target_.Reset();view_.Reset();
        if(!equal_) {
            D3D11_DEPTH_STENCIL_DESC state{};
            state.DepthEnable=TRUE;
            state.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
            state.DepthFunc=D3D11_COMPARISON_EQUAL;
            if(FAILED(device->CreateDepthStencilState(&state,&equal_))) return false;
        }
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=1;d.ArraySize=1;d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        Ptr<ID3D11Texture2D> texture;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&texture)) ||
           FAILED(device->CreateRenderTargetView(texture.Get(),nullptr,&target_)) ||
           FAILED(device->CreateShaderResourceView(texture.Get(),nullptr,&view_))) return false;
        width_=w;height_=h;
        return true;
    }
public:
    struct Stage {
        Ptr<ID3D11InputLayout> layout;
        Ptr<ID3D11VertexShader> vs;
        Ptr<ID3D11PixelShader> ps;
        Ptr<ID3D11Buffer> constants;
        std::array<Ptr<ID3D11ShaderResourceView>,slots> maps;
        std::array<Ptr<ID3D11SamplerState>,slots> samples;
        ProjectionPage::Range rows;
    };
    static bool sameLens(const ProjectionRows& a,const std::vector<uint8_t>& v,
                         const ProjectionRows& b,const std::vector<uint8_t>& w) noexcept {
        return a && b && (uint64_t(a.first)+4)*16<=v.size() && (uint64_t(b.first)+4)*16<=w.size() &&
               std::memcmp(v.data()+size_t(a.first)*16,w.data()+size_t(b.first)*16,64)==0;
    }
    template<class Draw> struct Visible {
        const Draw* color{};
        UINT count{};
    };
    template<class Draw,class Raster>
    ID3D11ShaderResourceView* draw(ID3D11Device* device,ID3D11DeviceContext1* c,UINT w,UINT h,
                                   ID3D11DepthStencilView* depth,ID3D11Buffer* rows,
                                   const Visible<Draw>* visible,UINT count,const Raster& raster) noexcept {
        if(!count || !visible || !c || !depth || !rows || !reserve(device,w,h)) return nullptr;
        const float none[4]{};
        c->ClearRenderTargetView(target_.Get(),none);
        c->OMSetRenderTargets(1,target_.GetAddressOf(),depth);
        c->OMSetDepthStencilState(equal_.Get(),0);
        c->OMSetBlendState(nullptr,nullptr,~0u);
        c->GSSetShader(nullptr,nullptr,0);
        const VertexBinding* bound=nullptr;
        // Nothing else draws in this private pass. Preserve the exact
        // submission order, but only rebind what changed. No cached state
        // crosses an eye, a render target switch or a call to draw().
        const Draw* last=nullptr;
        std::array<ID3D11ShaderResourceView*,slots> boundMaps{};
        std::array<ID3D11SamplerState*,slots> boundSamples{};
        for(UINT i=0;i<count;++i) {
            const auto& d=*visible[i].color;
            const auto& n=*d.authored;
            const Stage* prior=last?last->authored.get():nullptr;
            if(!last || d.vb!=last->vb || d.perInstance!=last->perInstance ||
               d.stride!=last->stride || d.instanceStride!=last->instanceStride ||
               d.vbOffset!=last->vbOffset || d.instanceOffset!=last->instanceOffset) {
                ID3D11Buffer* buffers[]={d.vb.Get(),d.perInstance.Get()};
                const UINT strides[]={d.stride,d.instanceStride},offsets[]={d.vbOffset,d.instanceOffset};
                c->IASetVertexBuffers(0,2,buffers,strides,offsets);
            }
            if(!last || d.ib!=last->ib) c->IASetIndexBuffer(d.ib.Get(),DXGI_FORMAT_R32_UINT,0);
            if(!prior || n.layout!=prior->layout) c->IASetInputLayout(n.layout.Get());
            if(!last || d.rasterIndex!=last->rasterIndex) c->RSSetState(raster[d.rasterIndex].Get());
            if(!prior || n.vs!=prior->vs) c->VSSetShader(n.vs.Get(),nullptr,0);
            c->VSSetConstantBuffers1(0,1,&rows,&n.rows.first,&n.rows.count);
            auto* next=d.vertexMap.texture?&d.vertexMap:nullptr;
            if(bound || next) VertexBinding::switchTo(c,bound,next);
            bound=next;
            if(!prior || n.ps!=prior->ps) c->PSSetShader(n.ps.Get(),nullptr,0);
            if(!prior || n.constants!=prior->constants) c->PSSetConstantBuffers(0,1,n.constants.GetAddressOf());
            decltype(boundMaps) textures{};
            decltype(boundSamples) samples{};
            for(UINT slot=0;slot<slots;++slot) {
                textures[slot]=n.maps[slot]?n.maps[slot].Get():d.textures[slot].Get();
                samples[slot]=n.samples[slot]?n.samples[slot].Get():d.samplers[slot].Get();
            }
            if(!last || textures!=boundMaps) {
                c->PSSetShaderResources(0,slots,textures.data());
                boundMaps=textures;
            }
            if(!last || samples!=boundSamples) {
                c->PSSetSamplers(0,slots,samples.data());
                boundSamples=samples;
            }
            if(d.perInstance) c->DrawIndexedInstanced(d.count,visible[i].count,d.firstIndex,0,0);
            else c->DrawIndexed(d.count,d.firstIndex,0);
            last=&d;
        }
        if(bound) VertexBinding::switchTo(c,bound,nullptr);
        c->OMSetRenderTargets(0,nullptr,nullptr);
        ID3D11ShaderResourceView* blank[slots]{};
        c->PSSetShaderResources(0,slots,blank);
        return view_.Get();
    }
};
} // namespace vr
