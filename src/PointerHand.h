#pragma once
#include <windows.h>
#include "PointerRig.h"
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace vr::axis {
// The game, the add-on's camera and Windows may all have different
// coordinates. One unprojected hand belongs to both eyes and to picks.
// A camera stroke never contributes to this hand's physical travel.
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
        bool orbit{},detached{},relative{};
        bool contains(POINT p) const noexcept {
            return p.x>=box.left && p.x<box.right && p.y>=box.top && p.y<box.bottom;
        }
        bool matches(const PointerInput& input) const noexcept {
            // A tracking restart changes the projection, never the
            // coordinates of a registered relative mouse. Invalidating
            // that hand on submit causes one good pair followed by a
            // fallback to the desktop edge. Keep the epoch requirement
            // for temporary absolute anchors. The actual pick still
            // needs a matching pose through PointerInput::updated.
            return generation==input.generation && orbit==input.orbit &&
                   input.epoch && (relative || epoch==input.epoch);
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
    // A split grip can drive Windows hundreds of pixels away while the
    // hand stays still. Once a real relative packet confirms that input
    // path, use its counts for aim until the registration actually ends.
    // Reaching the same pixel by coincidence must not change ownership.
    bool track(HWND w) noexcept {
        if(!anchor(w))return false;
        auto prior=state_.load();
        if(!prior.window || prior.window!=w)return false;
        if(prior.relative)return true;
        auto next=prior;
        next.relative=true;
        return state_.compare_exchange_strong(prior,next);
    }
    bool relative() const noexcept {return state_.load().relative;}
    // Normal camera capture, unlike loss of focus or a new device,
    // must not drop a live relative hand. Let GW2 handle the native
    // drag, then resume at its original unprojected click.
    void releaseTap() noexcept {
        downAt_=0;
        auto old=state_.load();
        if(old.window && !old.relative)state_.compare_exchange_strong(old,State{});
    }
    void park(HWND w,LPARAM client) noexcept {
        auto old=state_.load();
        if(!old.relative || old.window!=w)return;
        auto next=old;
        next.point={old.box.left+short(LOWORD(client)),old.box.top+short(HIWORD(client))};
        if(old.contains(next.point) && (next.point.x!=old.point.x || next.point.y!=old.point.y))
            state_.compare_exchange_strong(old,next);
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
        if(!relative())acquire(w,grid_.load(),p);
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
        const bool wheel=msg.message==WM_MOUSEWHEEL || msg.message==WM_MOUSEHWHEEL;
        const LONG left=wheel?0:hand.box.left,top=wheel?0:hand.box.top;
        const LPARAM key=MAKELPARAM(hand.point.x-left,hand.point.y-top);
        if(msg.lParam==key) {
            if(hand.relative)msg.pt=hand.point;
            return;
        }
        const POINT p{left+short(LOWORD(msg.lParam)),top+short(HIWORD(msg.lParam))};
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
        // Devices without a registered relative stream can resume
        // Windows ballistics. A confirmed stream never compares hand
        // motion with the unrelated distance to the desktop edge.
        const auto plausible=[](LONG from,LONG to,LONG delta) {
            return std::abs(int64_t(to)-from)<=12+8*std::abs(int64_t(delta));
        };
        if(!hand.relative && !hand.detached && plausible(hand.point.x,ci.ptScreenPos.x,dx) &&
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
        if(!next.relative && next.point.x==ci.ptScreenPos.x && next.point.y==ci.ptScreenPos.y)next={};
        if(state_.compare_exchange_strong(hand,next) && !hand.detached && !hand.relative)++recoveries;
    }
};
} // namespace vr::axis
