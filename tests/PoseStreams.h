#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>

namespace vr {
// The two streams have identical triangle order. Each is written as part
// of the *actual* rasterizing GS, before clipping. Neither the mesh nor
// its skinning constants need to be read back, interpreted or run twice.
// A tag is local to one source capture, never a persistent object key.
class PoseStreams {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Plane {
        Ptr<ID3D11Buffer> vertices;
        Ptr<ID3D11ShaderResourceView> view;
    } plane_[2];
    // Chunks start on a triangle boundary. A compact dispatch table skips
    // every unchanged or missing draw, with one submission per eye.
    static constexpr unsigned chunk=192, limit=2048;
    struct Range {
        unsigned size{},source{},current{};
        bool captured{},matched{};
    };
    std::array<Range,256> range_{};
    Ptr<ID3D11Buffer> packet_;
    unsigned used_{},capacity_{},groups_{},pairs_{},cursor_{};
    bool ready_{};
#ifdef GW2VR_RIG
    unsigned lastRider_{};
#endif
public:
#ifdef GW2VR_RIG
    // The player is labelled first. Tags are local to this one scene.
    void riders(unsigned last) noexcept {lastRider_=std::min(255u,last);}
    template<class Take>
    void playerRanges(Take take) const noexcept {
        if(!ready_ || !plane_[1].vertices) return;
        for(unsigned i=1;i<=lastRider_;++i) {
            const auto& r=range_[i];
            if(r.captured && r.matched && r.size && r.current<=cursor_ && r.size<=cursor_-r.current)
                take(plane_[1].vertices.Get(),i,r.current,r.size);
        }
    }
#endif
    void reset() noexcept {
#ifdef GW2VR_RIG
        lastRider_=0;
#endif
        range_={};
        used_=groups_=pairs_=0;
        ready_=false;
    }
    void reserve(uint8_t tag,unsigned count) noexcept {
        const auto blocks=(count+chunk-1)/chunk;
        if(!tag || !count || count%3 || count>limit*chunk || range_[tag].size || blocks>limit-used_) return;
        range_[tag]={count};
        used_+=blocks;
    }
    bool prepare(ID3D11Device* device) noexcept {
        if(!used_ || !device) return false;
        if(used_<=capacity_) return ready_=true;
        const UINT blocks=std::min(limit,((used_+255)/256)*256);
        Plane planes[2];
        D3D11_BUFFER_DESC b{};
        b.BindFlags=D3D11_BIND_STREAM_OUTPUT|D3D11_BIND_SHADER_RESOURCE;
        b.ByteWidth=blocks*chunk*16;
        D3D11_SHADER_RESOURCE_VIEW_DESC s{};
        s.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        s.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
        s.Buffer.NumElements=blocks*chunk;
        for(auto& p:planes) {
            if(FAILED(device->CreateBuffer(&b,nullptr,&p.vertices)) ||
               FAILED(device->CreateShaderResourceView(p.vertices.Get(),&s,&p.view))) return false;
        }
        b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        b.ByteWidth=limit*4*sizeof(unsigned);
        b.Usage=D3D11_USAGE_DYNAMIC;
        b.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        if(!packet_ && FAILED(device->CreateBuffer(&b,nullptr,&packet_))) return false;
        plane_[0]=std::move(planes[0]);plane_[1]=std::move(planes[1]);
        capacity_=blocks;
        return ready_=true;
    }
    void begin(bool reference) noexcept {
        groups_=pairs_=cursor_=0;
        for(auto& r:range_) {
            r.matched=false;
            if(reference) r.captured=false;
        }
    }
    bool records(uint8_t tag,bool reference) const noexcept {
        const auto& r=range_[tag];
        return ready_ && r.size && (reference || r.captured);
    }
    // A single SO bind for the primary batch. Non-streaming shaders
    // never append; only eligible calls select the SO variant of the GS.
    // Visibility can change between captures, so each side records its
    // own cursor and the join does not rely on matching byte offsets.
    void emit(ID3D11DeviceContext* ctx,uint8_t tag,bool reference) noexcept {
        auto& r=range_[tag];
        if(!cursor_) {
            const UINT offset=0;
            ctx->SOSetTargets(1,plane_[!reference].vertices.GetAddressOf(),&offset);
        }
        if(reference) {r.source=cursor_;r.captured=true;}
        else {
            r.current=cursor_;
            r.matched=true;
            groups_+=(r.size+chunk-1)/chunk;
            ++pairs_;
        }
        cursor_+=r.size;
    }
    unsigned pairs() const noexcept {return pairs_;}
    template<class Moved>
    bool render(ID3D11DeviceContext* ctx,ID3D11VertexShader* vs,ID3D11PixelShader* ps,
                ID3D11RasterizerState* raster,Moved moved) const noexcept {
        if(!ready_ || !groups_ || !vs || !ps || !raster) return false;
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(ctx->Map(packet_.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&map))) return false;
        auto* out=static_cast<unsigned*>(map.pData);
        unsigned blocks=0;
        for(unsigned i=1;i<range_.size();++i) {
            const auto& r=range_[i];
            if(!r.captured || !r.matched || !moved(uint8_t(i))) continue;
            for(unsigned k=0;k<r.size;k+=chunk) {
                out[blocks*4]=r.source+k;
                out[blocks*4+1]=r.current+k;
                out[blocks*4+2]=std::min(chunk,r.size-k);
                out[blocks*4+3]=i;
                ++blocks;
            }
        }
        ctx->Unmap(packet_.Get(),0);
        if(blocks!=groups_ || !blocks) return false;
        ID3D11ShaderResourceView* streams[]{plane_[0].view.Get(),plane_[1].view.Get()};
        ctx->VSSetConstantBuffers(2,1,packet_.GetAddressOf());
        ctx->VSSetShaderResources(30,2,streams);
        ctx->VSSetShader(vs,nullptr,0);
        ctx->PSSetShader(ps,nullptr,0);
        ctx->RSSetState(raster);
        ctx->Draw(blocks*chunk,0);
        ID3D11ShaderResourceView* none[2]{};
        ID3D11Buffer* blank{};
        ctx->VSSetShaderResources(30,2,none);
        ctx->VSSetConstantBuffers(2,1,&blank);
        ctx->RSSetState(nullptr);
        return true;
    }
};
} // namespace vr
