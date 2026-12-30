#pragma once
#include "Board.h"
#include "KeyGate.h"
#include <memory>

// The thread of the keyboard hook, of the key that leads home, and of the
// mouse hook while a window is used.
namespace vr::pane {
// Can our Alt+Tab work? For the line below its switch in the menu.
enum class AltTab:uint8_t{Off,                               // switched off, or no True VR at the moment
                          Waiting,                           // the hook stands, no key has come by yet
                          Ready,
                          GameReads,                         // the game reads the keyboard as raw input. Then Windows shows
                                                             // no key press to a hook in the same process
                          Refused};                          // Windows did not let it work. Next try when the game comes to the front

// May the hook act at this moment? Everything it asks can be read in a hook callback.
inline KeyState hookKeys(const Hub& h,HWND front,uint64_t now) noexcept {
    const HWND game=h.game;
    const bool ours=h.enabled && h.awake && game && front==game && h.lease.play(now),pinned=h.pinned;
    return {ours && h.panel && !(pinned && h.menuOpen),pinned,ours && h.altTab && h.keysPrimed && !h.probing};
}
// The same for the game's window callback. There only a pinned panel takes keys.
inline KeyState windowKeys(const Hub& h,uint64_t now) noexcept {
    return {h.enabled && h.panel && h.pinned && !h.menuOpen && h.lease.play(now),true,false};
}

// Where the keyboard hook lives. Today in this process. If the game reads the
// keyboard as raw input, a small helper program could stand behind the same
// three calls, and nothing else would change.
struct KeyPort{
    virtual bool deaf() noexcept=0;                          // a hook here would hear no key press
    virtual bool install() noexcept=0;
    virtual void remove() noexcept=0;
protected:
    ~KeyPort()=default;
};
// When the hook stands. No key is ever sent to try it: the first real key
// press that it hears is the proof, and one that only the game's window has
// seen is the proof of the opposite.
class HookKeeper{
public:
    struct Now{bool wanted{},owns{},front{};uint64_t time{};}; // owns: a swallowed key is still down. front: the game is
    explicit HookKeeper(KeyPort& port) noexcept:port_(port) {}
    void beat(const Now&) noexcept;
    void heard() noexcept {if(stands_) {state_=AltTab::Ready;tries_=0;}}
    void missed() noexcept {missed_=true;}
    void drop() noexcept;
    bool stands() const noexcept {return stands_;}
    AltTab state() const noexcept {return state_;}
private:
    KeyPort& port_;
    uint64_t looked_{},tried_{},unwanted_{};
    unsigned tries_{};
    AltTab state_{};
    bool stands_{},deaf_{},front_{},missed_{};
    void take() noexcept {if(stands_)port_.remove();stands_=false;}
};

struct HotKey{UINT key{},mods{};                             // as RegisterHotKey takes them
              explicit operator bool() const noexcept {return key!=0;}
              bool operator==(const HotKey& o) const noexcept {return key==o.key && mods==o.mods;}};
// From hub.homeChord. Empty for mouse buttons, and for keys that would be
// taken from every other program: without Ctrl or Alt only F1 to F24 may be.
HotKey homeKey(uint32_t chord,HKL layout) noexcept;
struct HomePort{
    virtual bool claim(HotKey) noexcept=0;
    virtual void release() noexcept=0;
    virtual bool down(UINT key) noexcept=0;
protected:
    ~HomePort()=default;
};
// The registered key exists exactly while another program is in front. Only
// when it was just used does it stay until it is let go: otherwise its repeats
// would reach the game and open the panel there.
class HomeKeeper{
public:
    explicit HomeKeeper(HomePort& port) noexcept:port_(port) {}
    void beat(bool away,HotKey want,uint64_t now) noexcept;
    void used() noexcept {held_=bool(have_);}
    void drop() noexcept {if(have_)port_.release();have_={};held_=false;}
    bool ready() const noexcept {return bool(have_);}
private:
    HomePort& port_;
    HotKey have_{};
    uint64_t failed_{};
    bool held_{};
};

// A thread that is asked to end and gets 500 ms for it. If it hangs, it keeps
// what it needs, and the DLL stays loaded.
struct Loop{
    std::atomic<bool> stop{};
    std::atomic<DWORD> id{};                                 // set once its message queue exists
    virtual ~Loop()=default;
    virtual void run() noexcept=0;
    virtual void abandon() noexcept {}                       // the 500 ms are over. Called by the thread that waited
};
class Runner{
public:
    Runner()=default;
    Runner(const Runner&)=delete;
    Runner& operator=(const Runner&)=delete;
    ~Runner() {stop();}
    bool start(std::shared_ptr<Loop>) noexcept;
    void stop() noexcept;
    bool running() const noexcept {return thread_!=nullptr;}
    // A timed-out stop releases the handle before the last hub write.
    static bool drained() noexcept;
private:
    std::shared_ptr<Loop> loop_;
    HANDLE thread_{};
};
inline std::atomic<DWORD> deskThread{};                      // to wake the desk worker

class InputThread{
public:
    bool start() noexcept;
    void stop() noexcept;                                    // hooks first, then join, 500 ms
    static void drop() noexcept;                             // any thread, only posts
    static AltTab altTab() noexcept;                         // any thread
    // For the desk thread, while a window is used.
    static bool arm() noexcept;                              // the mouse hook stands, at most 100 ms
    static void disarm() noexcept;                           // out as soon as no swallowed button is down
    static bool settle() noexcept;                           // keys that are down type nothing until released, 20 ms
private:
    Runner runner_;
};
} // namespace vr::pane
