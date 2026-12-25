#pragma once
#include <windows.h>
#include "PointerPresentation.h"
#include <array>

namespace vr::axis {
// Optional. Our camera drag and a cast key used to reach the game in the
// same input tick. Hold the key for one game frame after the release, and
// everything the player presses behind it, in the original order.
class CastSettle {
    std::array<MSG,10> queue_{};
    unsigned first_{},count_{};
public:
    // The game's camera glides on after our drag has ended. Wait until it is
    // reported at rest, at most this long, then send whatever it does.
    static constexpr ULONGLONG rest=100;
    static constexpr ULONGLONG limit=220;
    PresentedPick point{};  // the ground under the ring at the key press
    MSG hover{};
    ULONGLONG due{};        // nonzero while waiting for the frame
    bool sent{};            // the game has the pixel and owes it a frame
    void clear() noexcept {first_=count_=0;point={};hover={};due=0;sent=false;}
    bool holding(HWND w) const noexcept {return count_ && w && queue_[first_].hwnd==w;}
    HWND window() const noexcept {return count_?queue_[first_].hwnd:nullptr;}
    unsigned size() const noexcept {return count_;}
    bool full() const noexcept {return count_+1>=queue_.size();}
    void push(const MSG& m) noexcept {
        if(count_<queue_.size())queue_[(first_+count_++)%queue_.size()]=m;
    }
    bool pop(HWND w,MSG& out) noexcept {
        if(!holding(w))return false;
        out=queue_[first_];
        first_=(first_+1)%queue_.size();--count_;
        return true;
    }
};
} // namespace vr::axis
