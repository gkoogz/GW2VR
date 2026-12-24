#pragma once
#include "Board.h"

// The hand outside the game's rectangle, and who owns the left button. Game
// window thread unless noted. Package D.
namespace vr::pane {
class SurfaceHand{
public:
    // u and v: the hand's pixel on the sheet, now. A press in zone Game asks
    // with it what lies under a hand that did not move.
    struct Around{bool pointer{},front{},relative{},gameButton{},grip{};float u{.5f},v{.5f};uint64_t now{};};
    bool engaged() const noexcept {return false;}            // any thread. False without windows
    // Any thread. A decided press: whether it is ours. None yet: whether it
    // would be, in zone Free or with hub.under set.
    bool holdsLeft() const noexcept {return false;}
    bool away() const noexcept {return false;}               // any thread. Zone Free
    // Raw packet. True: we took something, the packet was changed.
    bool packet(RAWMOUSE&,LONG /*paceX*/,LONG /*paceY*/,const Scene&,const Around&) noexcept {return false;}
    // After the ordinary hand moved. back: put the hand on this place of the sheet again.
    bool moved(POINT /*spill*/,float /*oldU*/,float /*oldV*/,float /*u*/,float /*v*/,const Scene&,const Around&,
               float& /*backU*/,float& /*backV*/) noexcept {return false;}
    // Window message, before anything else looks at it. True: GW2 must not
    // see it. Either way MK_LBUTTON is gone from the keys while left is not
    // the game's, and MK_RBUTTON while a right press is kept back.
    bool message(UINT,WPARAM& /*keys*/,const Scene&,const Around&) noexcept {return false;}
    void keepRight(bool) noexcept {}                         // a refused right press from Free waits for motion
    bool home(const Scene&,const Around&,float& /*u*/,float& /*v*/) noexcept {return false;} // true once when the ray is back on the sheet
    bool aside() const noexcept {return false;}              // the next right press begins in Free
    void lost() noexcept {}
    const Hand& hand() const noexcept {return hand_;}
private:
    Hand hand_{};
};
} // namespace vr::pane
