#include "InputThread.h"
#include "MouseGate.h"
#include "../Settings.h"
#include <new>
#include <process.h>

// Package C.
namespace vr::pane {
namespace {
constexpr UINT dropMessage=WM_APP+0x47,mouseMessage=dropMessage+1,settleMessage=dropMessage+2;
std::atomic<bool> mouseWanted{},mouseStands{};
std::atomic<uint32_t> settleAsked{},settleDone{};
// Only the headset thread starts the room, once for both helpers. Each
// helper owns its reservation through its final write, even after timeout.
std::atomic<unsigned> activeHelpers{};
void wakeDesk() noexcept {if(const DWORD desk=deskThread)PostThreadMessageW(desk,WM_NULL,0,0);}
constexpr int homeId=0x4757;
// Between the hook and the game's window callback. No keys, only times.
std::atomic<DWORD> inputThread{};
std::atomic<AltTab> status{AltTab::Off};
std::atomic<bool> stands{},missedAlt{};
std::atomic<DWORD> installedAt{},heardAt{};                  // GetTickCount
std::atomic<uint64_t> quietUntil{};                          // Alt was ours, so no window menu until then

bool isDown(int key) noexcept {return (GetAsyncKeyState(key)&0x8000)!=0;}
uint64_t eventTime(DWORD at,uint64_t now) noexcept {         // the event's own time on the clock of the leases
    const DWORD age=DWORD(now)-at;
    return age<5000?now-age:now;
}

unsigned __stdcall enter(void* raw) {
    const std::unique_ptr<std::shared_ptr<Loop>> own(static_cast<std::shared_ptr<Loop>*>(raw));
    MSG m;
    PeekMessageW(&m,nullptr,WM_USER,WM_USER,PM_NOREMOVE);
    (*own)->id=GetCurrentThreadId();
    (*own)->run();
    --activeHelpers;
    return 0;
}

struct Input final:Loop,KeyPort,HomePort{
    std::atomic<HHOOK> hook{},mouseHook{};
    MouseGate mouse;
    Scene scene;Real real;Focus focus;                       // as the mouse hook read them last
    bool homeTab{};                                          // a Tab that led home is still down
    KeyGate gate;
    HookKeeper keeper{*this};
    HomeKeeper home{*this};
    uint64_t orphan{};
    bool dropped{};
    static thread_local Input* self;

    // KeyPort
    bool deaf() noexcept override {
        RAWINPUTDEVICE all[64];
        UINT count=64;
        const UINT n=GetRegisteredRawInputDevices(all,&count,sizeof all[0]);
        if(n==UINT(-1))return true;                          // unknown, so no hook
        for(UINT i=0;i<n;++i) {
            const auto kind=all[i].dwFlags&RIDEV_NOLEGACY;   // three values share these two bits
            if(all[i].usUsagePage!=1 || kind==RIDEV_EXCLUDE)continue;
            if(all[i].usUsage==6 || all[i].usUsage==7 || kind==RIDEV_PAGEONLY)return true;
        }
        return false;
    }
    bool install() noexcept override {
        HMODULE module{};
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&callback),&module))return false;
        gate=KeyGate{};
        const auto now=GetTickCount64();
        for(int key=0;key<256;++key)if(KeyGate::panelKey(uint8_t(key))>=0 && isDown(key))gate.passed(uint8_t(key),now);
        installedAt=heardAt=DWORD(now);
        hook=SetWindowsHookExW(WH_KEYBOARD_LL,callback,module,0);
        stands=hook!=nullptr;
        return hook!=nullptr;
    }
    void remove() noexcept override {
        abandon();
        if(gate.open())close(GetTickCount64());
        gate=KeyGate{};
    }
    void abandon() noexcept override {
        stands=false;
        mouseStands=false;
        if(const HHOOK old=mouseHook.exchange(nullptr))UnhookWindowsHookEx(old);
        if(const HHOOK old=hook.exchange(nullptr))UnhookWindowsHookEx(old);
    }
    // HomePort
    bool claim(HotKey key) noexcept override {return RegisterHotKey(nullptr,homeId,key.mods|MOD_NOREPEAT,key.key)!=FALSE;}
    void release() noexcept override {UnregisterHotKey(nullptr,homeId);}
    bool down(UINT key) noexcept override {return isDown(int(key));}

    void tell(const Event& e) noexcept {if(e.kind!=Event::Kind::None)hub.desk.events.push(e);}
    void close(uint64_t now) noexcept {Event e;e.kind=Event::Kind::Close;e.time=now;tell(e);}
    void publish() noexcept {
        const auto now=keeper.state();
        status=now;
        hub.keysPrimed=now==AltTab::Ready;
    }

    // Inside the hook: no lock, no allocation, no log, no call that waits.
    bool key(const KBDLLHOOKSTRUCT& k) noexcept {
        KeyIn in;
        in.key=uint8_t(k.vkCode);in.up=(k.flags&LLKHF_UP)!=0;
        const auto now=GetTickCount64();
        in.time=eventTime(k.time,now);
        if(!in.up) {
            heardAt=DWORD(now);
            if(keeper.state()!=AltTab::Ready) {keeper.heard();publish();}
        }
        if(KeyGate::isAlt(in.key))in.alt=!in.up || isDown(in.key==VK_RMENU?VK_LMENU:VK_RMENU);
        else in.alt=(k.flags&LLKHF_ALTDOWN)!=0;
        if(KeyGate::panelKey(in.key)>=0) {
            in.ctrl=isDown(VK_CONTROL);in.shift=isDown(VK_SHIFT);
            in.win=isDown(VK_LWIN) || isDown(VK_RWIN);
        }
        // While a window is used, Alt+Tab leads back to the game.
        if(in.key==VK_TAB && in.up && std::exchange(homeTab,false))return true;
        if(in.key==VK_TAB && !in.up && homeTab)return true;
        if(in.key==VK_TAB && !in.up && in.alt && !in.ctrl && !in.win && hub.enabled && hub.altTab &&
           GetForegroundWindow()!=hub.game && hub.lease.use(now) && hub.focus.load(focus) && focus.mode==Mode::Using) {
            homeTab=true;
            quietUntil=now+1000;
            hub.homeAsked.store({HomeCause::Shortcut});
            wakeDesk();
            return true;
        }
        Event e;
        const bool before=gate.open(),swallow=gate.step(in,hookKeys(hub,GetForegroundWindow(),now),e);
        if(before || gate.open())quietUntil=now+500;
        tell(e);
        return swallow;
    }
    static LRESULT CALLBACK callback(int code,WPARAM w,LPARAM l) {
        if(code==HC_ACTION && self) {
            LARGE_INTEGER from,to,rate;
            QueryPerformanceCounter(&from);
            const bool swallow=self->key(*reinterpret_cast<const KBDLLHOOKSTRUCT*>(l));
            QueryPerformanceCounter(&to);QueryPerformanceFrequency(&rate);
            const auto us=uint32_t((to.QuadPart-from.QuadPart)*1000000/rate.QuadPart);
            if(us>hub.longestHookUs)hub.longestHookUs=us;    // only this thread writes it
            if(swallow)return 1;
        }
        return CallNextHookEx(nullptr,code,w,l);
    }

    // Inside the mouse hook: the same rules.
    bool pointer(UINT message,const MSLLHOOKSTRUCT& m) noexcept {
        const auto now=GetTickCount64();
        MouseIn in;
        in.from=m.dwExtraInfo==ownInput?MouseIn::From::Own:MouseIn::From::Player;
        in.message=message;in.to=m.pt;in.time=now;
        in.wheel=GET_WHEEL_DELTA_WPARAM(m.mouseData);
        if(!GetCursorPos(&in.now))return false;
        hub.scene.load(scene);hub.real.load(real);
        if(!hub.focus.load(focus))return false;
        Event e;
        const auto out=mouse.step(in,{scene,real,focus,hub.lease.use(now) && Lease::fresh(real.time,now,500),now},e);
        tell(e);
        auto hand=mouse.hand();
        hand.time=now;
        // Our own click says nothing about the player's hand.
        if(in.from==MouseIn::From::Player)hub.desk.hand.store(hand);
        if(out.place)SetCursorPos(out.at.x,out.at.y);
        if(out.home) {hub.homeAsked.store({HomeCause::Click,focus.serial});wakeDesk();}
        return out.swallow;
    }
    static LRESULT CALLBACK mouseCallback(int code,WPARAM w,LPARAM l) {
        if(code==HC_ACTION && self && self->pointer(UINT(w),*reinterpret_cast<const MSLLHOOKSTRUCT*>(l)))return 1;
        return CallNextHookEx(nullptr,code,w,l);
    }
    void watchMouse() noexcept {
        if(mouseWanted && !dropped && !mouseHook) {
            HMODULE module{};
            if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCWSTR>(&mouseCallback),&module))return;
            mouse=MouseGate{};
            mouseHook=SetWindowsHookExW(WH_MOUSE_LL,mouseCallback,module,0);
            mouseStands=mouseHook!=nullptr;
        } else if((!mouseWanted || dropped) && mouseHook && (!mouse.owns() || dropped)) {
            mouseStands=false;
            mouse.end();
            UnhookWindowsHookEx(mouseHook.exchange(nullptr));
        } else if(!mouseWanted && mouseHook)mouseStands=false;
    }
    void settle() noexcept {
        uint8_t down[256]{};
        for(int key=8;key<256;++key)if(isDown(key))down[key]=0x80;
        gate.mute(down);
    }

    void beat() noexcept {
        const auto now=GetTickCount64();
        watchMouse();
        const HWND front=GetForegroundWindow(),game=hub.game;
        const bool on=!dropped && hub.enabled && hub.awake && game;
        if(missedAlt.exchange(false))keeper.missed();
        keeper.beat({on && hub.altTab,gate.owns(),front==game,now});
        publish();
        if(dropped) {keeper.drop();home.drop();publish();}
        const auto keys=hookKeys(hub,front,now);
        Event e;
        if(gate.tick(now,isDown(VK_MENU),keys,e))tell(e);
        if(gate.open())quietUntil=now+500;
        // A panel that Alt+Tab opened and nobody holds any more, for example
        // because the hook had to go.
        if(!hub.panel || hub.pinned || gate.open())orphan=0;
        else if(!orphan)orphan=now;
        else if(now-orphan>=300) {close(now);orphan=0;}
        const HKL layout=GetKeyboardLayout(front?GetWindowThreadProcessId(front,nullptr):0);
        home.beat(on && front!=game,homeKey(hub.homeChord,layout),now);
        hub.homeKey=home.ready();
    }
    void run() noexcept override {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_TIME_CRITICAL);
        self=this;
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        missedAlt=false;
        mouseWanted=false;
        inputThread=id.load();
        UINT_PTR timer=0;
        UINT pace=0;
        // The hook is called inside GetMessage. The timer drives the rest.
        while(!stop) {
            beat();
            const UINT want=hub.enabled && hub.awake && !dropped?50:250;
            if(want!=pace) {timer=SetTimer(nullptr,timer,want,nullptr);pace=timer?want:0;}
            MSG m;
            if(GetMessageW(&m,nullptr,0,0)<=0)break;
            if(m.message==dropMessage)dropped=true;
            else if(m.message==settleMessage) {settle();settleDone=uint32_t(m.wParam);}
            else if(m.message==WM_HOTKEY && m.wParam==homeId && GetForegroundWindow()!=hub.game) {
                home.used();
                // The right to choose the front window came with this key.
                // It has to hold for the desk thread too.
                AllowSetForegroundWindow(GetCurrentProcessId());
                hub.homeAsked.store({HomeCause::Shortcut});
                wakeDesk();
            }
        }
        keeper.drop();
        home.drop();
        mouseStands=false;
        if(const HHOOK old=mouseHook.exchange(nullptr))UnhookWindowsHookEx(old);
        if(timer)KillTimer(nullptr,timer);
        publish();
        hub.homeKey=false;
        DWORD mine=id;
        inputThread.compare_exchange_strong(mine,0);
        self=nullptr;
    }
};
thread_local Input* Input::self{};

// What the game's window callback remembers. Game window thread only.
struct WindowKeys{
    KeyGate gate;
    uint16_t codes[KeyGate::panelKeys]{};                    // positions of the keys that are ours, for their letters
};
uint16_t position(LPARAM l) noexcept {return uint16_t((l>>16)&0x1ff);} // with the bit for the extended keys
bool messageKey(int key) noexcept {return (GetKeyState(key)&0x8000)!=0;}
} // namespace

bool withhold(HWND,UINT message,WPARAM w,LPARAM l) noexcept {
    static WindowKeys mine;
    const auto now=GetTickCount64();
    const auto quiet=[&] {return now<quietUntil || (hub.panel && hub.enabled && hub.lease.play(now));};
    switch(message) {
    case WM_KEYDOWN:case WM_SYSKEYDOWN:case WM_KEYUP:case WM_SYSKEYUP:break;
    case WM_CHAR:case WM_SYSCHAR:case WM_DEADCHAR:case WM_SYSDEADCHAR:
        if(position(l))for(const auto code:mine.codes)if(code==position(l))return true;
        return false;
    case WM_KILLFOCUS:mine={};return false;
    // Windows saw Alt go down and up with nothing between, and would open the
    // window menu or change the language.
    case WM_SYSCOMMAND:return (w&0xfff0)==SC_KEYMENU && quiet();
    case WM_INPUTLANGCHANGEREQUEST:return quiet();
    default:return false;
    }
    KeyIn in;
    in.key=uint8_t(w);in.up=message==WM_KEYUP || message==WM_SYSKEYUP;
    const bool repeat=!in.up && ((l>>30)&1);
    if(in.key==VK_MENU && !in.up && !repeat && stands && isDown(VK_MENU)) {
        // The hook gets every key before the window does. Unless Windows has
        // thrown it out, which it does without a word.
        const auto at=DWORD(GetMessageTime());
        if(int(at-installedAt)>200 && int(at-heardAt)>50)missedAlt=true;
    }
    const int slot=KeyGate::panelKey(in.key);
    if(slot<0 || (!hub.enabled && !mine.gate.owns(in.key)))return false;
    in.time=eventTime(DWORD(GetMessageTime()),now);
    in.alt=((l>>29)&1)!=0;in.ctrl=messageKey(VK_CONTROL);in.shift=messageKey(VK_SHIFT);
    in.win=messageKey(VK_LWIN) || messageKey(VK_RWIN);
    if(repeat)mine.gate.passed(in.key,in.time);              // does nothing if the gate has seen the press
    Event e;
    const bool swallow=mine.gate.step(in,windowKeys(hub,now),e);
    mine.codes[slot]=swallow && !in.up?position(l):uint16_t(0);
    if(e.kind!=Event::Kind::None)hub.play.events.push(e);
    return swallow;
}

void HookKeeper::beat(const Now& n) noexcept {
    if(n.front && !front_)tries_=0;
    front_=n.front;
    if(!n.wanted) {
        if(!unwanted_)unwanted_=n.time|1;
        if(!n.owns || n.time>=unwanted_+KeyGate::lapse)take();
        state_=AltTab::Off;looked_=0;tries_=0;missed_=false;
        return;
    }
    unwanted_=0;
    if(!looked_ || n.time-looked_>=1000) {looked_=n.time|1;deaf_=port_.deaf();}
    if(missed_) {missed_=false;take();state_=AltTab::Waiting;} // Windows drops a hook that once answered too late
    if(!deaf_ && !stands_) {
        if(tries_>=3) {state_=AltTab::Refused;return;}
        if(tried_ && n.time-tried_<1000)return;
        tried_=n.time|1;
        ++tries_;
        if(!(deaf_=port_.deaf())) {
            stands_=port_.install();
            state_=stands_?AltTab::Waiting:AltTab::Refused;
        }
    }
    if(deaf_) {take();tries_=0;state_=AltTab::GameReads;}
    else if(stands_ && state_!=AltTab::Ready)state_=AltTab::Waiting;
}
void HookKeeper::drop() noexcept {
    take();
    state_=AltTab::Off;
}

HotKey homeKey(uint32_t chord,HKL layout) noexcept {
    const auto code=uint16_t(chord);
    const auto mods=uint8_t(chord>>16);
    if(!code || (code&KeyChord::mouse))return {};
    const UINT scan=(code&0xff)|(code&KeyChord::extended?0xe000u:0u);
    UINT key=MapVirtualKeyExW(scan,MAPVK_VSC_TO_VK_EX,layout);
    if(!key)key=MapVirtualKeyExW(scan,MAPVK_VSC_TO_VK_EX,GetKeyboardLayout(0));
    if(!key || key>=0xff || KeyGate::modifier(uint8_t(key)))return {};
    const bool alone=key>=VK_F1 && key<=VK_F24;
    if(!alone && !(mods&(KeyChord::ctrl|KeyChord::alt)))return {};
    return {key,UINT((mods&KeyChord::ctrl?MOD_CONTROL:0)|(mods&KeyChord::alt?MOD_ALT:0)|(mods&KeyChord::shift?MOD_SHIFT:0))};
}

void HomeKeeper::beat(bool away,HotKey want,uint64_t now) noexcept {
    if(held_ && !port_.down(have_.key))held_=false;
    const HotKey goal=held_?have_:away?want:HotKey{};
    if(!goal)failed_=0;
    if(goal==have_)return;
    if(have_) {port_.release();have_={};}
    if(!goal || (failed_ && now-failed_<1000))return;
    if(port_.claim(goal)) {have_=goal;failed_=0;}
    else failed_=now|1;                                      // another program has it
}

bool Runner::drained() noexcept {return activeHelpers==0;}
bool Runner::start(std::shared_ptr<Loop> loop) noexcept {
    if(thread_)return true;
    if(!loop)return false;
    auto* own=new(std::nothrow) std::shared_ptr<Loop>(loop);
    if(!own)return false;
    ++activeHelpers;
    thread_=reinterpret_cast<HANDLE>(_beginthreadex(nullptr,0,enter,own,0,nullptr));
    if(!thread_) {--activeHelpers;delete own;return false;}
    loop_=std::move(loop);
    return true;
}
void Runner::stop() noexcept {
    if(!thread_)return;
    loop_->stop=true;
    if(const DWORD id=loop_->id)PostThreadMessageW(id,WM_NULL,0,0);
    if(WaitForSingleObject(thread_,500)!=WAIT_OBJECT_0) {
        HMODULE module{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&enter),&module);
        loop_->abandon();
    }
    CloseHandle(thread_);
    thread_=nullptr;
    loop_.reset();
}

bool InputThread::start() noexcept {
    if(runner_.running())return true;
    try {return runner_.start(std::make_shared<Input>());} catch(...) {return false;}
}
void InputThread::stop() noexcept {runner_.stop();}
void InputThread::drop() noexcept {if(const DWORD id=inputThread)PostThreadMessageW(id,dropMessage,0,0);}
AltTab InputThread::altTab() noexcept {return status;}
namespace {
template<class Done> bool soon(DWORD ms,Done done) noexcept {
    for(const auto end=GetTickCount64()+ms;!done();Sleep(1))if(GetTickCount64()>end)return false;
    return true;
}
}
bool InputThread::arm() noexcept {
    const DWORD id=inputThread;
    if(!id)return false;
    mouseWanted=true;
    PostThreadMessageW(id,mouseMessage,0,0);
    return soon(100,[] {return mouseStands.load();});
}
void InputThread::disarm() noexcept {
    mouseWanted=false;
    if(const DWORD id=inputThread)PostThreadMessageW(id,mouseMessage,0,0);
}
bool InputThread::settle() noexcept {
    const DWORD id=inputThread;
    if(!id)return false;
    const auto turn=++settleAsked;
    return PostThreadMessageW(id,settleMessage,turn,0) && soon(20,[turn] {return settleDone.load()==turn;});
}
} // namespace vr::pane
