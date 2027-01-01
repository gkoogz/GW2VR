#pragma once
#include "InputThread.h"

// Everything about real windows that may block.
//
// Milestone 1: brings a minimized window back below the game, and the game
// back to the front after Ctrl+Alt+W. Each Restore and each way home, asked
// for or by key, ends with one Answer.
namespace vr::pane {
namespace delivery {
// Kept independent of foreground acquisition so the final mouse handoff
// can be exercised without moving the real mouse or contacting an app.
template<class Send> bool pair(Send send) noexcept {
    INPUT in[2]{};
    in[0].type=in[1].type=INPUT_MOUSE;
    in[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;in[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
    in[0].mi.dwExtraInfo=in[1].mi.dwExtraInfo=ownInput;
    const UINT sent=send(2,in,sizeof(INPUT));
    // A partial insertion can only owe an up. Never retry a down.
    if(sent==1)send(1,in+1,sizeof(INPUT));
    return sent==2;
}
template<class Move,class Valid,class Send>
Refusal click(POINT requested,Move move,Valid valid,Send send) noexcept {
    POINT at{};
    if(!move(requested,at) || at.x!=requested.x || at.y!=requested.y)return Refusal::ClickMissed;
    if(!valid(at))return Refusal::Covered;
    return pair(send)?Refusal::None:Refusal::ClickMissed;
}
} // namespace delivery

class DeskWorker{
public:
    bool start(InputThread&) noexcept;
    void stop() noexcept;
private:
    Runner runner_;
};
} // namespace vr::pane
