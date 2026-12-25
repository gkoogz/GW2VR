#pragma once
#include <windows.h>
#include "PointerPresentation.h"
#include "RigTrace.h"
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
#ifdef GW2VR_RIG
    static constexpr ULONGLONG limit=900;
#else
    static constexpr ULONGLONG limit=220;
#endif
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

// Windows and the hand keep sending moves around a key press, and the last
// one before the game's own tick decides where the skill lands. A move that
// followed 0.1 ms after our pixel put the pick back on the body. From the key
// press until the game has drawn with the key, every free move carries the
// ground that was aimed at. Window thread only, frames are counted elsewhere.
struct CastPoint {
    static constexpr unsigned frames=2;
    PresentedPick point{};
    LPARAM pixel{};
    ULONGLONG until{};
    unsigned frame{};
    bool gone{};      // the game has the key
    void aim(const PresentedPick& p,LPARAM at,ULONGLONG now) noexcept {
        point=p;pixel=at;until=now+CastSettle::limit+80;frame=0;gone=false;
    }
    void key(unsigned drawn,ULONGLONG now) noexcept {
        if(until && !gone) {gone=true;frame=drawn;until=now+80;}
#ifdef GW2VR_RIG
        until=now+2500;
#endif
    }
    void clear() noexcept {until=0;}
    bool live(unsigned drawn,ULONGLONG now) const noexcept {
        return until && now<=until && (!gone || drawn-frame<
#ifdef GW2VR_RIG
            rigtrace::holdFrames.load());
#else
            frames);
#endif
    }
};
} // namespace vr::axis
