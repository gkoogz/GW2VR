#pragma once
#include "PortraitStereo.h"
#include "TravelScreen.h"
#include <algorithm>
#include <cstdint>
#include <iterator>

namespace vr {
// Only for a map drawn at a different resolution from the desktop. The map
// quads, their ink, and the client-sized composite are different events.
// Preserve the pre-ink image, then apply the game's *actual* composite to it
// once, privately. A guessed StretchRect cannot reproduce the sampler, UVs,
// alpha, colour conversion and background used in the original transfer.
class MapTransfer {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    using Tex=ID3D11Texture2D;
    using Context=ID3D11DeviceContext;
    Ptr<Tex> paper_;
    Ptr<ID3D11ShaderResourceView> paperView_;
    Ptr<ID3D11RenderTargetView> output_;
    unsigned width_{},height_{};
    DXGI_FORMAT read_{};
    static bool singleOutput(Context* c,ID3D11RenderTargetView* target,ID3D11DepthStencilView** depth) noexcept {
        ID3D11RenderTargetView* colors[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        c->OMGetRenderTargets(UINT(std::size(colors)),colors,depth);
        bool safe=colors[0]==target;
        for(unsigned i=0;i<std::size(colors);++i)if(colors[i]){
            colors[i]->Release();
            if(i)safe=false;
        }
        if(*depth){
            Ptr<ID3D11DepthStencilState> state;
            c->OMGetDepthStencilState(&state,nullptr);
            D3D11_DEPTH_STENCIL_DESC ds{};
            if(!state)return false;
            state->GetDesc(&ds);
            if(ds.DepthEnable || ds.StencilEnable)return false;
        }
        if(!safe)return false;
        ID3D11Buffer* stream[D3D11_SO_BUFFER_SLOT_COUNT]{};
        c->SOGetTargets(UINT(std::size(stream)),stream);
        for(auto* v:stream)if(v){v->Release();safe=false;}
        // A replay must never issue an extra write through a pixel UAV.
        ID3D11UnorderedAccessView* writes[D3D11_1_UAV_SLOT_COUNT-1]{};
        Ptr<ID3D11Device> device;c->GetDevice(&device);
        const UINT count=device->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_1?
            UINT(std::size(writes)):D3D11_PS_CS_UAV_REGISTER_COUNT-1;
        c->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,1,count,writes);
        for(auto* v:writes)if(v){v->Release();safe=false;}
        Ptr<ID3D11Predicate> conditional;BOOL polarity{};
        c->GetPredication(&conditional,&polarity);
        return safe && !conditional;
    }
public:
    // Bound additional storage together with the two rows of the transfer.
    // A half-size compass is not a map. Matching the source again at the
    // final full-client transfer is mandatory even for a square window.
    static bool fits(unsigned w,unsigned h,const D3D11_TEXTURE2D_DESC& d) noexcept {
        if(!validLayers(PanelLayers::Map,GamePanel::WorldMap,w,h) ||
           !d.Width || !d.Height || d.Width>16384 || d.Height>16384 ||
           d.ArraySize!=1 || d.SampleDesc.Count!=1 ||
           (d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
            d.Format!=DXGI_FORMAT_B8G8R8A8_TYPELESS))return false;
        const auto dx=int64_t(d.Width)*h-int64_t(d.Height)*w;
        return d.Width*2+8>=w && d.Height*2+8>=h &&
            d.Width<=w*2+8 && d.Height<=h*2+8 && std::abs(dx)<=8ll*std::max(w,h) &&
            uint64_t(w)*h*2+uint64_t(d.Width)*d.Height<=48ull*1024*1024;
    }
    // Cached allocations only. PanelCapture owns the per-Present proof.
    void reset() noexcept {*this={};}
    bool save(ID3D11Device* dev,Context* c,Tex* source,ID3D11RenderTargetView* view,
              const D3D11_TEXTURE2D_DESC& d) noexcept {
        D3D11_RENDER_TARGET_VIEW_DESC from{};view->GetDesc(&from);
        if(from.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || from.Texture2D.MipSlice)return false;
        if(!paper_ || width_!=d.Width || height_!=d.Height){
            reset();
            D3D11_TEXTURE2D_DESC a{};
            a.Width=d.Width;a.Height=d.Height;a.ArraySize=a.MipLevels=a.SampleDesc.Count=1;
            a.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS;a.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if(FAILED(dev->CreateTexture2D(&a,nullptr,&paper_)))return false;
            width_=d.Width;height_=d.Height;
        }
        c->CopySubresourceRegion(paper_.Get(),0,0,0,0,source,0,nullptr);
        return true;
    }
    bool transfer(ID3D11Device* dev,Context* c,const PortraitStereo::Call& call,unsigned n,
                  ID3D11ShaderResourceView* original,Tex* client,ID3D11RenderTargetView* target,
                  Tex* atlas,unsigned w,unsigned h) noexcept {
        if(!paper_ || !call.issue || n!=6 || !original || !client || !target || !atlas)return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC in{};original->GetDesc(&in);
        D3D11_RENDER_TARGET_VIEW_DESC rt{};target->GetDesc(&rt);
        if(in.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || in.Texture2D.MostDetailedMip ||
           in.Texture2D.MipLevels!=1 ||
           (in.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && in.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) ||
           rt.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || rt.Texture2D.MipSlice ||
           rt.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)return false;
        D3D11_PRIMITIVE_TOPOLOGY topology{};c->IAGetPrimitiveTopology(&topology);
        UINT count=1;D3D11_VIEWPORT vp{};c->RSGetViewports(&count,&vp);
        if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || count!=1 ||
           vp.TopLeftX!=0 || vp.TopLeftY!=0 || vp.Width!=float(w) || vp.Height!=float(h))return false;
        Ptr<ID3D11DepthStencilView> depth;
        if(!singleOutput(c,target,&depth))return false;
        if(!paperView_ || read_!=in.Format){
            paperView_.Reset();
            if(FAILED(dev->CreateShaderResourceView(paper_.Get(),&in,&paperView_)))return false;
            read_=in.Format;
        }
        if(output_){
            Ptr<ID3D11Resource> old;output_->GetResource(&old);
            if(old.Get()!=atlas)output_.Reset();
        }
        if(!output_ && FAILED(dev->CreateRenderTargetView(atlas,&rt,&output_)))return false;
        // Row 0 starts with the real destination for fade, clipping and
        // blending. The validated viewport stays in that row. The game
        // runs its untouched draw next. Take row 1 from that result.
        c->CopySubresourceRegion(atlas,0,0,0,0,client,0,nullptr);
        c->OMSetRenderTargets(1,output_.GetAddressOf(),nullptr);
        c->PSSetShaderResources(0,1,paperView_.GetAddressOf());
        call.issue(c,n,call.first,call.base);
        c->PSSetShaderResources(0,1,&original);
        c->OMSetRenderTargets(1,&target,depth.Get());
        return true;
    }
};
} // namespace vr
