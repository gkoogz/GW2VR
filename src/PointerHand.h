#pragma once
#include <windows.h>
#include "PointerPace.h"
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
        uint64_t generation{},epoch{},motion{}; // raw ordinal applied to point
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
    // Windows moves its own cursor between the game's frames, even while
    // the game is busy and its raw counts are still queued. Remember where
    // it was when the hand last moved. The difference since then is fresh
    // travel the headset can already show. The queued counts still decide.
    struct Anchor {POINT os{};uint64_t at{};uint32_t turn{};};
    std::atomic<Anchor> anchor_{};
    // Only with floating windows: the headset thread brings the Windows
    // cursor back to the middle. The number is odd meanwhile. An anchor
    // counts only for the turn it was taken in, so nothing counts twice.
    std::atomic<uint32_t> turn_{};
    std::atomic<bool> keep_{};
    bool stays(const State& hand) const noexcept {return hand.relative && keep_;}
    std::atomic<float> ratio_{1.f};
    float handSum_{},osSum_{};
    static bool inside(const RECT& r,POINT p) noexcept {
        return p.x>r.left+2 && p.x<r.right-3 && p.y>r.top+2 && p.y<r.bottom-3;
    }
    void pair(const State& hand,POINT os,LONG dx,LONG dy,uint32_t turn) noexcept {
        const auto now=GetTickCount64();
        const auto old=anchor_.load();
        if((turn&1) || turn!=turn_) {anchor_=Anchor{};return;}
        if(old.at && old.turn==turn && now-old.at<200 && inside(hand.box,os) && inside(hand.box,old.os)) {
            handSum_=.92f*handSum_+std::hypot(float(dx),float(dy));
            osSum_=.92f*osSum_+std::hypot(float(os.x-old.os.x),float(os.y-old.os.y));
            if(osSum_>24)ratio_=std::clamp(handSum_/osSum_,.3f,4.f);
        }
        anchor_=Anchor{os,now,turn};
    }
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
    PointerPace pace;
    // Counts that belong to a camera drag, and cursor moves by the game,
    // are not travel of the hand.
    void ignore() noexcept {
        CURSORINFO ci{sizeof(ci)};
        const auto turn=turn_.load();
        if(state_.load().relative && GetCursorInfo(&ci))anchor_=Anchor{ci.ptScreenPos,GetTickCount64(),turn};
    }
    void warped(POINT p) noexcept {if(anchor_.load().at)anchor_=Anchor{p,GetTickCount64(),turn_};}
    // Any thread. Never changes the registered hand.
    bool live(uint64_t generation,bool moving,float& u,float& v,PointerGrid* grid) const noexcept {
        const auto hand=state_.load();
        const float width=float(hand.box.right-hand.box.left),height=float(hand.box.bottom-hand.box.top);
        if(!hand.window || !hand.relative || hand.generation!=generation || !(width>0 && height>0))return false;
        if(grid && (grid->orbit!=hand.orbit || grid->width!=int(width) || grid->height!=int(height)))return false;
        float x=hand.point.x-hand.box.left+.5f,y=hand.point.y-hand.box.top+.5f;
        const auto from=anchor_.load();
        CURSORINFO ci{sizeof(ci)};
        if(moving && from.at && from.turn==turn_ && GetTickCount64()-from.at<400 && GetCursorInfo(&ci) &&
           inside(hand.box,ci.ptScreenPos) && inside(hand.box,from.os)) {
            const auto os=ci.ptScreenPos;
            const float ratio=ratio_.load();
            const float dx=ratio*(os.x-from.os.x),dy=ratio*(os.y-from.os.y);
            // A larger jump in one game frame is a warp, not a wrist.
            if(std::hypot(dx,dy)<.30f*width) {x+=dx;y+=dy;}
        }
        u=std::clamp(x/width,.5f/width,1.f-.5f/width);
        v=std::clamp(y/height,.5f/height,1.f-.5f/height);
        // A raw packet advances travel before its point has been written.
        // Stamp only the ordinal stored WITH this point, never a queued
        // count or an extrapolated Windows pixel. Both can still preview.
        if(grid && hand.motion>grid->travel && hand.motion==travel.load() &&
           int(u*width)==hand.point.x-hand.box.left && int(v*height)==hand.point.y-hand.box.top) {
            const auto field=grid_.load();
            if(field.generation==generation && field.orbit==grid->orbit && field.epoch==grid->epoch)
                grid->travel=hand.motion;
        }
        return true;
    }
    void reset() noexcept {clear();grid_=Grid{};}
    void clear() noexcept {state_=State{};downAt_=0;}
    bool engaged() const noexcept {return state_.load().window!=nullptr;}
    void submit(const PointerInput& input) noexcept {
        auto hand=state_.load();
        // The menu may have been opened before the first depth pick.
        // Adopt its client pixel once. No depth or aim survives the menu.
        if(hand.relative && !hand.generation && input.generation && input.epoch) {
            auto next=hand;
            next.generation=input.generation;next.epoch=input.epoch;next.orbit=input.orbit;
            state_.compare_exchange_strong(hand,next);
            hand=state_.load();
        }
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
    // Entering Settings keeps the same unprojected hand. If there is no
    // registered hand yet, start from a real client pixel, never (0,0)
    // or the center chosen by the camera for its temporary drag.
    bool menu(HWND w,POINT screen) noexcept {
        if(!w)return false;
        if(anchor(w))return track(w);
        State next{};
        if(!bounds(w,next.box) || !next.contains(screen))return false;
        next.window=w;next.point=screen;next.relative=true;
        // Compare the observed state, including any structure padding.
        // Never replace a hand just acquired by the input thread.
        auto empty=state_.load();
        if(empty.window)return empty.window==w && empty.relative;
        return state_.compare_exchange_strong(empty,next) || (empty.window==w && empty.relative);
    }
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
        next.motion=0;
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
        if(!GetCursorInfo(&ci) || (!hand.contains(ci.ptScreenPos) && !stays(hand)))return false;
        ++restores;
        return true;
    }
    bool sample(HWND w,POINT os,POINT& picked) noexcept {
        auto hand=current(w);
        if(!hand.window)return false;
        if(!hand.contains(os) && !stays(hand)) {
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
        if(!hand.contains(p) && !stays(hand)) {state_.compare_exchange_strong(hand,State{});return;}
        msg.lParam=key;msg.pt=hand.point;
        ++corrections;
    }
    void move(HWND w,LONG dx,LONG dy,uint64_t motion) noexcept {
        auto hand=state_.load();
        if(!hand.window || hand.window!=w)return;
        CURSORINFO ci{sizeof(ci)};
        const auto turn=turn_.load();
        if(!GetCursorInfo(&ci) || (!hand.contains(ci.ptScreenPos) && !stays(hand))) {
            state_.compare_exchange_strong(hand,State{});
            return;
        }
        const LONG rawX=dx,rawY=dy;
        if(hand.relative)pace.scale(GetTickCount64(),dx,dy);
        // Devices without a registered relative stream can resume
        // Windows ballistics. A confirmed stream never compares hand
        // motion with the unrelated distance to the desktop edge.
        const auto plausible=[](LONG from,LONG to,LONG delta) {
            return std::abs(int64_t(to)-from)<=12+8*std::abs(int64_t(delta));
        };
        if(!hand.relative && !hand.detached && plausible(hand.point.x,ci.ptScreenPos.x,rawX) &&
                             plausible(hand.point.y,ci.ptScreenPos.y,rawY)) {
            state_.compare_exchange_strong(hand,State{});
            return;
        }
        auto next=hand;
        const auto shift=[](LONG x,LONG delta,LONG low,LONG end) {
            return LONG(std::clamp<int64_t>(int64_t(x)+delta,low,end-1));
        };
        next.point={shift(hand.point.x,dx,hand.box.left,hand.box.right),
                    shift(hand.point.y,dy,hand.box.top,hand.box.bottom)};
        spill={hand.point.x+dx-next.point.x,hand.point.y+dy-next.point.y};
        next.detached=true;next.motion=motion;
        if(!next.relative && next.point.x==ci.ptScreenPos.x && next.point.y==ci.ptScreenPos.y)next={};
        if(hand.relative)pair(hand,ci.ptScreenPos,dx,dy,turn);
        if(state_.compare_exchange_strong(hand,next) && !hand.detached && !hand.relative)++recoveries;
    }
    // The rest is only for floating windows.
    POINT spill{}; // what the last move() lost at the edge. Message thread
    bool at(HWND w,POINT& screen) const noexcept {
        const auto hand=state_.load();
        if(!w || hand.window!=w)return false;
        screen=hand.point;
        return true;
    }
    // A registered relative hand on another pixel, as if the player had
    // moved it there. True if it really changed.
    bool place(HWND w,POINT screen,bool aimed=false,bool ownerChanged=false) noexcept {
        auto old=state_.load();
        if(!old.relative || old.window!=w || !old.contains(screen) ||
           (!ownerChanged && old.point.x==screen.x && old.point.y==screen.y))return false;
        auto next=old;
        next.point=screen;next.motion=aimed?++travel:0;
        if(!state_.compare_exchange_strong(old,next))return false;
        if(!aimed)++travel;
        return true;
    }
    // Counts that move the pointer outside the rectangle, at the same pace.
    // The point itself rests.
    void stray(HWND w,LONG& dx,LONG& dy) noexcept {
        const auto hand=state_.load();
        const auto turn=turn_.load();
        CURSORINFO ci{sizeof(ci)};
        pace.scale(GetTickCount64(),dx,dy);
        if(hand.relative && hand.window==w && GetCursorInfo(&ci))pair(hand,ci.ptScreenPos,dx,dy,turn);
    }
    // Headset thread: travel that Windows already has and the game has not
    // read yet, as in live().
    bool fresh(HWND w,float& dx,float& dy) const noexcept {
        const auto hand=state_.load();
        const auto from=anchor_.load();
        CURSORINFO ci{sizeof(ci)};
        dx=dy=0;
        if(!w || hand.window!=w || !hand.relative || !from.at || from.turn!=turn_ || GetTickCount64()-from.at>=400 ||
           !GetCursorInfo(&ci) || !inside(hand.box,ci.ptScreenPos) || !inside(hand.box,from.os))return false;
        const float ratio=ratio_,x=ratio*(ci.ptScreenPos.x-from.os.x),y=ratio*(ci.ptScreenPos.y-from.os.y);
        if(!(std::hypot(x,y)<.30f*(hand.box.right-hand.box.left)))return false;
        dx=x;dy=y;
        return true;
    }
    // Headset thread, around its own SetCursorPos: parking(true), move the
    // cursor, parked(from,to), parking(false).
    void parking(bool) noexcept {++turn_;}
    void parked(POINT from,POINT to) noexcept {
        auto anchor=anchor_.load();
        const auto turn=turn_.load();
        if(!anchor.at || anchor.turn!=turn-1)return;
        anchor.os.x+=to.x-from.x;anchor.os.y+=to.y-from.y;
        anchor.turn=turn+1;
        anchor_=anchor;
    }
    // The Windows cursor may leave the client, the hand stays registered.
    // Only while the game is in front, which every caller has checked.
    void keep(bool on) noexcept {if(keep_!=on)keep_=on;}
};
} // namespace vr::axis
