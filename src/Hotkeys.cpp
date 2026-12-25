#include "Hotkeys.h"
#include <algorithm>

namespace vr {
namespace {
constexpr uint16_t leftArrow=KeyChord::extended|0x4b,rightArrow=KeyChord::extended|0x4d;
bool modifier(uint16_t code) {
    const auto plain=code&0xff;
    return !(code&KeyChord::mouse) && (plain==0x1d || plain==0x38 || code==0x2a || code==0x36);
}
bool arrow(uint16_t code) {return code==leftArrow || code==rightArrow;}
uint16_t scan(WPARAM key,LPARAM l) {
    unsigned code=unsigned(l>>16)&0xff;
    // Some tools send a key without its position.
    if(!code) code=MapVirtualKeyW(UINT(key),MAPVK_VK_TO_VSC)&0xff;
    return code ? uint16_t(code|((l>>24)&1 ? KeyChord::extended : 0)) : uint16_t(0);
}
bool isDown(int key) {return (GetKeyState(key)&0x8000)!=0;}
uint8_t modifiers() {
    return uint8_t((isDown(VK_CONTROL)?KeyChord::ctrl:0)|(isDown(VK_MENU)?KeyChord::alt:0)|(isDown(VK_SHIFT)?KeyChord::shift:0));
}
}

const char* Hotkeys::title(KeyAction a) {
    constexpr const char* names[]{"Open this menu","Recenter","Start or stop VR","Flat game screen","Next mode","Show performance","Windows in VR"};
    return names[size_t(a)];
}
const char* Hotkeys::hint(KeyAction a) {
    constexpr const char* texts[]{"Opens and closes this window.","Puts the view and the HUD straight in front of you.",
        "Starts VR in the mode you used last.","Shows the whole game picture on a screen. Press again to go back.",
        "Changes between Depth, True VR Orbit and True VR Fixed.","Shows or hides the small performance display.",
        "Opens your windows. From another program it goes back to the game."};
    return texts[size_t(a)];
}

std::string Hotkeys::name(const KeyChord& k) {
    if(!k) return "Not set";
    std::string out;
    if(k.mods&KeyChord::ctrl) out+="Ctrl+";
    if(k.mods&KeyChord::alt) out+="Alt+";
    if(k.mods&KeyChord::shift) out+="Shift+";
    if(k.code&KeyChord::mouse) {
        const unsigned button=k.code&0xff;
        return out+(button==3 ? std::string("Middle mouse") : "Mouse "+std::to_string(button));
    }
    wchar_t wide[64]{};
    char text[192]{};
    const LONG at=LONG(k.code&0xff)<<16|(k.code&KeyChord::extended ? 1L<<24 : 0);
    const int n=GetKeyNameTextW(at,wide,64);
    if(n<=0 || WideCharToMultiByte(CP_UTF8,0,wide,-1,text,sizeof text,nullptr,nullptr)<=0) return out+"key "+std::to_string(k.code&0xff);
    return out+text;
}

const char* Hotkeys::refused(const KeyChord& k,bool arrows) {
    if(!k) return nullptr;
    if(k.code&KeyChord::mouse) return (k.code&0xff)<3 ? "The left and right mouse buttons belong to the game." : nullptr;
    if(modifier(k.code)) return "Add another key.";
    if(k.code==(KeyChord::extended|0x5b) || k.code==(KeyChord::extended|0x5c)) return "The Windows key cannot be used.";
    if(k.code==0x01) return "Esc cannot be used.";
    if((k.mods&KeyChord::alt) && (k.code==0x3e || k.code==0x0f || k.code==0x1c)) return "Windows or the game already uses this.";
    if(arrows && arrow(k.code)) return "GW2VR turns your character with this key.";
    return nullptr;
}

void Hotkeys::bind(const std::array<KeyChord,count>& keys,bool arrows,bool windows) noexcept {
    for(size_t i=0;i<count;++i) bound_[i]=refused(keys[i],arrows) || (!windows && i==size_t(KeyAction::Windows)) ? 0 : pack(keys[i]);
    arrows_=arrows;
}

void Hotkeys::reset() noexcept {
    for(auto& b:bound_) b=0;
    pressed_=0;
    typing_=false;
    ignore();
}

bool Hotkeys::answer(KeyChord& out) noexcept {
    const auto got=offer_.exchange(0);
    if(!got) return false;
    out.code=uint16_t(got);
    out.mods=uint8_t(got>>16);
    return true;
}

bool Hotkeys::hold(uint16_t code) noexcept {
    // A full list means that releases went missing. Start over.
    auto free=std::find(held_.begin(),held_.end(),uint16_t(0));
    if(free==held_.end()) {held_={};free=held_.begin();}
    *free=code;
    return true;
}

bool Hotkeys::message(UINT msg,WPARAM w,LPARAM l) noexcept {
    switch(msg) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: case WM_CHAR: case WM_SYSCHAR:
    case WM_DEADCHAR: case WM_SYSDEADCHAR: case WM_KILLFOCUS: case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK:
    case WM_MBUTTONUP: case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: case WM_XBUTTONUP:
        return message(msg,w,l,modifiers(),isDown(VK_RMENU) && isDown(VK_LCONTROL));
    default: return false;
    }
}

bool Hotkeys::message(UINT msg,WPARAM w,LPARAM l,uint8_t mods,bool altGr) noexcept {
    uint16_t code{};
    bool down{},repeat{};
    switch(msg) {
    case WM_KILLFOCUS: held_={};return false;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: down=true;repeat=(l>>30)&1;[[fallthrough]];
    case WM_KEYUP: case WM_SYSKEYUP: code=scan(w,l);break;
    // The letter of a key that we took must not reach a text field.
    case WM_CHAR: case WM_SYSCHAR: case WM_DEADCHAR: case WM_SYSDEADCHAR:
        code=scan(0,l);
        return code && std::find(held_.begin(),held_.end(),code)!=held_.end();
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: down=true;[[fallthrough]];
    case WM_MBUTTONUP: code=KeyChord::mouse|3;break;
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: down=true;[[fallthrough]];
    case WM_XBUTTONUP: code=uint16_t(KeyChord::mouse|(HIWORD(w)==XBUTTON2 ? 5 : 4));break;
    default: return false;
    }
    if(!code) return false;
    const auto held=std::find(held_.begin(),held_.end(),code);
    if(held!=held_.end()) {
        if(!down) {*held=0;return true;}
        if(repeat) return true;
        *held=0; // the release went to another window
    }
    if(!down || repeat || modifier(code)) return false;
    const KeyChord chord{code,mods};
    if(listening_.exchange(false)) {
        offer_=some|(code==0x01 ? 0 : pack(chord));
        return hold(code);
    }
    // While someone types, only chords that make no letter may act.
    if(typing_ && (altGr || !(mods&(KeyChord::ctrl|KeyChord::alt))) && !(code&KeyChord::mouse)) return false;
    if(arrows_ && arrow(code)) return false;
    const auto want=pack(chord);
    for(size_t i=0;i<count;++i) if(bound_[i]==want) {
        const auto action=KeyAction(i);
        // Two quick presses of a switch cancel out, like two slow ones.
        if(action==KeyAction::Menu || action==KeyAction::FullScreen || action==KeyAction::Performance || action==KeyAction::Windows) pressed_^=bit(action);
        else pressed_|=bit(action);
        return hold(code);
    }
    return false;
}
} // namespace vr
