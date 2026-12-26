#pragma once
#include "../src/LiveSwitch.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vr::switches {
inline LiveSwitch compactHistory{"compact-history",false};
inline LiveSwitch shareHistory{"share-history",false};
inline LiveSwitch sharePages{"share-pages",false};
inline LiveSwitch shareAngles{"share-angles",false};
inline LiveSwitch releaseViewLights{"release-view-lights",false};
inline LiveSwitch spanHistory{"span-history",false};
}

namespace vr::scenery {
// A price list, never an owner. The primary pays the original packet cost.
// After removing actors and transient effects a view may return the prices
// of unused PS textures and private vertex pages. Shared owners pay the
// maximum charge for a given allocation exactly once. No estimates from
// dimensions or similarity of contents. All unknown resources keep their
// full cost, as do index buffers, instance records and constant pages.
class HistoryResources {
    struct Entry {
        uintptr_t id;
        size_t bytes;
        bool live{},kept{};
#ifdef GW2VR_RIG
        bool page{};
#endif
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
    // A price is shareable only if a live call owns this exact resource. A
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
#ifdef GW2VR_RIG
    void selectPage(const void* view) noexcept {
        if(auto p=lookup(view)) {p->kept=true;p->page=true;}
    }
    // Price each kept owner once. Resolve only primary sharing, before
    // other orientations compete for the same objects. Never emit IDs.
    template<class Report> void measure(const HistoryResources& active,
            const std::array<const void*,3>& lights,Report& r) const noexcept {
        size_t i=0;
        for(const auto& e:entries_) if(e.kept) {
            while(i<active.entries_.size() && active.entries_[i].id<e.id) ++i;
            size_t bytes=e.bytes;
            if(i<active.entries_.size()) {
                const auto& p=active.entries_[i];
                if(p.id==e.id && p.live && e.live) bytes-=std::min(bytes,p.bytes);
            }
            if(e.page) r.page+=bytes;
            else if(std::find(lights.begin(),lights.end(),reinterpret_cast<const void*>(e.id))!=lights.end())
                r.light+=bytes;
            else r.texture+=bytes;
        }
    }
#endif
    static constexpr size_t maxAngles=7;
    using Reserved=std::array<const HistoryResources*,maxAngles>;
    size_t marginal(size_t full,const HistoryResources& primary,const Reserved& other={}) const noexcept {
        if(!sealed_ || !primary.sealed_) return full;
        size_t cost=full;
        // Each sorted price list is visited at most once. No allocations,
        // COM queries or GPU commands during the handoff between scenes.
        std::array<size_t,maxAngles+1> cursor{};
        for(const auto& e:entries_) if(e.kept && e.live) {
            auto charge=[&](const HistoryResources& owner,size_t& p) {
                const auto& table=owner.entries_;
                while(p<table.size() && table[p].id<e.id) ++p;
                if(p==table.size() || table[p].id!=e.id || !table[p].live) return size_t(0);
                return table[p].bytes;
            };
            size_t covered=charge(primary,cursor[0]);
            for(size_t i=0;i<other.size() && other[i] && covered<e.bytes;++i)
                covered=std::max(covered,charge(*other[i],cursor[i+1]));
            const auto rebate=std::min(e.bytes,covered);
            if(rebate>cost) return full;
            cost-=rebate;
        }
        return cost;
    }
};
}
