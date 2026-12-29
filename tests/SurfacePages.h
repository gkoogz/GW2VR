#pragma once
#include "Snapshot.h"
#include "SurfaceMesh.h"
#ifdef GW2VR_MOTION_AUDIT
#include "PageTraffic.h"
#endif
#include <d3d11_1.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include <emmintrin.h>
#include <unordered_map>

namespace vr {
// Keep position and material constants together. D3D11.1 offsets are in
// 16-byte registers and must start and end on 256-byte boundaries. Slots
// are VS b0 followed by PS b0..3. Empty slots remain explicitly unbound.
struct ConstantRanges {UINT first[5]{},count[5]{};};

class ConstantPage {
    struct Entry {
        size_t bytes,offset;
#ifdef GW2VR_TEST_PIXEL_DELTA
        PixelRef proof; // never trust a recycled address
#endif
    };
#ifdef GW2VR_TEST_PIXEL_DELTA
    size_t packedHits_{};
#endif
    std::unordered_multimap<uint64_t,Entry> locations_;
    std::vector<uint8_t> store_;
    size_t limit_;
    std::vector<uint8_t>* scratch_{};
public:
    // Two otherwise identical objects often differ by a single translation.
    // Sampling a few bytes can put every object in the same bucket, forcing
    // quadratic byte comparisons. Hash every 16-byte register with SSE2.
    // This is a lookup hint only. add() still verifies size and every byte.
    static uint64_t keyFor(const uint8_t* data,size_t n) noexcept {
        const auto mix=[](__m128i h,__m128i row) {
            return _mm_xor_si128(_mm_add_epi64(h,_mm_slli_epi64(h,5)),row);
        };
        const auto load=[data](size_t i) {
            return _mm_loadu_si128(reinterpret_cast<const __m128i*>(data+i));
        };
        // Independent accumulators let the CPU process a cache line at
        // a time without waiting on the preceding row's result.
        auto h=_mm_setzero_si128();
        size_t i=0;
        if(n>=64) {
            auto b=h,c=h,d=h;
            for(;i+64<=n;i+=64) {
                h=mix(h,load(i));b=mix(b,load(i+16));
                c=mix(c,load(i+32));d=mix(d,load(i+48));
            }
            h=mix(mix(mix(h,b),c),d);
        }
        for(;i<n;i+=16) h=mix(h,load(i));
        alignas(16) uint64_t halves[2];
        _mm_store_si128(reinterpret_cast<__m128i*>(halves),h);
        return (halves[0]*0x9e3779b97f4a7c15ull+halves[1])^n;
    }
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
#ifdef GW2VR_TEST_PIXEL_DELTA
        if(packedHits_) pixelDelta.packedHits.fetch_add(packedHits_,std::memory_order_relaxed);
#endif
        if(scratch_ && store_.capacity()<=reuseLimit) {
            store_.clear();
            store_.swap(*scratch_);
        }
    }
    size_t bytes() const {return store_.size();}
#ifdef GW2VR_MOTION_AUDIT
    void observe(bool surface) const noexcept {audit::pageTraffic.observe(surface,store_);}
#endif
    size_t unique() const {return locations_.size();}
    bool add(const std::vector<uint8_t>& data,ConstantRanges& row,UINT slot
#ifdef GW2VR_TEST_PIXEL_DELTA
             ,const PixelRef& proof={}
#endif
             ) {
        const auto n=data.size();
        if(!n || n>65536 || (n&15) || slot>=5) return false;
        const auto padded=(n+255u)&~size_t(255);
#ifdef GW2VR_TEST_PIXEL_DELTA
        if(proof && (slot==0 || &data!=&proof->bytes)) return false;
        const auto key=proof?proof->key:keyFor(data.data(),n);
#else
        const auto key=keyFor(data.data(),n);
#endif
        auto range=locations_.equal_range(key);
        for(auto it=range.first;it!=range.second;++it) {
            auto& e=it->second;
            if(e.bytes!=n) continue;
#ifdef GW2VR_TEST_PIXEL_DELTA
            if(proof && proof==e.proof) ++packedHits_;
            else
#endif
            if(std::memcmp(store_.data()+e.offset,data.data(),n)) continue;
#ifdef GW2VR_TEST_PIXEL_DELTA
            if(proof && !e.proof) e.proof=proof;
#endif
            row.first[slot]=UINT(e.offset/16);
            row.count[slot]=UINT(padded/16);
            return true;
        }
        const size_t offset=store_.size();
        if(offset+padded>limit_) return false;
        store_.insert(store_.end(),data.begin(),data.end());
        store_.resize(offset+padded,0);
        Entry entry{n,offset};
#ifdef GW2VR_TEST_PIXEL_DELTA
        entry.proof=proof;
#endif
        locations_.emplace(key,std::move(entry));
        row.first[slot]=UINT(offset/16);
        row.count[slot]=UINT(padded/16);
        return true;
    }
    bool material(const Snapshot& s,ConstantRanges& row) {
        if(!s.material || !s.material->program) return true;
        for(UINT i=0;i<4;++i) if(s.material->program->constants&(1u<<i)) {
#ifdef GW2VR_TEST_PIXEL_DELTA
            if(!add(s.material->constant(i),row,i+1,s.material->sharedConstants[i])) return false;
#else
            if(!add(s.material->constants[i],row,i+1)) return false;
#endif
        }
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
#ifdef GW2VR_MOTION_AUDIT
            packed.observe(true);
#endif
            constantBytes=packed.bytes();constantCount=packed.unique();
        }
        geometryBytes=bytes+count*sizeof(uint32_t);
        source_=draws.data();device_=device;
        return true;
    }
};
} // namespace vr
