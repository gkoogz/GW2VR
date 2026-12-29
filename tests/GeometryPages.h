#pragma once
#include "Snapshot.h"
#include "DrawShape.h"
#include "StagePool.h"
#include "GpuStreams.h"
#include "MeshResidency.h"
#include <algorithm>
#include <cstdint>
#include <emmintrin.h>
#include <vector>

namespace vr {
// Pack the three non-constant input streams in submission order. Every draw
// gets new bytes, including repeated bindings of mutable ring buffers.
// The game thread maps after the fence. A CPU worker can read those bytes
// only until it signals completion. All D3D calls stay on the game thread.
class GeometryPages {
    static constexpr UINT pageSize=2u*1024*1024;
    struct Page {
        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        UINT size{}, used{};
    };
    std::vector<Page> pages_;
    struct View {const uint8_t* data{}; UINT size{};};
    std::vector<View> views_;
    UINT reserved_{},shortCount_{};
    std::unique_ptr<StreamPublisher> publisher_;
    std::shared_ptr<StreamTicket> ticket_;
    bool requestGpu_{},streaming_{};

    // Require no more than SSE2 (Windows x64). Signed min/max after flipping
    // the sign bit preserves the entire unsigned 16-bit domain. End on the
    // last complete vector, so no read can straddle the next stream.
    template<typename T>
    static bool bounds(const T* input,UINT count,uint64_t limit,UINT& low,UINT& high) {
        low=UINT_MAX;
        high=0;
        UINT k=0;
        if constexpr(sizeof(T)==2) {
            if(count>=8) {
                const auto sign=_mm_set1_epi16(-32768);
                auto lo=_mm_set1_epi16(32767),hi=sign;
                for(;k+8<=count;k+=8) {
                    const auto v=_mm_xor_si128(sign,_mm_loadu_si128(reinterpret_cast<const __m128i*>(input+k)));
                    lo=_mm_min_epi16(lo,v);
                    hi=_mm_max_epi16(hi,v);
                }
                alignas(16) uint16_t minLane[8],maxLane[8];
                _mm_store_si128(reinterpret_cast<__m128i*>(minLane),_mm_xor_si128(lo,sign));
                _mm_store_si128(reinterpret_cast<__m128i*>(maxLane),_mm_xor_si128(hi,sign));
                for(UINT lane=0;lane<8;++lane) {
                    low=std::min(low,UINT(minLane[lane]));
                    high=std::max(high,UINT(maxLane[lane]));
                }
            }
        }
        for(;k<count;++k) {
            low=std::min(low,UINT(input[k]));
            high=std::max(high,UINT(input[k]));
        }
        return high>low && high<limit;
    }
public:
    // One shared texture, two tile pools and two linear buffers consume
    // up to 5 x 48 MiB across both devices. The private packet copy uses
    // only the packed extent. An overflowing range still uses staging.
    static constexpr UINT streamCapacity=48u*tiled::rowBytes;
    static_assert(tiled::validCapacity(streamCapacity));
    struct Range {ID3D11Buffer* source{}; UINT first{},bytes{};};
    struct Slice {
        UINT page{},at{},indexSize{},indexBytes{},vertexBytes{},instanceBytes{};
        UINT compactOffset{},low{};
        UINT gpuOffset=UINT_MAX;
        DrawShape shape{};
    };
    struct Stats {UINT maps{},streams{},failures{},payload{},compact{},gpuDraws{},gpuBytes{},gpuPacked{};} stats;

    // Initial WARP calibration still needs vertex bytes. Refresh can instead
    // transport the vertex prefix on the GPU and validate fresh indices on
    // the CPU. Acquire only when the first eligible stream actually arrives.
    void enableGpu(bool enable) { requestGpu_=enable; }
    void sealGpu(ID3D11DeviceContext* ctx) {
        if(!streaming_) return;
        ticket_=publisher_->seal(ctx);
        if(ticket_) stats.gpuPacked=ticket_->bytes;
        else ++stats.failures;
        streaming_=false;
    }
    // Called by the owner of the game context. Never revoke a ticket
    // already handed to the readback worker or the eye renderer.
    void cancelGpu() noexcept {
        if(publisher_) publisher_->cancel();
        streaming_=false;
    }
    void clearGpu() {
        requestGpu_=streaming_=false;
        ticket_.reset();
        publisher_.reset();
    }

    // The worker widens and rebases its private copy after giving up
    // access to the staging bytes and before attempting calibration.
    struct Indices {
        struct Job {UINT draw,offset,count,low;};
        std::vector<uint16_t> compact;
        std::vector<Job> jobs;
        void accept(const Slice& s,UINT draw) {
            if(s.indexSize==2 || s.low)
                jobs.push_back({draw,s.compactOffset,s.indexSize==2?s.indexBytes/2:0,s.low});
        }
        void finish(std::vector<Snapshot>& draws) {
            for(const auto& job:jobs) {
                auto& dst=draws[job.draw].indices;
                if(job.count) {
                    const auto first=compact.data()+job.offset;
                    // Widen and rebase in one vectorizable loop. Bounds
                    // were checked before the staging pages were released.
                    dst.resize(job.count);
                    std::transform(first,first+job.count,dst.begin(),
                                   [low=job.low](uint16_t v){return uint32_t(v)-low;});
                } else if(job.low) for(auto& v:dst) v-=job.low;
            }
            compact.clear();
            jobs.clear();
        }
    };
    // Caller checked source byte ranges against the bound buffer descriptors.
    // The remaining budget includes all pages, alignment gaps and VS constants.
    bool stage(ID3D11DeviceContext* ctx,StagePool& pool,UINT budget,Range ib,UINT indexSize,
               Range vb,Range instances,Slice& s,DrawShape shape={},bool inspectVertices=false) {
        const bool invalidIndex=shape.direct ? indexSize || ib.source || ib.first || ib.bytes || shape.shift :
            !ib.source || !ib.bytes || (indexSize!=2 && indexSize!=4) || ib.bytes%indexSize;
        if(!views_.empty() || invalidIndex || !vb.source || !vb.bytes ||
           (instances.bytes && !instances.source)) return false;
        const auto bytes64=uint64_t(ib.bytes)+vb.bytes+instances.bytes;
        if(bytes64>budget || reserved_>budget) return false;
        if(requestGpu_ && !shape.direct) {
            requestGpu_=false;
            if(!publisher_) publisher_=std::make_unique<StreamPublisher>();
            streaming_=publisher_->begin(ctx,streamCapacity);
        }
        UINT gpuOffset=UINT_MAX;
        // A direct draw has an exact vertex extent and no IB to map.
        // Keep the small contiguous payload in the same page as instances.
        const bool streamed=!inspectVertices && !shape.direct && streaming_ && !(vb.first%4) && !(vb.bytes%4) &&
            publisher_->append(ctx,vb.source,vb.first,vb.bytes,gpuOffset);
        return append(ctx,pool,budget,ib,indexSize,vb,instances,s,shape,streamed?gpuOffset:UINT_MAX);
    }
    // Only the immutable indexed mesh can live longer than the draw. Stage
    // slot 1 at every invocation, even when a ring buffer is rebound.
    bool stageInstances(ID3D11DeviceContext* ctx,StagePool& pool,UINT budget,Range instances,Slice& s) {
        if(!ctx || !views_.empty() || !instances.source || !instances.bytes ||
           instances.first>UINT_MAX-instances.bytes || instances.bytes>budget || reserved_>budget) return false;
        return append(ctx,pool,budget,{},0,{},instances,s,{},UINT_MAX);
    }
private:
    bool append(ID3D11DeviceContext* ctx,StagePool& pool,UINT budget,Range ib,UINT indexSize,
                Range vb,Range instances,Slice& s,DrawShape shape,UINT gpuOffset) {
        const bool streamed=gpuOffset!=UINT_MAX;
        const auto bytes=ib.bytes+(streamed?0:vb.bytes)+instances.bytes;
        // Preserve natural IB alignment even with an odd vertex stride.
        auto at=pages_.empty()?0u:((pages_.back().used+15u)&~15u);
        if(pages_.empty() || uint64_t(at)+bytes>pages_.back().size) {
            if(bytes>budget-reserved_) return false;
            Microsoft::WRL::ComPtr<ID3D11Device> dev;
            ctx->GetDevice(&dev);
            Page page;
            page.size=std::min(budget-reserved_,std::max(pageSize,bytes));
            if(!pool.buffer(dev.Get(),page.size,page.buffer)) return false;
            pages_.push_back(std::move(page));
            reserved_+=pages_.back().size;
            at=0;
        }
        auto& page=pages_.back();
        s={UINT(pages_.size()-1),at,indexSize,ib.bytes,vb.bytes,instances.bytes};
        s.shape=shape;
        if(streamed) {
            s.gpuOffset=gpuOffset;
            vb.bytes=0;
            ++stats.streams;
        }
        for(auto r:{ib,vb,instances}) if(r.bytes) {
            const D3D11_BOX box{r.first,0,0,r.first+r.bytes,1,1};
            ctx->CopySubresourceRegion(page.buffer.Get(),0,at,0,0,r.source,0,&box);
            at+=r.bytes;
            ++stats.streams;
        }
        page.used=at;
        if(indexSize==2) shortCount_+=ib.bytes/2;
        return true;
    }

public:
    // An individual page can contain hundreds of unrelated draws. A busy
    // page in the primary scene must not look like a hundred objects vanished.
    // Return every borrowed view before deferring, retaining the checkouts
    // (including the original bytes) until the next producer callback.
    template<class Context> bool mapReady(Context* ctx,bool deferBusy=true) {
        if(!views_.empty()) return true;
        views_.resize(pages_.size());
        for(size_t i=0;i<pages_.size();++i) {
            auto& page=pages_[i];
            ++stats.maps;
            D3D11_MAPPED_SUBRESOURCE m{};
            const auto hr=ctx->Map(page.buffer.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING && deferBusy) {
                for(size_t j=0;j<i;++j) if(views_[j].data)
                    ctx->Unmap(pages_[j].buffer.Get(),0);
                views_.clear();
                return false;
            }
            if(FAILED(hr)) {
                ++stats.failures;
                continue;
            }
            views_[i]={static_cast<const uint8_t*>(m.pData),page.used};
        }
        return true;
    }
    // Optional independent captures have no continuation after this call.
    void map(ID3D11DeviceContext* ctx) {mapReady(ctx,false);}
    // A short-lived view for checking the streamed part of the player
    // before the CPU worker takes over. Use only on the producer, while
    // mapped. No staging pointer belongs to an animation packet.
    template<class F> void inspect(const Slice& s,F&& read) const {
        if(s.page>=views_.size() || s.gpuOffset!=UINT_MAX || s.shape.direct || s.shape.strip ||
           s.shape.shift || s.instanceBytes || !s.vertexBytes ||
           (s.indexSize!=2 && s.indexSize!=4) || !s.indexBytes || s.indexBytes%s.indexSize) return;
        const auto& view=views_[s.page];
        if(!view.data || uint64_t(s.at)+s.indexBytes+s.vertexBytes>view.size) return;
        const auto* indices=view.data+s.at;
        read(indices,indices+s.indexBytes,s.indexBytes,s.indexSize,s.vertexBytes);
    }
    // Worker only. No COM access or context calls. Invalid snapshots are
    // removed in submission order, before assigning any destination indices.
    UINT resolve(std::vector<Snapshot>& draws,const std::vector<Slice>& slices,Indices& indices) {
        indices.compact.clear();
        indices.jobs.clear();
        indices.compact.reserve(shortCount_);
        indices.jobs.reserve(draws.size());
        size_t accepted=0;
        for(size_t d=0;d<draws.size() && d<slices.size();++d) {
            auto s=slices[d];
            auto& out=draws[d];
            if(out.reuseMesh) {
                if(!out.meshRange || !out.meshRange->ready.load(std::memory_order_acquire) ||
                   !out.meshRange->vertex || out.meshRange->bytes!=out.vbBytes ||
                   out.meshRange->offset!=out.vbOffset || !out.meshRange->topology || out.meshRange->topology->values.empty() ||
                   out.meshRange->topology->stride!=out.stride || out.borrowed || !out.indices.empty() ||
                   out.streamedVB || out.splitVertices || out.singlePlacement ||
                   s.indexBytes || s.indexSize || s.vertexBytes || s.gpuOffset!=UINT_MAX ||
                   !out.instanceCount || (!out.instanceStride && out.instanceCount!=1) ||
                   s.instanceBytes!=uint64_t(out.instanceStride)*out.instanceCount) continue;
                if(s.instanceBytes) {
                    if(s.page>=views_.size() || s.instanceBytes>(8u<<20) || out.instanceStride>256) continue;
                    const auto& view=views_[s.page];
                    if(!view.data || uint64_t(s.at)+s.instanceBytes>view.size) continue;
                    out.instances.assign(view.data+s.at,view.data+s.at+s.instanceBytes);
                    if(!out.validInputRows()) continue;
                    stats.payload+=s.instanceBytes;
                }
                out.borrowed=out.meshRange->topology;
                if(d!=accepted) draws[accepted]=std::move(out);
                ++accepted;
                continue;
            }
            const bool badIndex=s.shape.direct ? s.indexBytes || s.indexSize || s.gpuOffset!=UINT_MAX :
                (s.indexSize!=2 && s.indexSize!=4) || s.indexBytes%s.indexSize || s.at%s.indexSize;
            if(!out.stride || s.page>=views_.size() || badIndex) continue;
            const auto view=views_[s.page];
            const bool streamed=s.gpuOffset!=UINT_MAX;
            const auto cpuVertexBytes=streamed?0u:s.vertexBytes;
            if(!view.data || uint64_t(s.at)+s.indexBytes+cpuVertexBytes+s.instanceBytes>view.size) continue;
            if(streamed && (!ticket_ || ticket_->state!=StreamTicket::fresh ||
               uint64_t(s.gpuOffset)+s.vertexBytes>ticket_->bytes)) continue;
            const auto src=view.data+s.at;
            const auto limit=s.vertexBytes/out.stride;
            if(out.splitVertices && (!out.instanceStride || out.instanceCount!=1 ||
               s.vertexBytes%out.stride || s.instanceBytes!=uint64_t(limit)*out.instanceStride)) continue;
            const auto count=s.shape.direct?limit:s.indexBytes/s.indexSize;
            UINT high{};
            stats.payload+=s.indexBytes;
            // For an indexed list the negative base is a constant shift.
            // Validate the raw extrema once in the original index space.
            // Only vertex addressing needs the shifted extrema: rebasing
            // removes the shift from every triangle (i-S)-(min-S)=i-min.
            const UINT shift=s.shape.strip || s.shape.direct ? 0u : s.shape.shift;
            if(shift && (!s.shape.valid(count) || limit<3)) continue;
            const auto end=uint64_t(limit)+shift;
            if(s.shape.strip || s.shape.direct) {
                const bool valid=s.indexSize==2 ?
                    s.shape.normalize(reinterpret_cast<const uint16_t*>(src),count,limit,out.indices,s.low,high) :
                    s.shape.normalize(reinterpret_cast<const uint32_t*>(src),count,limit,out.indices,s.low,high);
                if(!valid) continue;
                // Already 32 bit, still apply the common low-index rebase.
                s.indexSize=4;
            } else if(s.indexSize==2) {
                const auto input=reinterpret_cast<const uint16_t*>(src);
                s.compactOffset=UINT(indices.compact.size());
                indices.compact.insert(indices.compact.end(),input,input+count);
                if(!bounds(indices.compact.data()+s.compactOffset,count,end,s.low,high)) continue;
            } else {
                const auto input=reinterpret_cast<const uint32_t*>(src);
                out.indices.assign(input,input+count);
                if(!bounds(out.indices.data(),count,end,s.low,high)) continue;
            }
            if(s.low<shift) continue;
            const UINT low=s.low-shift;
            high-=shift;
            const auto vb=src+s.indexBytes;
            if(streamed) {
                out.streamedVB=ticket_;
                out.vbOffset=s.gpuOffset+low*out.stride;
                out.vbBytes=(high+1-low)*out.stride;
                ++stats.gpuDraws;
                stats.gpuBytes+=out.vbBytes;
            } else out.vb.assign(vb+low*out.stride,vb+(high+1)*out.stride);
            if(s.instanceBytes) {
                const auto instance=vb+cpuVertexBytes;
                if(out.splitVertices) {
                    // The same index selects both attributes. Do this on
                    // the worker after validating every referenced row.
                    out.instances.assign(instance+low*out.instanceStride,instance+(high+1)*out.instanceStride);
                } else out.instances.assign(instance,instance+s.instanceBytes);
            }
            stats.payload+=UINT(out.vb.size())+s.instanceBytes;
            indices.accept(s,UINT(accepted));
            if(d!=accepted) draws[accepted]=std::move(out);
            ++accepted;
        }
        stats.compact=UINT(indices.compact.size());
        const auto rejected=UINT(draws.size()-accepted);
        draws.resize(accepted);
        return rejected;
    }
    // Game thread, only after the CPU reader has surrendered all views.
    void unmap(ID3D11DeviceContext* ctx,StagePool& pool) noexcept {
        for(size_t i=0;i<views_.size();++i) if(views_[i].data) {
            auto& buffer=pages_[i].buffer;
            ctx->Unmap(buffer.Get(),0);
            try { pool.recycle(buffer); } catch(...) { buffer.Reset(); }
        }
        views_.clear();
        pages_.clear();
    }
    void reset() {
        if(!views_.empty()) return;
        if(publisher_) publisher_->cancel();
        ticket_.reset();
        requestGpu_=streaming_=false;
        pages_.clear();
        reserved_=shortCount_=0;
        stats={};
    }
};
} // namespace vr
