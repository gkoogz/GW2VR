#pragma once
#include "KeyGate.h"

// The thread of the keyboard hook, of the key that leads home, and of the
// mouse hook while a window is used.
namespace vr::pane {
class InputThread{
public:
    bool start() noexcept;
    void stop() noexcept;                                    // hooks first, then join, 500 ms
    static void drop() noexcept;                             // any thread, only posts
    bool arm() noexcept;                                     // M2: both hooks in and primed, 100 ms
    void disarm() noexcept;                                  // M2: out as soon as no button is owned
    bool settle() noexcept;                                  // M2: mute what is down, 20 ms
};
} // namespace vr::pane
