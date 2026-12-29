#pragma once
#include <windows.h>
#include <atomic>

namespace gw2vr::hostlink {
// The standalone host and add-on share a DLL. No window message or
// modifier on the system mouse can opt a third-party host into this path.
struct MenuInput {
    // A camera stroke has to go through the game's message queue. Remember
    // only the exact event we just translated, until its dispatch or the
    // next dequeue on this thread. Never deliver it to a checkbox.
    struct Dispatch {
        HWND window{};
        UINT code{};
        WPARAM flags{};
        LPARAM point{};
        void mark(const MSG& m) noexcept { *this={m.hwnd,m.message,m.wParam,m.lParam}; }
        bool take(HWND w,UINT m,WPARAM wp,LPARAM lp) noexcept {
            if(!window || window!=w || code!=m || flags!=wp || point!=lp)return false;
            *this={};
            return true;
        }
    };
    // Host callbacks are installed before the add-on starts. Physical
    // widget presses are delivered before the game's message translation.
    bool (*widget)(HWND,UINT,WPARAM,LPARAM){};
    bool (*position)(HWND,POINT&){};
    std::atomic<HWND> owner{};
    std::atomic<unsigned> buttons{};
    std::atomic<bool> hover{};
    std::atomic<unsigned> rawReleases{};
    bool active(HWND w) const noexcept {return w && owner.load()==w;}
    bool holds(int vk) const noexcept {
        // A head sample can arrive between the raw edge and the window
        // message. Neither ordering should interrupt a widget drag.
        const unsigned index=vk==VK_LBUTTON?0u:vk==VK_RBUTTON?1u:vk==VK_MBUTTON?2u:
            vk==VK_XBUTTON1?3u:vk==VK_XBUTTON2?4u:5u;
        return index<5 && ((buttons.load()&(1u<<index)) || (rawReleases.load()&(2u<<(2*index))));
    }
    bool onWidget() const noexcept {return hover || buttons;}
    // The window release can arrive before its raw packet, after a slider
    // has already crossed the edge of Settings. Pair the raw stream with
    // its own presses so the last packet cannot leak into free look.
    bool widgetPacket(USHORT flags) noexcept {
        constexpr unsigned starts=RI_MOUSE_LEFT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_DOWN|
            RI_MOUSE_MIDDLE_BUTTON_DOWN|RI_MOUSE_BUTTON_4_DOWN|RI_MOUSE_BUTTON_5_DOWN;
        const unsigned press=(flags&starts)<<1,release=flags&(starts<<1);
        const bool ours=onWidget();
        if(!(press|release))return ours;
        const auto prior=rawReleases.fetch_and(~(press|release));
        if(ours && press)rawReleases.fetch_or(press&~release);
        return ours || (prior&release)!=0;
    }
    void leave() noexcept {
        if(owner.load()) {owner=nullptr;hover=false;rawReleases=0;}
    }
};
inline MenuInput settings;
inline thread_local MenuInput::Dispatch cameraDispatch;
} // namespace gw2vr::hostlink
