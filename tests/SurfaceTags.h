#pragma once
#include "WorldLedger.h"
#include "SurfaceMesh.h"
#include "Snapshot.h"
#include <array>
#include <d3d11_1.h>
#include <wrl/client.h>

namespace vr::ledger {
// Optional attachment on the private source-depth pass. A tag is local
// to one immutable packet. It follows the winning triangle through both
// the prepared and position-only passes, with identical vertex transforms,
// rasterization and D32 comparison. No extra geometry is submitted.
// A nearer transparent quad can cover an unrelated layer. A tag is a
// candidate for investigation, never proof that its shader made the colour.
class SurfaceTags {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr UINT capacity=SurfaceLimits::draws;
    static constexpr UINT fields=Milestones-Tagged;
    static_assert(capacity==1024 && fields==6);
    Ptr<ID3D11PixelShader> tagPS_;
    // Constant buffer offsets have 256-byte granularity. Four immutable
    // 64 KiB pages also work on drivers with no oversized buffers.
    std::array<Ptr<ID3D11Buffer>,4> pages_;
    Ptr<ID3D11DeviceContext1> context_;
    ID3D11DeviceContext* parent_{}; // Identity only. Context1 keeps the same COM object alive.
    Ptr<ID3D11RenderTargetView> target_;
    Ptr<ID3D11ShaderResourceView> labels_;
    Ptr<ID3D11Texture2D> counts_,read_;
    Ptr<ID3D11UnorderedAccessView> output_;
    std::array<Ticket,capacity> tickets_{};
    UINT width_{},height_{},draws_{};
    bool pending_{},enabled_{},failed_{};
    bool init(ID3D11Device* dev,ID3D11DeviceContext* ctx,ID3DBlob* code) {
        D3D11_FEATURE_DATA_D3D11_OPTIONS features{};
        if(!code || FAILED(dev->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&features,sizeof(features))) ||
           !features.ConstantBufferOffsetting || FAILED(ctx->QueryInterface(IID_PPV_ARGS(&context_))) ||
           FAILED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&tagPS_))) return false;
        parent_=ctx;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=65536;b.Usage=D3D11_USAGE_IMMUTABLE;b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        std::array<UINT,16384> data{};
        D3D11_SUBRESOURCE_DATA initial{data.data()};
        for(UINT i=0;i<pages_.size();++i) {
            for(UINT j=0;j<256;++j) data[j*64]=1u+i*256+j;
            if(FAILED(dev->CreateBuffer(&b,&initial,&pages_[i]))) return false;
        }
        D3D11_TEXTURE2D_DESC d{};
        d.Width=capacity;d.Height=fields;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_UINT;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&counts_)) ||
           FAILED(dev->CreateUnorderedAccessView(counts_.Get(),nullptr,&output_))) return false;
        d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        return SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&read_));
    }
    bool resize(ID3D11Device* dev,UINT w,UINT h) {
        if(w==width_ && h==height_ && labels_ && target_) return true;
        target_.Reset();labels_.Reset();
        width_=height_=0;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R16_UINT;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        Ptr<ID3D11Texture2D> img;
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&img)) ||
           FAILED(dev->CreateRenderTargetView(img.Get(),nullptr,&target_)) ||
           FAILED(dev->CreateShaderResourceView(img.Get(),nullptr,&labels_))) return false;
        width_=w;height_=h;return true;
    }
public:
    bool needsShader() const noexcept {return !tagPS_ && !failed_;}
    bool pending() const noexcept {return pending_;}
    void reset() noexcept {enabled_=false;}
    bool prepare(ID3D11Device* dev,ID3D11DeviceContext* ctx,UINT w,UINT h,
                 const std::vector<Snapshot>& draws,ID3DBlob* code) noexcept {
        reset();
        if(failed_ || pending_ || !ctx || (parent_ && parent_!=ctx) || !dev || !w || !h || w>4096 || h>4096 ||
           draws.empty() || draws.size()>capacity) return false;
        if((!tagPS_ && !init(dev,ctx,code)) || !resize(dev,w,h)) {
            failed_=true;return false;
        }
        draws_=UINT(draws.size());
        for(UINT i=0;i<draws_;++i) tickets_[i]=draws[i].witness;
        constexpr FLOAT zero[4]{};
        ctx->ClearRenderTargetView(target_.Get(),zero);
        enabled_=true;
        return true;
    }
    bool ready(ID3D11DeviceContext* ctx,UINT w,UINT h,UINT size) const noexcept {
        return enabled_ && ctx==parent_ &&
               width_==w && height_==h && size==draws_;
    }
    void bind(ID3D11DepthStencilView* depth) const noexcept {
        context_->OMSetRenderTargets(1,target_.GetAddressOf(),depth);
        context_->PSSetShader(tagPS_.Get(),nullptr,0);
    }
    void draw(UINT i) const noexcept {
        const UINT start=(i%256)*16,span=16;
        context_->PSSetConstantBuffers1(1,1,pages_[i/256].GetAddressOf(),&start,&span);
    }
    bool beginCount(ID3D11DeviceContext* ctx) noexcept {
        if(!enabled_ || ctx!=parent_ || pending_) return false;
        constexpr UINT zero[4]{};
        ctx->ClearUnorderedAccessViewUint(output_.Get(),zero);
        ctx->CSSetShaderResources(7,1,labels_.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(1,1,output_.GetAddressOf(),nullptr);
        return true;
    }
    void finishCount(ID3D11DeviceContext* ctx) noexcept {
        ID3D11ShaderResourceView* empty=nullptr;
        ID3D11UnorderedAccessView* none=nullptr;
        ctx->CSSetShaderResources(7,1,&empty);
        ctx->CSSetUnorderedAccessViews(1,1,&none,nullptr);
        ctx->CopyResource(read_.Get(),counts_.Get());
        pending_=true;enabled_=false;
    }
    void collect(ID3D11DeviceContext* ctx) noexcept {
        if(!pending_ || ctx!=parent_) return;
        D3D11_MAPPED_SUBRESOURCE map{};
        const auto hr=ctx->Map(read_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING) return;
        pending_=false;
        if(FAILED(hr)) {failed_=true;return;}
        for(UINT j=0;j<fields;++j) {
            const auto* row=reinterpret_cast<const UINT*>(static_cast<const uint8_t*>(map.pData)+j*map.RowPitch);
            for(UINT i=0;i<draws_;++i) if(auto* c=tickets_[i].counters)
                if(row[i]) c->counts[Tagged+j].fetch_add(row[i],std::memory_order_relaxed);
        }
        ctx->Unmap(read_.Get(),0);
    }
};
} // namespace vr::ledger
