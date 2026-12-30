#pragma once
#include "Snapshot.h"
#include "GpuStreams.h"
#include <unordered_map>
#include <unordered_set>

namespace vr {
// Vertex pages here are ordinary private buffers, detached from the
// producer's shared transfer slots. Their contents cannot change again.
// A resident range can only replace an identical, current game draw's
// immutable mesh. All of its uniforms and visibility are still sampled.
struct MeshRange {
    Microsoft::WRL::ComPtr<ID3D11Buffer> vertex;
    std::shared_ptr<const VerifiedIndices> topology;
    UINT offset{},bytes{},pageBytes{};
    std::atomic<bool> ready{};
    // Producer-only. All keys for this range have the same immutable
    // buffers, offsets, index format and count, stride and vertex bound.
    // The attribute offset can still differ between input layouts. Store
    // only the index set, never the shader binding or any pose values.
    unsigned jointOffset{},jointSet{};

    // Sole writer on the eye device during import. Publication is optional.
    void publish(const Snapshot& s,ID3D11Buffer* page,const std::shared_ptr<StreamTicket>& ticket) noexcept {
        if(ready.load(std::memory_order_relaxed) || !page || !ticket || s.streamedVB!=ticket ||
           ticket->state!=StreamTicket::done || !s.stride || !s.vbBytes || s.vbBytes%s.stride ||
           uint64_t(s.vbOffset)+s.vbBytes>ticket->bytes || s.borrowed || s.indices.empty() || s.indices.size()%3) return;
        const auto high=*std::max_element(s.indices.begin(),s.indices.end());
        if(high>=s.vbBytes/s.stride) return;
        try {
            auto list=std::make_shared<VerifiedIndices>();
            list->values=s.indices;list->last=high;list->stride=s.stride;
            topology=std::move(list);
        } catch(...) {return;}
        vertex=page;offset=s.vbOffset;bytes=s.vbBytes;pageBytes=ticket->bytes;
        ready.store(true,std::memory_order_release);
    }
};

// Each bank is seeded from exactly one capture. Keep the same two-page
// upper bound even during a fast turn. A clock may retire unused data,
// but must never force a synchronous reload of a still-visible page.
class MeshResidency {
    struct Key {
        ID3D11Buffer* vb{};
        ID3D11Buffer* ib{};
        UINT vertex{},index{},count{},stride{},indexSize{},prefix{};
        bool operator==(const Key& b) const noexcept {
            return vb==b.vb && ib==b.ib && vertex==b.vertex && index==b.index &&
                   count==b.count && stride==b.stride && indexSize==b.indexSize && prefix==b.prefix;
        }
    };
    struct Hash {
        size_t operator()(const Key& k) const noexcept {
            return (size_t(k.vb)>>4) ^ (size_t(k.ib)<<3) ^ size_t(k.count)*293 ^
                   k.vertex ^ (k.index<<7);
        }
    };
    struct Bank {
        unsigned sequence{},lastHit{};
        size_t saved{},recent{};
        // Hold original immutable buffers to prevent address recycling.
        std::unordered_map<Key,std::shared_ptr<MeshRange>,Hash> ranges;
        std::unordered_map<ID3D11Buffer*,Microsoft::WRL::ComPtr<ID3D11Buffer>> held;
        size_t bytes{},indexBytes{};
        void clear(unsigned id=0) noexcept {
            sequence=lastHit=id;ranges.clear();held.clear();bytes=indexBytes=saved=recent=0;
        }
        void finish(unsigned now) noexcept {
            // A short history prevents a one-frame occluder from evicting
            // the most useful bank. Count bytes avoided, not object age.
            if(saved) lastHit=now;
            else if(sequence && now-lastHit>=48) {clear();return;}
            recent=recent-recent/4+saved;
            saved=0;
        }
        std::shared_ptr<MeshRange> lookup(const Key& key) const noexcept {
            auto it=ranges.find(key);
            return it!=ranges.end() && it->second->ready.load(std::memory_order_acquire) ?
                it->second:nullptr;
        }
        void prepare(const Key& key,UINT vBytes,UINT iBytes,Snapshot& draw) {
            if(auto it=ranges.find(key);it!=ranges.end()) {draw.meshRange=it->second;return;}
            const size_t charge=(!held.count(key.vb)?size_t(vBytes):0)+(!held.count(key.ib)?size_t(iBytes):0);
            const size_t indices=size_t(key.count)*4;
            if(ranges.size()>=1200 || bytes+charge>(128u<<20) || indexBytes+indices>(8u<<20)) return;
            bytes+=charge;indexBytes+=indices;
            held.try_emplace(key.vb,key.vb);
            held.try_emplace(key.ib,key.ib);
            draw.meshRange=ranges.emplace(key,std::make_shared<MeshRange>()).first->second;
        }
    };
    Bank first_,second_;
    Bank* seed_{};
    unsigned sequence_{},lastSeed_{};
    size_t misses_{};
    bool timed_{};
public:
    struct Report {
        unsigned draws{},reused{};
        size_t requested{},saved{};
    } report;
    void clear() noexcept {
        first_.clear();second_.clear();seed_=nullptr;
        sequence_=lastSeed_=0;misses_=0;report={};
    }
    // `clock` replaces the scene count as the age of a bank when scenes
    // overlap. Otherwise a higher rate would only refresh them sooner.
    void start(unsigned sequence,bool active,unsigned clock=0) noexcept {
        if(!active || !sequence) {clear();return;}
        if(sequence!=sequence_+1 || timed_!=(clock!=0)) clear();
        sequence_=sequence;timed_=clock!=0;
        if(timed_) sequence=clock;
        seed_=nullptr;
        first_.finish(sequence);
        second_.finish(sequence);
        if(!first_.sequence && !second_.sequence) seed_=&first_;
        else if(misses_>(1u<<20) && sequence-lastSeed_>=4) {
            // Prefer an empty bank. Otherwise only displace a bank if
            // replacing it is likely to save more than it costs to lose.
            if(!first_.sequence) seed_=&first_;
            else if(!second_.sequence) seed_=&second_;
            else {
                auto& colder=first_.recent<second_.recent?first_:second_;
                if(misses_>colder.recent/4) seed_=&colder;
            }
        }
        if(seed_) {seed_->clear(sequence);lastSeed_=sequence;}
        report={};misses_=0;
    }
    bool acquire(Snapshot& draw,ID3D11Buffer* vb,const D3D11_BUFFER_DESC& v,UINT vertex,UINT prefix,
                 ID3D11Buffer* ib,const D3D11_BUFFER_DESC& i,UINT index,UINT indexSize,UINT count,bool livePlacements=false) noexcept {
        if(!sequence_ || !vb || !ib || v.Usage!=D3D11_USAGE_IMMUTABLE || i.Usage!=D3D11_USAGE_IMMUTABLE ||
           !draw.stride || draw.surfaceOnly || draw.overlay!=OverlayBlend::None || draw.vertexSample ||
           draw.splitVertices || draw.singlePlacement || !draw.instanceCount ||
           (draw.instanceStride ? (!livePlacements || draw.instanceStride>256 ||
               uint64_t(draw.instanceStride)*draw.instanceCount>(8u<<20)) : draw.instanceCount!=1) ||
           (indexSize!=2 && indexSize!=4) || !count || count%3 || !prefix ||
           uint64_t(vertex)+prefix>v.ByteWidth || uint64_t(index)+uint64_t(count)*indexSize>i.ByteWidth) return false;
        const Key key{vb,ib,vertex,index,count,draw.stride,indexSize,prefix};
        ++report.draws;
        const size_t bytes=size_t(prefix)+size_t(count)*indexSize;
        report.requested+=bytes;
        auto* bank=&first_;
        auto range=bank->lookup(key);
        if(!range) {bank=&second_;range=bank->lookup(key);}
        if(range && range->bytes<=prefix && range->topology && range->topology->values.size()==count &&
           range->topology->stride==draw.stride) {
            draw.vbOffset=range->offset;draw.vbBytes=range->bytes;
            draw.meshRange=std::move(range);draw.reuseMesh=true;
            ++report.reused;report.saved+=bytes;bank->saved+=bytes;
            return true;
        }
        misses_+=bytes;
        if(seed_) try {seed_->prepare(key,v.ByteWidth,i.ByteWidth,draw);} catch(...) {}
        return false;
    }
};
} // namespace vr
