#pragma once
#include "MeshResidency.h"
#include "SurfaceMesh.h"
#include <algorithm>
#include <array>
#include <memory>
#include <unordered_map>
#include <vector>

namespace vr {
// Private replay index pages for the immutable vertex ranges published by
// MeshResidency. One packet can discover many ranges but needs only one
// immutable GPU upload for them. A returning draw uses its own current
// position in the packet, vertex range, uniforms, programs and images.
class ResidentIndices {
public:
    using Buffer=Microsoft::WRL::ComPtr<ID3D11Buffer>;
    // Two banks of up to 1,200 topologies and 8 MiB each. A retired page
    // pinned by a displayed or retained view still occupies a slot and
    // counts towards the byte limit. Never wait for a slot or rewrite it.
    static constexpr size_t maxRows=2400,maxPages=16,maxUpload=8u<<20,maxBytes=2*maxUpload;
    static constexpr unsigned maxAge=48;
    struct Report {
        unsigned eligible{},hits{},packed{},uploads{},fallback{},pages{};
        size_t uploadBytes{},retainedBytes{};
    };
    struct Page {Buffer indices;};
    using Lease=std::shared_ptr<const Page>;
private:
    struct Slot {std::weak_ptr<const Page> owner;size_t bytes{};};
    std::array<Slot,maxPages> slots_{};
    struct Row {
        std::weak_ptr<const VerifiedIndices> proof;
        Lease page;
        UINT first{};
        unsigned born{},used{};
    };
    std::unordered_map<const VerifiedIndices*,Row> rows_;
    unsigned serial_{};
    Slot* begin(bool enabled,Report& report) noexcept {
        ++serial_;
        if(!enabled) rows_.clear();
        for(auto i=rows_.begin();i!=rows_.end();) {
            const auto& r=i->second;
            if(!r.page || r.proof.expired() || serial_-r.used>maxAge) i=rows_.erase(i);
            else ++i;
        }
        Slot* free=nullptr;
        for(auto& slot:slots_) {
            if(slot.owner.expired()) free=&slot;
            else {++report.pages;report.retainedBytes+=slot.bytes;}
        }
        return free;
    }
    // Only a published, checked topology is immutable. On its first use
    // publication can be complete while this snapshot still owns the
    // original indices. Require full equality in that case. The borrowed
    // path is the same identity already checked in GeometryPages.
    static const VerifiedIndices* verified(const Snapshot& s) noexcept {
        if(!s.meshRange || !s.instances.empty() || s.instanceStride || s.instanceCount!=1 ||
           s.surfaceOnly || s.overlay!=OverlayBlend::None || s.splitVertices || s.singlePlacement ||
           !s.stride || !s.meshRange->ready.load(std::memory_order_acquire)) return nullptr;
        const auto& t=s.meshRange->topology;
        if(!t || t->stride!=s.stride || t->values.empty() || t->values.size()%3 ||
           t->values.size()>maxUpload/sizeof(UINT) || t->last>=s.vbBytes/s.stride) return nullptr;
        if(s.borrowed) return s.reuseMesh && t==s.borrowed && s.indices.empty()?t.get():nullptr;
        return !s.reuseMesh && s.streamedVB && t->values==s.indices?t.get():nullptr;
    }
public:
    // Entries belong to one call of NativeStereo::init. A node address
    // survives unordered_map rehash. No pointers into a capture persist.
    struct Binding {const Snapshot* source{};Row* row{};};
    using Batch=std::vector<Binding>;
    void prepare(ID3D11Device* device,const std::vector<Snapshot>& batch,const SurfaceMesh& mesh,
                 bool enabled,size_t available,size_t buffers,Batch& bindings,Report& report) noexcept try {
        auto* slot=begin(enabled,report);
        if(!enabled || !device || batch.empty() || batch.size()>8192 || mesh.parts.empty()) return;
        bindings.resize(batch.size());
        // This is part of NativeStereo's existing private buffer allowance.
        const auto cap=std::min(maxBytes,available);
        const auto room=slot && buffers>report.pages && cap>report.retainedBytes ?
            std::min(maxUpload,cap-report.retainedBytes):0;
        size_t bytes=0;
        std::vector<Row*> pending;
        for(const auto& part:mesh.parts) {
            if(part.draw>=batch.size() || bindings[part.draw].source) continue;
            const auto& s=batch[part.draw];
            const auto* key=verified(s);
            if(!key) continue;
            auto& b=bindings[part.draw];
            b.source=&s;
            auto it=rows_.find(key);
            if(it!=rows_.end()) {
                // The input holds this exact object through preparation.
                // Its address alone is insufficient after an eviction.
                if(it->second.proof.expired()) continue;
                b.row=&it->second;
                b.row->used=serial_;
                continue;
            }
            const auto n=key->values.size()*sizeof(UINT);
            if(n>room-bytes || rows_.size()>=maxRows) continue;
            auto& row=rows_.try_emplace(key).first->second;
            row.proof=s.meshRange->topology;
            row.first=UINT(bytes/sizeof(UINT));
            row.born=row.used=serial_;
            pending.push_back(&row);
            b.row=&row;
            bytes+=n;
        }
        if(!bytes) return;
        std::vector<uint32_t> packed;
        packed.reserve(bytes/sizeof(UINT));
        for(const auto& row:pending) {
            const auto proof=row->proof.lock();
            if(!proof || row->first!=packed.size()) return;
            packed.insert(packed.end(),proof->values.begin(),proof->values.end());
        }
        if(packed.size()*sizeof(UINT)!=bytes) return;
        auto page=std::make_shared<Page>();
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=UINT(bytes);
        desc.BindFlags=D3D11_BIND_INDEX_BUFFER;
        desc.Usage=D3D11_USAGE_IMMUTABLE;
        const D3D11_SUBRESOURCE_DATA data{packed.data(),0,0};
        if(FAILED(device->CreateBuffer(&desc,&data,&page->indices)) || !page->indices) return;
        // No pending row is usable until the complete upload succeeded.
        *slot={page,bytes};
        for(auto* row:pending) row->page=page;
        ++report.uploads;++report.pages;
        report.uploadBytes=bytes;
        report.retainedBytes+=bytes;
    } catch(const std::bad_alloc&) {} // Missing bindings use ordinary immutable buffers.

    bool bind(const Batch& bindings,unsigned ordinal,const Snapshot& s,Buffer& buffer,UINT& first,
              Lease& lease,Report& report) const noexcept {
        if(ordinal>=bindings.size() || bindings[ordinal].source!=&s) return false;
        ++report.eligible;
        const auto* row=bindings[ordinal].row;
        if(!row || !row->page) {++report.fallback;return false;}
        lease=row->page;
        buffer=lease->indices;
        first=row->first;
        if(row->born==serial_) ++report.packed;
        else ++report.hits;
        return true;
    }
};
} // namespace vr
