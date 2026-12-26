#pragma once
#include "Types.h"

// Which mouse event goes where while a window is used. No Windows calls. It
// stands behind a mouse hook that exists only during that time.
//
// On the window the real cursor moves, and the headset shows its place on the
// picture. At the rim the cursor stays behind, and the hand goes on as a
// direction from the seat, like outside the game's rectangle in Play. So it
// reaches the bar, the X and other windows, and nothing jumps.
namespace vr::pane {
struct MouseIn{enum class From:uint8_t{Player,Camera,Own} from{};
               UINT message{};POINT to{},now{};int wheel{};uint64_t time{};};
struct MouseContext{const Scene& scene;const Real& real;const Focus& focus;bool lease{};uint64_t now{};};
struct MouseOut{bool swallow{};
                bool place{};POINT at{};                     // set the cursor there
                bool home{};};                               // back to the game
class MouseGate{
public:
    MouseOut step(const MouseIn& in,const MouseContext& c,Event& out) noexcept {
        out={};
        if(in.from!=MouseIn::From::Player)return {};
        const int b=button(in.message);
        const auto mode=c.focus.mode;
        const bool active=c.lease && (mode==Mode::Entering || mode==Mode::Using || mode==Mode::Returning);
        // The owner of a press gets its release, whatever happened between.
        if(b>=0 && !down(in.message)) {
            const auto was=std::exchange(owner_[b],Owner::Free);
            if(was==Owner::Free || was==Owner::Real)return {};
            if(was==Owner::Ours) {
                if(active) {
                    const auto h=hit(c.scene,pointerAt(c.scene,hand_));
                    tell(out,Event::Kind::Release,h,c);
                }
                letGo();
            }
            return {true,false,{},was==Owner::Home && active && mode==Mode::Using &&
                                  c.focus.serial==homeSerial_[b]};
        }
        if(!active)return {};
        if(mode!=Mode::Using) {                              // on its way. Nothing may hit the wrong window
            if(b>=0)owner_[b]=Owner::Nobody;
            return {true};
        }
        if(!known_ || c.focus.serial!=serial_)begin(in.now,c);
        if(!c.real.id || c.real.id!=c.focus.user)return {};
        if(in.message==WM_MOUSEMOVE)return move(in,c);
        if(in.message==WM_MOUSEWHEEL || in.message==WM_MOUSEHWHEEL) {
            if(on_)return {};
            if(hand_.held && hand_.part==Part::Bar && in.message==WM_MOUSEWHEEL) {
                Hit h;h.id=hand_.held;h.part=hand_.part;
                tell(out,Event::Kind::Wheel,h,c,in.wheel);
            }
            return {true};
        }
        if(b<0)return {};
        if(on_) {owner_[b]=Owner::Real;return {};}
        owner_[b]=Owner::Nobody;
        if(waits(c.scene))return {true};                     // nobody may click what he cannot see
        const auto h=hit(c.scene,pointerAt(c.scene,hand_));
        if(!h){
            owner_[b]=b<2?Owner::Home:Owner::Nobody;
            homeSerial_[b]=c.focus.serial;
        }
        else if(!b && !hand_.held) {
            owner_[b]=Owner::Ours;
            hand_.held=h.id;hand_.part=h.part;hand_.u=h.u;hand_.v=h.v;
            tell(out,Event::Kind::Press,h,c);
        }
        return {true};
    }
    // The use is over. Presses that were swallowed keep their releases.
    void end() noexcept {known_=on_=false;letGo();hand_.onContent=false;hand_.zone=Zone::Game;}
    bool owns() const noexcept {                             // a pressed button is ours
        for(const auto o:owner_)if(o!=Owner::Free && o!=Owner::Real)return true;
        return false;
    }
    const Hand& hand() const noexcept {return hand_;}
private:
    enum class Owner:uint8_t{Free,Real,Ours,Home,Nobody};    // Free: pressed before we looked
    Owner owner_[4]{};
    uint32_t homeSerial_[4]{};
    Hand hand_{};
    uint32_t serial_{},count_{0x80000000u};                  // apart from the numbers of the hand in Play
    bool known_{},on_{};

    static constexpr int button(UINT message) noexcept {
        switch(message) {
        case WM_LBUTTONDOWN:case WM_LBUTTONUP:return 0;
        case WM_RBUTTONDOWN:case WM_RBUTTONUP:return 1;
        case WM_MBUTTONDOWN:case WM_MBUTTONUP:return 2;
        case WM_XBUTTONDOWN:case WM_XBUTTONUP:return 3;
        default:return -1;
        }
    }
    static constexpr bool down(UINT message) noexcept {
        return message==WM_LBUTTONDOWN || message==WM_RBUTTONDOWN || message==WM_MBUTTONDOWN || message==WM_XBUTTONDOWN;
    }
    static bool holds(const RECT& r,POINT p) noexcept {return p.x>=r.left && p.x<r.right && p.y>=r.top && p.y<r.bottom;}
    static bool onUsed(const Real& real,POINT p) noexcept {
        if(holds(real.bounds,p))return true;
        for(unsigned i=0;i<real.popupCount && i<maxPopups;++i)if(holds(real.popups[i],p))return true;
        return false;
    }
    bool waits(const Scene& scene) const noexcept {return scene.handSerial==hand_.serial && !scene.ringSeen;}
    void letGo() noexcept {hand_.held=0;hand_.part=Part::None;}
    void at(const Real& real,POINT p) noexcept {
        const float w=float(std::max(1L,real.bounds.right-real.bounds.left)),h=float(std::max(1L,real.bounds.bottom-real.bounds.top));
        hand_.u=(float(p.x-real.bounds.left)+.5f)/w;hand_.v=(float(p.y-real.bounds.top)+.5f)/h;
    }
    void begin(POINT now,const MouseContext& c) noexcept {
        known_=on_=true;serial_=c.focus.serial;
        letGo();
        hand_.zone=Zone::Game;hand_.onContent=true;
        at(c.real,now);
    }
    MouseOut move(const MouseIn& in,const MouseContext& c) noexcept {
        if(on_) {
            // While a button is held the cursor may go anywhere, so that a
            // selection can run past the edge.
            const bool held=std::any_of(std::begin(owner_),std::end(owner_),[](Owner o) {return o==Owner::Real;});
            if(held || onUsed(c.real,in.to)) {at(c.real,in.to);return {};}
            const auto& r=c.real.bounds;
            const POINT edge{std::clamp(in.to.x,r.left,std::max(r.left,r.right-1)),std::clamp(in.to.y,r.top,std::max(r.top,r.bottom-1))};
            at(c.real,edge);
            const Item* item=find(c.scene,c.focus.user);
            if(!item)return {true};
            on_=false;
            hand_.onContent=false;hand_.zone=Zone::Free;hand_.serial=++count_;
            direction(item->place.point(hand_.u,hand_.v),hand_.startYaw,hand_.startPitch);
            hand_.x=in.to.x-edge.x;hand_.y=in.to.y-edge.y;
            return {true};
        }
        hand_.x+=in.to.x-in.now.x;hand_.y+=in.to.y-in.now.y;
        if(hand_.held)return {true};
        const auto h=hit(c.scene,pointerAt(c.scene,hand_));
        if((h.part!=Part::Content && h.part!=Part::Popup) || h.id!=c.focus.user)return {true};
        on_=true;
        hand_.onContent=true;hand_.zone=Zone::Game;hand_.u=h.u;hand_.v=h.v;
        const auto& r=c.real.bounds;
        POINT p{r.left+LONG(std::floor(h.u*float(r.right-r.left))),r.top+LONG(std::floor(h.v*float(r.bottom-r.top)))};
        if(h.part==Part::Content)p={std::clamp(p.x,r.left,std::max(r.left,r.right-1)),std::clamp(p.y,r.top,std::max(r.top,r.bottom-1))};
        return {true,true,p};
    }
    static const Item* find(const Scene& scene,Id id) noexcept {
        for(unsigned i=0;i<scene.count && i<maxItems;++i)
            if(scene.items[i].whole==Part::Content && scene.items[i].id==id)return &scene.items[i];
        return nullptr;
    }
    void tell(Event& out,Event::Kind kind,const Hit& h,const MouseContext& c,int amount=0) const noexcept {
        out={};
        out.kind=kind;out.hit=h;out.amount=amount;out.time=c.now;
        const auto s=pointerAt(c.scene,hand_);
        out.yaw=s.yaw;out.pitch=s.pitch;
    }
};
} // namespace vr::pane
