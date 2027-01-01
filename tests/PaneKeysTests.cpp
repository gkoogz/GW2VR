// Which key goes where, when the hook may stand, and the key that leads home.
// Installs no hook, registers no key, sends no input and never comes to the
// front.
#include "panes/DeskWorker.h"
#include "panes/PaneRoom.h"
#include "Settings.h"
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace vr;
using namespace vr::pane;
using Kind=Event::Kind;
namespace {
void require(bool ok,const char* why) {
    if(!ok) {std::fprintf(stderr,"FAILED: %s\n",why);std::exit(1);}
}
void finalClick() {
    // Only the local sink below can receive these records.
    for(int scenario=0;scenario<6;++scenario) {
        unsigned calls=0;
        const auto place=[&](POINT p,POINT& actual) {
            require(p.x==-1300 && p.y==640,"Physical pixel changed before placement");
            actual=p;
            if(scenario==1)++actual.x;
            return scenario!=0;
        };
        const auto valid=[&](POINT p) {return scenario!=2 && p.x==-1300 && p.y==640;};
        const auto sink=[&](UINT n,const INPUT* input,int bytes)->UINT {
            require(bytes==sizeof(INPUT) && n==(calls?1u:2u),"Wrong click length");
            for(unsigned i=0;i<n;++i)
                require(input[i].type==INPUT_MOUSE && input[i].mi.dwExtraInfo==ownInput &&
                        input[i].mi.dwFlags==DWORD((i || calls)?MOUSEEVENTF_LEFTUP:MOUSEEVENTF_LEFTDOWN),
                        "Click order, owner or release-only cleanup changed");
            ++calls;
            return scenario==3?0u:scenario==4?1u:2u;
        };
        const auto why=delivery::click({-1300,640},place,valid,sink);
        require(why==(scenario==5?Refusal::None:scenario==2?Refusal::Covered:Refusal::ClickMissed),
                "A failed click was reported as an activation");
        require(calls==(scenario<3?0u:scenario==4?2u:1u),"Unexpected click or retry");
    }
}
// The hook callback may touch nothing that needs a lock.
static_assert(std::atomic<AltTab>::is_always_lock_free && std::atomic<HHOOK>::is_always_lock_free);

// A gate with a clock, a keyboard and what was told last.
struct Desk{
    KeyGate gate;
    KeyState s{false,false,true};
    Event e;
    uint64_t now=1000000;
    bool lalt{},ralt{},ctrl{},shift{},win{};
    bool key(int code,bool up=false) {
        if(code==VK_LMENU)lalt=!up;
        if(code==VK_RMENU)ralt=!up;
        if(code==VK_LCONTROL)ctrl=!up;
        if(code==VK_LSHIFT)shift=!up;
        if(code==VK_LWIN)win=!up;
        return gate.step({uint8_t(code),up,lalt||ralt,ctrl,shift,win,now},s,e);
    }
    bool down(int code) {return key(code);}
    bool up(int code) {return key(code,true);}
    bool tick() {return gate.tick(now,lalt||ralt,s,e);}
    bool told(Kind k,int amount=0) const {return e.kind==k && e.amount==amount;}
    void open() {                                            // Alt+Tab, and the headset shows the panel
        require(!down(VK_LMENU) && down(VK_TAB) && told(Kind::Open,1) && gate.open(),"Alt+Tab opens the panel");
        s.panel=true;now+=20;
    }
};

void rules() {
    {   // open, step, choose
        Desk d;d.open();
        require(d.up(VK_TAB) && d.told(Kind::None),"The release of a swallowed press is swallowed");
        d.now+=300;require(d.down(VK_TAB) && d.told(Kind::Step,1) && d.up(VK_TAB),"Tab steps on");
        require(!d.down(VK_LSHIFT) && d.down(VK_TAB) && d.told(Kind::Step,-1) && d.up(VK_TAB) && !d.up(VK_LSHIFT),"Shift+Tab steps back");
        require(!d.up(VK_LMENU) && d.told(Kind::Choose) && !d.gate.open(),"Letting go of Alt chooses, and passes");
    }
    {   // a tap
        Desk d;d.open();d.now=1000149;
        require(!d.up(VK_LMENU) && d.told(Kind::Tap),"Under 150 ms it is a tap");
        require(d.up(VK_TAB),"Tab let go after Alt still belongs to us");
        Desk slow;slow.open();slow.now=1000150;
        slow.up(VK_LMENU);require(slow.told(Kind::Choose),"From 150 ms on it chooses");
        Desk twice;twice.open();twice.up(VK_TAB);twice.down(VK_TAB);twice.up(VK_LMENU);
        require(twice.told(Kind::Choose),"Two quick steps are no tap");
        Desk back;back.down(VK_LMENU);back.down(VK_LSHIFT);
        require(back.down(VK_TAB) && back.told(Kind::Open,-1),"With Shift it opens backwards");
    }
    {   // held keys
        Desk d;d.open();
        int steps=0;
        for(int i=0;i<60;++i) {d.now+=30;require(d.down(VK_TAB),"Repeats are swallowed");steps+=d.e.kind==Kind::Step;}
        require(steps==15,"A held Tab steps every 120 ms");
        require(d.down(VK_ESCAPE) && d.told(Kind::Close) && !d.gate.open(),"Esc closes");
        for(int i=0;i<10;++i) {d.now+=30;require(d.down(VK_TAB) && d.told(Kind::None),"A held Tab does not open it again");}
        require(d.up(VK_TAB) && d.up(VK_ESCAPE) && !d.up(VK_LMENU) && d.told(Kind::None),"After Esc nothing is chosen");
    }
    // the panel's keys
    for(int code:{VK_LEFT,VK_RIGHT,VK_RETURN,VK_SPACE,VK_ESCAPE,VK_UP,VK_DOWN,VK_F4}) {
        Desk d;d.open();
        require(d.down(code),"The panel's keys are swallowed");
        const bool right=code==VK_LEFT?d.told(Kind::Step,-1):code==VK_RIGHT?d.told(Kind::Step,1):
                         code==VK_RETURN||code==VK_SPACE?d.told(Kind::Choose):code==VK_ESCAPE?d.told(Kind::Close):d.told(Kind::None);
        require(right && d.up(code),"The panel's keys do what they say");
        Desk closed;
        require(!closed.down(code) && !closed.up(code) && closed.told(Kind::None),"Without a panel they pass");
        Desk ctrl;ctrl.open();ctrl.down(VK_LCONTROL);
        require(!ctrl.down(code) && !ctrl.up(code),"With Ctrl they are Windows' own, as in Ctrl+Shift+Esc");
        Desk lost;lost.open();lost.s={};
        require(!lost.down(code) && lost.told(Kind::Close),"After the lease they pass, and the panel goes");
    }
    {   // everything else
        Desk d;d.open();
        for(int code:{int('W'),int('Q'),VK_F1,VK_SHIFT,VK_LCONTROL,VK_LWIN,VK_RMENU,VK_BACK,0xe8})
            require(!d.down(code) && !d.up(code) && d.told(Kind::None),"All other keys pass");
        require(d.gate.open(),"And they leave the panel open");
    }
    {   // who may open it
        Desk d;
        require(!d.down(VK_TAB) && d.told(Kind::None) && !d.up(VK_TAB),"A plain Tab passes");
        d.down(VK_TAB);
        require(!d.down(VK_LMENU) && !d.down(VK_TAB) && !d.gate.open() && !d.up(VK_TAB),"Tab before Alt is not ours");
        d.up(VK_LMENU);
        for(int with:{VK_LCONTROL,VK_LWIN}) {
            d.down(VK_LMENU);d.down(with);
            require(!d.down(VK_TAB) && !d.up(VK_TAB) && !d.gate.open(),"Ctrl+Alt+Tab, AltGr+Tab and Win+Tab are Windows' own");
            d.up(with);d.up(VK_LMENU);
        }
        d.s.allowed=false;d.down(VK_LMENU);
        require(!d.down(VK_TAB) && !d.up(VK_TAB) && !d.gate.open(),"Not allowed: Windows' own Alt+Tab");
    }
    {   // both Alt keys
        Desk d;d.open();d.now+=300;d.down(VK_RMENU);d.up(VK_LMENU);
        require(d.told(Kind::None) && d.gate.open(),"One Alt is still down");
        d.up(VK_RMENU);require(d.told(Kind::Choose),"The last Alt chooses");
    }
    {   // Alt let go where nobody saw it
        Desk d;d.open();d.lalt=false;
        require(d.tick() && d.told(Kind::Close) && !d.gate.open() && !d.tick(),"A lost release closes and never chooses");
        require(d.up(VK_TAB),"Its Tab stays ours");
    }
    {   // the lease ends
        Desk d;d.open();
        require(!d.tick(),"Nothing to tell while all is well");
        d.s={};require(d.tick() && d.told(Kind::Close),"The end of the lease closes");
        require(d.down(VK_TAB),"A swallowed press is still ours");
        require(!d.down('A') && !d.down(VK_RETURN),"Every new press passes at once");
        for(int i=0;i<66;++i) {d.now+=30;require(d.down(VK_TAB),"for up to 2 s");}
        d.now+=30;require(!d.down(VK_TAB) && !d.up(VK_TAB),"and not longer");
        Desk alt;alt.open();alt.now+=400;alt.s.allowed=false;
        require(!alt.up(VK_LMENU) && alt.told(Kind::Close),"Without a lease Alt does not choose either");
    }
    {   // the headset closes it, for example by a click on a tile
        Desk d;d.open();d.tick();d.s.panel=false;d.now+=100;
        require(!d.tick() && d.gate.open(),"One slow frame closes nothing");
        d.now+=60;require(d.tick() && d.told(Kind::Close) && !d.gate.open(),"Then Alt chooses no more");
        Desk never;never.down(VK_LMENU);never.down(VK_TAB);never.now+=900;
        require(!never.tick() && never.gate.open(),"A panel that is still on its way is not closed");
    }
    {   // pinned
        Desk d;d.s={true,true,false};
        require(d.down(VK_RIGHT) && d.told(Kind::Step,1) && d.up(VK_RIGHT) && d.down(VK_RETURN) && d.told(Kind::Choose),"A pinned panel takes its keys without Alt and without a hook");
        d.s.panel=false;require(d.up(VK_RETURN),"Enter is still ours when the panel has gone");
        d.s={true,true,true};d.down(VK_LMENU);
        require(d.down(VK_TAB) && d.told(Kind::Step,1) && !d.gate.open(),"Alt+Tab steps in it");
        d.now+=500;d.up(VK_LMENU);require(d.told(Kind::None),"and it stays open");
    }
    {   // a key that was held before
        Desk d;require(!d.down(VK_LEFT),"Left turns the character");
        d.open();d.now+=30;
        require(!d.down(VK_LEFT) && d.told(Kind::None) && !d.up(VK_LEFT),"The game gets the release of a press it saw");
        Desk hooked;hooked.gate.passed(VK_LEFT,hooked.now);hooked.open();
        require(!hooked.down(VK_LEFT) && !hooked.up(VK_LEFT) && hooked.down(VK_LEFT),"Also if it was pressed before the hook came");
        Desk away;away.down(VK_LEFT);away.open();away.now+=60000;away.tick();
        require(away.down(VK_LEFT) && away.told(Kind::Step,-1),"A release that nobody saw costs no press later");
    }
    {   // the focus moves
        Desk d;uint8_t held[256]{};
        held['W']=held[VK_TAB]=held[VK_LSHIFT]=0x80;held['Q']=1;
        d.gate.mute(held);
        require(d.down('W') && d.down('W') && !d.up('W') && !d.down('W'),"No repeats of a held key, its release passes");
        require(!d.down('Q') && !d.down(VK_LSHIFT),"Keys that are up or modifiers are not held back");
        Desk ours;ours.open();ours.gate.mute(held);
        require(ours.down(VK_TAB) && ours.up(VK_TAB),"A swallowed press stays ours");
    }
}

// Random keys from a keyboard as it really behaves, with a headset that opens
// and closes the panel a little later.
void storm() {
    std::mt19937 random(20261224);
    const auto chance=[&](unsigned of) {return random()%of==0;};
    const int codes[]{VK_TAB,VK_TAB,VK_LMENU,VK_LMENU,VK_RMENU,VK_LSHIFT,VK_LCONTROL,VK_LWIN,VK_LEFT,VK_RIGHT,VK_RETURN,
                      VK_SPACE,VK_ESCAPE,VK_UP,VK_DOWN,VK_F4,'W','A','1',VK_F1};
    struct Press{bool down{},ours{},muted{};} keys[256];
    Desk d;
    int last=0,opens=0,chosen=0,taps=0,steps=0,closes=0,swallowed=0;
    uint64_t over=0;                                         // when the last lease ended
    bool wish=false;uint64_t wishAt=0;
    const auto heard=[&](bool held) {
        const auto k=d.e.kind;
        if(k==Kind::Open) {++opens;require(held && d.s.allowed && !d.ctrl && !d.win,"Only an allowed Alt+Tab opens");wish=true;wishAt=d.now+random()%60;}
        else if(k==Kind::Step)++steps;
        else if(k==Kind::Choose || k==Kind::Tap || k==Kind::Close) {
            (k==Kind::Choose?chosen:k==Kind::Tap?taps:closes)++;
            require(k==Kind::Close || d.s.allowed || (d.s.panel && d.s.pinned),"Nothing is chosen without a lease");
            wish=false;wishAt=d.now+random()%60;
        }
        if(d.gate.open())require(k!=Kind::Choose && k!=Kind::Tap && k!=Kind::Close,"The panel is told once");
    };
    for(int i=0;i<100000;++i) {
        d.now+=random()%40;
        if(chance(400))d.s.allowed=!d.s.allowed;
        else if(!d.s.allowed && chance(60))d.s.allowed=true;
        if(chance(500)) {d.s.pinned=!d.s.pinned;d.s.panel=d.s.pinned;}
        if(!d.s.pinned && wishAt && d.now>=wishAt) {d.s.panel=wish;wishAt=0;}
        if(chance(3)) {
            d.tick();heard(true);
            if(!d.s.allowed || !(d.lalt||d.ralt))require(!d.gate.open(),"One look is enough to end it");
        }
        if(chance(1500)) {
            uint8_t held[256]{};
            for(int k=0;k<256;++k)if(keys[k].down) {held[k]=0x80;if(!KeyGate::modifier(uint8_t(k)) && !keys[k].ours)keys[k].muted=true;}
            d.gate.mute(held);
        }
        int code=codes[random()%std::size(codes)];
        const bool go=d.gate.open() && chance(15);           // the player lets go of Alt, often at once
        if(go)code=d.lalt?VK_LMENU:VK_RMENU;
        const bool repeat=!go && last && keys[last].down && chance(2);
        if(repeat)code=last;
        auto& k=keys[code];
        const bool up=k.down && !repeat,first=!k.down;
        // Alt is held for a while, Ctrl and Win are rare.
        if(up && !go && KeyGate::isAlt(uint8_t(code)) && !chance(6))continue;
        if(first && (code==VK_LCONTROL || code==VK_LWIN) && !chance(4))continue;
        if(d.s.allowed || d.s.panel)over=0;else if(!over)over=d.now;
        const bool took=d.key(code,up);
        heard(d.lalt||d.ralt);
        swallowed+=took;
        const bool old=over && d.now-over>=KeyGate::lapse;    // then even our own presses may pass
        if(KeyGate::modifier(uint8_t(code)))require(!took,"Alt, Ctrl, Shift and Win always pass");
        else if(up)require(took==k.ours || (old && !took),"A pair of press and release stays whole");
        else if(!first)require(took==(k.ours||k.muted) || (old && k.ours && !took),"No repeat between a swallowed press and its release");
        else {
            if(KeyGate::panelKey(uint8_t(code))<0)require(!took,"Keys that the panel does not use pass");
            if(!d.s.allowed && !d.s.panel)require(!took,"Without a lease every new press passes");
        }
        if(up)k={};
        else {
            k.down=true;last=code;
            if(first) {k.ours=took;k.muted=false;}
            else if(old && k.ours && !took)k.ours=false;
        }
    }
    std::printf("storm: 100000 keys, %d swallowed, %d opened, %d chosen, %d taps, %d closed, %d steps\n",swallowed,opens,chosen,taps,closes,steps);
    require(opens>300 && chosen>100 && taps>5 && closes>100 && steps>300 && swallowed>3000,"The storm must reach every part");

    // Now without any order, with releases that never come. Whatever state the
    // gate is in: once the lease is gone, nothing new is held back, and after
    // 2 s nothing at all.
    for(int round=0;round<2000;++round) {
        Desk x;
        for(int i=0;i<40;++i) {
            x.now+=random()%300;
            x.s={chance(2),chance(2),!chance(3)};
            x.key(codes[random()%std::size(codes)],chance(2));
        }
        x.s={false,x.s.pinned,false};
        const int code=codes[random()%std::size(codes)];
        x.up(code);
        require(!x.down(code) && !x.up(code),"A key that is let go is free at once");
        x.now+=KeyGate::lapse+1;
        for(int i=0;i<256;++i)require(!x.key(i) && !x.key(i,true),"After 2 s the whole keyboard is free");
    }
}

// Each condition for the hook, missing alone.
void conditions() {
    static Hub h;
    const uint64_t now=5000000;
    const HWND game=reinterpret_cast<HWND>(uintptr_t(0x100)),other=reinterpret_cast<HWND>(uintptr_t(0x200));
    const auto reset=[&] {
        h.enabled=h.altTab=h.awake=h.keysPrimed=true;h.probing=h.pinned=h.menuOpen=false;h.panel=true;
        h.game=game;h.lease.headset=now-300;h.lease.game=now-2000;
    };
    reset();
    auto k=hookKeys(h,game,now);
    require(k.allowed && k.panel && !k.pinned,"With everything in place Alt+Tab is ours");
    const auto none=[&](const char* why) {k=hookKeys(h,game,now);require(!k.allowed && !k.panel,why);reset();};
    h.enabled=false;none("Windows in VR switched off");
    h.awake=false;none("No True VR");
    h.game=nullptr;none("No game window");
    h.lease.headset=now-301;none("The headset thread hangs");
    h.lease.game=now-2001;none("The game hangs");
    h.lease.headset=0;none("The headset thread never ran");
    k=hookKeys(h,other,now);require(!k.allowed && !k.panel,"Another program is in front");
    k=hookKeys(h,nullptr,now);require(!k.allowed && !k.panel,"Nobody is in front");
    h.altTab=false;k=hookKeys(h,game,now);require(!k.allowed && k.panel,"Alt+Tab switched off");reset();
    h.keysPrimed=false;require(!hookKeys(h,game,now).allowed,"The hook has not heard a key");reset();
    h.probing=true;require(!hookKeys(h,game,now).allowed,"The background test runs");reset();
    h.pinned=true;require(hookKeys(h,game,now).panel && windowKeys(h,now).panel && !windowKeys(h,now).allowed,"A pinned panel takes keys on both ways");
    h.menuOpen=true;require(!hookKeys(h,game,now).panel && !windowKeys(h,now).panel,"The VR menu has the keyboard");reset();
    require(!windowKeys(h,now).panel,"Without a hook only a pinned panel takes keys");
    h.pinned=true;h.lease.headset=now-301;require(!windowKeys(h,now).panel,"A panel of a headset thread that hangs takes no keys");
}

struct FakeHook final:KeyPort{
    bool raw{},works=true,in{};
    int installs{},looks{};
    bool deaf() noexcept override {++looks;return raw;}
    bool install() noexcept override {require(!in && !raw,"Never twice, and never while the game reads the keyboard");++installs;in=works;return works;}
    void remove() noexcept override {require(in,"Only what is there can go");in=false;}
};
void keeper() {
    uint64_t now=1000;
    const auto run=[&](HookKeeper& k,uint64_t ms,bool wanted=true,bool owns=false,bool front=true) {
        for(const auto end=now+ms;now<end;now+=50)k.beat({wanted,owns,front,now});
    };
    {
        FakeHook port;port.raw=true;HookKeeper k(port);
        run(k,5000);
        require(!port.installs && k.state()==AltTab::GameReads,"The game reads the keyboard: no hook, and it says so");
        require(port.looks>=5 && port.looks<=12,"It looks about once a second");
        port.raw=false;run(k,1100);
        require(port.in && k.state()==AltTab::Waiting,"When that ends, the hook comes within a second");
        k.heard();require(k.state()==AltTab::Ready,"The first key press proves it");
        run(k,3000);require(port.installs==1 && k.state()==AltTab::Ready,"and it stays");
        port.raw=true;run(k,1100);
        require(!port.in && k.state()==AltTab::GameReads,"If the game begins later, the hook goes within a second");
    }
    {
        FakeHook port;HookKeeper k(port);
        run(k,100,false);require(!port.installs && !port.looks && k.state()==AltTab::Off,"Not wanted, nothing done");
        run(k,100);k.heard();
        run(k,1900,false,true);require(port.in && k.state()==AltTab::Off,"A swallowed key may still be let go");
        run(k,200,false,true);require(!port.in,"but not for longer than 2 s");
        run(k,1100);require(port.in,"Wanted again");
        run(k,50,false);require(!port.in,"Without such a key it goes at once");
        run(k,1100);k.drop();require(!port.in && k.state()==AltTab::Off && !k.stands(),"VR stops: at once in any case");
    }
    {
        FakeHook port;HookKeeper k(port);
        run(k,100);k.heard();k.missed();run(k,1200);
        require(port.installs==2 && port.in && k.state()==AltTab::Waiting,"One Alt press that only the game saw brings a new hook");
        for(int i=0;i<10;++i) {k.missed();run(k,1200);}
        require(!port.in && port.installs<=5 && k.state()==AltTab::Refused,"It does not try for ever");
        run(k,500,true,false,false);run(k,1200);
        require(port.in && k.state()==AltTab::Waiting,"When the game comes back to the front it tries again");
    }
    {
        FakeHook port;port.works=false;HookKeeper k(port);
        run(k,20000);require(port.installs==3 && k.state()==AltTab::Refused,"Three tries");
    }
}

struct FakeKeys final:HomePort{
    HotKey have{};bool free=true,pressed{};int claims{};
    bool claim(HotKey k) noexcept override {require(!have && bool(k),"One key at a time");++claims;if(free)have=k;return free;}
    void release() noexcept override {require(bool(have),"Only what is there can go");have={};}
    bool down(UINT) noexcept override {return pressed;}
};
void home() {
    const auto pack=[](uint16_t code,int mods) {return uint32_t(code)|uint32_t(mods)<<16;};
    const HKL layout=GetKeyboardLayout(0);
    constexpr int ctrl=KeyChord::ctrl,alt=KeyChord::alt,shift=KeyChord::shift;
    const auto w=homeKey(pack(0x11,ctrl|alt),layout);
    require(w && w.mods==(MOD_CONTROL|MOD_ALT),"Ctrl+Alt+W can be registered");
    require(homeKey(pack(0x11,alt|shift),layout).mods==(MOD_ALT|MOD_SHIFT) && homeKey(pack(0x11,ctrl),layout),"With Ctrl or Alt");
    require(!homeKey(pack(0x11,0),layout) && !homeKey(pack(0x11,shift),layout) && !homeKey(pack(0x39,0),layout),"Never a key that people type with");
    require(!homeKey(pack(KeyChord::extended|0x4b,0),layout) && homeKey(pack(KeyChord::extended|0x4b,ctrl),layout).key==VK_LEFT,"Arrows only with Ctrl or Alt");
    for(int f=0;f<10;++f)require(homeKey(pack(uint16_t(0x3b+f),0),layout).key==UINT(VK_F1+f),"F keys also alone");
    require(homeKey(pack(0x57,0),layout).key==VK_F11 && homeKey(pack(0x58,shift),layout).key==VK_F12,"F11 and F12");
    require(!homeKey(0,layout) && !homeKey(pack(KeyChord::mouse|4,ctrl),layout) && !homeKey(pack(0x38,ctrl),layout),"No key, a mouse button, Alt itself");

    uint64_t now=1000;
    FakeKeys port;HomeKeeper k(port);
    const auto run=[&](bool away,HotKey want,int beats) {for(int i=0;i<beats;++i) {k.beat(away,want,now);now+=50;}};
    run(false,w,5);require(!port.claims && !k.ready(),"In the game nothing is registered");
    run(true,w,1);require(port.have==w && k.ready(),"Another program in front: at once");
    run(true,w,50);require(port.claims==1,"and only once");
    run(false,w,1);require(!port.have && !k.ready(),"Back in the game: gone at once");
    run(true,w,1);port.pressed=true;k.used();run(false,w,20);
    require(port.have==w,"Pressed and still held: its repeats must not reach the game");
    port.pressed=false;run(false,w,1);require(!port.have,"Let go: gone");
    const auto f=homeKey(pack(0x3f,0),layout);
    run(true,w,1);run(true,f,1);require(port.have==f,"A new key in the menu counts at once");
    run(true,{},1);require(!port.have && !k.ready(),"No key set");
    port.free=false;port.claims=0;run(true,w,60);
    require(!k.ready() && port.claims>=2 && port.claims<=4,"Taken by another program: once a second, and the notice knows");
    port.free=true;run(true,w,21);require(k.ready(),"Free again");
    k.drop();require(!port.have && !k.ready(),"VR stops");
    std::mt19937 random(7);
    for(int i=0;i<20000;++i) {
        const bool away=random()%3!=0;
        if(random()%50==0)port.free=!port.free;
        if(random()%20==0 && port.have && away) {port.pressed=true;k.used();}
        if(random()%5==0)port.pressed=false;
        run(away,random()%40?w:f,1);
        require(bool(port.have)==k.ready() && (away || !port.have || port.pressed),"Exactly while another program is in front, or until the used key is let go");
    }
}

// The game's window callback, without a hook.
void window() {
    BYTE none[256]{};
    SetKeyboardState(none);                                  // of this thread only
    const auto send=[](UINT m,WPARAM w,unsigned scan,bool repeat=false) {
        return withhold(nullptr,m,w,LPARAM(scan<<16|1)|(repeat?1<<30:0));
    };
    Event e;
    hub.game=reinterpret_cast<HWND>(uintptr_t(0x100));
    hub.awake=true;hub.panel=hub.pinned=true;
    const auto alive=[] {hub.lease.headset=hub.lease.game=GetTickCount64();};
    alive();
    require(!send(WM_KEYDOWN,VK_RIGHT,0x14d) && !hub.play.events.pop(e),"Switched off, the game gets everything");
    require(!send(WM_KEYUP,VK_RIGHT,0x14d),"also the release");
    hub.enabled=true;
    require(send(WM_KEYDOWN,VK_RIGHT,0x14d) && hub.play.events.pop(e) && e.kind==Kind::Step && e.amount==1 && send(WM_KEYUP,VK_RIGHT,0x14d),"Right steps in a pinned panel");
    require(!send(WM_KEYDOWN,'W',0x11) && !send(WM_CHAR,'w',0x11) && !send(WM_LBUTTONDOWN,MK_LBUTTON,0),"Other keys and the mouse stay with the game");
    alive();
    require(send(WM_KEYDOWN,VK_RETURN,0x1c) && hub.play.events.pop(e) && e.kind==Kind::Choose && send(WM_CHAR,'\r',0x1c),"Enter chooses, and its letter opens no chat");
    hub.panel=false;
    require(send(WM_KEYUP,VK_RETURN,0x1c) && !send(WM_KEYDOWN,VK_RETURN,0x1c) && !send(WM_CHAR,'\r',0x1c) && !send(WM_KEYUP,VK_RETURN,0x1c),"The next Enter is the game's");
    // Left was held when the panel opened.
    hub.panel=true;alive();
    require(!send(WM_KEYDOWN,VK_LEFT,0x14b,true) && !send(WM_KEYUP,VK_LEFT,0x14b) && !hub.play.events.pop(e),"The game gets the release of a press it saw");
    require(withhold(nullptr,WM_SYSCOMMAND,SC_KEYMENU,0) && withhold(nullptr,WM_INPUTLANGCHANGEREQUEST,0,0) && !withhold(nullptr,WM_SYSCOMMAND,SC_CLOSE,0),"No window menu and no other language while the panel is open");
    require(send(WM_KEYDOWN,VK_ESCAPE,1) && hub.play.events.pop(e) && e.kind==Kind::Close,"Esc closes");
    withhold(nullptr,WM_KILLFOCUS,0,0);hub.panel=false;
    require(!send(WM_KEYDOWN,VK_ESCAPE,1) && !withhold(nullptr,WM_SYSCOMMAND,SC_KEYMENU,0),"After a loss of focus nothing is held back");
    hub.panel=true;hub.lease.headset=1;
    require(!send(WM_KEYDOWN,VK_SPACE,0x39) && !send(WM_KEYUP,VK_SPACE,0x39),"A headset thread that hangs keeps no key");
    hub.enabled=hub.awake=hub.panel=hub.pinned=false;hub.game=nullptr;
}

// The two threads, with everything switched off, so that nothing is installed.
void threads() {
    for(int i=0;i<20;++i) {
        InputThread input;DeskWorker desk;
        require(input.start() && input.start() && desk.start(input),"The threads start");
        if(i&1)Sleep(5);
        if(i%5==0)InputThread::drop();
        const auto from=GetTickCount64();
        input.stop();desk.stop();
        require(GetTickCount64()-from<400,"and end when asked");
        require(!hub.keysPrimed && !hub.homeKey && InputThread::altTab()==AltTab::Off && !deskThread,"and leave nothing behind");
    }
}

// Simulate a hung cross-process call. This thread never takes focus, reads
// a key, or touches a real window. Its last write represents Desk::leave.
void delayedExit() {
    struct Delayed final:Loop {
        std::atomic<bool> entered{},orphaned{},release{};
        void run() noexcept override {
            entered=true;
            while(!release)Sleep(1);
            hub.lease.desk=0;
        }
        void abandon() noexcept override {orphaned=true;}
    };
    const auto until=[](auto done){
        for(const auto end=GetTickCount64()+2500;!done();Sleep(1))if(GetTickCount64()>end)return false;
        return true;
    };
    auto old=std::make_shared<Delayed>();
    {
        Runner worker;
        require(worker.start(old) && until([&]{return old->entered.load();}),"Old session running");
        worker.stop();
        require(old->orphaned,"Stop must remain bounded");
    }
    Settings settings;
    settings.paneAltTab=settings.paneInput=false;
    auto next=std::make_unique<PaneRoom>();
    const auto tick=[&]{next->beat({&settings,true,true,nullptr,false,GetTickCount64()});};
    hub.lease.desk=77;
    tick();
    require(!next->report().on && !next->report().failed && !hub.enabled && hub.lease.desk==77,
            "Restart cannot take the hub away from a retiring helper");
    old->release=true;
    require(until([&]{tick();return next->report().on;}),"Restart automatically after the final callback");
    require(hub.enabled && !next->report().failed,"The new room owns the hub");
    next->stop();
    require(!hub.enabled && !hub.lease.desk && !deskThread,"The replacement closes normally");
}

// Both windows are our own, invisible and far outside of every monitor.
void restore() {
    WNDCLASSW c{};
    c.lpfnWndProc=DefWindowProcW;c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"GW2VRPaneKeysTests";
    RegisterClassW(&c);
    const auto make=[&](DWORD style) {
        const HWND w=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE,c.lpszClassName,L"",style,
                                     -20000,-20000,300,200,nullptr,nullptr,c.hInstance,nullptr);
        if(w)SetLayeredWindowAttributes(w,0,0,LWA_ALPHA);
        return w;
    };
    const HWND game=make(WS_POPUP),target=make(WS_OVERLAPPEDWINDOW);
    if(!game || !target) {std::puts("restore: no desktop, skipped");return;}
    ShowWindow(game,SW_SHOWNOACTIVATE);
    const auto pump=[](DWORD ms) {
        for(const auto end=GetTickCount64()+ms;GetTickCount64()<end;Sleep(1))
            for(MSG m;PeekMessageW(&m,nullptr,0,0,PM_REMOVE);)DispatchMessageW(&m);
    };
    InputThread input;DeskWorker desk;
    require(desk.start(input),"The desk worker starts");
    hub.game=game;
    Request r;
    r.kind=Request::Kind::Restore;r.id=5;r.window=target;r.tid=GetWindowThreadProcessId(target,&r.pid);
    const auto ask=[&] {
        Answer a;
        require(hub.wishes.push(r),"The wish fits");
        for(const auto end=GetTickCount64()+3000;GetTickCount64()<end;) {
            pump(5);
            if(hub.answers.pop(a)) {require(a.kind==r.kind && a.id==5,"The answer belongs to the wish");return a.why;}
        }
        require(false,"An answer must come");
        return a.why;
    };
    for(int maximized=0;maximized<2;++maximized) {
        WINDOWPLACEMENT p{sizeof p};
        GetWindowPlacement(target,&p);
        p.showCmd=SW_SHOWMINNOACTIVE;p.flags=maximized?WPF_RESTORETOMAXIMIZED:0;
        SetWindowPlacement(target,&p);
        pump(20);
        require(IsIconic(target),"The window is minimized");
        require(ask()==Refusal::None && !IsIconic(target),"It comes back");
        pump(30);
        bool below=false;
        for(HWND w=game;w && !below;w=GetWindow(w,GW_HWNDNEXT))below=w==target;
        require(below,"below the game");
        require(GetForegroundWindow()!=target && GetForegroundWindow()!=game,"without the focus");
        if(maximized)std::printf("restore: a window that was maximized comes back %s\n",IsZoomed(target)?"maximized":"at its normal size");
    }
    require(ask()==Refusal::None,"One that is not minimized needs nothing");
    ++r.pid;require(ask()==Refusal::Gone,"Another window with the same handle is not touched");--r.pid;
    require(Lease::fresh(hub.lease.desk,GetTickCount64(),500),"The desk worker shows that it is alive");
    DestroyWindow(target);
    require(ask()==Refusal::Gone,"Closed");
    r.kind=Request::Kind::Use;
    const unsigned sent=hub.useAccepted.load(),refused=hub.useRefused.load();
    require(ask()==Refusal::Gone && hub.useAccepted==sent && hub.useRefused==refused+1,
            "A closed desktop target must be counted as refused, never clicked");
    desk.stop();
    hub.game=nullptr;
    DestroyWindow(game);
}
} // namespace

int main() {
    finalClick();
    rules();
    storm();
    conditions();
    keeper();
    home();
    window();
    threads();
    delayedExit();
    restore();
    std::puts("PASS: the keys of the panel, Alt+Tab, the hook's conditions, the way home and restoring.");
    return 0;
}
