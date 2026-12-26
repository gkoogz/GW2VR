#pragma once
#include "../src/LiveSwitch.h"
#include "Snapshot.h"
#include "SurfaceMesh.h"
#include "InstanceHistory.h"
#include <wrl/client.h>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace vr {
namespace switches {
inline LiveSwitch placementPages{"placement-pages",false};
}

// Batching makes the buffer address unsuitable as a placement identifier.
// Keep exact original row bytes alive with any instanced draw using the page.
// The byte offset is for IA binding. Equality is independent of packing order.
class PlacementPage {
    using Buffer=Microsoft::WRL::ComPtr<ID3D11Buffer>;
    using Bytes=std::vector<uint8_t>;
    struct Slice { UINT offset{},count{}; };
    Buffer buffer_;
    std::shared_ptr<const Bytes> bytes_;
    std::vector<Slice> slots_;
    size_t rows_{};
public:
    static constexpr size_t maxDraws=8192,maxBytes=1024*1024,maxRow=64*1024;
    struct Key {
        std::shared_ptr<const Bytes> page;
        UINT offset{},count{};
        bool equal(const Key& other) const noexcept {
            return page && other.page && count && count==other.count &&
                size_t(offset)+count<=page->size() && size_t(other.offset)+count<=other.page->size() &&
                ((page==other.page && offset==other.offset) ||
                 std::memcmp(page->data()+offset,other.page->data()+other.offset,count)==0);
        }
    };
    bool build(ID3D11Device* device,const std::vector<Snapshot>& batch,
               const SurfaceMesh& mesh,const scenery::InstancePlan& extra) {
        *this={};
        if(!device || batch.size()<2 || batch.size()>maxDraws || mesh.parts.size()<2) return false;
        std::vector<Slice> slots(batch.size());
        size_t end=0,rows=0;
        for(const auto& part:mesh.parts) {
            const auto i=part.draw;
            if(i>=batch.size() || slots[i].count) continue;
            const auto& s=batch[i];
            // Leave split vertices, source-depth pages and the optional
            // appended placement tail on their original routes.
            if(s.instances.empty() || s.instances.size()>maxRow || s.splitVertices ||
               s.surfaceOnly || !s.material || !s.material->program ||
               extra.find(i) || !s.validInputRows()) continue;
            const auto start=(end+15)&~size_t(15);
            if(start>maxBytes || s.instances.size()>maxBytes-start) continue;
            slots[i]={UINT(start),UINT(s.instances.size())};
            end=start+s.instances.size();
            ++rows;
        }
        if(rows<2) return false;
        auto data=std::make_shared<Bytes>(end);
        for(size_t i=0;i<slots.size();++i) if(slots[i].count)
            std::memcpy(data->data()+slots[i].offset,batch[i].instances.data(),slots[i].count);
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=UINT(end);
        d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        d.Usage=D3D11_USAGE_IMMUTABLE;
        const D3D11_SUBRESOURCE_DATA initial{data->data(),0,0};
        Buffer gpu;
        if(FAILED(device->CreateBuffer(&d,&initial,&gpu)) || !gpu) return false;
        slots_=std::move(slots);
        bytes_=std::move(data);
        buffer_=std::move(gpu);
        rows_=rows;
        return true;
    }
    bool bind(size_t index,Buffer& buffer,UINT& offset,Key& key) const noexcept {
        if(index>=slots_.size() || !slots_[index].count) return false;
        const auto& slot=slots_[index];
        buffer=buffer_;
        offset=slot.offset;
        key={bytes_,offset,slot.count};
        return true;
    }
    size_t bytes() const noexcept {return bytes_?bytes_->size():0;}
    size_t rows() const noexcept {return rows_;}
};
} // namespace vr
