#pragma once
#include <windows.h>
#include "PointerRig.h"
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace vr::axis {
// Unprojected pointer in screen pixels. Only an observed, relative
// hardware press in a registered game view can claim the hand. A camera
// release, a missing frame and a fresh headset turn are not hand motion.
// Window-only devices continue to use the regular click path.
class PointerHand {
    // An expired depth map is no longer safe for hover projection.
    // A short gap can still retain this independent 2D registration.
    struct Grid {
        uint64_t generation{},epoch{},travel{};
        float x{},y{};
        bool orbit{};
    };
    std::atomic<Grid> grid_{};
    struct State {
        HWND window{};
        RECT box{};
        POINT point{};
        uint64_t generation{},epoch{};
        bool orbit{},detached{};
        bool contains(POINT p) const noexcept {
            return p.x>=box.left && p.x<box.right && p.y>=box.top && p.y<box.bottom;
        }
        bool matches(const PointerInput& input) const noexcept {
            return generation==input.generation && epoch==input.epoch && orbit==input.orbit;
        }
    };
    std::atomic<State> state_{};
    std::atomic<uint64_t> downAt_{};
    static bool bounds(HWND w,RECT& box) noexcept {
        RECT client{};
        POINT origin{};
        if(!GetClientRect(w,&client) || !ClientToScreen(w,&origin))return false;
        box={origin.x,origin.y,origin.x+client.right,origin.y+client.bottom};
        return true;
    }
    State current(HWND w) noexcept {
        auto hand=state_.load();
        if(!hand.window || hand.window!=w)return {};
        RECT rect{};
        if(bounds(w,rect) && EqualRect(&rect,&hand.box))return hand;
        state_.compare_exchange_strong(hand,State{});
        return {};
    }
    void acquire(HWND w,const Grid& input,POINT p) noexcept {
        State hand{};
        if(!input.generation || !input.epoch || !bounds(w,hand.box) || !hand.contains(p))return;
        hand.window=w;hand.point=p;hand.generation=input.generation;
        hand.epoch=input.epoch;hand.orbit=input.orbit;
        state_=hand;
    }
public:
    std::atomic<uint64_t> travel{};
    std::atomic<unsigned> restores{},corrections{},recoveries{},presses{},rightTaps{};
    void reset() noexcept {clear();grid_=Grid{};}
    void clear() noexcept {state_=State{};downAt_=0;}
    bool engaged() const noexcept {return state_.load().window!=nullptr;}
    void submit(const PointerInput& input) noexcept {
        auto hand=state_.load();
        if(hand.window && !hand.matches(input))clear();
        const auto& field=input.original.field;
        grid_=Grid{input.generation,input.epoch,input.travel,field.sourceX,field.sourceY,input.orbit};
    }
    // A gameplay action can arrive with no mouse button message at all.
    // Recover the exact physical pixel which produced the last ray, even
    // if Windows is already reporting the camera's return point. Never
    // reach across new mouse travel for an older rendered coordinate.
    bool anchor(HWND w) noexcept {
        if(current(w).window)return true;
        const auto input=grid_.load();
        if(!input.generation || !input.epoch || input.travel!=travel.load() ||
           !(input.x>0 && input.x<1 && input.y>0 && input.y<1))return false;
        RECT box{};
        if(!bounds(w,box))return false;
        acquire(w,input,{box.left+LONG(input.x*(box.right-box.left)),
                         box.top+LONG(input.y*(box.bottom-box.top))});
        return engaged();
    }
    // A split right grip controls steering. Its hardware deltas belong
    // to the camera, while the hand remains at the grip's original pixel.
    bool hold(HWND w,POINT p) noexcept {
        if(!current(w).window)acquire(w,grid_.load(),p);
        return engaged();
    }
    // A raw press can precede the window down, or arrive just after it.
    // Re-use the rendered hand only if no physical travel has occurred
    // since the cursor poll for that exact projection.
    void rawDown(HWND w,ULONGLONG now,const POINT* pending,bool moved) noexcept {
        downAt_=pending?0:now;
        if(engaged())return;
        const auto input=grid_.load();
        if(pending)acquire(w,input,*pending);
        else if(!moved)anchor(w);
    }
    void press(HWND w,ULONGLONG now,POINT screen) noexcept {
        const auto stamp=downAt_.exchange(0);
        if(stamp && now>=stamp && now-stamp<=400 && !engaged())acquire(w,grid_.load(),screen);
        if(engaged())++presses;
    }
    // Invoked only after the split grip has positively classified a
    // hardware-backed right tap. A strafe, chord or hold never enters.
    void rightTap(HWND w,const MSG& original,MSG& up) noexcept {
        POINT p{short(LOWORD(original.lParam)),short(HIWORD(original.lParam))};
        if(!ClientToScreen(w,&p))return;
        acquire(w,grid_.load(),p);
        if(engaged()) {
            ++rightTaps;
            message(w,up);
        }
    }
    // The game may request the *same* stale cursor several times, or
    // restore a different camera site. This is confined to the foreground
    // client's own cursor requests. Never move the Windows cursor.
    bool suppress(HWND w,int x,int y) noexcept {
        const auto hand=current(w);
        if(!hand.window || !hand.contains({x,y}) || (hand.point.x==x && hand.point.y==y))return false;
        CURSORINFO ci{sizeof(ci)};
        if(!GetCursorInfo(&ci) || !hand.contains(ci.ptScreenPos))return false;
        ++restores;
        return true;
    }
    bool sample(HWND w,POINT os,POINT& picked) noexcept {
        auto hand=current(w);
        if(!hand.window)return false;
        if(!hand.contains(os)) {
            state_.compare_exchange_strong(hand,State{});
            return false;
        }
        picked=hand.point;
        return true;
    }
    // Never run this twice on a queued event or on a projected hover.
    void message(HWND w,MSG& msg) noexcept {
        auto hand=current(w);
        if(!hand.window)return;
        const LPARAM key=MAKELPARAM(hand.point.x-hand.box.left,hand.point.y-hand.box.top);
        if(msg.lParam==key)return;
        const POINT p{hand.box.left+short(LOWORD(msg.lParam)),hand.box.top+short(HIWORD(msg.lParam))};
        if(!hand.contains(p)) {state_.compare_exchange_strong(hand,State{});return;}
        msg.lParam=key;msg.pt=hand.point;
        ++corrections;
    }
    void move(HWND w,LONG dx,LONG dy) noexcept {
        auto hand=state_.load();
        if(!hand.window || hand.window!=w)return;
        CURSORINFO ci{sizeof(ci)};
        if(!GetCursorInfo(&ci) || !hand.contains(ci.ptScreenPos)) {
            state_.compare_exchange_strong(hand,State{});
            return;
        }
        // Normal motion immediately resumes Windows speed and ballistics.
        // Only integrate relative input if a position change could not
        // plausibly belong to this packet (e.g. 500 px on a single count).
        const auto plausible=[](LONG from,LONG to,LONG delta) {
            return std::abs(int64_t(to)-from)<=12+8*std::abs(int64_t(delta));
        };
        if(!hand.detached && plausible(hand.point.x,ci.ptScreenPos.x,dx) &&
                             plausible(hand.point.y,ci.ptScreenPos.y,dy)) {
            state_.compare_exchange_strong(hand,State{});
            return;
        }
        auto next=hand;
        const auto shift=[](LONG x,LONG delta,LONG low,LONG end) {
            return LONG(std::clamp<int64_t>(int64_t(x)+delta,low,end-1));
        };
        next.point={shift(hand.point.x,dx,hand.box.left,hand.box.right),
                    shift(hand.point.y,dy,hand.box.top,hand.box.bottom)};
        next.detached=true;
        if(next.point.x==ci.ptScreenPos.x && next.point.y==ci.ptScreenPos.y)next={};
        if(state_.compare_exchange_strong(hand,next) && !hand.detached)++recoveries;
    }
};
} // namespace vr::axis
