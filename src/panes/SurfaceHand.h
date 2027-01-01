#pragma once
#include "Board.h"

// The hand outside the game's rectangle, and who owns the left button. Game
// window thread unless noted. Package D.
namespace vr::pane {
// In zone Game nothing changes: the hand is the pixel it always was. In zone
// Free that pixel rests, and the pointer is a direction from the seat. This
// class adds up its travel. Turning the travel into a direction is the
// headset's work (Ring), so both always mean the same place.
//
// The game sees whole pairs only. A press can show up twice, as a raw packet
// and as a window message, in either order, and one of the two can be lost.
// The first sign decides who owns it. Everything that belongs to the same
// press follows, up to both releases.
class SurfaceHand{
public:
    // u and v: the hand's pixel on the sheet, now. A press in zone Game asks
    // with it what lies under a hand that did not move.
    // gameButton: the game holds the left or right button. grip: right steers.
    struct Around{
        bool pointer{},front{},relative{},gameButton{},grip{};
        float u{.5f},v{.5f};
        uint64_t now{};
        bool menu{};                  // physical Settings pixel, no world registration required
        int edgeX{},edgeY{};          // -1 left/top, +1 right/bottom, 0 inside
        bool sheet{};                 // unsteered native client, including Depth
    };
    static constexpr int friction=16;                        // pixels against the edge before the hand leaves
    bool engaged() const noexcept {                          // any thread. False without windows
        return hub.targets() || busy_.load(std::memory_order_relaxed);
    }
    // Any thread. A decided press: whether it is ours. None yet: whether it
    // would be, in zone Free or with hub.under set.
    bool holdsLeft() const noexcept {
        const auto now=GetTickCount64();
        const auto left=left_.load();
        const auto done=left>>2;
        if((left&3) && (!done || now<=done+pairing))return (left&3)==2;
        if(now<quiet_)return true;
        return hub.targets() && (free_ || hub.under || (hub.panel && reachable_));
    }
    bool away() const noexcept {return free_ && hub.targets();} // any thread. Zone Free
    // Raw packet. True: we took something, the packet was changed.
    bool packet(RAWMOUSE& m,LONG paceX,LONG paceY,const Scene& scene,const Around& a) noexcept {
        look(scene,a);
        bool changed=false;
        auto& flags=m.usButtonFlags;
        const auto take=[&](int bits) {flags&=USHORT(~bits);changed=true;};
        if(m.lLastX || m.lLastY) {
            tablet_=(m.usFlags&MOUSE_MOVE_ABSOLUTE)!=0;
            if(a.sheet && !flags && !tablet_)passedRelease(Raw);
            // A turn of the character, or a drag the game owns, keeps its
            // counts. The last ones can come together with the release.
            const bool right=kept_ || limbo_ || (rightRaw_ && (flags&RI_MOUSE_RIGHT_BUTTON_UP));
            if(!tablet_ && !a.grip && !a.gameButton && (right || hand_.zone==Zone::Free)) {
                if(!right && !still_) {hand_.x+=paceX;hand_.y+=paceY;}
                m.lLastX=m.lLastY=0;changed=true;
            }
        }
        homeward(scene,a);
        if((flags&RI_MOUSE_LEFT_BUTTON_DOWN) && withheld(down(Raw,scene,a)))take(RI_MOUSE_LEFT_BUTTON_DOWN);
        if((flags&RI_MOUSE_LEFT_BUTTON_UP) && withheld(up(Raw,scene,a)))take(RI_MOUSE_LEFT_BUTTON_UP);
        if((flags&(RI_MOUSE_WHEEL|RI_MOUSE_HWHEEL)) && wheel(scene,a,0,false)) {
            take(RI_MOUSE_WHEEL|RI_MOUSE_HWHEEL);m.usButtonData=0;
        }
        if(flags&RI_MOUSE_RIGHT_BUTTON_DOWN) {
            if(!a.grip)under(scene,a);
            rightRaw_=beside(scene,a);
            steered_=a.grip;                                 // so the game does not get this packet
            rightGone_=0;
            if(rightRaw_ && !a.grip) {limbo_=true;take(RI_MOUSE_RIGHT_BUTTON_DOWN);}
        }
        if(flags&RI_MOUSE_RIGHT_BUTTON_UP) {
            limbo_=steered_=false;rightGone_=0;
            if(rightRaw_) {rightRaw_=false;take(RI_MOUSE_RIGHT_BUTTON_UP);}
        }
        finish(a.now);
        return changed;
    }
    // After the ordinary hand moved. back: put the hand on this place of the sheet again.
    bool moved(POINT spill,float oldU,float oldV,float u,float v,const Scene& scene,const Around& a,
               float& backU,float& backV) noexcept {
        look(scene,a);
        if(hand_.zone!=Zone::Game || !usable(scene,a) || !(a.relative || a.menu) || a.gameButton || a.grip || owes()) {
            pushX_=pushY_=0;return false;
        }
        const auto at=goldSight(scene,u,v,!a.relative);
        if(a.relative && (u!=oldU || v!=oldV))if(const auto h=hit(scene,at,false)) {
            leave(scene,at,h);
            finish(a.now);
            backU=oldU;backV=oldV;
            return true;
        }
        // Friction, so that a quick move to the minimap does not slip out.
        // Only one stroke counts, and only against the edge.
        // With just the eye, leave the rest of the perimeter as it was.
        if(!scene.count && scene.eye.valid() && (u>.30f || v<.70f)) {
            pushX_=pushY_=0;return false;
        }
        if(a.now-pushedAt_>250)pushX_=pushY_=0;
        if(a.menu) {
            // Windows stops at the last physical pixel, but the device keeps
            // sending counts. Only count outward pressure on that same rim.
            const auto outward=[](int edge,LONG& delta,int& accumulated) {
                if(!edge || (delta && (delta>0)!=(edge>0)))delta=accumulated=0;
            };
            outward(a.edgeX,spill.x,pushX_);
            outward(a.edgeY,spill.y,pushY_);
        }
        const auto push=[](int& sum,LONG lost,bool inward) {
            if(!lost) {if(inward)sum=0;return 0;}
            if((lost<0)!=(sum<0))sum=0;
            sum=int(std::clamp<int64_t>(int64_t(sum)+lost,-100000,100000));
            const int over=std::abs(sum)-friction;
            return over<0 ? 0:(lost<0?-1:1)*std::min<int>(over,int(std::abs(lost)));
        };
        const int x=push(pushX_,spill.x,u!=oldU),y=push(pushY_,spill.y,v!=oldV);
        if(spill.x || spill.y)pushedAt_=a.now;
        if(std::abs(pushX_)>=friction || std::abs(pushY_)>=friction) {
            leave(scene,at,{});
            hand_.x=x;hand_.y=y;
            finish(a.now);
        }
        return false;
    }
    // Window message, before anything else looks at it. True: GW2 must not
    // see it. Either way MK_LBUTTON is gone from the keys while left is not
    // the game's, and MK_RBUTTON while a right press is kept back.
    // WM_NULL only clears the keys, for the moves of our own camera.
    bool message(UINT code,WPARAM& keys,const Scene& scene,const Around& a) noexcept {
        bool ours=false;
        if(code!=WM_NULL)look(scene,a);
        switch(code) {
        case WM_MOUSEMOVE:
            if(a.sheet && !(keys&MK_LBUTTON))passedRelease(Window);
            // Windows says the button is up, wherever its release went.
            if(!(keys&MK_LBUTTON))for(auto* p=presses_;p!=presses_+count_;++p)
                if(p->down[Window] && !p->up[Window]) {release(*p,Window,scene,a,false);prune(a.now);break;}
            if(!(keys&MK_RBUTTON))rightUp(a.now);
            if(tablet_ && hand_.zone==Zone::Free && !still_) {
                follow(scene,a);
                homeward(scene,a);
                ours=hand_.zone==Zone::Free;
            }
            break;
        case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK: homeward(scene,a);ours=withheld(down(Window,scene,a));break;
        case WM_LBUTTONUP: ours=withheld(up(Window,scene,a));break;
        case WM_MOUSEWHEEL:case WM_MOUSEHWHEEL:
            homeward(scene,a);
            ours=wheel(scene,a,code==WM_MOUSEWHEEL?GET_WHEEL_DELTA_WPARAM(keys):0,true);break;
        case WM_RBUTTONDOWN:case WM_RBUTTONDBLCLK:
            rightGone_=0;
            homeward(scene,a);
            if(!a.grip)under(scene,a);
            aside_=beside(scene,a);
            if(aside_ && steered_)rightRaw_=true;
            break;
        case WM_RBUTTONUP: rightUp(a.now);break;
        }
        if(leftInMessages()>=Owner::Nobody)keys&=~WPARAM(MK_LBUTTON);
        if(kept_)keys&=~WPARAM(MK_RBUTTON);
        if(code!=WM_NULL)finish(a.now);
        return ours;
    }
    void keepRight(bool on) noexcept {                       // a refused right press from Free waits for motion
        kept_=on;limbo_=false;
        finish(GetTickCount64());
    }
    bool home(const Scene& scene,const Around& a,float& u,float& v) noexcept { // true once when the ray is back on the sheet
        look(scene,a);
        homeward(scene,a);
        const bool back=arrived_;
        arrived_=false;
        if(back) {u=homeU_;v=homeV_;}
        finish(a.now);
        return back;
    }
    bool aside() const noexcept {return aside_;}             // the next right press begins in Free
    // Any thread. The focus or the window is gone. A drag ends in place. The
    // rest of a press we own stays ours, the game never saw its beginning.
    void lost() noexcept {
        if(!engaged())return;
        free_=false;
        if(thread_==GetCurrentThreadId())forget(GetTickCount64());
        else lost_=true;                                     // at the next event of the window
    }
    const Hand& hand() const noexcept {return hand_;}
private:
    enum class Owner:uint8_t{None,Game,Nobody,Ours};         // Nobody: withheld, without effect
    enum Stream:uint8_t{Raw,Window};
    struct Press{Owner owner{};bool down[2]{},up[2]{};uint64_t at{},done{};};  // done: its first release
    static constexpr uint64_t pairing=400;                   // ms between the two signs, as in PointerHand::press
    static constexpr uint64_t settling=250,gapStill=100,gapHome=500;
    static constexpr unsigned most=4;
    Hand hand_{};
    Press presses_[most]{};                                  // oldest first
    unsigned count_{};
    int pushX_{},pushY_{};
    uint64_t pushedAt_{},gap_{},rightGone_{};
    float homeU_{},homeV_{};
    bool arrived_{},outside_{},still_{},tablet_{};
    // Right: kept back, down but not decided, its raw release is not for the
    // game, its raw press went to the steering, it began outside.
    bool kept_{},limbo_{},rightRaw_{},steered_{},aside_{};
    std::atomic<bool> busy_{},free_{},reachable_{},lost_{};
    std::atomic<uint64_t> left_{},quiet_{};                  // left_: 1 the game's, 2 withheld, and done<<2
    std::atomic<DWORD> thread_{};

    static bool withheld(Owner o) noexcept {return o>=Owner::Nobody;}
    // A stream can miss both edges of a complete game click. Once *that*
    // stream has moved with the button up after the other one's release,
    // its next down begins a new click. Keep a partially received pair so
    // its real up still belongs to the original owner. Skip camera packets
    // (filtered by the caller) and held or queued motion. Never split a
    // withheld click: parking can move the mouse between its two copies.
    void passedRelease(Stream stream) noexcept {
        for(unsigned i=0;i<count_;++i) {
            auto& p=presses_[i];
            if(p.owner!=Owner::Game || !p.done || p.down[stream])continue;
            if((GetKeyState(VK_LBUTTON)|GetAsyncKeyState(VK_LBUTTON))&0x8000)return;
            p.down[stream]=p.up[stream]=true;
        }
    }
    static bool open(const Scene& scene) noexcept {
        return (scene.count && hub.live.load(std::memory_order_relaxed)) ||
               (scene.eye.valid() && hub.roomEye.load(std::memory_order_relaxed));
    }
    static bool reachable(const Scene& scene,const Around& a) noexcept {
        return a.pointer && a.front && scene.pointer && open(scene);
    }
    static bool usable(const Scene& scene,const Around& a) noexcept {
        return reachable(scene,a) && Lease::fresh(scene.time,a.now,gapStill);
    }
    // The ring waits at the rim of the lenses and nobody moved the mouse.
    bool waits(const Scene& scene) const noexcept {
        return scene.handSerial==hand_.serial && !scene.ringSeen &&
               std::hypot(hand_.x-scene.ringX,hand_.y-scene.ringY)<.5;
    }
    bool owes() const noexcept {                             // a press that is not the game's is still down
        for(unsigned i=0;i<count_;++i)if(withheld(presses_[i].owner) && !presses_[i].done)return true;
        return false;
    }
    Owner leftInMessages() const noexcept {
        for(unsigned i=0;i<count_;++i)if(presses_[i].down[Window] && !presses_[i].up[Window])return presses_[i].owner;
        return count_ && !presses_[count_-1].done ? presses_[count_-1].owner:Owner::None;
    }
    // Before everything: may the pointer be out there at all?
    void look(const Scene& scene,const Around& a) noexcept {
        thread_=GetCurrentThreadId();
        if(lost_.exchange(false))forget(a.now);
        reachable_=a.front && scene.pointer && open(scene);
        still_=false;
        if(hand_.zone!=Zone::Free) {gap_=0;return;}
        if(!reachable_) {giveUp(scene,a.now);return;}
        const bool old=a.now>scene.time && a.now-scene.time>gapStill;
        if(!old && a.pointer) {gap_=0;return;}
        still_=true;
        if(!gap_)gap_=old?scene.time:a.now;
        if(a.now>gap_ && a.now-gap_>gapHome)giveUp(scene,a.now);
    }
    void giveUp(const Scene& scene,uint64_t now) noexcept {
        if(hand_.held) {
            Hit h;
            h.id=hand_.held;h.part=hand_.part;
            tell(Event::Kind::Cancel,h,scene,now);
        }
        for(unsigned i=0;i<count_;++i)if(presses_[i].owner==Owner::Ours)presses_[i].owner=Owner::Nobody;
        drop();
        hand_.zone=Zone::Game;
        arrived_=still_=false;gap_=0;pushX_=pushY_=0;
        quiet_=now+settling;                                 // the second half of a double click hits nothing
    }
    void forget(uint64_t now) noexcept {
        if(hand_.zone==Zone::Free)giveUp({},now);
        limbo_=false;pushX_=pushY_=0;
        finish(now);
    }
    void rightUp(uint64_t now) noexcept {                    // its raw release may still come, but not forever
        limbo_=false;
        if(rightRaw_ && !rightGone_)rightGone_=now;
    }
    void drop() noexcept {hand_.held=0;hand_.part=Part::None;hand_.u=hand_.v=0;}
    // The ring stays where it was seen. From now on the seat counts, not the head.
    void leave(const Scene& scene,const Sight& from,const Hit& h) noexcept {
        float u,v,range=h.range;
        if(!h && !scene.sheet.meets(from,u,v,range))range=scene.sheet.distance;
        const auto p=along(from,range);
        ++hand_.serial;
        hand_.zone=Zone::Free;
        direction(p,hand_.startYaw,hand_.startPitch);
        hand_.x=hand_.y=0;
        drop();
        outside_=bool(h);arrived_=false;gap_=0;pushX_=pushY_=0;
    }
    void homeward(const Scene& scene,const Around& a) noexcept {
        if(hand_.zone!=Zone::Free || still_ || a.grip || a.gameButton || kept_ || limbo_ || owes() || waits(scene))return;
        const auto at=pointerAt(scene,hand_);
        float u,v;
        if(!onSheet(scene,at,u,v) || hit(scene,at)) {outside_=true;return;}
        // It left at the last pixel, which is still on the sheet.
        constexpr float rim=.002f;
        if(!outside_ && !(u>rim && u<1-rim && v>rim && v<1-rim))return;
        hand_.zone=Zone::Game;
        drop();
        arrived_=!tablet_;homeU_=u;homeV_=v;                 // a tablet's hand is there already
    }
    // Something of ours under a hand that did not move. A hand that is just
    // coming back has nothing under it.
    Hit under(const Scene& scene,const Around& a) noexcept {
        if(hand_.zone!=Zone::Game || arrived_ || a.gameButton || !usable(scene,a))return {};
        const auto at=goldSight(scene,a.u,a.v,!a.relative);
        const auto h=hit(scene,at,false);
        if(h)leave(scene,at,h);
        return h;
    }
    bool beside(const Scene& scene,const Around& a) const noexcept { // a right click here is not for the game
        return !a.gameButton && (hand_.zone==Zone::Free || (scene.panel && usable(scene,a)));
    }
    Owner decide(const Scene& scene,const Around& a) noexcept {
        if(a.gameButton || a.grip)return Owner::Game;        // both buttons run
        if(a.now<quiet_)return Owner::Nobody;
        Hit h;
        if(hand_.zone==Zone::Free) {
            // Nobody may close a window he cannot see.
            if(still_ || waits(scene))return Owner::Nobody;
            h=hit(scene,pointerAt(scene,hand_));
        } else {
            if(!reachable(scene,a))return Owner::Game;
            // During a short missed pair, the old picture can tell us
            // what to shield, never what to activate. An uncovered game
            // click remains native. Never queue input for a later frame.
            if(!Lease::fresh(scene.time,a.now,gapStill)) {
                if(a.sheet && scene.count && hub.live && Lease::fresh(scene.time,a.now,gapHome) &&
                   (scene.panel || hit(scene,goldSight(scene,a.u,a.v,!a.relative),false))) {
                    ++hub.sheetStalls;
                    return Owner::Nobody;
                }
                return Owner::Game;
            }
            h=under(scene,a);
            if(!h && !arrived_ && hit(scene,goldSight(scene,a.u,a.v,!a.relative)).menu)return Owner::Game;
        }
        // While the panel is open there is only the panel, and beside it.
        if(scene.panel && h.part!=Part::Tile && h.part!=Part::Panel)h={};
        if(h) {
            hand_.held=h.id;hand_.part=h.part;hand_.u=h.u;hand_.v=h.v;
            tell(Event::Kind::Press,h,scene,a.now);
            return Owner::Ours;
        }
        if(scene.panel) {
            if(scene.pinned)tell(Event::Kind::Close,h,scene,a.now);
            return Owner::Nobody;
        }
        return hand_.zone==Zone::Free?Owner::Nobody:Owner::Game;
    }
    Owner down(Stream s,const Scene& scene,const Around& a) noexcept {
        for(unsigned i=0;i<count_;++i)if(presses_[i].down[s] && !presses_[i].up[s])release(presses_[i],s,scene,a,true); // its release was lost
        prune(a.now);
        for(unsigned i=0;i<count_;++i)if(auto& p=presses_[i];!p.down[s] && a.now-p.at<=pairing) {p.down[s]=true;return p.owner;}
        Press p;
        p.owner=decide(scene,a);p.down[s]=true;p.at=a.now;
        if(count_==most) {std::copy(presses_+1,presses_+most,presses_);--count_;}
        presses_[count_++]=p;
        return p.owner;
    }
    Owner up(Stream s,const Scene& scene,const Around& a) noexcept {
        Press* found{};
        for(unsigned i=0;i<count_ && !found;++i)if(presses_[i].down[s] && !presses_[i].up[s])found=&presses_[i];
        for(unsigned i=0;i<count_ && !found;++i)if(!presses_[i].down[s] && !presses_[i].up[s])found=&presses_[i]; // its press was lost
        if(!found)return Owner::None;                        // older than the windows, so the game's
        const auto owner=found->owner;
        release(*found,s,scene,a,false);
        prune(a.now);
        return owner;
    }
    void release(Press& p,Stream s,const Scene& scene,const Around& a,bool guessed) noexcept {
        p.down[s]=p.up[s]=true;
        if(p.done)return;
        p.done=a.now;
        if(p.owner!=Owner::Ours)return;
        if(a.sheet && (still_ || !usable(scene,a) || waits(scene))) {
            if(still_)++hub.sheetStalls;
            guessed=true;
        }
        const auto h=hit(scene,pointerAt(scene,hand_));
        if(!guessed && h.part==Part::Close && h.id==hand_.held)quiet_=a.now+settling;
        tell(guessed?Event::Kind::Cancel:Event::Kind::Release,h,scene,a.now);
        drop();
    }
    void prune(uint64_t now) noexcept {
        unsigned kept=0;
        for(unsigned i=0;i<count_;++i) {
            const auto p=presses_[i];
            if((p.up[Raw] && p.up[Window]) || (p.done && now>p.done && now-p.done>pairing))continue;
            presses_[kept++]=p;
        }
        count_=kept;
    }
    // True: not the game's.
    bool wheel(const Scene& scene,const Around& a,int amount,bool speak) noexcept {
        const bool free=hand_.zone==Zone::Free;
        Hit to;
        if(hand_.held && hand_.part==Part::Bar) {to.id=hand_.held;to.part=hand_.part;}
        else if(scene.panel && (free || usable(scene,a)))to=hit(scene,free?pointerAt(scene,hand_):goldSight(scene,a.u,a.v,!a.relative));
        else {
            if(a.grip || a.gameButton || (free && waits(scene)))return false;
            return bool(free?hit(scene,pointerAt(scene,hand_)):under(scene,a));
        }
        if(speak && amount)tell(Event::Kind::Wheel,to,scene,a.now,amount);
        return true;
    }
    // A tablet says where it is, not how far it went.
    void follow(const Scene& scene,const Around& a) noexcept {
        auto to=goldSight(scene,a.u,a.v,true);
        const auto h=hit(scene,to);
        float u,v,range=h.range;
        if(!h && !scene.sheet.meets(to,u,v,range))range=scene.sheet.distance;
        const auto p=along(to,range);
        float yaw,pitch;
        direction(p,yaw,pitch);
        const bool known=scene.handSerial==hand_.serial;
        const float ringYaw=known?scene.ringYaw:hand_.startYaw,ringPitch=known?scene.ringPitch:hand_.startPitch;
        constexpr double gain=Limits::perPixel*HudPlacement::rad;
        hand_.x=(known?scene.ringX:0)+std::remainder(double(yaw)-ringYaw,6.283185307179586)*std::max(std::cos(ringPitch),.5f)/gain;
        hand_.y=(known?scene.ringY:0)-(double(pitch)-ringPitch)/gain;
    }
    void tell(Event::Kind kind,const Hit& h,const Scene& scene,uint64_t now,int amount=0) noexcept {
        Event e;
        e.kind=kind;e.hit=h;e.amount=amount;e.time=now;
        if(hand_.zone==Zone::Free) {const auto at=pointerAt(scene,hand_);e.yaw=at.yaw;e.pitch=at.pitch;}
        hub.play.events.push(e);
    }
    void finish(uint64_t now) noexcept {
        prune(now);
        if(rightGone_ && now>rightGone_ && now-rightGone_>pairing) {rightRaw_=steered_=false;rightGone_=0;}
        free_=hand_.zone==Zone::Free;
        const auto* last=count_?&presses_[count_-1]:nullptr;
        left_=last ? (last->owner==Owner::Game?1:2)|(last->done<<2):0;
        busy_=free_ || count_ || kept_ || limbo_ || rightRaw_ || arrived_ || now<quiet_;
        hand_.time=now;
        hub.play.hand.store(hand_);
    }
};
} // namespace vr::pane
