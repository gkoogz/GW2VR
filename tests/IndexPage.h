#pragma once
#include "../src/LiveSwitch.h"
#include "Snapshot.h"
#include "SurfaceMesh.h"
#include <wrl/client.h>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace vr {
namespace switches {
inline LiveSwitch indexPages{"index-pages",false};
}

// One immutable private buffer, indexed in uint32_t elements. Only the
// normal, non-instanced opaque batch participates. InstanceSet uses the
// identity of individual, byte-compared index buffers across captures.
// Surface pages and late particle replacements have their own offsets.
class IndexPage {
    static constexpr UINT none=std::numeric_limits<UINT>::max();
    std::vector<UINT> offsets_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> gpu_;
    size_t bytes_{},rows_{};
    bool reused_{};
public:
    // This is exactly the last page, never a chain of older pages.
    // Moving to the builder doesn't invalidate the renderer's COM binding.
    struct Previous {
        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        std::unique_ptr<uint32_t[]> data;
        size_t words{};
    };
    static constexpr size_t maxBytes=8u<<20;
    static constexpr size_t maxRow=256u<<10;
    static constexpr size_t maxDraws=8192;
    bool build(ID3D11Device* device,const std::vector<Snapshot>& batch,
               const SurfaceMesh& mesh,Previous* previous=nullptr) {
        *this={};
        Previous prior;
        if(previous) prior=std::move(*previous);
        if(!device || batch.size()<2 || batch.size()>maxDraws || mesh.parts.size()<2) return false;
        std::vector<UINT> slots(batch.size(),none);
        size_t words=0,rows=0;
        for(const auto& part:mesh.parts) {
            const auto i=part.draw;
            if(i>=batch.size() || slots[i]!=none) continue;
            const auto& s=batch[i];
            const size_t count=s.indices.size();
            if(!s.material || !s.material->program || s.surfaceOnly || !s.instances.empty() ||
               !count || count%3 || count>maxRow/sizeof(uint32_t) ||
               count>maxBytes/sizeof(uint32_t)-words) continue;
            slots[i]=UINT(words);
            words+=count;
            ++rows;
        }
        if(rows<2) return false;
        if(prior.buffer && prior.data && prior.words==words) {
            Microsoft::WRL::ComPtr<ID3D11Device> owner;
            prior.buffer->GetDevice(&owner);
            bool equal=owner.Get()==device;
            for(size_t i=0;equal && i<slots.size();++i) if(slots[i]!=none) {
                const auto& r=batch[i].indices;
                equal=!std::memcmp(prior.data.get()+slots[i],r.data(),r.size()*sizeof(uint32_t));
            }
            if(equal) {
                *previous=std::move(prior);
                gpu_=previous->buffer;
                offsets_=std::move(slots);
                bytes_=words*sizeof(uint32_t);
                rows_=rows;
                reused_=true;
                return true;
            }
        }
        // Every word is covered exactly once by the disjoint ranges above.
        // A prior page is immutable even while its CPU storage is recycled.
        auto data=prior.words==words && prior.data ? std::move(prior.data) :
            std::unique_ptr<uint32_t[]>(new uint32_t[words]);
        for(size_t i=0;i<slots.size();++i) if(slots[i]!=none) {
            const auto& r=batch[i].indices;
            std::memcpy(data.get()+slots[i],r.data(),r.size()*sizeof(uint32_t));
        }
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=UINT(words*sizeof(uint32_t));
        desc.BindFlags=D3D11_BIND_INDEX_BUFFER;
        desc.Usage=D3D11_USAGE_IMMUTABLE;
        const D3D11_SUBRESOURCE_DATA initial{data.get(),0,0};
        Microsoft::WRL::ComPtr<ID3D11Buffer> page;
        if(FAILED(device->CreateBuffer(&desc,&initial,&page)) || !page) return false;
        offsets_=std::move(slots);
        gpu_=std::move(page);
        if(previous) *previous=Previous{gpu_,std::move(data),words};
        bytes_=desc.ByteWidth;
        rows_=rows;
        return true;
    }
    bool lookup(size_t draw,Microsoft::WRL::ComPtr<ID3D11Buffer>& ib,UINT& start) const noexcept {
        if(draw>=offsets_.size() || offsets_[draw]==none) return false;
        ib=gpu_;
        start=offsets_[draw];
        return true;
    }
    bool reused() const noexcept {return reused_;}
    size_t bytes() const noexcept {return bytes_;}
    size_t rows() const noexcept {return rows_;}
};
} // namespace vr
