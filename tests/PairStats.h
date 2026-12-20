#pragma once
#include "ConeOverlap.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <ostream>

// One entry per completed Geometry pair, even if the source scene was reused.
// The display thread only publishes a small value. Aggregate on the journal
// thread and never persist a pose, a position, a mouse event or a binding.
namespace vr::ledger {
class PairStats {
    using Activity=ConeOverlap::Activity;
    static constexpr unsigned capacity=4096;
    struct Pair {
        uint64_t at;
        unsigned sequence,age,angle,nearField,farField,centre;
        Activity mode;
    };
    std::array<Pair,capacity> data_{};
    std::atomic<unsigned> head_{},tail_{},lost_{};
    std::atomic<uint64_t> state_{};
    // Only the writer owns the previous-pair state.
    uint64_t last_{},shortfall_{};
    unsigned lastPacket_{};
    bool narrow_{};

    static constexpr unsigned angleBins[]{10,20,30,40,50,60,70,80,90,100,120,150,200,300,450,600,900,1800};
    static constexpr unsigned ageBins[]{16,25,33,50,67,83,100,133,166,200,250,333,500,1000,60000};
    struct Summary {
        uint64_t pairs{},fresh{},age{},angle{},close{},farField{},centre{},below95{},below50{};
        uint64_t maxAge{},maxAngle{},worstMs{};
        std::array<unsigned,std::size(angleBins)> angles{};
        std::array<unsigned,std::size(ageBins)> ages{};
    };
public:
    // One producer for each channel. No spin or wait on either thread.
    void activity(uint64_t now,Activity mode) noexcept {
        state_.store((now<<8) | uint8_t(mode),std::memory_order_relaxed);
    }
    void submit(uint64_t now,uint64_t taken,unsigned packet,ConeOverlap::Reading r) noexcept {
        if(!packet || !taken || now<taken || !r.central()) return;
        const auto at=head_.load(std::memory_order_relaxed);
        if(at-tail_.load(std::memory_order_acquire)>=capacity) {
            lost_.fetch_add(1,std::memory_order_relaxed);
            return;
        }
        const uint64_t mark=state_.load(std::memory_order_relaxed);
        Activity active{};
        // A later game tick may have started while these eyes were being
        // rendered. Use a recent controller sample only, never stale state.
        if((mark>>8)<=now && now-(mark>>8)<=150 && (mark&255u)<unsigned(Activity::Count))
            active=Activity(mark&255u);
        data_[at%capacity]={now,packet,unsigned(std::min<uint64_t>(now-taken,60000)),
            unsigned(std::lround(r.angle*572.957795)),unsigned(std::lround(r.close*1000)),
            unsigned(std::lround(r.distant*1000)),unsigned(std::lround(r.centre*1000)),active};
        head_.store(at+1,std::memory_order_release);
    }
    unsigned write(std::ostream& out) {
        std::array<Summary,unsigned(Activity::Count)> groups{};
        auto i=tail_.load(std::memory_order_relaxed);
        const auto end=head_.load(std::memory_order_acquire);
        while(i!=end) {
            const auto& p=data_[i++%capacity];
            auto& s=groups[unsigned(p.mode)];
            const bool consecutive=last_ && p.at>=last_ && p.at-last_<=250;
            ++s.pairs;
            s.fresh+=!consecutive || p.sequence!=lastPacket_;
            s.age+=p.age;s.angle+=p.angle;s.close+=p.nearField;s.farField+=p.farField;s.centre+=p.centre;
            s.below95+=p.centre<950;
            s.below50+=p.centre<500;
            if(p.centre<950 && consecutive && narrow_) shortfall_+=p.at-last_;
            else shortfall_=0;
            s.worstMs=std::max(s.worstMs,shortfall_);
            s.maxAge=std::max<uint64_t>(s.maxAge,p.age);
            s.maxAngle=std::max<uint64_t>(s.maxAngle,p.angle);
            ++s.angles[std::lower_bound(std::begin(angleBins),std::end(angleBins),p.angle)-std::begin(angleBins)];
            ++s.ages[std::lower_bound(std::begin(ageBins),std::end(ageBins),p.age)-std::begin(ageBins)];
            last_=p.at;lastPacket_=p.sequence;narrow_=p.centre<950;
        }
        tail_.store(end,std::memory_order_release);
        unsigned rows=0;
        for(unsigned group=0;group<groups.size();++group) {
            const auto& s=groups[group];
            if(!s.pairs) continue;
            out<<"P\t"<<group<<'\t'<<s.pairs<<'\t'<<s.fresh<<'\t'<<s.age<<'\t'<<s.angle
               <<'\t'<<s.close<<'\t'<<s.farField<<'\t'<<s.centre<<'\t'<<s.below95<<'\t'<<s.below50
               <<'\t'<<s.maxAge<<'\t'<<s.maxAngle<<'\t'<<s.worstMs;
            for(auto n:s.angles) out<<'\t'<<n;
            for(auto n:s.ages) out<<'\t'<<n;
            out<<'\n';
            ++rows;
        }
        const auto missed=lost_.exchange(0);
        if(missed) out<<"Y\t"<<missed<<'\n';
        return rows+unsigned(missed!=0);
    }
};
} // namespace vr::ledger
