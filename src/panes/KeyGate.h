#pragma once
#include "Types.h"

// Which key goes where. No Windows calls in the class. Package C.
//
// One gate stands behind the keyboard hook, a second one in the game's window
// callback, where the keys of a pinned panel arrive without any hook. Both
// belong to one thread each.
namespace vr::pane {
struct KeyIn{uint8_t key{};bool up{};
             bool alt{};                                     // an Alt key is down once this event has happened
             bool ctrl{},shift{},win{};uint64_t time{};};    // GetTickCount64
struct KeyState{bool panel{},pinned{},allowed{};};           // allowed: our Alt+Tab may act now
class KeyGate{
public:
    static constexpr uint64_t tap=150,pace=120,lapse=2000,vanish=150;
    // A key that is held repeats at least this often, also with the slow
    // repeat that Windows offers as an aid. A press after a longer silence is
    // a new one, and the release went where we could not see it.
    static constexpr uint64_t silence=2500;
    static constexpr int panelKeys=9;
    static constexpr int panelKey(uint8_t key) noexcept {    // -1: no key of the panel
        switch(key) {
        case VK_TAB:return 0;case VK_LEFT:return 1;case VK_RIGHT:return 2;case VK_RETURN:return 3;case VK_SPACE:return 4;
        case VK_ESCAPE:return 5;case VK_UP:return 6;case VK_DOWN:return 7;case VK_F4:return 8;default:return -1;
        }
    }
    static constexpr bool isAlt(uint8_t key) noexcept {return key==VK_MENU || key==VK_LMENU || key==VK_RMENU;}
    static constexpr bool modifier(uint8_t key) noexcept {
        return (key>=VK_LSHIFT && key<=VK_RMENU) || key==VK_SHIFT || key==VK_CONTROL || key==VK_MENU || key==VK_LWIN || key==VK_RWIN;
    }

    // True: swallow. out.kind None: nothing to tell. Letting go of Alt passes
    // and still has something to tell. Open: amount -1 if Shift was held.
    bool step(const KeyIn& in,const KeyState& s,Event& out) noexcept {
        out={};
        if(s.allowed || s.panel)ended_=0;
        else if(!ended_)ended_=in.time|1;
        follow(in.time,s,out);
        if(modifier(in.key)) {
            if(in.up && !in.alt && isAlt(in.key) && open_) {
                open_=false;
                tell(out,!moved_ && !past(in.time,opened_,tap) ? Event::Kind::Tap : Event::Kind::Choose,in.time);
            }
            return false;
        }
        auto& k=keys_[in.key];
        // After the end of a lease a press stays ours for a while, not for good.
        if(k.what==What::Ours && ended_ && past(in.time,ended_,lapse))k={};
        if(in.up) {
            const bool ours=k.what==What::Ours;
            k={};
            return ours;
        }
        if(k.what!=What::Free) {
            if(!k.last || !past(in.time,k.last,silence)) {
                k.last=in.time;
                if(k.what==What::Ours)repeat(in,s,out);
                return k.what!=What::Passed;
            }
            k={};
        }
        if(panelKey(in.key)<0)return false;                  // passes and is not stored
        const bool ours=!in.ctrl && !in.win && press(in,s,out);
        k={in.time,ours?What::Ours:What::Passed};
        return ours;
    }
    // Keys that are held while the focus moves: no repeats until released.
    // As GetKeyboardState writes them, bit 0x80 is down.
    void mute(const uint8_t (&down)[256]) noexcept {
        for(int i=0;i<256;++i)
            if((down[i]&0x80) && !modifier(uint8_t(i)) && keys_[i].what!=What::Ours)keys_[i]={0,What::Muted};
    }
    // This key of the panel is held, and its press went elsewhere before this gate saw anything.
    void passed(uint8_t key,uint64_t now) noexcept {
        if(panelKey(key)>=0 && keys_[key].what==What::Free)keys_[key]={now,What::Passed};
    }
    // Every 50 ms while open(). True: out has something to tell. Only ever
    // closes the panel, never chooses.
    bool tick(uint64_t now,bool altDown,const KeyState& s,Event& out) noexcept {
        out={};
        follow(now,s,out);
        if(open_ && !altDown) {open_=false;tell(out,Event::Kind::Close,now);}
        return out.kind!=Event::Kind::None;
    }
    bool open() const noexcept {return open_;}               // opened by Alt+Tab, and Alt is still held
    bool owns(uint8_t key) const noexcept {return keys_[key].what==What::Ours;}
    bool owns() const noexcept {
        for(int key=0;key<256;++key)if(panelKey(uint8_t(key))>=0 && owns(uint8_t(key)))return true;
        return false;
    }
private:
    enum class What:uint8_t{Free,Passed,Ours,Muted};         // Passed only for the panel's own keys
    struct Key{uint64_t last{};What what{};} keys_[256]{};
    uint64_t opened_{},stepped_{},shown_{},ended_{};
    bool open_{},moved_{};

    static constexpr bool past(uint64_t now,uint64_t then,uint64_t limit) noexcept {return now>then && now-then>=limit;}
    static void tell(Event& out,Event::Kind kind,uint64_t time,int amount=0) noexcept {out={};out.kind=kind;out.time=time;out.amount=amount;}
    // In doubt it closes: the lease ended, another window is in front, or the
    // headset has closed the panel itself.
    void follow(uint64_t now,const KeyState& s,Event& out) noexcept {
        if(!open_)return;
        if(s.panel)shown_=now;
        if(s.allowed && !(shown_ && !s.panel && past(now,shown_,vanish)))return;
        open_=false;
        tell(out,Event::Kind::Close,now);
    }
    void go(const KeyIn& in,Event& out,int by) noexcept {
        moved_=true;stepped_=in.time;
        tell(out,Event::Kind::Step,in.time,by);
    }
    bool press(const KeyIn& in,const KeyState& s,Event& out) noexcept {
        const bool any=open_ || (s.panel && s.pinned);
        if(in.key==VK_TAB) {
            if(!in.alt || !s.allowed)return false;
            if(any)go(in,out,in.shift?-1:1);
            else {
                open_=true;moved_=in.shift;shown_=0;opened_=stepped_=in.time;
                tell(out,Event::Kind::Open,in.time,in.shift?-1:1);
            }
            return true;
        }
        if(!any)return false;
        switch(in.key) {
        case VK_LEFT:go(in,out,-1);break;
        case VK_RIGHT:go(in,out,1);break;
        case VK_RETURN:case VK_SPACE:open_=false;tell(out,Event::Kind::Choose,in.time);break;
        case VK_ESCAPE:open_=false;tell(out,Event::Kind::Close,in.time);break;
        default:break;                                       // Up, Down, F4: nothing, and nobody else gets them
        }
        return true;
    }
    void repeat(const KeyIn& in,const KeyState& s,Event& out) noexcept {
        if(!(open_ || (s.panel && s.pinned)) || !past(in.time,stepped_,pace))return;
        if(in.key==VK_LEFT || in.key==VK_RIGHT)go(in,out,in.key==VK_LEFT?-1:1);
        else if(in.key==VK_TAB && in.alt && s.allowed && !in.ctrl && !in.win)go(in,out,in.shift?-1:1);
    }
};
// First thing in the add-on's window callback. True: the game must not see
// it. In InputThread.cpp.
bool withhold(HWND,UINT message,WPARAM,LPARAM) noexcept;
} // namespace vr::pane
