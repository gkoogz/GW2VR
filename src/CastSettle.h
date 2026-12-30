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
    static constexpr ULONGLONG limit=140;
    PresentedPick point{};  // the ground under the ring at the key press
    MSG hover{};
    ULONGLONG due{};        // nonzero while waiting for the frame
    void clear() noexcept {first_=count_=0;point={};hover={};due=0;}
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

// The game does not place a ground skill at the key press. Measured with Chaos
// Storm: the cursor it lands under is the one of 300 to 330 ms later. By then
// the head and the hand have moved on. So from the key press on every free
// move carries the ground that was aimed at, projected into the camera of the
// moment. A click, the next key or a panel under the hand ends it. A key that
// waits behind the running skill is read later still, hence the long limit.
// Window thread only.
struct CastPoint {
    static constexpr ULONGLONG hold=1000,sure=450;
    PresentedPick point{};
    LPARAM pixel{};
    ULONGLONG since{},until{};
    // The player clicked while the ground was held. The game picks what is
    // under the pointer once per frame, so this click waits for its hover.
    static constexpr ULONGLONG catchUp=62;
    ULONGLONG clicked{};
    void click(ULONGLONG now) noexcept {if(live(now))clicked=now;clear();}
    void aim(const PresentedPick& p,LPARAM at,ULONGLONG now) noexcept {
        point=p;pixel=at;since=now;until=now+hold;
    }
    void clear() noexcept {until=0;}
    void panel(ULONGLONG now) noexcept {if(until && now-since>=sure)until=0;}
    bool live(ULONGLONG now) const noexcept {return until && now<=until;}
    // The ground was selected at the press, not at the latest presentation.
    // Both a free hover and a key release must see its projection through
    // the current camera. Never extend a hold or reuse a stale screen pixel.
    bool resolve(const PointerInput& input,const PointerRig& rig,ULONGLONG now,
                 int w,int h,PointerMap::Pixel& p) noexcept {
        if(!live(now) || !rig.current(now,input.orbit,input.generation,input.epoch) ||
           !point.project(input,w,h,p)) {
            clear();
            return false;
        }
        pixel=MAKELPARAM(p.x,p.y);
        return true;
    }
};
} // namespace vr::axis
