#pragma once
#include <array>
#include <cstdint>
#include <mutex>
#include <utility>

namespace vr {
// Hands finished eye pairs from the world thread to the headset thread.
//
//   Free -> Drawing -> Sent -> Ready -> Shown -> Resting -> Free
//
// Only the world thread touches the contents of a slot from Drawing to Sent,
// only the headset thread while it is Shown. No graphics call and no wait
// happens under the lock. The GPU side of each step is confirmed by the
// caller before it reports the step: ready() after the pair's own completion
// query, rested() after the query behind the last image that sampled it.
// So neither device ever waits for the other.
template<class Payload,unsigned Count=3>
class PairExchange {
public:
    static constexpr unsigned count=Count;
    enum class State : uint8_t {Free,Drawing,Sent,Ready,Shown,Resting};
    struct Counts {uint64_t drawn{},shown{},skipped{},refused{};};
private:
    mutable std::mutex lock_;
    struct Slot {
        State state=State::Free;
        uint64_t order{};
        Payload data{};
#ifdef GW2VR_TEST_PAIR_TIMELINE
        uint64_t ticket{}; // fence values can include non-presentation milestones
        bool cancelled{};
#endif
    };
    std::array<Slot,Count> slots_;
    uint64_t next_{};
    Counts counts_{};
    bool open_=true;
#ifdef GW2VR_TEST_PAIR_TIMELINE
    uint64_t lastTicket_{},shownThrough_{};
    // The GPU is done writing. A late proof cannot bring a superseded
    // picture back, even after the headset retired the shown slot.
    void complete(Slot& s) noexcept {
        if(open_ && !s.cancelled && s.order>shownThrough_)s.state=State::Ready;
        else {
            s.state=State::Free;
            ++counts_.skipped;
        }
    }
#endif
    bool move(unsigned i,State from,State to) noexcept {
        if(i>=Count || slots_[i].state!=from)return false;
        slots_[i].state=to;
        return true;
    }
public:
    // World thread. An index to draw into, or -1 while all are in use.
    int begin() noexcept {
        std::lock_guard guard(lock_);
        if(!open_)return -1;
        for(unsigned i=0;i<Count;++i)if(move(i,State::Free,State::Drawing)) {
#ifdef GW2VR_TEST_PAIR_TIMELINE
            slots_[i].ticket=0;
            slots_[i].cancelled=false;
#endif
            return int(i);
        }
        ++counts_.refused;
        return -1;
    }
    bool sent(unsigned i) noexcept {
        std::lock_guard guard(lock_);
        if(!move(i,State::Drawing,State::Sent))return false;
        slots_[i].order=++next_;
        ++counts_.drawn;
        return true;
    }
    bool ready(unsigned i) noexcept {
        std::lock_guard guard(lock_);
#ifdef GW2VR_TEST_PAIR_TIMELINE
        // A query identified by slot alone is for the ordinary path.
        if(i>=Count || slots_[i].state!=State::Sent || slots_[i].ticket)return false;
        complete(slots_[i]);
        return true;
#else
        return move(i,State::Sent,open_?State::Ready:State::Free);
#endif
    }
#ifdef GW2VR_TEST_PAIR_TIMELINE
    bool sent(unsigned i,uint64_t ticket) noexcept {
        std::lock_guard guard(lock_);
        if(!ticket || ticket==UINT64_MAX || ticket<=lastTicket_ ||
           !move(i,State::Drawing,State::Sent))return false;
        slots_[i].ticket=lastTicket_=ticket;
        slots_[i].order=++next_;
        ++counts_.drawn;
        return true;
    }
    // Only for an independent completion query of this exact submission.
    bool ready(unsigned i,uint64_t ticket) noexcept {
        std::lock_guard guard(lock_);
        if(!ticket || i>=Count || slots_[i].state!=State::Sent || slots_[i].ticket!=ticket)return false;
        complete(slots_[i]);
        return true;
    }
    // The caller sampled the fence BEFORE entering the exchange. Either
    // thread can publish the same progress. Only Sent slots can advance.
    unsigned readyThrough(uint64_t proof) noexcept {
        if(!proof || proof==UINT64_MAX)return 0;
        std::lock_guard guard(lock_);
        unsigned released=0;
        for(auto& s:slots_)if(s.state==State::Sent && s.ticket && s.ticket<=proof) {
            complete(s);
            ++released;
        }
        return released;
    }
#endif
    // Drawing failed, or the pair must not be shown.
    void drop(unsigned i) noexcept {
        std::lock_guard guard(lock_);
#ifdef GW2VR_TEST_PAIR_TIMELINE
        if(i<Count && slots_[i].state==State::Sent && slots_[i].ticket) {
            slots_[i].cancelled=true; // never overwrite work still on the GPU
            return;
        }
#endif
        if(i<Count && (slots_[i].state==State::Drawing || slots_[i].state==State::Sent))slots_[i].state=State::Free;
    }
    // Headset thread. Moves to the newest finished pair, if there is a newer
    // one than what is shown. Pairs overtaken unseen are free at once.
    // Returns the index to draw from, or -1. old receives the pair that was
    // shown before. It is Resting until rested() confirms the GPU is done.
    int take(int& old) noexcept {
        std::lock_guard guard(lock_);
        old=-1;
        int best=-1,shown=-1;
        for(unsigned i=0;i<Count;++i) {
            if(slots_[i].state==State::Shown)shown=int(i);
            else if(slots_[i].state==State::Ready && (best<0 || slots_[i].order>slots_[best].order))best=int(i);
        }
        if(best<0)return shown;
        for(unsigned i=0;i<Count;++i)if(int(i)!=best && slots_[i].state==State::Ready) {
            slots_[i].state=State::Free;
            ++counts_.skipped;
        }
        if(shown>=0) {slots_[shown].state=State::Resting;old=shown;}
        slots_[best].state=State::Shown;
#ifdef GW2VR_TEST_PAIR_TIMELINE
        shownThrough_=slots_[best].order;
#endif
        ++counts_.shown;
        return best;
    }
    // Nothing of the shown pair may appear again.
    int retire() noexcept {
        std::lock_guard guard(lock_);
#ifdef GW2VR_TEST_PAIR_TIMELINE
        // A retirement cuts off all earlier work. Sent slots still need
        // GPU proof, including a draw interrupted before sent().
        shownThrough_=next_;
        for(auto& s:slots_) {
            if(s.state==State::Drawing)s.cancelled=true;
            if(s.state==State::Ready) {s.state=State::Free;++counts_.skipped;}
        }
#endif
        for(unsigned i=0;i<Count;++i)if(move(i,State::Shown,State::Resting))return int(i);
        return -1;
    }
    bool rested(unsigned i) noexcept {
        std::lock_guard guard(lock_);
        return move(i,State::Resting,State::Free);
    }
    State state(unsigned i) const noexcept {
        std::lock_guard guard(lock_);
        return i<Count?slots_[i].state:State::Free;
    }
    // Valid for the owner of the slot's present state only.
    Payload& operator[](unsigned i) noexcept {return slots_[i].data;}
    const Payload& operator[](unsigned i) const noexcept {return slots_[i].data;}
    // Refuse new pairs. Slots in use still finish their way to Free.
    void close() noexcept {std::lock_guard guard(lock_);open_=false;}
    Counts counts() const noexcept {std::lock_guard guard(lock_);return counts_;}
};
} // namespace vr
