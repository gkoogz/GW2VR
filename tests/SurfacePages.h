#pragma once
#include "Snapshot.h"
#include "SurfaceMesh.h"
#include <d3d11_1.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace vr {
// Keep position and material constants together. D3D11.1 offsets are in
// 16-byte registers and must start and end on 256-byte boundaries. Slots
// are VS b0 followed by PS b0..3. Empty slots remain explicitly unbound.
struct ConstantRanges {UINT first[5]{},count[5]{};};

class ConstantPage {
    struct Entry {size_t bytes,offset;};
    std::unordered_multimap<uint64_t,Entry> locations_;
    std::vector<uint8_t> store_;
    size_t limit_;
    std::vector<uint8_t>* scratch_{};
public:
    // Borrow scratch only while assembling one set of immutable constants.
    // The D3D buffer owns its own data after CreateBuffer returns. Clear all
    // row offsets and bytes even if assembly throws or the upload fails.
    static constexpr size_t reuseLimit=8ull<<20;
    explicit ConstantPage(size_t limit,std::vector<uint8_t>* scratch=nullptr):
            limit_(limit),scratch_(scratch) {
        if(scratch_) {scratch_->clear();store_.swap(*scratch_);}
    }
    ConstantPage(const ConstantPage&)=delete;
    ConstantPage& operator=(const ConstantPage&)=delete;
    ~ConstantPage() {
        if(scratch_ && store_.capacity()<=reuseLimit) {
            store_.clear();
            store_.swap(*scratch_);
        }
    }
    size_t bytes() const {return store_.size();}
    size_t unique() const {return locations_.size();}
    bool add(const std::vector<uint8_t>& data,ConstantRanges& row,UINT slot) {
        const auto n=data.size();
        if(!n || n>65536 || (n&15) || slot>=5) return false;
        const auto padded=(n+255u)&~size_t(255);
        uint64_t key=n;
        // A hash narrows the search. Sharing always requires identical
        // bytes, even across intervening draws with a colliding signature.
        for(size_t i=0;i<16;++i) key=key*131+data[i*(n-1)/15];
        auto range=locations_.equal_range(key);
        for(auto it=range.first;it!=range.second;++it) {
            const auto& e=it->second;
            if(e.bytes==n && !std::memcmp(store_.data()+e.offset,data.data(),n)) {
                row.first[slot]=UINT(e.offset/16);
                row.count[slot]=UINT(padded/16);
                return true;
            }
        }
        const size_t offset=store_.size();
        if(offset+padded>limit_) return false;
        store_.insert(store_.end(),data.begin(),data.end());
        store_.resize(offset+padded,0);
        locations_.emplace(key,Entry{n,offset});
        row.first[slot]=UINT(offset/16);
        row.count[slot]=UINT(padded/16);
        return true;
    }
    bool material(const Snapshot& s,ConstantRanges& row) {
        if(!s.material || !s.material->program) return true;
        for(UINT i=0;i<4;++i)
            if((s.material->program->constants&(1u<<i)) && !add(s.material->constants[i],row,i+1)) return false;
        return true;
    }
    Microsoft::WRL::ComPtr<ID3D11Buffer> upload(ID3D11Device* device) const {
        Microsoft::WRL::ComPtr<ID3D11Buffer> out;
        if(!device || store_.empty()) return {};
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=UINT(store_.size());d.Usage=D3D11_USAGE_IMMUTABLE;
        d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA init{store_.data(),0,0};
        if(FAILED(device->CreateBuffer(&d,&init,&out))) return {};
        return out;
    }
};

// The builder owns these pages until its future resolves. Source depth
// and the two eyes use the same immutable streams. The source may need
// positions for rows where a pixel shader or texture was unavailable.
// A borrowed input identity is used only while that packet is alive.
class SurfacePages {
    using Buffer=Microsoft::WRL::ComPtr<ID3D11Buffer>;
    const Snapshot* source_{};
    ID3D11Device* device_{};
    template<class T> static Buffer upload(ID3D11Device* device,UINT role,const std::vector<T>& bytes) {
        if(bytes.empty() || bytes.size()>SurfaceLimits::bytes/sizeof(T)) return {};
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=UINT(bytes.size()*sizeof(T));d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=role;
        D3D11_SUBRESOURCE_DATA data{bytes.data(),0,0};
        Buffer out;
        if(FAILED(device->CreateBuffer(&d,&data,&out))) return {};
        return out;
    }
public:
    struct Offset {
        UINT vertices{},instances{},indices{};
        ConstantRanges cb;
        bool complete{};
    };
    Buffer vertices,indices,constants;
    std::vector<Offset> rows;
    size_t geometryBytes{},constantBytes{},constantCount{};
    bool matches(ID3D11Device* device,const std::vector<Snapshot>& draws) const {
        return indices && device_==device && source_==draws.data() && rows.size()==draws.size();
    }
    bool build(ID3D11Device* device,const std::vector<Snapshot>& draws,bool offsetting,bool pixels,
               std::vector<uint8_t>* scratch=nullptr) {
        *this={};
        if(!device || draws.empty() || draws.size()>SurfaceLimits::draws) return false;
        size_t count=0,bytes=0;
        for(const auto& s:draws) {
            if(s.indices.size()>SurfaceLimits::elements-count || s.cb.size()>65536 ||
               s.instances.size()>SurfaceLimits::bytes || s.vb.size()>SurfaceLimits::bytes) return false;
            count+=s.indices.size();
            bytes+=((s.vb.size()+3u)&~size_t(3))+((s.instances.size()+3u)&~size_t(3));
            if(bytes>SurfaceLimits::bytes) return false;
        }
        if(!count) return false;
        std::vector<uint8_t> vb;
        std::vector<uint32_t> ib;
        vb.reserve(bytes);ib.reserve(count);
        auto stream=[&](const std::vector<uint8_t>& src) {
            const auto start=UINT(vb.size());
            vb.insert(vb.end(),src.begin(),src.end());
            vb.resize((vb.size()+3u)&~size_t(3));
            return start;
        };
        ConstantPage packed(SurfaceLimits::bytes,scratch);
        rows.resize(draws.size());
        for(size_t i=0;i<draws.size();++i) {
            const auto& s=draws[i];
            auto& o=rows[i];
            o.indices=UINT(ib.size());
            ib.insert(ib.end(),s.indices.begin(),s.indices.end());
            o.vertices=stream(s.vb);
            o.instances=stream(s.instances);
            // A damaged or oversized material falls back individually.
            // Earlier good rows must never be discarded at a page limit.
            if(offsetting && packed.add(s.cb,o.cb,0) && pixels && packed.material(s,o.cb)) o.complete=true;
        }
        if(!vb.empty() && !(vertices=upload(device,D3D11_BIND_VERTEX_BUFFER,vb))) return false;
        indices=upload(device,D3D11_BIND_INDEX_BUFFER,ib);
        if(!indices) return false;
        if(offsetting && (constants=packed.upload(device))) {
            constantBytes=packed.bytes();constantCount=packed.unique();
        }
        geometryBytes=bytes+count*sizeof(uint32_t);
        source_=draws.data();device_=device;
        return true;
    }
};
} // namespace vr
