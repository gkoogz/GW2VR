#pragma once
#include "BlockDiff.h"
#include "BlockCounts.h"
#include "BlockTicket.h"
#include "Material.h"
#include "LiveSwitch.h"
#ifdef GW2VR_TEST_WRITES
#include "TextureWrites.h"
#endif
#include <algorithm>
#include <array>
#include <unordered_map>

namespace vr {
// The source pointer is only a search hint. A new version can become
// equivalent to an older one *only* after comparing every compressed
// block of every transferred level. Neither pointer equality nor a
// sampling heuristic can authorize reusing a texture.
struct BlockMarks {
    struct Stamp {
        uintptr_t hint{};
        UINT level{},w{},h{},tail{},x{},y{};
        DXGI_FORMAT format{};
        std::array<TransientImage::MipOrigin,5> mips{};
        uint64_t version{},candidate{};
        UINT bytes{};
#ifdef GW2VR_TEST_WRITES
        SourceRevision proof{};
        bool predicted{};
#endif
        bool fits(const TransientImage& t) const noexcept {
            if(w!=t.w || h!=t.h || tail!=t.tailCount || tail>mips.size() ||
               x!=t.blockX || y!=t.blockY || format!=t.format)return false;
            for(UINT k=0;k<tail;++k)
                if(mips[k].x!=t.blockTail[k].x || mips[k].y!=t.blockTail[k].y)return false;
            return true;
        }
    };
    std::vector<Stamp> stamps;
    std::unordered_map<UINT,UINT> offsets;
    static UINT origin(const TransientImage& t) noexcept {return t.blockX|(t.blockY<<16);}
    static uint64_t version(const TransientImage& t) noexcept {
        if(!t.blocks || !t.blocks->marks)return 0;
        const auto& m=*t.blocks->marks;
        auto found=m.offsets.find(origin(t));
        if(found==m.offsets.end())return 0;
        const auto& stamp=m.stamps[found->second];
        return stamp.fits(t)?stamp.version:0;
    }
};

// Predication also applies to CopySubresourceRegion. A suppressed write
// cannot certify a new version, even if the source itself is immutable.
class BlockCopyPredicate {
    ID3D11DeviceContext* context_{};
    Microsoft::WRL::ComPtr<ID3D11Predicate> held_;
    BOOL value_{};
    bool checked_{};
public:
    explicit BlockCopyPredicate(ID3D11DeviceContext* ctx,bool producer) noexcept {
        const bool lift=bcDelta.unpredicate.load(std::memory_order_relaxed);
        if(!ctx || (!lift && !bcDelta.immutable.load(std::memory_order_relaxed) && !switches::compareBlocks.on()))return;
        ctx->GetPredication(&held_,&value_);
        checked_=true;
        if(!held_)return;
        if(producer)++bcDelta.predicated;
        if(lift) { context_=ctx;ctx->SetPredication(nullptr,FALSE); }
    }
    BlockCopyPredicate(const BlockCopyPredicate&)=delete;
    ~BlockCopyPredicate() {if(context_)context_->SetPredication(held_.Get(),value_);}
    bool safe() const noexcept {return checked_ && (!held_ || context_);}
};

// Producer only. A proof belongs to the physical atlas and expires after
// its next publication. The shelf allocator never overlaps two current
// regions. Keeping the exact immutable texture alive rules out pointer
// reuse, including a resource recreated with the same descriptor.
class ImmutableBlocks {
    struct Entry {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> source;
        BlockMarks::Stamp place;
    };
    std::unordered_map<UINT,Entry> last_,writing_;
    size_t bytes_{};
public:
    void swap(ImmutableBlocks& other) noexcept {
        last_.swap(other.last_);writing_.swap(other.writing_);
        std::swap(bytes_,other.bytes_);
    }
    void clear() noexcept {last_.clear();writing_.clear();bytes_=0;}
    void seal(bool published) noexcept {
        if(published) last_.swap(writing_);
        else last_.clear();
        writing_.clear();bytes_=0;
    }
    bool reuse(ID3D11Texture2D* source,const D3D11_TEXTURE2D_DESC& d,UINT level,
               UINT stride,const TransientImage& t) noexcept {
        if(d.Usage!=D3D11_USAGE_IMMUTABLE)return false;
        const size_t bytes=t.blockBytes();
        ++bcDelta.immutableTiles;bcDelta.immutableBytes+=bytes;
        const auto origin=BlockMarks::origin(t);
        const auto it=last_.find(origin);
        const bool hit=it!=last_.end() && it->second.source.Get()==source &&
            it->second.place.level==level && it->second.place.fits(t);
        // Charge the entire original mip chain, even for a small headset
        // image. Cap both the number of COM references and bytes per set.
        size_t size=0;
        for(UINT i=0;i<d.MipLevels;++i) size+=size_t(stride)*
            std::max(1u,((d.Width>>i)+3)/4)*std::max(1u,((d.Height>>i)+3)/4);
        if(writing_.size()<512 && bytes_+size<=(16u<<20))try {
            writing_.emplace(origin,Entry{source,{0,level,t.w,t.h,t.tailCount,t.blockX,t.blockY,t.format,t.blockTail}});
            bytes_+=size;
        } catch(...) {} // The next frame copies any entry we could not keep.
        if(hit) {++bcDelta.immutableHits;bcDelta.immutableSaved+=bytes;}
        return hit;
    }
};

class BlockDelta {
    static inline std::atomic<uint64_t> counter_{};
    BlockDiff diff_;
    std::shared_ptr<BlockMarks> last_,pending_;
    std::unordered_multimap<uintptr_t,UINT> lookup_;
    std::vector<BlockDiff::Rect> rects_;
    bool failed_{};
public:
    void clear() noexcept {
        failed_=false;
        diff_.reset();
        last_.reset();pending_.reset();lookup_.clear();rects_.clear();
    }
    void record(ID3D11Texture2D* source,UINT level,const TransientImage& image
#ifdef GW2VR_TEST_WRITES
                ,SourceRevision proof={}
#endif
                ) noexcept {
        if(failed_ || !switches::compareBlocks.on())return;
        try {
            if(!pending_)pending_=std::make_shared<BlockMarks>();
            const auto id=UINT(pending_->stamps.size());
            if(id>=BlockTicket::maxBlocks || !pending_->offsets.emplace(BlockMarks::origin(image),id).second) {
                failed_=true;return;
            }
            pending_->stamps.push_back({reinterpret_cast<uintptr_t>(source),level,image.w,image.h,
                image.tailCount,image.blockX,image.blockY,image.format,image.blockTail,
                counter_.fetch_add(1,std::memory_order_relaxed)+1,0,UINT(image.blockBytes())});
#ifdef GW2VR_TEST_WRITES
            pending_->stamps.back().proof=proof;
#endif
        } catch(...) {failed_=true;}
    }
    // Submit once before the normal scene fence and before releasing
    // the shared atlas. A reader that misses this packet will simply
    // have no private copy under the new version on the next import.
    void seal(ID3D11DeviceContext* ctx,ID3D11Texture2D* atlas,BlockTicket& ticket,
              ID3D11Texture2D* preceding=nullptr) noexcept {
        if(!ctx || !pending_ || failed_ || !switches::compareBlocks.on()) {
            if(switches::compareBlocks.on())++bcDelta.rejected;
            clear();return;
        }
        try {
            bcDelta.recorded+=pending_->stamps.size();
            rects_.clear();
            if(last_)for(UINT id=0;id<pending_->stamps.size();++id) {
                auto& now=pending_->stamps[id];
                auto range=lookup_.equal_range(now.hint);
                for(auto it=range.first;it!=range.second;++it) {
                    const auto& before=last_->stamps[it->second];
                    if(before.level!=now.level || before.format!=now.format || before.tail!=now.tail ||
                       before.w!=now.w || before.h!=now.h)continue;
                    now.candidate=before.version;
#ifdef GW2VR_TEST_WRITES
                    now.predicted=now.proof.same(before.proof);
#endif
                    rects_.push_back({now.x,now.y,before.x,before.y,now.w/4,now.h/4,id});
                    for(UINT i=0;i<now.tail;++i) {
                        const auto a=now.mips[i],b=before.mips[i];
                        rects_.push_back({a.x,a.y,b.x,b.y,now.w>>(3+i),now.h>>(3+i),id});
                    }
                    break;
                }
            }
            if(rects_.empty())++bcDelta.seeds;
            const bool ok=preceding ? diff_.submitPair(ctx,atlas,preceding,rects_)
                                    : diff_.submit(ctx,atlas,rects_);
            if(!ok) {++bcDelta.submitFailed;clear();return;}
            if(preceding)++bcDelta.paired;
            ++bcDelta.submitted;
            lookup_.clear();
            for(UINT i=0;i<pending_->stamps.size();++i)
                lookup_.emplace(pending_->stamps[i].hint,i);
            last_=std::move(pending_);
            ticket.marks=last_;
        } catch(...) {clear();}
    }
    void resolve(ID3D11DeviceContext* ctx) noexcept {
        if(!last_ || rects_.empty())return;
        rects_.clear();
        std::array<UINT,BlockTicket::maxBlocks> changed{};
        // Never block the producer. A late read publishes new versions
        // for the entire page, even if it was actually identical.
        bool valid=false;
        try {valid=diff_.poll(ctx,changed);} catch(...) {}
        // submit() already advanced the private snapshot. Keeping the
        // unique new versions lets the next packet compare against it.
        if(!valid) {++bcDelta.late;return;}
        unsigned long long eligible=0,same=0,bytes=0;
        for(size_t i=0;i<last_->stamps.size();++i) {
            auto& stamp=last_->stamps[i];
            if(!stamp.candidate)continue;
            ++eligible;bytes+=stamp.bytes;
#ifdef GW2VR_TEST_WRITES
            if(texture::counts.requested) {
                auto& audit=texture::counts;
                if(stamp.predicted) {
                    ++audit.predicted;
                    if(changed[i])++audit.wrong;
                    else audit.confirmedBytes+=stamp.bytes;
                } else if(changed[i])++audit.changed;
                else ++audit.unknown;
            }
#endif
            if(changed[i]==0) {stamp.version=stamp.candidate;++same;}
        }
        bcDelta.compared+=eligible;bcDelta.unchanged+=same;bcDelta.checkedBytes+=bytes;
    }
};
} // namespace vr
