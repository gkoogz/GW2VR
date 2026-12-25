#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>

namespace vr {
// What Windows says about the foreground. These reads never send a message,
// so a game that has stopped answering cannot hold up the headset.
struct Foreground {
    bool window{};    // some window has the foreground
    bool ours{};      // it belongs to the game's process
    bool minimised{}; // the game window is an icon
    bool pointed{};   // the mouse pointer is on a visible part of the game: a click there brings it back
    static Foreground read(HWND game) noexcept;
};

// Did the game lose the foreground? Runs on the headset thread, because a
// game in the background may stop presenting altogether.
class FocusWatch {
public:
    // Windows has no foreground window for a moment on every switch.
    static constexpr uint64_t graceMs=1000;
    struct State {
        bool lost{},minimised{};
        bool wasMinimised{};    // at any time during the latest loss
        uint8_t losses{};       // which loss this is, never zero after the first
        uint32_t lostMs{};      // how long the latest one lasted so far
    };
    State step(bool known,const Foreground& f,uint64_t now) noexcept {
        if(!known) {*this={};return {};}
        const bool before=state_.lost;
        if(f.window) {
            nobodySince_=0;
            state_.lost=!f.ours;
        } else {
            if(!nobodySince_ || now<nobodySince_)nobodySince_=now;
            if(now-nobodySince_>graceMs)state_.lost=true;
        }
        state_.minimised=state_.lost && f.minimised;
        if(state_.lost && !before) {
            since_=now;state_.wasMinimised=false;
            if(!++state_.losses)state_.losses=1;
        }
        if(state_.lost) {
            state_.lostMs=uint32_t(now-since_);
            state_.wasMinimised|=state_.minimised;
        }
        return state_;
    }
private:
    State state_{};
    uint64_t nobodySince_{},since_{};
};

// Supplied by the input side, called by the headset thread every frame.
using FocusWatchdog=void(*)(uint64_t now) noexcept;
inline std::atomic<FocusWatchdog> focusWatchdog{};
} // namespace vr
