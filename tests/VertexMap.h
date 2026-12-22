#pragma once
#include "Material.h"
#include "BlockTicket.h"
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <memory>
#include <unordered_map>

namespace vr {
// A read-only position input, independent of the pixel shader's slots.
// Zero denotes no binding. Actual D3D slots are encoded as slot + 1.
struct VertexRead {
    UINT resource{},sampler{};
    bool active() const noexcept {return resource!=0;}
    bool valid() const noexcept {return resource && resource<=16 && sampler<=16;}
};

struct VertexMap {
    // Preserve every visible mip. The position shader may choose a level
    // explicitly, including on a subview whose first mip isn't level zero.
    static constexpr UINT levels=12;
    static constexpr size_t budget=16u<<20;
    std::array<std::shared_ptr<TransientImage>,levels> mips{};
    UINT count{};
    static bool shape(DXGI_FORMAT f,UINT w,UINT h,UINT& pitch,UINT& rows) noexcept {
        if(!w || !h || w>2048 || h>2048) return false;
        rows=h;
        switch(f) {
        case DXGI_FORMAT_BC1_UNORM:case DXGI_FORMAT_BC1_UNORM_SRGB:
        case DXGI_FORMAT_BC4_UNORM:case DXGI_FORMAT_BC4_SNORM:
            pitch=((w+3)/4)*8;rows=(h+3)/4;break;
        case DXGI_FORMAT_BC2_UNORM:case DXGI_FORMAT_BC2_UNORM_SRGB:
        case DXGI_FORMAT_BC3_UNORM:case DXGI_FORMAT_BC3_UNORM_SRGB:
        case DXGI_FORMAT_BC5_UNORM:case DXGI_FORMAT_BC5_SNORM:
        case DXGI_FORMAT_BC6H_SF16:case DXGI_FORMAT_BC6H_UF16:
        case DXGI_FORMAT_BC7_UNORM:case DXGI_FORMAT_BC7_UNORM_SRGB:
            pitch=((w+3)/4)*16;rows=(h+3)/4;break;
        case DXGI_FORMAT_R8_UNORM:case DXGI_FORMAT_R8_SNORM:pitch=w;break;
        case DXGI_FORMAT_R8G8_UNORM:case DXGI_FORMAT_R8G8_SNORM:
        case DXGI_FORMAT_R16_FLOAT:case DXGI_FORMAT_R16_UNORM:case DXGI_FORMAT_R16_SNORM:pitch=2*w;break;
        case DXGI_FORMAT_R16G16_FLOAT:case DXGI_FORMAT_R16G16_UNORM:case DXGI_FORMAT_R16G16_SNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_SNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R32_FLOAT:case DXGI_FORMAT_R10G10B10A2_UNORM:pitch=4*w;break;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:case DXGI_FORMAT_R16G16B16A16_UNORM:
        case DXGI_FORMAT_R16G16B16A16_SNORM:case DXGI_FORMAT_R32G32_FLOAT:pitch=8*w;break;
        case DXGI_FORMAT_R32G32B32A32_FLOAT:pitch=16*w;break;
        default:return false;
        }
        return true;
    }
    bool valid() const noexcept {
        if(!count || count>levels || !mips[0]) return false;
        const auto& base=*mips[0];
        size_t total=0;
        for(UINT i=0;i<count;++i) {
            if(!mips[i] || (std::max(base.w,base.h)>>i)==0) return false;
            const auto& m=*mips[i];
            UINT pitch{},rows{};
            if(m.pendingCopy || m.format!=base.format || m.w!=std::max(1u,base.w>>i) ||
               m.h!=std::max(1u,base.h>>i) || !shape(m.format,m.w,m.h,pitch,rows) ||
               m.pitch!=pitch || m.pixels.size()!=size_t(pitch)*rows) return false;
            total+=m.pixels.size();
        }
        return total<=budget;
    }
};

struct VertexSample {
    std::shared_ptr<const VertexMap> map;
    D3D11_SAMPLER_DESC sampler{};
    // The GPU path is for a calibrated, single-level draw only. Depth
    // fitting needs ordinary bytes on its own device and uses map.
    std::shared_ptr<TransientImage> field;
    bool generated{}; // Also true for CPU copies during calibration.
    bool complete() const noexcept {
        if(map) return !field && map->valid();
        if(!field || !field->blocks) return false;
        const auto& ticket=*field->blocks;
        const auto state=ticket.state.load();
        return (state==BlockTicket::ready || state==BlockTicket::done) &&
               ticket.handle && ticket.stride==4 && ticket.page<BlockTicket::fields &&
               ticket.field==field->format && BlockTicket::transferable(ticket.field) &&
               field->w && field->h && field->w<=BlockTicket::extent && field->h<=BlockTicket::extent &&
               field->pitch==4*field->w &&
               !field->light && !field->normals && !field->cubeMips && !field->tailCount &&
               !field->level && !field->pendingCopy && field->pixels.empty();
    }
};

// One cache per device and batch. A sampler belongs to the draw, not to
// the map. A different mip chain or later frame must never alias the view.
class VertexMapCache {
    using View=Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>;
    struct Entry {std::shared_ptr<const VertexMap> source;View gpu;};
    std::unordered_multimap<size_t,Entry> maps_;
    // Copies of mutable inputs are only eligible for sharing after
    // readback. A sparse key narrows the search. Compare every byte.
    static size_t key(const VertexMap& m) noexcept {
        const auto& base=*m.mips[0];
        size_t k=((size_t(base.format)*4096+base.w)*4096+base.h)*16+m.count;
        for(UINT i=0;i<m.count;++i) {
            const auto& v=m.mips[i]->pixels;
            k=((k*131+v.front())*131+v[v.size()/2])*131+v.back();
        }
        return k;
    }
    static bool equal(const VertexMap& a,const VertexMap& b) noexcept {
        if(&a==&b) return true;
        if(a.count!=b.count || a.mips[0]->format!=b.mips[0]->format ||
           a.mips[0]->w!=b.mips[0]->w || a.mips[0]->h!=b.mips[0]->h) return false;
        for(UINT i=0;i<a.count;++i) if(a.mips[i]->pixels!=b.mips[i]->pixels) return false;
        return true;
    }
public:
    View upload(ID3D11Device* device,const std::shared_ptr<const VertexMap>& map) {
        if(!device || !map || !map->valid()) return {};
        const auto id=key(*map);
        const auto range=maps_.equal_range(id);
        for(auto i=range.first;i!=range.second;++i)
            if(equal(*i->second.source,*map)) return i->second.gpu;
        const auto& base=*map->mips[0];
        D3D11_TEXTURE2D_DESC d{};
        d.Width=base.w;d.Height=base.h;d.Format=base.format;
        d.MipLevels=map->count;d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA inputs[VertexMap::levels]{};
        for(UINT i=0;i<map->count;++i) {
            const auto& m=*map->mips[i];
            inputs[i]={m.pixels.data(),m.pitch,0};
        }
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        View view;
        if(FAILED(device->CreateTexture2D(&d,inputs,&texture)) ||
           FAILED(device->CreateShaderResourceView(texture.Get(),nullptr,&view))) return {};
        maps_.emplace(id,Entry{map,view});
        return view;
    }
};

struct BlockTexture;
struct VertexBinding {
    VertexRead slots{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texture;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> filter;
    // Held by the transient draw. Filtering this draw out of the rolling
    // scenery releases its private texture independently of the BC tiles.
    std::shared_ptr<BlockTexture> lease;
    template<class Sampler>
    bool prepare(ID3D11Device* dev,VertexMapCache& cache,VertexRead read,
                 const std::shared_ptr<const VertexSample>& sample,Sampler getSampler,
                 Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> field={}) {
        if(!read.valid() || !sample || !dev) return false;
        if(sample->field && (!sample->complete() || !field)) return false;
        auto image=sample->field?std::move(field):cache.upload(dev,sample->map);
        if(!image) return false;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> state;
        if(read.sampler) {
            if(D3D11_DECODE_IS_COMPARISON_FILTER(sample->sampler.Filter)) return false;
            state=getSampler(sample->sampler);
            if(!state) return false;
        }
        slots=read;texture=std::move(image);filter=std::move(state);
        return true;
    }
    bool prepare(ID3D11Device* dev,VertexMapCache& cache,VertexRead read,
                 const std::shared_ptr<const VertexSample>& sample) {
        return prepare(dev,cache,read,sample,[dev](const D3D11_SAMPLER_DESC& desc) {
            Microsoft::WRL::ComPtr<ID3D11SamplerState> state;
            if(FAILED(dev->CreateSamplerState(&desc,&state))) state.Reset();
            return state;
        });
    }
    // The state is local to a private replay context. Release both slots
    // when switching declarations or leaving the pass.
    static unsigned switchTo(ID3D11DeviceContext* ctx,const VertexBinding* old,const VertexBinding* next) {
        const VertexBinding empty{};
        const auto& a=old?*old:empty;
        const auto& b=next?*next:empty;
        unsigned calls=0;
        if(a.slots.resource && a.slots.resource!=b.slots.resource) {
            ctx->VSSetShaderResources(a.slots.resource-1,1,empty.texture.GetAddressOf());++calls;
        }
        if(a.slots.sampler && a.slots.sampler!=b.slots.sampler) {
            ctx->VSSetSamplers(a.slots.sampler-1,1,empty.filter.GetAddressOf());++calls;
        }
        if(b.slots.resource && (a.slots.resource!=b.slots.resource || a.texture!=b.texture)) {
            ctx->VSSetShaderResources(b.slots.resource-1,1,b.texture.GetAddressOf());++calls;
        }
        if(b.slots.sampler && (a.slots.sampler!=b.slots.sampler || a.filter!=b.filter)) {
            ctx->VSSetSamplers(b.slots.sampler-1,1,b.filter.GetAddressOf());++calls;
        }
        return calls;
    }
};
}
