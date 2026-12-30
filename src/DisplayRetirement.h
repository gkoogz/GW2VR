#pragma once
#include <array>
#include <cstdint>

namespace vr {
// Headset thread only. A slot can be written again only after a query
// following the last draw that actually sampled it has completed. A new
// pair may be selected without ever being sampled (map, hidden headset).
template<unsigned Slots,unsigned Marks=8>
class DisplayRetirement {
    static_assert(Slots && Marks);
    struct Use {uint64_t after{};bool waiting{};};
    std::array<Use,Slots> uses_{};
    uint64_t sent_{},done_{},since_{};
    bool missing_{},pending_{};
public:
    enum class Result { Complete, Pending, Failed, Timeout };
    static constexpr unsigned capacity=Marks;
    static constexpr uint64_t timeoutMs=2000;
    uint64_t outstanding() const noexcept {return sent_-done_;}
    bool missing() const noexcept {return missing_;}

    // End a marker after the last use of either eye. All unmarked
    // submissions share the next marker, in GPU command order.
    template<class End> void mark(unsigned slot,End end) noexcept {
        uses_[slot].after=sent_+1;
        if(outstanding()==Marks) {missing_=true;return;}
        end(unsigned(++sent_%Marks));
        missing_=false;
    }
    // True when the caller can immediately return a replaced slot.
    bool replaced(unsigned slot) noexcept {
        auto& use=uses_[slot];
        use.waiting=use.after>done_;
        return !use.waiting;
    }

    template<class Query,class CatchUp,class Release>
    Result poll(uint64_t now,Query query,CatchUp catchUp,Release release) noexcept {
        while(done_<sent_) {
            const auto state=query(unsigned((done_+1)%Marks));
            if(state==Result::Pending) {
                if(!pending_ || now<since_) {since_=now;pending_=true;}
                if(now-since_>=timeoutMs)return Result::Timeout;
                break;
            }
            if(state!=Result::Complete)return state;
            ++done_;
            pending_=false;
        }
        // If no more world draws arrive, the ordinary End+Flush will
        // never run. Submit just one replacement marker when space opens.
        if(missing_ && outstanding()<Marks) {
            catchUp(unsigned(++sent_%Marks));
            missing_=false;
        }
        for(unsigned i=0;i<Slots;++i) {
            auto& use=uses_[i];
            if(use.waiting && use.after<=done_) {
                use.waiting=false;
                release(i);
            }
        }
        return outstanding()?Result::Pending:Result::Complete;
    }
};
} // namespace vr
