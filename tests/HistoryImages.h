#pragma once
#include "../src/LiveSwitch.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vr::switches {
inline LiveSwitch compactHistory{"compact-history",false};
inline LiveSwitch shareHistory{"share-history",false};
}

namespace vr::scenery {
// A price list, never an owner. The primary pays the original packet cost.
// After removing actors and transient effects a view may return the prices
// of unused PS textures, then pay only for views the current primary does
// not already own. No estimates from dimensions or similarity of pixels.
// Geometry, constant pages and all unknown resources keep their full cost.
class HistoryImages {
    struct Entry {
        uintptr_t id;
        size_t bytes;
        bool live{},kept{};
    };
    std::vector<Entry> entries_;
    bool enabled_{},sealed_{};
    size_t priced_{};
    auto find(uintptr_t id) const noexcept {
        return std::lower_bound(entries_.begin(),entries_.end(),id,
            [](const Entry& e,uintptr_t value){return e.id<value;});
    }
    Entry* lookup(const void* view) noexcept {
        if(!sealed_ || !view) return nullptr;
        const auto id=reinterpret_cast<uintptr_t>(view);
        const auto it=find(id);
        return it!=entries_.end() && it->id==id ? &entries_[it-entries_.cbegin()] : nullptr;
    }
public:
    static constexpr size_t limit=8192;
    void begin(bool enabled) noexcept {
        enabled_=enabled;
        sealed_=false;
        priced_=0;
        entries_.clear();
    }
    // Called only while importing. Failure always falls back to charging
    // the original packet, with all block and light leases intact.
    void note(const void* view,size_t bytes) noexcept {
        if(!enabled_) return;
        if(!view || !bytes || sealed_ || entries_.size()==limit || bytes>SIZE_MAX-priced_) {
            begin(false);
            return;
        }
        try {
            entries_.push_back({reinterpret_cast<uintptr_t>(view),bytes});
            priced_+=bytes;
        } catch(...) {begin(false);}
    }
    bool seal(size_t payload) noexcept {
        if(!enabled_ || priced_>payload || entries_.empty()) {
            begin(false);
            return false;
        }
        // An aliased slot can have several charges. Return at most one.
        std::sort(entries_.begin(),entries_.end(),[](const Entry& a,const Entry& b){
            return a.id!=b.id ? a.id<b.id : a.bytes>b.bytes;
        });
        entries_.erase(std::unique(entries_.begin(),entries_.end(),
            [](const Entry& a,const Entry& b){return a.id==b.id;}),entries_.end());
        sealed_=true;
        return true;
    }
    bool ready() const noexcept {return sealed_;}
    // A price is shareable only if a live call owns this very SRV. A
    // failed preparation may leave a price without a corresponding call.
    void own(const void* view) noexcept {if(auto p=lookup(view)) p->live=true;}
    void resetSelection() noexcept {for(auto& e:entries_) e.kept=false;}
    void select(const void* view) noexcept {if(auto p=lookup(view)) p->kept=true;}
    bool unused(const void* view) noexcept {
        auto p=lookup(view);
        return p && !p->kept;
    }
    size_t standalone(size_t gross) const noexcept {
        if(!sealed_ || priced_>gross) return gross;
        for(const auto& e:entries_) if(!e.kept) gross-=e.bytes;
        return gross;
    }
    void trim() noexcept {
        entries_.erase(std::remove_if(entries_.begin(),entries_.end(),
            [](const Entry& e){return !e.kept;}),entries_.end());
        priced_=0;
        for(const auto& e:entries_) priced_+=e.bytes;
    }
    // Recompute this discount every time the primary changes. Never store
    // a price relative to an earlier primary on a keyframe.
    size_t marginal(size_t full,const HistoryImages& primary) const noexcept {
        if(!sealed_ || !primary.sealed_) return full;
        size_t cost=full;
        auto p=primary.entries_.begin();
        for(const auto& e:entries_) if(e.kept && e.live) {
            while(p!=primary.entries_.end() && p->id<e.id) ++p;
            if(p==primary.entries_.end()) break;
            if(p->id==e.id && p->live) {
                const auto rebate=std::min(e.bytes,p->bytes);
                if(rebate>cost) return full;
                cost-=rebate;
            }
        }
        return cost;
    }
};
}
