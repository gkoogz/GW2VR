#pragma once
#include "Types.h"

// Which key goes where. No Windows calls in the class. Package C.
namespace vr::pane {
struct KeyIn{uint8_t key{};bool up{},alt{},ctrl{},shift{},win{};uint64_t time{};};
struct KeyState{bool panel{},pinned{},allowed{};};           // allowed: our Alt+Tab may act now
class KeyGate{
public:
    bool step(const KeyIn&,const KeyState&,Event& /*out*/) noexcept {return false;}   // true: swallow. out.kind None: nothing to tell
    void mute(const uint8_t (&)[256]) noexcept {}                                     // keys held while the focus moves
    bool tick(uint64_t /*now*/,bool /*altDown*/,const KeyState&,Event& /*out*/) noexcept {return false;}
};
// First thing in the add-on's window callback. True: the game must not see
// it. In InputThread.cpp.
bool withhold(HWND,UINT message,WPARAM,LPARAM) noexcept;
} // namespace vr::pane
