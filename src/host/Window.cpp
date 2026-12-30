#include "Window.h"
#include "MenuInput.h"
#include "Log.h"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <mutex>
#include <new>
#include <string>
#include <vector>
namespace gw2vr::window {
void (*onClose)()=nullptr;
void (*onDestroy)()=nullptr;
namespace {
struct Shortcut { std::string id; INPUTBINDS_PROCESS call; Chord chord; bool down{}; };
struct Escape { std::string name; bool* open; bool visible{},close{}; };
std::mutex lists;  // callbacks, shortcuts and Escape. Never held during a call.
std::mutex inputs; // the inbox and the last published capture decision
struct Registration { uint64_t id; WNDPROC_CALLBACK call; };
std::vector<Registration> callbacks;
uint64_t lastRegistration{};
std::vector<Shortcut> shortcuts;
std::vector<Escape> escapes;
std::atomic<HWND> window{};
// What lies beneath our procedure, for every window that ever had it. Another
// add-on may have put its own on top. Ours then stays in that window's chain
// for good and must keep passing on to the same place.
struct Place {
    std::atomic<HWND> window{};
    std::atomic<WNDPROC> before{};
    WNDPROC game{};  // the game's own procedure
    bool unicode=true;
    bool left{};     // still in the chain after detach
    Place* next{};
};
std::atomic<Place*> places{}; // never freed. A message may be on its way
Place* find(HWND w) noexcept {
    for(auto* p=places.load();p;p=p->next) if(p->window==w) return p;
    return nullptr;
}
unsigned gameButtons{},ourButtons{}; // who received the press
bool menuCapture{}; // only return a capture the menu actually took
// Window messages may arrive while another thread draws the settings menu.
// The window thread must never touch the current ImGui context or the
// add-on's visibility flags. Keep ownership immediate, delivery per frame.
struct Button {
    bool down{},shown{};
    unsigned char changes{};
    void set(bool held) noexcept {
        if(down==held)return;
        down=held;
        // Allow two fast clicks or taps, but never replay a long stale backlog.
        if(++changes>4)changes-=2;
    }
    bool read() noexcept {
        if(changes){--changes;shown=!shown;}
        return shown;
    }
};
struct Key {
    Button state{};
    bool game{};
    bool press(bool menu) noexcept {
        if(!state.down) {
            game=!menu;
            // Only queue edges the text field owns. Gameplay and system
            // keys keep their immediate state, even across focus changes.
            if(game)state={true,true,0};
            else state.set(true);
        }
        return !game;
    }
    bool release() noexcept {
        if(!state.down)return false;
        if(game)state={};
        else state.set(false);
        return !game;
    }
};
struct Inbox {
    using Characters=std::array<ImWchar16,512>;
    bool mouse{},text{},reset{};
    float wheel{},horizontal{};
    Button buttons[5]{};
    std::array<Key,256> keys{};
    Characters chars{};
    size_t count{};
} inbox;
void clearInput() noexcept {
    gameButtons=ourButtons=0;
    hostlink::settings.buttons=0;
    inbox={};inbox.reset=true;
}
bool escapeHeld{};
std::atomic<unsigned> calling{};
thread_local unsigned localCalls{};
struct Calling {
    Calling() { ++localCalls; ++calling; }
    ~Calling() { --calling; --localCalls; }
};
// Allow in-progress calls on other threads to drain without waiting for
// ourselves or hanging shutdown if the message pump is blocked.
void settle() {
    for(int i=0;i<100 && calling>localCalls;++i) Sleep(1);
}

// The usual path is one handler and one lock. Copy just the current entry
// and mark it in use before releasing the list lock. Any later entries must
// still be registered when their turn comes, even after a nested message.
bool dispatch(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    std::unique_lock guard(lists);
    if(callbacks.empty())return false;
    const Calling scope;
    const auto last=callbacks.back().id;
    auto entry=callbacks.front();
    for(;;) {
        guard.unlock();
        if(!entry.call(w,m,wp,lp))return true;
        if(entry.id==last)return false;
        guard.lock();
        const auto it=std::upper_bound(callbacks.begin(),callbacks.end(),entry.id,
            [](uint64_t id,const Registration& r){return id<r.id;});
        if(it==callbacks.end() || it->id>last)return false;
        entry=*it;
    }
}

LRESULT pass(WNDPROC to,bool unicode,HWND w,UINT m,WPARAM wp,LPARAM lp) {
    if(!to) return unicode?DefWindowProcW(w,m,wp,lp):DefWindowProcA(w,m,wp,lp);
    return unicode?CallWindowProcW(to,w,m,wp,lp):CallWindowProcA(to,w,m,wp,lp);
}
int button(UINT m,WPARAM wp,bool& down) {
    down=true;
    switch(m) {
    case WM_LBUTTONUP: down=false; [[fallthrough]];
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: return 0;
    case WM_RBUTTONUP: down=false; [[fallthrough]];
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: return 1;
    case WM_MBUTTONUP: down=false; [[fallthrough]];
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: return 2;
    case WM_XBUTTONUP: down=false; [[fallthrough]];
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: return GET_XBUTTON_WPARAM(wp)==XBUTTON1?3:4;
    }
    return -1;
}
bool held(int key) { return (GetKeyState(key)&0x8000)!=0; }
void focusLost() {
    hostlink::settings.leave();
    hostlink::settings.buttons=0;
    {
        std::vector<Shortcut> release;
        std::unique_lock guard(lists);
        for(auto& s:shortcuts) if(s.down) { s.down=false; release.push_back(s); }
        const Calling scope;
        guard.unlock();
        for(auto& s:release) s.call(s.id.c_str(),true);
    }
    if(std::exchange(menuCapture,false) && GetCapture()==window.load()) ReleaseCapture();
    escapeHeld=false;
    std::lock_guard guard(inputs);
    clearInput();
}
// True when a press belongs to a shortcut of ours.
bool shortcut(UINT m,LPARAM lp) {
    const bool down=m==WM_KEYDOWN || m==WM_SYSKEYDOWN;
    const UINT scan=UINT(lp>>16)&0x1ff; // with the extended bit
    std::unique_lock guard(lists);
    for(auto& s:shortcuts) {
        if(!s.chord.scan || s.chord.scan!=scan) continue;
        if(down) {
            if(s.down)return true;
            if(s.chord.ctrl!=held(VK_CONTROL) || s.chord.alt!=held(VK_MENU) || s.chord.shift!=held(VK_SHIFT)) continue;
            if(lp&(1<<30)) continue; // held since before the modifiers
            s.down=true;
        } else if(!s.down) continue;
        else s.down=false;
        const auto hit=s;
        const Calling scope;
        guard.unlock();
        hit.call(hit.id.c_str(),!down);
        return true;
    }
    return false;
}
bool escape(UINT m,WPARAM wp) {
    if(wp!=VK_ESCAPE) return false;
    if(m==WM_KEYUP) return std::exchange(escapeHeld,false);
    if(m!=WM_KEYDOWN) return false;
    if(escapeHeld) return true;
    std::lock_guard guard(lists);
    for(auto e=escapes.rbegin();e!=escapes.rend();++e) if(e->visible && !e->close) {
        e->close=true;
        return escapeHeld=true;
    }
    return false;
}
// Feeds our menu. True when the game must not see the message. The official
// handler takes the mouse capture on every press and drops it on release,
// which would cut the game's own camera drags short. It never sees buttons:
// "grab" asks the caller to take (1) or drop (-1) the capture for presses that
// start on our windows. Windows sends a message for that, so not in here,
// where the lock is held.
bool feed(HWND w,UINT m,WPARAM wp,LPARAM,int& grab,bool widgetOnly=false) {
    std::lock_guard guard(inputs);
    if(window.load()!=w)return false;
    bool down{};
    const int b=button(m,wp,down);
    if(b>=0) {
        const unsigned bit=1u<<b;
        auto& button=inbox.buttons[b];
        if(down) {
            if((inbox.mouse || ourButtons) && !gameButtons) {
                ourButtons|=bit;
                hostlink::settings.buttons=ourButtons;
                button.set(true);
                if(!widgetOnly)grab=1;
                return true;
            }
            if(widgetOnly)return false;
            gameButtons|=bit;
            button.set(true);
            return false;
        }
        // A release goes to whoever got the press.
        if(ourButtons&bit) {
            ourButtons&=~bit;
            hostlink::settings.buttons=ourButtons;
            button.set(false);
            if(!ourButtons && !gameButtons) grab=-1;
            return true;
        }
        if(widgetOnly)return false;
        gameButtons&=~bit;
        button.set(false);
        return false;
    }
    const bool overMenu=inbox.mouse && !gameButtons;
    switch(m) {
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        if(!overMenu) return false;
        (m==WM_MOUSEWHEEL?inbox.wheel:inbox.horizontal)+=float(GET_WHEEL_DELTA_WPARAM(wp))/WHEEL_DELTA;
        return true;
    case WM_MOUSEMOVE: return overMenu;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        return wp<inbox.keys.size() && inbox.keys[wp].press(inbox.text && m!=WM_SYSKEYDOWN);
    case WM_KEYUP: case WM_SYSKEYUP:
        return wp<inbox.keys.size() && inbox.keys[wp].release();
    case WM_CHAR:
        if(!inbox.text)return false;
        if(wp && wp<0x10000 && inbox.count<inbox.chars.size())inbox.chars[inbox.count++]=ImWchar16(wp);
        return true;
    }
    return false;
}
// The route is only for physical button edges and the wheel. A slider
// holds its button across its border, but never holds GW2's camera capture.
bool widget(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    if(window.load()!=w)return false;
    int grab=0;
    const bool ours=feed(w,m,wp,lp,grab,true);
    if(grab<0 && std::exchange(menuCapture,false) && GetCapture()==w) ReleaseCapture();
    return ours;
}
bool menu(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    int grab=0;
    const bool ours=feed(w,m,wp,lp,grab);
    if(grab>0 && !GetCapture()) {SetCapture(w);menuCapture=GetCapture()==w;}
    if(grab<0 && std::exchange(menuCapture,false) && GetCapture()==w) ReleaseCapture();
    return ours;
}
// Raw mouse input would zoom or turn the camera while the pointer is on our
// menu. Leave everything else, above all a drag the game already owns.
bool rawOverMenu(LPARAM lp) {
    {
        std::lock_guard guard(inputs);
        if(!inbox.mouse || gameButtons) return false;
    }
    RAWINPUTHEADER head{};
    UINT size=sizeof head;
    return GetRawInputData(reinterpret_cast<HRAWINPUT>(lp),RID_HEADER,&head,&size,sizeof head)==sizeof head && head.dwType==RIM_TYPEMOUSE;
}
LRESULT CALLBACK procedure(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    auto* place=find(w);
    const auto to=place?place->before.load():nullptr;
    const bool unicode=place?place->unicode:IsWindowUnicode(w)!=FALSE;
    if(m==WM_NCDESTROY && place) place->window=nullptr; // Windows may use the number again
    if(w!=window.load()) return pass(to,unicode,w,m,wp,lp);
    if(hostlink::cameraDispatch.take(w,m,wp,lp))return pass(to,unicode,w,m,wp,lp);
    if(m==WM_CLOSE && onClose) onClose();
    if(m==WM_KILLFOCUS || (m==WM_ACTIVATEAPP && !wp)) focusLost();
    const bool key=m==WM_KEYDOWN || m==WM_SYSKEYDOWN || m==WM_KEYUP || m==WM_SYSKEYUP;
    if(dispatch(w,m,wp,lp)) {
        // Nobody may be left with a key or button that never comes up.
        if(m==WM_KEYUP || m==WM_SYSKEYUP || m==WM_LBUTTONUP || m==WM_RBUTTONUP || m==WM_MBUTTONUP || m==WM_XBUTTONUP) menu(w,m,wp,lp);
        return 0;
    }
    if(key && (escape(m,wp) || shortcut(m,lp))) return 0;
    if(menu(w,m,wp,lp)) return 0;
    // While the two owners coexist, the raw input reader separates real
    // counts (pointer) from tagged counts (camera) before GW2 uses them.
    if(m==WM_INPUT && !hostlink::settings.active(w) && rawOverMenu(lp))
        return unicode?DefWindowProcW(w,m,wp,lp):DefWindowProcA(w,m,wp,lp);
    if(m==WM_DESTROY && onDestroy) onDestroy(); // may detach us. "to" stays valid.
    return pass(to,unicode,w,m,wp,lp);
}
}
void frameInput() noexcept {
    {
        std::lock_guard guard(lists);
        for(auto& e:escapes)if(std::exchange(e.close,false)) {
            *e.open=false;e.visible=false;
        }
    }
    auto& io=ImGui::GetIO();
    Inbox::Characters chars;
    size_t count;
    {
        std::lock_guard guard(inputs);
        for(int b=0;b<5;++b)io.MouseDown[b]=inbox.buttons[b].read();
        for(size_t k=0;k<inbox.keys.size();++k)io.KeysDown[k]=inbox.keys[k].state.read();
        if(std::exchange(inbox.reset,false))io.InputQueueSurrogate=0;
        io.MouseWheel+=std::exchange(inbox.wheel,0.f);
        io.MouseWheelH+=std::exchange(inbox.horizontal,0.f);
        count=std::exchange(inbox.count,0);
        std::copy_n(inbox.chars.begin(),count,chars.begin());
        std::fill_n(inbox.chars.begin(),count,ImWchar16{});
    }
    for(size_t i=0;i<count;++i)io.AddInputCharacterUTF16(chars[i]);
}
void publishInput() noexcept {
    {
        std::lock_guard guard(lists);
        for(auto& e:escapes)e.visible=*e.open && !e.close;
    }
    const auto& io=ImGui::GetIO();
    std::lock_guard guard(inputs);
    if(inbox.reset)return; // Focus was lost while this frame was drawing.
    inbox.mouse=io.WantCaptureMouse;
    inbox.text=io.WantTextInput;
}
HWND current() noexcept { return window; }
void attach(HWND w) noexcept {
    if(!w || window==w) return;
    hostlink::settings.widget=widget;
    const bool unicode=IsWindowUnicode(w)!=FALSE;
    const auto now=reinterpret_cast<WNDPROC>(unicode?GetWindowLongPtrW(w,GWLP_WNDPROC):GetWindowLongPtrA(w,GWLP_WNDPROC));
    auto* place=find(w);
    // Left in place earlier, and somebody else may be in front of it. In front
    // a second time, ours and theirs would call each other without end. The
    // game's own procedure calls nobody, so then ours has dropped out.
    if(place && (now==&procedure || (place->left && now!=place->before && now!=place->game))) { place->left=false; window=w; return; }
    if(!place) for(place=places;place;place=place->next) if(const HWND old=place->window;!old || !IsWindow(old)) break;
    if(!place) {
        place=new(std::nothrow) Place;
        if(!place) return;
        place->next=places;
        places=place;
    }
    // Another add-on may already sit in front of the game. The class still
    // knows the game's own procedure, if it lies inside the game's program.
    const auto own=unicode?GetClassLongPtrW(w,GCLP_WNDPROC):GetClassLongPtrA(w,GCLP_WNDPROC);
    const auto* base=reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    const auto* pe=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const bool inside=own>=reinterpret_cast<ULONG_PTR>(base) && own<reinterpret_cast<ULONG_PTR>(base)+pe->OptionalHeader.SizeOfImage;
    place->before=now;
    place->game=inside?reinterpret_cast<WNDPROC>(own):now;
    place->unicode=unicode;
    place->left=false;
    place->window=w;
    window=w;
    if(unicode) SetWindowLongPtrW(w,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&procedure));
    else SetWindowLongPtrA(w,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&procedure));
    log::line(LOGL_INFO,"Window ready. Steering goes to %s procedure.",inside?"the game's own":"the current");
}
void detach() noexcept {
    const HWND w=window.exchange(nullptr);
    if(!w) return;
    hostlink::settings.leave();
    hostlink::settings.buttons=0;
    if(auto* place=find(w)) {
        const bool unicode=place->unicode;
        const auto now=reinterpret_cast<WNDPROC>(unicode?GetWindowLongPtrW(w,GWLP_WNDPROC):GetWindowLongPtrA(w,GWLP_WNDPROC));
        const auto before=reinterpret_cast<LONG_PTR>(place->before.load());
        place->left=now!=&procedure;
        if(place->left) log::line(LOGL_INFO,"Another add-on sits in front of our window procedure. Ours stays and passes messages on.");
        else if(unicode) SetWindowLongPtrW(w,GWLP_WNDPROC,before);
        else SetWindowLongPtrA(w,GWLP_WNDPROC,before);
    }
    std::lock_guard guard(inputs);
    clearInput();
}
void clear() noexcept {
    std::lock_guard guard(lists);
    callbacks.clear();shortcuts.clear();escapes.clear();
}
void addCallback(WNDPROC_CALLBACK c) {
    std::lock_guard guard(lists);
    if(c && std::none_of(callbacks.begin(),callbacks.end(),[&](const auto& r){return r.call==c;}))
        callbacks.push_back({++lastRegistration,c});
}
void removeCallback(WNDPROC_CALLBACK c) {
    {
        std::lock_guard guard(lists);
        callbacks.erase(std::remove_if(callbacks.begin(),callbacks.end(),
            [&](const auto& r){return r.call==c;}),callbacks.end());
    }
    settle();
}
void addShortcut(const char* id,INPUTBINDS_PROCESS c,const char* chord) {
    if(!id || !c) return;
    const auto parsed=parseChord(chord);
    if(!parsed.scan) log::line(LOGL_WARNING,"A default shortcut could not be read.");
    std::lock_guard guard(lists);
    shortcuts.push_back({id,c,parsed});
}
void removeShortcut(const char* id) {
    if(!id) return;
    {
        std::lock_guard guard(lists);
        shortcuts.erase(std::remove_if(shortcuts.begin(),shortcuts.end(),[&](auto& s){return s.id==id;}),shortcuts.end());
    }
    settle();
}
void addEscape(const char* name,bool* open) {
    if(!name || !open) return;
    std::lock_guard guard(lists);
    escapes.push_back({name,open});
}
void removeEscape(const char* name) {
    if(!name) return;
    std::lock_guard guard(lists);
    escapes.erase(std::remove_if(escapes.begin(),escapes.end(),[&](auto& e){return e.name==name;}),escapes.end());
}
LRESULT sendToGame(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    const auto* place=w && w==window.load()?find(w):nullptr;
    if(!place || !place->game) return 0;
    // Callers read zero as "not delivered", while most messages answer zero.
    const auto r=pass(place->game,place->unicode,w,m,wp,lp);
    return r?r:1;
}
Chord parseChord(const char* text) noexcept try {
    Chord c;
    std::string all=text?text:"",part;
    for(size_t i=0;i<=all.size();++i) {
        if(i<all.size() && all[i]!='+') { part+=char(std::toupper(static_cast<unsigned char>(all[i]))); continue; }
        if(part=="CTRL") c.ctrl=true;
        else if(part=="ALT") c.alt=true;
        else if(part=="SHIFT") c.shift=true;
        else if(part.size()==1) {
            // By place on the keyboard, so the key follows the user's layout.
            const SHORT key=VkKeyScanA(char(std::tolower(static_cast<unsigned char>(part[0]))));
            c.scan=key==-1?0:MapVirtualKeyW(LOBYTE(key),MAPVK_VK_TO_VSC);
        }
        else return {};
        part.clear();
    }
    return c;
} catch(...) { return {}; }
}
