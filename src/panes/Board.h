#pragma once
#include "Types.h"
#include <atomic>
#include <cstring>
#include <type_traits>

namespace vr::pane {
// One writer, any number of readers, no lock. A reader that meets the writer
// looks again for a few microseconds, which is longer than any store takes.
// If the writer was interrupted in the middle, it gives up and uses what it had.
template<class T> class Latest{
    static_assert(std::is_trivially_copyable_v<T> && std::is_default_constructible_v<T>);
    static_assert(std::atomic<uint64_t>::is_always_lock_free && std::atomic<uint32_t>::is_always_lock_free);
    static constexpr size_t words=(sizeof(T)+7)/8;
    std::atomic<uint32_t> turn_{};
    std::atomic<uint64_t> data_[words]{};
public:
    void store(const T& value) noexcept {
        uint64_t raw[words]{};
        std::memcpy(raw,&value,sizeof value);
        const auto turn=turn_.load(std::memory_order_relaxed);
        turn_.store(turn+1,std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for(size_t i=0;i<words;++i)data_[i].store(raw[i],std::memory_order_relaxed);
        turn_.store(turn+2,std::memory_order_release);
    }
    bool load(T& out) const noexcept {
        uint64_t raw[words];
        for(int attempt=0;attempt<200;++attempt) {
            const auto turn=turn_.load(std::memory_order_acquire);
            if(!turn)return false;                 // nothing written yet
            if(turn&1) {YieldProcessor();continue;}
            for(size_t i=0;i<words;++i)raw[i]=data_[i].load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if(turn_.load(std::memory_order_relaxed)!=turn)continue;
            std::memcpy(&out,raw,sizeof out);
            return true;
        }
        return false;
    }
};

// One producer thread, one consumer thread. Full: push refuses.
template<class T,unsigned N> class Queue{
    static_assert(N && !(N&(N-1)) && std::is_trivially_copyable_v<T>);
    T items_[N]{};
    std::atomic<uint32_t> in_{},out_{};
public:
    bool push(const T& value) noexcept {
        const auto in=in_.load(std::memory_order_relaxed);
        if(in-out_.load(std::memory_order_acquire)>=N)return false;
        items_[in&(N-1)]=value;
        in_.store(in+1,std::memory_order_release);
        return true;
    }
    bool pop(T& value) noexcept {
        const auto out=out_.load(std::memory_order_relaxed);
        if(out==in_.load(std::memory_order_acquire))return false;
        value=items_[out&(N-1)];
        out_.store(out+1,std::memory_order_release);
        return true;
    }
};

// A function that another thread may take away, for example because the code
// behind it is about to be removed. Any number of callers.
template<class... A> class Door{
public:
    using Call=bool(*)(A...) noexcept;
    void open(Call call) noexcept {call_=call;}
    bool operator()(A... a) noexcept {         // false: closed
        ++inside_;                             // before the look at call_, so that shut() sees one of the two
        const Call call=call_;
        const bool done=call && call(a...);
        --inside_;
        return done;
    }
    // True: nobody is inside and nobody will be. False: a call hangs, so
    // what it needs must stay.
    bool shut(uint32_t ms) noexcept {
        call_=nullptr;
        const auto from=GetTickCount64();
        for(int i=0;inside_;++i) {
            if(GetTickCount64()-from>ms)return false;
            if(i<1000)SwitchToThread();else Sleep(1); // most calls end at once
        }
        return true;
    }
    explicit operator bool() const noexcept {return call_.load()!=nullptr;}
private:
    std::atomic<Call> call_{};
    std::atomic<uint32_t> inside_{};
};

// Who proved recently that he is alive. Times are GetTickCount64.
struct Lease{
    std::atomic<uint64_t> headset{},game{},desk{};
    static bool fresh(uint64_t stamp,uint64_t now,uint64_t limit) noexcept {return stamp && (now<=stamp || now-stamp<=limit);}
    bool play(uint64_t now) const noexcept {return fresh(headset,now,300) && fresh(game,now,2000);}
    bool use(uint64_t now) const noexcept {return fresh(headset,now,300) && fresh(desk,now,500);}
    bool park(uint64_t now) const noexcept {return fresh(headset,now,300) && fresh(game,now,250);}
};

struct Source{Latest<Hand> hand;Queue<Event,64> events;};

// A return click belongs to the window that owned the original press.
// Carry its focus serial across the thread boundary so a delayed release
// cannot raise the game over a newer window or over a Windows dialog.
enum class HomeCause:uint32_t{None,Click,Shortcut,Closed};
struct HomeRequest {
    HomeCause cause{};
    uint32_t serial{};
    explicit operator bool() const noexcept {return cause!=HomeCause::None;}
    bool current(const Focus& focus) const noexcept {
        return (cause!=HomeCause::Click && cause!=HomeCause::Closed) ||
            (focus.mode==Mode::Using && focus.serial==serial);
    }
};
static_assert(std::atomic<HomeRequest>::is_always_lock_free);
struct Hub{
    Latest<Scene> scene;                   // headset thread
    Source play;                           // game window thread: mouse in Play, keys of a pinned panel
    Source desk;                           // input thread: keyboard hook, mouse hook in use mode
    Latest<Focus> focus;                   // desk thread
    Latest<Real> real;                     // desk thread
    Latest<Menus> menus;                   // game render thread
    Queue<Request,16> wishes;              // headset -> desk
    Queue<Answer,16> answers;              // desk -> headset
    Lease lease;
    std::atomic<HWND> game{};
    std::atomic<bool> live{};              // a window or the panel exists
    std::atomic<bool> roomEye{};           // local only. Does not authorize desktop access
    bool targets() const noexcept {
        return live.load(std::memory_order_relaxed) || roomEye.load(std::memory_order_relaxed);
    }
    std::atomic<bool> under{};             // headset thread, after each scene: underGold()
    std::atomic<bool> enabled{},altTab{},input{};    // the three settings
    std::atomic<bool> awake{};             // the headset shows True VR
    std::atomic<bool> panel{},pinned{};    // open now
    std::atomic<bool> menuOpen{},typing{},exclusive{},probing{}; // game render thread
    std::atomic<bool> keysPrimed{},mousePrimed{},homeKey{};      // input thread
    std::atomic<HomeRequest> homeAsked{};
    // Counts only. No window title, process ID, key or pointer position.
    std::atomic<unsigned> contentPresses{},useRequests{},useAccepted{},useRefused{},sheetStalls{};
    std::atomic<unsigned> directReturns{},returnFailures{},xrLosses{};
    std::atomic<uint64_t> lastReturn{};
    std::atomic<uint64_t> browserSeen{};   // headset thread. Active WGC sessions only, never tiles
    // The runtime can revoke input focus while continuing to display
    // both eyes. Count a following transition once, without assuming why.
    void lostXR(uint64_t now) noexcept {
        const auto when=lastReturn.exchange(0);
        if(when && now>=when && now-when<=600)++xrLosses;
    }
    // Game render thread -> headset thread: Ctrl+Alt+W in the game, or the
    // menu button. Opens or closes the pinned panel. Not an Event: that
    // thread may not push into play, whose producer is the window thread.
    std::atomic<bool> panelAsked{};
    // KeyChord: code, mods<<16. Registered only with Ctrl or Alt, or for F1
    // to F24. A bare letter would be taken from every other program.
    std::atomic<uint32_t> homeChord{};
    std::atomic<uint32_t> longestHookUs{};
    // Open while the hooks of DragAxis.h stand. Called by the headset thread
    // only. Whoever removes a hook shuts them first.
    Door<Hand&> hand;                      // the hand in Play with the travel of this very moment
    Door<> park;                           // once per headset frame: brings the Windows cursor back inside
};
inline Hub hub;
} // namespace vr::pane
