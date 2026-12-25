#pragma once
#include <atomic>
// What the add-on and its own host tell each other inside one DLL. Every
// pointer stays empty when another host loads the add-on.
namespace gw2vr::hostlink {
// Set by the host.
inline const char* (*worldStatus)()=nullptr; // why world drawing is unavailable, or null while it works
// Set by the add-on while it is loaded.
inline void (*ownDrawing)(bool)=nullptr;     // marks our menu draws, so they never count as the game's
inline void (*stopVr)()=nullptr;             // ask only, never wait
inline void (*saveSettings)()=nullptr;
// The pointer is on a floating window or outside the game's rectangle. The
// Windows cursor waits in the middle then and must not touch the menus.
inline std::atomic<bool> mouseAway{};
// One sentence for the menu when world drawing is missing.
inline const char* worldHelp() {
    const char* text=worldStatus?worldStatus():nullptr;
    return text?text:"World drawing is not running. Restart the game, or run the GW2VR installer again.";
}
}
