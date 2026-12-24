#pragma once
#include <windows.h>
#include <atomic>
#include "PointerRig.h"

namespace vr::axis {
// GW2 can consume a ground target on the key edge, before a click or
// another frame. One short-lived registration joins that event, the
// free hover and a direct client cursor poll. The hand stays in its
// own coordinate system. The desktop cursor is never repositioned.
struct PointerAction {
    struct Target {
        HWND window{};
        POINT pixel{},screen{};
        uint64_t generation{},epoch{},travel{};
        ULONGLONG until{};
        bool orbit{},delivered{};
    };
    std::atomic<Target> target{};
    std::atomic<bool> gameplay{},armed{};
    std::atomic<unsigned> starts{},releases{},refreshes{},unavailable{},panels{},presented{},
                          polls{},corrected{},arrived{},mismatch{},handGuards{},
                          freePolls{},hoverPolls{},clickPolls{},settled{},hurried{};
    std::atomic<unsigned> noField{},emptyField{},noHand{},noProjection{},noQueue{};
    bool miss(std::atomic<unsigned>& reason) noexcept {
        ++reason;++unavailable;return false;
    }
    void clear() noexcept {armed=false;target=Target{};}
    static constexpr ULONGLONG lifetime=40;
    // A normal game frame consumes the input earlier than the backup
    // deadline. Only retire a delivered target. Never cancel a second
    // press racing a late Present or an event still in the queue.
    void frame(ULONGLONG now) noexcept {
        if(!armed)return;
        auto t=target.load();
        if(t.delivered && now+30>=t.until)target.compare_exchange_strong(t,Target{});
    }
    void delivered(Target t) noexcept {
        if(t.delivered)return;
        auto latest=t;
        latest.delivered=true;
        target.compare_exchange_strong(t,latest);
    }
    static bool key(UINT code) noexcept {return code==WM_KEYDOWN || code==WM_KEYUP;}
    static bool eligible(const MSG& m) noexcept {
        if(!key(m.message))return false;
        // Skills can be rebound. Leave movement, modifiers, system
        // shortcuts and translated character input completely alone.
        const auto k=m.wParam;
        if(k=='W'||k=='A'||k=='S'||k=='D')return false;
        return (k>='0' && k<='9') || (k>='A' && k<='Z') ||
               (k>=VK_NUMPAD0 && k<=VK_DIVIDE) || (k>=VK_F1 && k<=VK_F12) ||
               (k>=VK_OEM_1 && k<=VK_OEM_3) || (k>=VK_OEM_4 && k<=VK_OEM_8);
    }
    bool current(HWND w,ULONGLONG now) const noexcept {
        if(!armed || !gameplay)return false;
        const auto t=target.load();
        return w && t.window==w && now<=t.until;
    }
    bool matches(HWND w,const PointerInput& input,uint64_t motion,ULONGLONG now,Target& t) const noexcept {
        t=target.load();
        return w && t.window==w && now<=t.until && gameplay &&
               t.generation==input.generation && t.epoch==input.epoch &&
               t.orbit==input.orbit && t.travel==motion;
    }
};
} // namespace vr::axis
