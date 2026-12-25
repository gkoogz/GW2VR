#pragma once
#include <windows.h>
#include <atomic>
#include "PointerRig.h"
#include "LiveSwitch.h"

namespace vr {
namespace switches {
// The head camera waits for a tapped skill key to come up before it presses
// for the game camera again. Off: it presses as soon as the key's own pause
// is over, as before, and the key's release takes the press away again.
inline LiveSwitch tapWait{"tap-wait"};
// A held Ctrl rests the head camera, as before. Off: a camera drag that the
// game has already taken goes on under the key, and only a new press waits
// for it to come up. Not yet tried in the game, so the old way is the one
// a player gets.
inline LiveSwitch ctrlRest{"ctrl-rest"};
}
namespace axis {
// A tapped skill key reaches the game twice, down and up, and each edge
// takes the head camera's press away so that the game sees the pointer. In
// 50 minutes of play 293 of 1197 camera presses came within 350 ms after a
// key edge and were taken away by the next one after a median of 49 ms (no
// log names the keys: most likely the same key's release, 132 ms after its
// press). Leave the game camera alone until that key is up, for a quarter
// second at most. A key held longer is
// a strafe or a channel and gets its camera then, and a key that was held
// longer twice running is not waited for at all until it is tapped again.
// Which key is kept in memory only, as a number, and never written.
struct KeyTap {
    static constexpr ULONGLONG limit=250;
    std::atomic<WPARAM> code{};
    std::atomic<ULONGLONG> since{},until{};
    std::atomic<bool> counted{};
    std::atomic<unsigned> keys{},waited{},released{},known{};
    std::atomic<uint8_t> longHolds[256]{};
    void down(WPARAM k,ULONGLONG now) noexcept {
        const bool held=longHolds[k&255]>=2;
        code=k;since=now;until=held?0:now+limit;counted=false;++keys;
        if(held)++known;
    }
    void up(WPARAM k,ULONGLONG now) noexcept {
        if(!k || k!=code.load())return;
        auto& n=longHolds[k&255];
        if(now-since.load()<=limit)n=0;
        else if(n<2)++n;
        if(counted.exchange(false) && now<until.load())++released;
        code=0;until=0;
    }
    void clear() noexcept {
        code=0;since=until=0;counted=false;keys=waited=released=known=0;
        for(auto& n:longHolds)n=0;
    }
    // Asked by the head camera before it presses. Counts a key once.
    bool holds(ULONGLONG now) noexcept {
        if(!switches::tapWait.on() || !code.load() || now>=until.load())return false;
        if(!counted.exchange(true))++waited;
        return true;
    }
};
inline KeyTap keyTap;
}
}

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
                          freePolls{},hoverPolls{},clickPolls{},settled{},hurried{},lowered{},hidden{},picked{},kept{};
    std::atomic<float> lastDrop{};
    std::atomic<unsigned> noField{},emptyField{},noHand{},noProjection{},noQueue{};
    // Key presses that went to the interface and not to the world, by the
    // reason (panelReason). `panels` counts their edges, down and up.
    std::atomic<unsigned> panelWhy[6]{};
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
