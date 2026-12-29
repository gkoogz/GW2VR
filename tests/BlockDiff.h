#pragma once
#include "../src/ComputeBindings.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <vector>

namespace vr {
// Compare this lane's packed BC blocks while the producer still holds the
// atlas. Each successful submit replaces the preceding snapshot.
// A later submission supersedes an unread result. The caller owns the
// association between one id and *all* of its current and previous mips.
class BlockDiff {
public:
    struct Rect {UINT x,y,oldX,oldY,w,h,id;};
private:
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr UINT entries=2048,limit=entries*6;
    struct Row {Rect r; UINT stamp;};
    static_assert(sizeof(Row)==32);
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11ComputeShader> shader_;
    Ptr<ID3D11Texture2D> previous_;
    Ptr<ID3D11ShaderResourceView> before_,current_,instructions_;
    Ptr<ID3D11Buffer> upload_,result_,readback_;
    Ptr<ID3D11UnorderedAccessView> output_;
    std::vector<Row> rows_;
    UINT width_{},height_{},stamp_{};
    DXGI_FORMAT format_{};
    bool pending_{},paired_{};

    // One group per rectangle. A moved tile can have an entirely different
    // origin for each level. UINT loads preserve every bit of the BC blocks.
    static ID3DBlob* program() noexcept {
        static const auto code=[] {
            static constexpr char source[]=R"(
Texture2D<uint4> current : register(t0);
Texture2D<uint4> previous : register(t1);
Buffer<uint4> rows : register(t2);
RWBuffer<uint> confirmed : register(u0);
groupshared uint different;
[numthreads(16,16,1)]
void compare(uint3 group:SV_GroupID,uint3 lane:SV_GroupThreadID,uint index:SV_GroupIndex) {
    if(index==0) different=0;
    GroupMemoryBarrierWithGroupSync();
    uint4 at=rows[group.x*2];
    uint4 size=rows[group.x*2+1];
    bool mismatch=false;
    for(uint y=lane.y;y<size.y;y+=16)
        for(uint x=lane.x;x<size.x;x+=16) {
            uint2 local=uint2(x,y);
            mismatch = mismatch || any(current.Load(int3(at.xy+local,0))!=previous.Load(int3(at.zw+local,0)));
        }
    if(mismatch) InterlockedOr(different,1);
    GroupMemoryBarrierWithGroupSync();
    if(index==0) confirmed[group.x]=different ? 0 : size.w;
}
)";
            Ptr<ID3DBlob> blob;
            if(FAILED(D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,"compare","cs_5_0",
                D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,nullptr))) blob.Reset();
            return blob;
        }();
        return code.Get();
    }
    bool prepare(ID3D11Device* device,D3D11_TEXTURE2D_DESC d) noexcept {
        auto* code=program();
        if(!code || device->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0 ||
           FAILED(device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader_)))
            return false;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags=0;
        if(!paired_ && (FAILED(device->CreateTexture2D(&d,nullptr,&previous_)) ||
           FAILED(device->CreateShaderResourceView(previous_.Get(),nullptr,&before_)))) return false;
        D3D11_BUFFER_DESC buffer{};
        buffer.ByteWidth=limit*sizeof(Row);
        buffer.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SHADER_RESOURCE_VIEW_DESC input{};
        input.Format=DXGI_FORMAT_R32G32B32A32_UINT;
        input.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
        input.Buffer.NumElements=limit*2;
        if(FAILED(device->CreateBuffer(&buffer,nullptr,&upload_)) ||
           FAILED(device->CreateShaderResourceView(upload_.Get(),&input,&instructions_))) return false;
        buffer.ByteWidth=limit*sizeof(UINT);
        buffer.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
        view.Format=DXGI_FORMAT_R32_UINT;
        view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        view.Buffer.NumElements=limit;
        if(FAILED(device->CreateBuffer(&buffer,nullptr,&result_)) ||
           FAILED(device->CreateUnorderedAccessView(result_.Get(),&view,&output_))) return false;
        buffer.Usage=D3D11_USAGE_STAGING;
        buffer.BindFlags=0;
        buffer.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(FAILED(device->CreateBuffer(&buffer,nullptr,&readback_))) return false;
        device_=device;width_=d.Width;height_=d.Height;format_=d.Format;
        return true;
    }
    bool view(ID3D11Texture2D* atlas) noexcept {
        Ptr<ID3D11Resource> source;
        if(current_) current_->GetResource(&source);
        return source.Get()==atlas || SUCCEEDED(device_->CreateShaderResourceView(atlas,nullptr,
            current_.ReleaseAndGetAddressOf()));
    }
    bool compare(ID3D11DeviceContext1* dc) noexcept {
        D3D11_BOX region{0,0,0,UINT(rows_.size()*sizeof(Row)),1,1};
        dc->UpdateSubresource(upload_.Get(),0,&region,rows_.data(),0,0);
        {
            // The game device may be single-threaded. Preserve live graphics
            // and compute state, including class instances and UAV counters.
            ComputeBindings saved(dc);
            ID3D11ShaderResourceView* views[]{current_.Get(),before_.Get(),instructions_.Get()};
            dc->CSSetShaderResources(0,3,views);
            // D3D can silently null a read conflicting with an output.
            Ptr<ID3D11ShaderResourceView> a,b;
            dc->CSGetShaderResources(0,1,&a);
            dc->CSGetShaderResources(1,1,&b);
            if(a.Get()!=current_.Get() || b.Get()!=before_.Get()) return false;
            dc->CSSetShader(shader_.Get(),nullptr,0);
            dc->CSSetUnorderedAccessViews(0,1,output_.GetAddressOf(),nullptr);
            const UINT zeros[4]{};
            dc->ClearUnorderedAccessViewUint(output_.Get(),zeros);
            dc->Dispatch(UINT(rows_.size()),1,1);
        }
        dc->CopyResource(readback_.Get(),result_.Get());
        return true;
    }
    bool issue(ID3D11DeviceContext* ctx,ID3D11Texture2D* atlas,const std::vector<Rect>& rects,
               bool pair,ID3D11Texture2D* preceding) {
        if(!ctx || !atlas || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE || rects.size()>limit)
            return false;
        Ptr<ID3D11Predicate> predicate;
        BOOL value{};
        ctx->GetPredication(&predicate,&value);
        if(predicate) return false; // The atlas copies themselves may have been predicated.
        Ptr<ID3D11Device> device,owner;
        ctx->GetDevice(&device);atlas->GetDevice(&owner);
        if(!device || device.Get()!=owner.Get()) return false;
        D3D11_TEXTURE2D_DESC d{};
        atlas->GetDesc(&d);
        if((d.Format!=DXGI_FORMAT_R16G16B16A16_UINT && d.Format!=DXGI_FORMAT_R32G32B32A32_UINT) ||
           d.ArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1 || d.CPUAccessFlags ||
           d.Usage!=D3D11_USAGE_DEFAULT || !(d.BindFlags&D3D11_BIND_SHADER_RESOURCE) ||
           (d.BindFlags&D3D11_BIND_UNORDERED_ACCESS)) return false;
        if(pair!=paired_ || device_.Get()!=device.Get() || width_!=d.Width || height_!=d.Height || format_!=d.Format) {
            if(!rects.empty()) return false;
            reset();
            paired_=pair;
            if(!prepare(device.Get(),d)) return false;
        }
        if(pair && (preceding==atlas || (!rects.empty() && (!preceding || preceding!=previous_.Get()))))
            return false;
        if(!view(atlas)) return false;
        rows_.clear();
        if(!rects.empty()) {
            if(!++stamp_) return false;
            rows_.reserve(rects.size());
            for(const auto& r:rects) {
                if(r.id>=entries || !r.w || !r.h || r.w>width_ || r.h>height_ ||
                   r.x>width_-r.w || r.oldX>width_-r.w || r.y>height_-r.h || r.oldY>height_-r.h)
                    return false;
                rows_.push_back({r,stamp_});
            }
            Ptr<ID3D11DeviceContext1> dc;
            if(FAILED(ctx->QueryInterface(IID_PPV_ARGS(&dc))) || !compare(dc.Get())) return false;
        }
        if(pair) {
            previous_=atlas;
            current_.Swap(before_);
        } else ctx->CopyResource(previous_.Get(),atlas);
        pending_=true;
        return true;
    }
public:
    static bool warmup() noexcept {return program()!=nullptr;}
    void reset() noexcept {*this=BlockDiff{};}
    bool submit(ID3D11DeviceContext* ctx,ID3D11Texture2D* atlas,const std::vector<Rect>& rects) noexcept {
        try { if(issue(ctx,atlas,rects,false,nullptr)) return true; }
        catch(...) {} // Comparison is optional. Re-seed before using history.
        reset();
        return false;
    }
    // The caller holds both keyed pages and guarantees the predecessor
    // has not been written since the previous submitPair. Only the newly
    // published page changes hands. An empty list seeds the next comparison.
    bool submitPair(ID3D11DeviceContext* ctx,ID3D11Texture2D* atlas,ID3D11Texture2D* preceding,
                    const std::vector<Rect>& rects) noexcept {
        try { if(issue(ctx,atlas,rects,true,preceding)) return true; }
        catch(...) {}
        reset();
        return false;
    }
    bool poll(ID3D11DeviceContext* ctx,std::array<UINT,entries>& changed) noexcept {
        changed.fill(1);
        if(!pending_ || !ctx || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        Ptr<ID3D11Device> device;
        ctx->GetDevice(&device);
        if(device.Get()!=device_.Get()) return false;
        if(!rows_.empty()) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if(ctx->Map(readback_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m)!=S_OK)
                return false;
            const auto* data=static_cast<const UINT*>(m.pData);
            for(const auto& row:rows_) changed[row.r.id]=0;
            for(size_t i=0;i<rows_.size();++i)
                if(data[i]!=stamp_) changed[rows_[i].r.id]=1;
            ctx->Unmap(readback_.Get(),0);
        }
        pending_=false;
        return true;
    }
};
}
