#include "Window.h"
#include "MenuInput.h"
#include "Log.h"
#include <imgui.h>
#include <backends/imgui_impl_win32.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <new>
#include <string>
#include <vector>
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND,UINT,WPARAM,LPARAM);
namespace gw2vr::window {
void (*onClose)()=nullptr;
void (*onDestroy)()=nullptr;
namespace {
struct Shortcut { std::string id; INPUTBINDS_PROCESS call; Chord chord; bool down{}; };
struct Escape { std::string name; bool* open; };
std::mutex lists;  // callbacks, shortcuts and Escape. Never held during a call.
std::mutex inputs; // ImGui's input fields
std::vector<WNDPROC_CALLBACK> callbacks;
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
unsigned unseen{},released{}; // presses no frame has read yet, and those already over
bool gameKeys[256]{};
bool escapeHeld{};
std::atomic<int> calling{};
std::atomic<DWORD> callingThread{};
struct Calling {
    Calling() { callingThread=GetCurrentThreadId(); ++calling; }
    ~Calling() { --calling; }
};
// After a removal the caller may free what the callback uses.
void settle() {
    for(int i=0;i<100 && calling && callingThread!=GetCurrentThreadId();++i) Sleep(1);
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
    std::vector<Shortcut> release;
    {
        std::lock_guard guard(lists);
        for(auto& s:shortcuts) if(s.down) { s.down=false; release.push_back(s); }
    }
    { const Calling scope; for(auto& s:release) s.call(s.id.c_str(),true); }
    if(std::exchange(menuCapture,false) && GetCapture()==window.load()) ReleaseCapture();
    gameButtons=ourButtons=0;
    std::memset(gameKeys,0,sizeof gameKeys);
    escapeHeld=false;
    std::lock_guard guard(inputs);
    unseen=released=0;
    if(!ImGui::GetCurrentContext()) return;
    auto& io=ImGui::GetIO();
    std::fill(std::begin(io.KeysDown),std::end(io.KeysDown),false);
    std::fill(std::begin(io.MouseDown),std::end(io.MouseDown),false);
}
// True when a press belongs to a shortcut of ours.
bool shortcut(UINT m,LPARAM lp) {
    const bool down=m==WM_KEYDOWN || m==WM_SYSKEYDOWN;
    const UINT scan=UINT(lp>>16)&0x1ff; // with the extended bit
    Shortcut hit{};
    bool repeat=false;
    {
        std::lock_guard guard(lists);
        for(auto& s:shortcuts) {
            if(!s.chord.scan || s.chord.scan!=scan) continue;
            if(down) {
                if(s.down) { repeat=true; break; }
                if(s.chord.ctrl!=held(VK_CONTROL) || s.chord.alt!=held(VK_MENU) || s.chord.shift!=held(VK_SHIFT)) continue;
                if(lp&(1<<30)) continue; // held since before the modifiers
                s.down=true;
            } else if(!s.down) continue;
            else s.down=false;
            hit=s;
            break;
        }
    }
    if(repeat) return true;
    if(!hit.call) return false;
    const Calling scope;
    hit.call(hit.id.c_str(),!down);
    return true;
}
bool escape(UINT m,WPARAM wp) {
    if(wp!=VK_ESCAPE) return false;
    if(m==WM_KEYUP) return std::exchange(escapeHeld,false);
    if(m!=WM_KEYDOWN) return false;
    if(escapeHeld) return true;
    std::lock_guard guard(lists);
    for(auto e=escapes.rbegin();e!=escapes.rend();++e) if(e->open && *e->open) {
        *e->open=false;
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
bool feed(HWND w,UINT m,WPARAM wp,LPARAM lp,int& grab,bool widgetOnly=false) {
    std::lock_guard guard(inputs);
    if(!ImGui::GetCurrentContext() || !ImGui::GetIO().BackendPlatformName) return false;
    auto& io=ImGui::GetIO();
    bool down{};
    const int b=button(m,wp,down);
    if(b>=0) {
        const unsigned bit=1u<<b;
        // ImGui reads the buttons once per frame. A quick click is over
        // before that, so its release waits until the press was read.
        const auto press=[&]{io.MouseDown[b]=true;unseen|=bit;released&=~bit;};
        const auto release=[&]{if(unseen&bit) released|=bit;else io.MouseDown[b]=false;};
        if(down) {
            if((io.WantCaptureMouse || ourButtons) && !gameButtons) {
                ourButtons|=bit;
                hostlink::settings.buttons=ourButtons;
                press();
                if(!widgetOnly)grab=1;
                return true;
            }
            if(widgetOnly)return false;
            gameButtons|=bit;
            press();
            return false;
        }
        // A release goes to whoever got the press.
        if(ourButtons&bit) {
            ourButtons&=~bit;
            hostlink::settings.buttons=ourButtons;
            release();
            if(!ourButtons) grab=-1;
            return true;
        }
        if(widgetOnly)return false;
        gameButtons&=~bit;
        release();
        return false;
    }
    const bool overMenu=io.WantCaptureMouse && !gameButtons;
    switch(m) {
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        if(!overMenu) return false;
        ImGui_ImplWin32_WndProcHandler(w,m,wp,lp);
        return true;
    case WM_MOUSEMOVE: return overMenu;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        ImGui_ImplWin32_WndProcHandler(w,m,wp,lp);
        if(io.WantTextInput && m==WM_KEYDOWN) return true; // Alt+F4 stays with the game
        if(wp<256) gameKeys[wp]=true;
        return false;
    case WM_KEYUP: case WM_SYSKEYUP:
        ImGui_ImplWin32_WndProcHandler(w,m,wp,lp);
        if(wp<256 && std::exchange(gameKeys[wp],false)) return false;
        return io.WantTextInput;
    case WM_CHAR:
        ImGui_ImplWin32_WndProcHandler(w,m,wp,lp);
        return io.WantTextInput;
    }
    return false;
}
// The route is only for physical button edges and the wheel. A slider
// holds its button across its border, but never holds GW2's camera capture.
bool widget(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    if(window.load()!=w)return false;
    int grab=0;
    const bool ours=feed(w,m,wp,lp,grab,true);
    if(grab<0 && std::exchange(menuCapture,false) && !gameButtons && GetCapture()==w) ReleaseCapture();
    return ours;
}
bool menu(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    int grab=0;
    const bool ours=feed(w,m,wp,lp,grab);
    if(grab>0 && !GetCapture()) {SetCapture(w);menuCapture=GetCapture()==w;}
    if(grab<0 && std::exchange(menuCapture,false) && !gameButtons && GetCapture()==w) ReleaseCapture();
    return ours;
}
// Raw mouse input would zoom or turn the camera while the pointer is on our
// menu. Leave everything else, above all a drag the game already owns.
bool rawOverMenu(LPARAM lp) {
    {
        std::lock_guard guard(inputs);
        if(!ImGui::GetCurrentContext() || !ImGui::GetIO().WantCaptureMouse || gameButtons) return false;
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
    std::vector<WNDPROC_CALLBACK> calls;
    {
        std::lock_guard guard(lists);
        calls=callbacks;
    }
    bool handled=false;
    if(!calls.empty()) {
        const Calling scope;
        for(auto c:calls) if(!c(w,m,wp,lp)) { handled=true; break; }
    }
    const bool key=m==WM_KEYDOWN || m==WM_SYSKEYDOWN || m==WM_KEYUP || m==WM_SYSKEYUP;
    if(handled) {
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
std::mutex& inputLock() noexcept { return inputs; }
void frameButtons() noexcept {
    // Presses the last frame has read may come up now. A click that is new to
    // this frame stays down for all of it, or the menu would see it pressed
    // and not held at the same time.
    for(int b=0;b<5;++b) if(released&~unseen&(1u<<b)) ImGui::GetIO().MouseDown[b]=false;
    released&=unseen;
    unseen=0;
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
    gameButtons=ourButtons=0;
    std::memset(gameKeys,0,sizeof gameKeys);
}
void clear() noexcept {
    std::lock_guard guard(lists);
    callbacks.clear();shortcuts.clear();escapes.clear();
}
void addCallback(WNDPROC_CALLBACK c) {
    std::lock_guard guard(lists);
    if(c && std::find(callbacks.begin(),callbacks.end(),c)==callbacks.end()) callbacks.push_back(c);
}
void removeCallback(WNDPROC_CALLBACK c) {
    {
        std::lock_guard guard(lists);
        callbacks.erase(std::remove(callbacks.begin(),callbacks.end(),c),callbacks.end());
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
