#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace vr {
// Insert-only index for one packed constants page. No draw pointers, no hash
// matches accepted without the caller's exact size/data (or lease) check.
// A successor page may retain capacity via clear(), never entries or leases.
template<class Entry>
class ConstantIndex {
    struct Node {
        std::uint64_t key;
        std::size_t next; // 1-based, zero ends the chain
        Entry value;
    };
    std::vector<Node> entries_;
    std::vector<std::size_t> heads_;

    static std::size_t slot(std::uint64_t key,std::size_t count) noexcept {
        // Constants differing in upper float bits often share all low bits.
        key=(key^(key>>32))*0x9e3779b97f4a7c15ull;
        return std::size_t(key^(key>>32))&(count-1);
    }
    void grow() {
        const auto count=heads_.empty()?8:heads_.size()*2;
        std::vector<std::size_t> heads(count);
        entries_.reserve(count);
        for(std::size_t i=0;i<entries_.size();++i) {
            auto& e=entries_[i];
            auto& head=heads[slot(e.key,count)];
            e.next=head;
            head=i+1;
        }
        heads_.swap(heads);
    }
public:
    std::size_t size() const noexcept {return entries_.size();}
    void clear() noexcept {
        entries_.clear();
        std::fill(heads_.begin(),heads_.end(),0);
    }

    // Use the returned entry before the next insertion or clear.
    template<class Exact>
    Entry* find(std::uint64_t key,Exact exact) {
        if(entries_.empty())return nullptr;
        for(auto i=heads_[slot(key,heads_.size())];i;) {
            auto& node=entries_[i-1];
            if(node.key==key && exact(node.value))return &node.value;
            i=node.next;
        }
        return nullptr;
    }
    void emplace(std::uint64_t key,Entry value) {
        if(entries_.size()==heads_.size())grow();
        auto& head=heads_[slot(key,heads_.size())];
        entries_.push_back({key,head,std::move(value)});
        head=entries_.size();
    }
};
} // namespace vr
