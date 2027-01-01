// Menu logic without a game: icon place, shortcuts, game phase, automatic
// start, headset watch, performance numbers, and the menu itself driven
// through a private ImGui context.
#include "AutoStart.h"
#include "host/MenuFonts.h"
#include "FlatNotice.h"
#include "GamePhase.h"
#include "HeadsetWatch.h"
#include "Hotkeys.h"
#include "IconPlace.h"
#include "PerfMonitor.h"
#include "VrMenu.h"
#include "panes/InputThread.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <future>
#include <vector>

using namespace vr;
namespace {
void require(bool ok,const char* why) {
    if(!ok) {std::fprintf(stderr,"FAILED: %s\n",why);std::exit(1);}
}
bool at(const IconRect& r,float x,float y,float side) {return r.x==x && r.y==y && r.w==side && r.h==side;}

void icon() {
    IconInput in;
    in.width=2560;in.height=1440;in.scale=1.11f;
    require(at(placeIcon(in),0,33,38),"Alone, the icon must stand where the other host's icon was measured");
    in.other=true;in.bar={0,33,38,38};
    require(at(placeIcon(in),38,33,38),"The icon must stand right of the other icon on the same line");
    in.bar={};
    require(at(placeIcon(in),38,33,38),"A bar of unknown place must use the measured one");
    in.bar={0,33,76,38};
    require(at(placeIcon(in),76,33,38),"A bar with two icons must push ours on");
    in.bar={400,0,34,34};
    require(at(placeIcon(in),434,0,34),"The icon must follow a bar that was moved and scaled");
    in.bar={2520,33,38,38};
    require(at(placeIcon(in),2482,33,38),"At the right edge the icon must go to the left of the bar");
    in.bar={};in.other=false;in.place=1;
    require(at(placeIcon(in),366,0,33),"After eleven game icons");
    in.place=2;in.x=100;in.y=200;
    require(at(placeIcon(in),111,222,38),"A free place must follow the interface size");
    for(const float scale:{.9f,1.f,1.11f,1.22f,2.4f,std::nanf("")}) for(unsigned place=0;place<3;++place)
        for(const float x:{-9000.f,0.f,9000.f}) {
            IconInput any;
            any.width=1280;any.height=720;any.scale=scale;any.place=place;any.slots=30;any.x=x;any.y=x;
            const auto r=placeIcon(any);
            require(r.x>=0 && r.y>=0 && r.right()<=1280 && r.bottom()<=720 && r.w>20,"The icon left the window");
        }
    const std::string ini="[Window][Debug##Default]\nPos=60,60\nSize=400,400\nCollapsed=0\n\n"
        "[Window][QuickAccess]\nPos=0,33\nSize=38,38\nCollapsed=0\n\n[Window][Other]\nPos=5,6\nSize=7,8\n";
    GameDpi game;
    require(game.scale(192)==1.f,"Missing game option doubled the bar");
    game.observe(R"(<OPTION Name="dpiScaling" Registered="True" Type="Bool" Value="true"/>)");
    for(unsigned dpi:{96u,120u,144u,168u,192u,240u,288u})
        require(game.scale(dpi)==float(dpi)/96,"Game option did not follow the monitor");
    game.observe(R"(<OPTION Name="dpiScaling" Value="false")");
    game.observe(R"(<OPTION Name="dpiScaling"/><OPTION Name="another" Value="false"/>)");
    require(game.scale(192)==2.f,"Unrelated or incomplete option changed the bar");
    game.observe(R"(<OPTION Name="dpiScaling" Value="false"/>)");
    require(game.scale(192)==1.f,"Disabling DPI in GW2 did not restore the bar");
    const auto r=iniWindow(ini,"QuickAccess");
    require(r.x==0 && r.y==33 && r.w==38 && r.h==38,"Reading the other bar's place");
    require(!iniWindow(ini,"Missing") && !iniWindow("[Window][QuickAccess]\n\n[Window][Other]\nPos=5,6\nSize=7,8\n","QuickAccess"),
            "A section without values must not borrow the next one");
}

LPARAM position(unsigned code,bool extended=false,bool repeat=false,bool up=false) {
    return LPARAM(1|(code<<16)|(extended?1u<<24:0)|(repeat||up?1u<<30:0)|(up?1u<<31:0));
}
void hotkeys() {
    constexpr uint8_t ca=KeyChord::ctrl|KeyChord::alt;
    Hotkeys keys;
    Settings s;
    keys.bind(s.keys,false);
    const auto menu=Hotkeys::bit(KeyAction::Menu);
    require(keys.message(WM_SYSKEYDOWN,'V',position(0x2f),ca) && keys.take()==menu,"Ctrl+Alt+V must open the menu once");
    require(keys.message(WM_KEYDOWN,'V',position(0x2f,false,true),ca) && !keys.take(),"A held key must not repeat");
    require(keys.message(WM_SYSCHAR,'v',position(0x2f),ca),"The letter of a taken key must not reach a text field");
    require(keys.message(WM_KEYUP,'V',position(0x2f,false,false,true),0),"The game must not see the release of a taken key");
    require(!keys.message(WM_KEYUP,'V',position(0x2f,false,false,true),0),"A later release belongs to the game");
    require(!keys.message(WM_KEYDOWN,'V',position(0x2f),uint8_t(ca|KeyChord::shift)) &&
            !keys.message(WM_KEYDOWN,'V',position(0x2f),0) && !keys.take(),"Only the exact modifiers count");
    require(!keys.message(WM_CHAR,'v',position(0x2f),0),"Ordinary letters belong to the game");
    // Two quick presses of a switch cancel out before the next frame.
    for(int i=0;i<2;++i) {keys.message(WM_KEYDOWN,'V',position(0x2f),ca);keys.message(WM_KEYUP,'V',position(0x2f,false,false,true),ca);}
    require(!keys.take(),"Two presses must cancel out");
    // Losing the keyboard while a key is down.
    keys.message(WM_KEYDOWN,'C',position(0x2e),ca);
    keys.message(WM_KILLFOCUS,0,0,0);
    require(!keys.message(WM_KEYUP,'C',position(0x2e,false,false,true),0) &&
            keys.take()==Hotkeys::bit(KeyAction::Recenter),"A lost release must be forgotten");

    s.keys[size_t(KeyAction::StartStop)]={0x31,0};             // N
    s.keys[size_t(KeyAction::NextMode)]={KeyChord::mouse|4,0};
    s.keys[size_t(KeyAction::Performance)]={KeyChord::extended|0x4b,0}; // left arrow
    keys.bind(s.keys,false);
    keys.typing(true);
    require(!keys.message(WM_KEYDOWN,'N',position(0x31),0) && !keys.take(),"A bare key must stay a letter while typing");
    require(keys.message(WM_KEYDOWN,'C',position(0x2e),ca) && keys.take(),"A chord must work while typing");
    // AltGr arrives as left Ctrl and right Alt together. With C it is a letter
    // on a Polish keyboard. Set the key state of this thread only.
    {
        BYTE before[256]{},state[256]{};
        require(GetKeyboardState(before)!=0,"Reading this thread's keys");
        state[VK_CONTROL]=state[VK_LCONTROL]=state[VK_MENU]=state[VK_RMENU]=0x80;
        require(SetKeyboardState(state)!=0,"Setting this thread's keys");
        require(!keys.message(WM_KEYDOWN,'C',position(0x2e)) && !keys.take() && !keys.message(WM_CHAR,0x107,position(0x2e)),
                "A letter typed with AltGr must reach the chat");
        keys.message(WM_KEYUP,'C',position(0x2e,false,false,true));
        keys.typing(false);
        require(keys.message(WM_KEYDOWN,'C',position(0x2e)) && keys.take()==Hotkeys::bit(KeyAction::Recenter),"AltGr still is Ctrl+Alt while playing");
        keys.message(WM_KEYUP,'C',position(0x2e,false,false,true));
        keys.typing(true);
        state[VK_RMENU]=0;state[VK_LMENU]=0x80;
        SetKeyboardState(state);
        require(keys.message(WM_KEYDOWN,'C',position(0x2e)) && keys.take(),"The left Alt key makes no letter");
        keys.message(WM_KEYUP,'C',position(0x2e,false,false,true));
        SetKeyboardState(before);
    }
    keys.typing(false);
    require(keys.message(WM_KEYDOWN,'N',position(0x31),0) && keys.take()==Hotkeys::bit(KeyAction::StartStop),"A bare key must work while playing");
    require(keys.message(WM_XBUTTONDOWN,MAKEWPARAM(0,XBUTTON1),0,0) && keys.message(WM_XBUTTONUP,MAKEWPARAM(0,XBUTTON1),0,0) &&
            keys.take()==Hotkeys::bit(KeyAction::NextMode),"A side mouse button must work");
    require(!keys.message(WM_XBUTTONDOWN,MAKEWPARAM(0,XBUTTON2),0,0) && !keys.message(WM_LBUTTONDOWN,0,0,0) && !keys.take(),"Other buttons belong to the game");
    require(!keys.message(WM_KEYDOWN,VK_NUMPAD4,position(0x4b),0),"The number pad is not the arrow key");
    require(keys.message(WM_KEYDOWN,VK_LEFT,position(0x4b,true),0) && keys.take(),"An arrow works while the mod does not need it");
    keys.message(WM_KEYUP,VK_LEFT,position(0x4b,true,false,true),0);
    keys.bind(s.keys,true);
    require(!keys.message(WM_KEYDOWN,VK_LEFT,position(0x4b,true),0) && !keys.take(),"The mod's own turning key must reach the game");

    // The key for windows is the game's until that feature is on.
    keys.bind(s.keys,false);
    require(!keys.message(WM_KEYDOWN,'W',position(0x11),ca) && !keys.message(WM_KEYUP,'W',position(0x11,false,false,true),ca) &&
            !keys.message(WM_CHAR,'w',position(0x11),ca) && !keys.take(),"Ctrl+Alt+W must reach the game while windows are off");
    keys.bind(s.keys,false,true);
    require(keys.message(WM_KEYDOWN,'W',position(0x11),ca) && keys.take()==Hotkeys::bit(KeyAction::Windows) &&
            keys.message(WM_KEYUP,'W',position(0x11,false,false,true),ca),"Ctrl+Alt+W opens the windows once they are on");
    for(int i=0;i<2;++i) {
        keys.message(WM_KEYDOWN,'W',position(0x11),ca);
        keys.message(WM_KEYUP,'W',position(0x11,false,false,true),ca);
    }
    require(!keys.take(),"Opened and closed within one slow frame is closed");
    require(!keys.message(WM_KEYDOWN,'W',position(0x11),0),"A character must still run");
    require(!std::strcmp(Hotkeys::title(KeyAction::Windows),"Windows in VR") && *Hotkeys::hint(KeyAction::Windows),"Every action has a name and a hint");
    keys.bind(s.keys,true);

    keys.listen();
    KeyChord got;
    require(!keys.message(WM_KEYDOWN,VK_CONTROL,position(0x1d),KeyChord::ctrl) && keys.listening() && !keys.answer(got),"A modifier alone is no answer");
    require(keys.message(WM_KEYDOWN,'K',position(0x25),KeyChord::ctrl) && keys.answer(got) && got==KeyChord{0x25,KeyChord::ctrl} &&
            !keys.listening() && !keys.take(),"The next key must be the answer");
    keys.listen();
    require(keys.message(WM_KEYDOWN,VK_ESCAPE,position(0x01),0) && keys.answer(got) && !got,"Esc must cancel");
    keys.listen();keys.ignore();
    require(!keys.message(WM_KEYDOWN,'K',position(0x25),0) && !keys.answer(got),"A cancelled question must not take a key");

    require(Hotkeys::refused({KeyChord::extended|0x4d,0},true) && !Hotkeys::refused({KeyChord::extended|0x4d,0},false),"Arrow keys are refused only while they turn the character");
    require(Hotkeys::refused({0x3e,KeyChord::alt},false) && Hotkeys::refused({KeyChord::extended|0x5b,0},false) &&
            Hotkeys::refused({KeyChord::mouse|2,0},false) && !Hotkeys::refused({KeyChord::mouse|3,0},false) && !Hotkeys::refused({0x2f,ca},true),"Refused keys");
    require(Hotkeys::name({KeyChord::mouse|5,KeyChord::shift})=="Shift+Mouse 5" && Hotkeys::name({})=="Not set" &&
            Hotkeys::name({0x2f,ca}).rfind("Ctrl+Alt+",0)==0 && Hotkeys::name({0x2f,ca}).size()>9,"Key names");
}

std::vector<unsigned char> mumble(uint32_t tick,uint32_t pid,uint32_t ui,const wchar_t* identity) {
    std::vector<unsigned char> m(5460);
    std::memcpy(m.data()+4,&tick,4);
    std::memcpy(m.data()+592,identity,std::wcslen(identity)*2);
    std::memcpy(m.data()+1108+48,&ui,4);
    std::memcpy(m.data()+1108+80,&pid,4);
    return m;
}
void phase() {
    const auto raw=mumble(9,42,33,L"{\"name\": \"x\",\"uisz\":2,\"fov\":1.2}");
    const auto link=GameLink::read(raw.data());
    require(link.tick==9 && link.pid==42 && link.ui==33 && link.scale==1.11f,"Reading the game's public values");
    require(!GameLink::read(nullptr).pid && !GameLink::read(mumble(9,0,33,L"\"uisz\":2").data()).scale,"No values before the first world");

    uint64_t now=1000;
    GamePhase p;
    GameLink none,own;
    own.pid=7;
    const auto run=[&](GameLink& l,unsigned ms,bool ticking,bool world,bool ui,bool served=true,unsigned step=20) {
        for(unsigned t=0;t<ms;t+=step) {now+=step;if(ticking) ++l.tick;p.update(now,l,7,world,ui,served);}
        return p.phase();
    };
    require(run(none,900,false,false,true)==Phase::Starting && run(none,400,false,false,true)==Phase::CharacterSelect,"Character select needs a second of interface frames");
    // Values that an earlier world left behind.
    own.tick=500;
    require(run(own,1000,false,false,true)==Phase::CharacterSelect,"A still tick is not a world");
    GameLink other;other.pid=8;
    require(run(other,1000,true,true,true)==Phase::CharacterSelect,"Another game's values are not our world");
    require(run(own,60,true,true,true)==Phase::World,"A moving tick is a world");
    own.ui=MumbleUi::mapOpen;
    require(run(own,40,true,false,true)==Phase::Map,"The open map");
    own.ui=0;
    require(run(own,40,true,true,true)==Phase::World && run(own,200,false,false,true)==Phase::World,"A 200 ms stall stays in the world");
    require(run(own,40,true,true,true)==Phase::World,"Back after the stall");
    now+=4000; // one long hitch without any frame
    require(run(own,40,false,false,true)==Phase::World,"A hitch is not a loading screen");
    require(run(own,800,false,false,true)==Phase::Loading,"No world and a still tick is a loading screen");
    require(run(own,2000,false,true,true)==Phase::Loading && run(own,1500,false,true,true)==Phase::CharacterSelect,"A drawn world with a still tick for 3 s");
    require(run(own,40,true,true,true)==Phase::World,"The next world");
    GamePhase alone;p=alone;
    require(run(none,2500,false,false,false,false)==Phase::Starting && run(none,1000,false,false,false,false)==Phase::CharacterSelect,"Without world data the frames themselves must do");
    p=alone;
    require(run(none,8000,false,false,false,true)==Phase::Starting,"Nothing drawn is no character select");
}

struct Sim {
    AutoStart a;
    AutoStart::Input in;
    unsigned starts{};
    Sim() {in.now=1000;in.enabled=true;in.ready=in.foreground=true;in.sign=HeadsetSign::Present;}
    void run(uint64_t ms) {for(const auto end=in.now+ms;in.now<end;) {in.now+=20;if(a.update(in)) {++starts;in.active=true;in.end=SessionEnd::None;}}}
    void end(SessionEnd e) {in.active=false;in.end=e;run(20);}
};
void automatic() {
    {
        Sim s;
        s.run(4900);
        require(!s.starts && !s.a.countdown(s.in.now),"Too early");
        s.run(300);
        require(!s.starts && s.a.countdown(s.in.now)>2,"A countdown must come first");
        s.run(20000);
        require(s.starts==1 && s.a.mine(),"Exactly one start");
        s.a.stopped();s.end(SessionEnd::Stopped);
        s.run(600000);
        require(s.starts==1,"Stop VR must hold");
        s.in.sign=HeadsetSign::Absent;s.run(5000);
        s.in.sign=HeadsetSign::Present;s.run(20000);
        require(s.starts==1,"A short gap is not a new headset");
        s.in.sign=HeadsetSign::Absent;s.run(11000);
        s.in.sign=HeadsetSign::Present;s.run(4000);
        require(s.starts==2,"A headset that comes back starts VR again");
    }
    {
        Sim s;
        s.in.foreground=false;s.run(60000);
        require(!s.starts,"Never while another program is in front");
        s.in.foreground=true;s.run(1000);
        require(s.a.countdown(s.in.now)>0,"Countdown in front");
        s.in.foreground=false;s.run(10000);
        require(!s.starts && !s.a.countdown(s.in.now),"Leaving the game must cancel the countdown");
        s.in.foreground=true;s.in.ready=false;s.run(10000);
        require(!s.starts,"Never on a loading screen");
        s.in.ready=true;s.run(1000);s.a.stopped();s.run(60000);
        require(!s.starts,"Cancel must hold");
        s.in.enabled=false;s.run(1000);s.in.enabled=true;s.run(4000);
        require(s.starts==1,"Switching the option on again is a new wish");
    }
    {
        Sim s;
        std::vector<uint64_t> at;
        for(unsigned n=0;n<8;++n) {
            const auto before=s.starts;
            const auto begun=s.in.now;
            for(unsigned i=0;i<200 && s.starts==before;++i) s.run(1000);
            if(s.starts==before) break;
            at.push_back(s.in.now-begun);
            s.end(SessionEnd::NoHeadset);
        }
        require(s.starts==AutoStart::maxTries && at[1]>=12000 && at[1]<16000 && at[2]>=22000 && at[2]<26000 && at[4]>=62000,"Waits 10, 20, 40 and 60 s, then gives up");
    }
    {
        // The link keeps breaking while the compositor stays up.
        Sim s;
        const auto lose=[&](uint64_t ran) {
            const auto before=s.starts;
            for(unsigned i=0;i<30 && s.starts==before;++i) s.run(1000);
            if(s.starts==before) return false;
            s.run(ran);s.end(SessionEnd::Lost);
            return true;
        };
        unsigned n=0;
        while(n<20 && lose(2000)) ++n;
        require(n==AutoStart::maxTries,"A session that is lost again and again must not restart forever");
        s.run(600000);
        require(s.starts==n && !s.a.countdown(s.in.now),"After that VR waits for the player");
        s.in.sign=HeadsetSign::Absent;s.run(11000);s.in.sign=HeadsetSign::Present;
        // A long evening with a loss now and then is another matter.
        for(unsigned i=0;i<12;++i) require(lose(i%3==2?90000:1000),"A session that ran well starts the count again");
    }
    {
        Sim s;s.run(9000);s.end(SessionEnd::NoRuntime);s.run(600000);
        require(s.starts==1 && !s.a.wantsWatch(false),"A missing runtime is not worth a retry");
        s.a.started();s.in.active=true;s.run(1000);s.end(SessionEnd::Lost);s.run(30000);
        require(s.starts==2,"After a manual start, a lost headset may come back");
        s.end(SessionEnd::Closed);s.run(600000);
        require(s.starts==2,"Closing VR from the headset must hold");
    }
    {
        Sim s;s.in.sign=HeadsetSign::Unknown;s.run(9000);
        require(s.starts==1,"An unknown runtime gets one attempt");
        s.end(SessionEnd::NoHeadset);s.run(600000);
        require(s.starts==1,"And only one");
        s.in.sign=HeadsetSign::Present;s.run(9000);
        require(s.starts==2,"Until a headset really shows up");
    }
    {
        Sim s;s.in.sign=HeadsetSign::Checking;s.run(60000);
        require(!s.starts,"No answer yet is no headset");
        s.in.enabled=false;s.in.sign=HeadsetSign::Present;s.run(60000);
        require(!s.starts,"The option is off");
    }
}

void watch() {
    require(HeadsetWatch::classify(L"C:\\Steam\\SteamVR\\steamxr_win64.json")==RuntimeKind::SteamVR &&
            HeadsetWatch::classify(L"C:/x/oculus_openxr_64.json")==RuntimeKind::Oculus &&
            HeadsetWatch::classify(L"VirtualDesktop-OpenXR.json")==RuntimeKind::VirtualDesktop &&
            HeadsetWatch::classify(L"C:\\oculus\\other.json")==RuntimeKind::Other &&
            HeadsetWatch::classify(L"")==RuntimeKind::None,"Runtime names");
    std::vector<std::wstring> on{L"vrserver.exe",L"OVRServer_x64.exe"};
    const auto running=[&](const wchar_t* n) {return std::find(on.begin(),on.end(),n)!=on.end();};
    require(HeadsetWatch::judge(RuntimeKind::SteamVR,running)==HeadsetSign::Absent,"SteamVR without a headset");
    require(HeadsetWatch::judge(RuntimeKind::Oculus,running)==HeadsetSign::Unknown &&
            HeadsetWatch::judge(RuntimeKind::None,running)==HeadsetSign::Absent,"Other runtimes");
    on.push_back(L"vrcompositor.exe");
    require(HeadsetWatch::judge(RuntimeKind::SteamVR,running)==HeadsetSign::Present,"SteamVR with a headset");
    // The real thread, with a runtime that cannot exist on this PC.
    SetEnvironmentVariableW(L"XR_RUNTIME_JSON",L"Z:\\none\\steamxr_test.json");
    require(HeadsetWatch::activeRuntime().find(L"steamxr_test")!=std::wstring::npos,"The process override comes first");
    HeadsetWatch w;
    require(w.sign()==HeadsetSign::Checking,"Nothing is known before the first look");
    w.want(true);
    for(int i=0;i<200 && w.sign()==HeadsetSign::Checking;++i) Sleep(10);
    require(w.sign()==HeadsetSign::Absent || w.sign()==HeadsetSign::Present,"The watch must answer");
    w.want(false);
    require(w.sign()==HeadsetSign::Checking,"An old answer must not survive a pause");
    const auto from=GetTickCount64();
    w.stop();
    require(GetTickCount64()-from<1000,"Stopping must not wait for the next look");

    using namespace std::chrono_literals;
    std::promise<void> began,again,first,second;
    unsigned scans=0;
    HeadsetWatch delayed([&] {
        if(++scans==1) {
            began.set_value();
            first.get_future().wait();
        } else {
            again.set_value();
            second.get_future().wait();
        }
        return HeadsetSign::Present;
    });
    delayed.want(true);
    require(began.get_future().wait_for(1s)==std::future_status::ready,"Initial scan never ran");
    delayed.want(false);delayed.want(true);
    first.set_value();
    require(again.get_future().wait_for(1s)==std::future_status::ready,"A resume notification was lost during a scan");
    require(delayed.sign()==HeadsetSign::Checking,"A previous scan answered after resume");
    const auto started=GetTickCount64();
    std::thread finish([&]{Sleep(75);second.set_value();});
    delayed.stop();finish.join();
    require(GetTickCount64()-started<1000 && scans==2 && delayed.sign()==HeadsetSign::Checking,
            "Stop during enumeration slept through the next poll");
}

void monitor() {
    PerfMonitor m;
    PerfInput in;
    in.active=in.trueVr=in.adaptive=true;in.gpuMs=17.5f;in.displayMs=12.5f;in.ageMs=173;in.world=1214;in.eye=3036;
    double pairs=1000,scenes=50;
    uint64_t now=5000;
    const auto run=[&](unsigned ms) {
        for(double t=0;t<ms;t+=1000./31) {
            pairs+=30.1/31;scenes+=8.7/31;now+=32+(unsigned(t)%31==0);
            in.pairs=uint64_t(pairs);in.scenes=uint64_t(scenes);in.copied=uint64_t(pairs);
            if(in.trueDepth)in.centers=in.pairs/2;
            m.sample(now,in);
            const auto& v=m.view();
            require(!v.valid || (v.headset>=0 && v.headset<60),"A jump in the numbers");
        }
    };
    const auto about=[](float a,float b) {return std::abs(a-b)<=std::max(.6f,b*.06f);};
    run(6000);
    auto v=m.view();
    require(v.valid && about(v.headset,29.2f) && about(v.updates,8.4f) && about(v.game,30.2f) && v.display==80,"Rates");
    require(v.slow && v.gpuOver && v.share()==40 && v.hint==PerfView::Hint::Heavy,"The world at its floor points at the scene");
    pairs=scenes=0;
    run(1000);
    run(4000);
    require(m.view().valid && about(m.view().headset,29.2f),"A new session starts new numbers");
    in.trueDepth=true;run(150);
    require(!m.view().valid,"True Depth inherited old world counts");
    run(3500);
    require(m.view().trueDepth && about(m.view().centerHz,14.6f) && about(m.view().updates,8.4f),
            "True Depth must count independent center and surround updates");
    in.trueVr=in.trueDepth=false;run(4000);
    require(!m.view().trueVr && about(m.view().updates,29.2f),"Depth counts game pictures");
    in.active=false;run(100);
    require(!m.view().valid,"No numbers without VR");
}

void defaults() {
    Settings s;
    s.keys[0]={0x25,1};s.iconPlace=2;s.iconX=5;s.mode=1;s.cameraOrigin=2;s.autoStart=true;s.hudSize=80;s.headThread=true;s.renderScale=1.4f;
    s.unknown.emplace_back("later","1");
    const auto r=restored(s);
    require(r.keys==s.keys && r.iconPlace==2 && r.iconX==5 && r.mode==1 && r.cameraOrigin==2 && r.autoStart && r.unknown.size()==1,"Personal choices must stay");
    require(r.hudSize==Settings{}.hudSize && r.headThread && r.smoothMotion && r.keepScenery &&
            !r.sceneSlots && r.sceneryPace==0 && r.sceneryLighting==2 && r.detail==1 &&
            r.renderScale==.70f && r.immersive,"Default player preferences");
}

// The real menu in a private context. Clicks go to where a widget is.
struct Desk {
    VrMenu menu;
    Settings s;
    MenuView v;
    Hotkeys keys;
    MenuWish wish;
    bool open=true;
    IconRect iconAt{0,33,38,38};
    bool quick{},floating{};
    gw2vr::host::MenuFonts fonts;
    Desk(bool standalone=false) {
        ImGui::CreateContext();
        auto& io=ImGui::GetIO();
        io.IniFilename=nullptr;io.DisplaySize={1920,1080};io.DeltaTime=1.f/60;
        if(standalone) {
            wchar_t windows[MAX_PATH]{};
            const auto len=GetWindowsDirectoryW(windows,MAX_PATH);
            require(len && len<MAX_PATH,"Windows font directory");
            const auto font=std::filesystem::path(windows)/"Fonts"/"segoeui.ttf";
            fonts.prepare(*io.Fonts,std::filesystem::exists(font)?font.u8string().c_str():nullptr);
        }
        unsigned char* p;int w,h;
        io.Fonts->GetTexDataAsRGBA32(&p,&w,&h);
        if(standalone) {
            std::printf("Windows font atlas %dx%d\n",w,h);
            require(p && w>0 && h>0 && w<=4096 && h<=4096,"Menu fonts exceeded the atlas");
        }
        v.title="Ready";
        for(int i=0;i<3;++i) frame();
    }
    ~Desk() {ImGui::DestroyContext();}
    void frame() {
        wish={};
        ImGui::NewFrame();
        menu.icon(iconAt,1.11f,open,s,v,wish);
        if(floating)menu.monitor(iconAt,v.perf,s,wish);
        if(quick) menu.quick(iconAt,s,v,wish);
        if(open) menu.window(open,s,v,keys,wish);else menu.closed(keys);
        ImGui::Render();
    }
    // Scans one window for a widget by its id path and leaves the mouse on it.
    bool seen(const char* window,const std::vector<const char*>& path) {
        auto* w=ImGui::FindWindowByName(window);
        require(w && w->Active,"The window is missing");
        ImGuiID id=w->ID;
        // "#i" and four bytes stand for a pushed number.
        for(auto* part:path) id=!std::strncmp(part,"#i",2) ? ImHashData(part+2,4,id) : ImHashStr(part,0,id);
        auto& io=ImGui::GetIO();
        for(float y=2;y<w->Size.y;y+=5) for(float x=4;x<w->Size.x;x+=12) {
            io.MousePos={w->Pos.x+x,w->Pos.y+y};
            frame();
            if(ImGui::GetCurrentContext()->HoveredId==id) return true;
        }
        return false;
    }
    MenuWish click(const char* window,const std::vector<const char*>& path,bool shift=false) {
        auto& io=ImGui::GetIO();
        io.KeyShift=shift;
        if(!seen(window,path)) {
            std::fprintf(stderr,"%s\n",path.back());
            require(false,"The widget cannot be reached");
        }
        io.MouseDown[0]=true;frame();
        io.MouseDown[0]=false;frame();
        const auto got=wish;
        io.MousePos={-1,-1};
        frame();
        return got;
    }
    void tab(const char* name) {click("GW2 VR",{"##Tabs",name});frame();}
    void liveSlider(const std::vector<const char*>& path) {
        require(seen("GW2 VR",path),"Missing live slider");
        auto& io=ImGui::GetIO();
        io.MouseDown[0]=true;frame();
        require(wish.changed && open,"Slider did not update while held");
        io.MouseDown[0]=false;frame();
        io.MousePos={-1,-1};frame();
    }
};
void sceneryReports() {
    SceneryFeedback f;
    using Light=SceneryFeedback::Light;
    f.select(2,2);
    f.sample(5000,40,10,8,630);
    require(!f.recent(5010).ready,"A partial first interval must not count");
    f.sample(10000,100,0,0,0);
    auto a=f.recent(10000);
    require(a.ready && !a.delayed && a.light==Light::Fresh,"A preference does not imply it did work");
    f.sample(15000,100,18,2,-1);a=f.recent(16000);
    require(a.ready && a.delayed && a.light==Light::Checking,"Missing coverage must not count as reuse");
    f.sample(20000,100,0,5,620);a=f.recent(20500);
    require(a.ready && !a.delayed && a.light==Light::Reused,"Independent lighting use missing");
    f.select(2,2);require(f.recent(21000).ready,"Unrelated changes lost the summary");
    f.select(2,1);require(!f.recent(21001).ready,"Old lighting mode leaked");
    f.sample(25000,10,1,1,800);
    require(!f.recent(25001).ready,"Mixed modes were reported as one");
    f.sample(30000,12,0,2,0);
    require(f.recent(30001).light==Light::Fresh && !f.recent(38001).ready,"Empty match or stale feedback");
    f.sample(60000,4,2,2,700);
    require(!f.recent(60000).ready && !f.recent(50000).ready,"Long pause or clock jump lost");
    f.sample(65000,0,0,1,30);
    require(!f.recent(65001).ready,"An absent timing sample was called a normal update");
}
void experimentMenu() {
    Desk d;
    d.v.busy=d.v.state.worldReady=true;d.v.running=2;
    d.v.scenerySupply=768;
    d.s.sceneryPace=2;d.s.sceneryLighting=1;
    d.s.sceneryMiB=1024;d.s.smoothMotion=true;d.s.keepScenery=true;
    d.s.renderScale=.85f;
    auto& io=ImGui::GetIO();
    io.DisplaySize={1920,1600};
    d.tab("Advanced");
    pane::Menus boxes{};
    VrMenu::boxes(boxes);
    auto* menu=ImGui::FindWindowByName("GW2 VR");
    require(boxes.holds((menu->Pos.x+menu->Size.x*.5f)/io.DisplaySize.x,
                        (menu->Pos.y+menu->Size.y*.5f)/io.DisplaySize.y) && !boxes.holds(.95f,.45f),
            "Settings must cover their window without covering the game");
    const auto click=[&](const char* label) {
        return d.click("GW2 VR",{"##Tabs","Advanced",label}).changed;
    };
    require(!d.wish.changed && d.s.sceneryPace==2 && d.s.sceneryLighting==1 && d.s.keepScenery,
            "Looking at the menu changed an old custom combination");
    for(unsigned pace=0;pace<=2;++pace)for(unsigned light=0;light<=2;++light) {
        d.s.sceneryPace=pace;d.s.sceneryLighting=light;
        for(int i=0;i<4;++i)d.frame();
        require(!d.wish.changed && d.s.sceneryPace==pace && d.s.sceneryLighting==light,
                "Menu must represent every saved timing without migration");
    }
    d.s.sceneryLighting=1;d.frame();
    require(click("Favor character animation") && d.s.sceneryPace==2 && d.s.sceneryLighting==2 && d.s.keepScenery,
            "Animation choice must update just the two timing settings");
    require(!click("Favor character animation"),"Reselecting the active timing rewrites the settings");
    require(click("Original timing") && !d.s.sceneryPace && !d.s.sceneryLighting && d.s.keepScenery,
            "Original timing must restore the previous cadence and lighting");
    constexpr const char* adjust="Adjust scenery and lighting separately";
    require(!click(adjust),"Expanding timing controls changed a setting");
    const auto detail=[&](const char* name) {return d.click("GW2 VR",{"##Tabs","Advanced",adjust,name}).changed;};
    require(detail("Balanced") && d.s.sceneryPace==1 && !d.s.sceneryLighting,"Pacing changed lighting");
    require(detail("Automatic (recommended)") && d.s.sceneryPace==1 && d.s.sceneryLighting==2,"Automatic changed timing");
    require(detail("Favor characters") && d.s.sceneryPace==2 && d.s.sceneryLighting==2,"Cannot recreate preset manually");
    require(detail("Per scene (test only)") && d.s.sceneryPace==2 && d.s.sceneryLighting==1,"Lost test mode");
    require(detail("Full speed (recommended)") && !d.s.sceneryPace && d.s.sceneryLighting==1,"Lost original capture rate");
    require(detail("Every frame") && !d.s.sceneryLighting,"Lost original lighting");
    click(adjust);
    constexpr const char* more="Other experiments";
    require(!click(more),"Other experiments opened with changes");
    for(int i=0;i<4;++i)d.frame();
    auto* root=ImGui::FindWindowByName("GW2 VR");
    const ImGuiID page=ImHashStr("Advanced",0,ImHashStr("##Tabs",0,root->ID));
    require(!root->DC.StateStorage->GetInt(ImHashStr(adjust,0,page)),"Separate adjustments did not close");
    require(root->DC.StateStorage->GetInt(ImHashStr(more,0,page)),"Second group did not open");
    const auto toggle=[&](const char* name) {return d.click("GW2 VR",{"##Tabs","Advanced",more,name}).changed;};
    require(toggle("Smooth head motion") && d.s.headThread && !d.s.sceneSlots,"Head motion toggled the wrong setting");
    require(toggle("Prepare the next scene early") && d.s.sceneSlots,"Second capture toggle is lost");
    require(toggle("Keep scenery outside the view") && !d.s.keepScenery,"Scenery toggle is lost");
    toggle("Keep scenery outside the view");
    click(more);
    click("Favor character animation");
    require(click("Turn off all performance experiments") && !d.s.headThread && !d.s.sceneSlots && !d.s.keepScenery &&
            !d.s.sceneryPace && !d.s.sceneryLighting,"Reset left some experiments on");
    require(d.s.sceneryMiB==1024 && !d.s.smoothMotion && d.s.renderScale==.85f,"Reset changed unrelated picture settings");
    d.s.playerHeight=1.25f;d.s.playerPitch=-12;d.s.orbitSensitivity=170;d.s.depthOrbitSensitivity=85;
    d.s.hudSize=87;d.s.mode=3;d.s.cursorSpeed=81;d.s.arrowTurn=true;
    d.s.shareGpu=d.s.effects=d.s.smoothEdges=false;d.s.width=4;d.s.detail=2;
    require(click("Use recommended settings") && d.s.recommended(),"Advanced preset did not apply");
    require(d.s.sceneryMiB==768 && d.s.detail==1 && d.s.shareGpu && d.s.effects && d.s.smoothEdges &&
        d.s.headThread && d.s.keepScenery && d.s.smoothMotion && !d.s.sceneSlots && d.s.sceneryPace==0 &&
        d.s.sceneryLighting==2 && d.s.width==2.8f,"Everyday defaults do not match the menu");
    require(d.s.mode==3 && d.s.playerHeight==1.25f && d.s.playerPitch==-12 && d.s.orbitSensitivity==170 &&
        d.s.depthOrbitSensitivity==85 && d.s.hudSize==87 && d.s.cursorSpeed==81 && d.s.arrowTurn &&
        d.s.renderScale==.85f,"Recommended settings changed personal choices");
}
void menuBounds(bool standalone=false) {
    Desk d(standalone);
    d.v.busy=d.v.served=d.v.state.projected=d.v.state.passthrough=true;
    d.v.running=1;d.v.title="True VR Orbit is on";
    d.v.perf={true,true,true,true,77,80,23,58,14.7f,12.5f,173,1848,3072,PerfView::Hint::Heavy};
    d.s.keyboard=d.s.panes=d.s.paneAltTab=d.s.performance=true;d.s.iconPlace=2;
    d.v.altTab=pane::AltTab::GameReads;
    auto* root=ImGui::FindWindowByName("GW2 VR");
    auto& io=ImGui::GetIO();
    d.s.hudAspect=ClientAspect::square;
    for(const auto screen:{ImVec2{1920,1080},ImVec2{1440,1080},ImVec2{1082,1080},
                           ImVec2{2560,1440},ImVec2{1442,1440},ImVec2{3840,2160},
                           ImVec2{2880,2160},ImVec2{2162,2160},ImVec2{1366,768},
                           ImVec2{1280,720},ImVec2{1024,768}}){
        io.DisplaySize=screen;
        for(float scale:{1.f,1.25f,1.5f,1.75f,2.f,2.5f,3.f}){
            if(screen.y<2160 && scale>2.f)continue;
            if(standalone) {
                io.FontDefault=d.fonts.select(unsigned(screen.x),unsigned(screen.y),unsigned(96*scale));
                if(d.fonts.normal.back())
                    require(io.FontDefault->FontSize>=17.f && (screen.y<2160 || io.FontDefault->FontSize>=26.f),
                            "4K font still at desktop minimum");
                d.quick=true;
                for(float x:{0.f,screen.x-38})for(float y:{0.f,screen.y-38}) {
                    d.iconAt={x,y,38,38};
                    d.v.countdown=x>0?0.f:2.f;
                    d.frame();d.frame();d.frame();
                    auto* q=ImGui::FindWindowByName("##GW2VRQuick");
                    require(q && q->Active && q->Pos.x>=0 && q->Pos.y>=0 && q->Pos.x+q->Size.x<=screen.x &&
                        q->Pos.y+q->Size.y<=screen.y && q->ScrollMax.x<=2,"Quick menu clipped at a corner");
                }
                d.v.countdown=0;d.quick=false;
            } else io.FontGlobalScale=scale;
            ImGui::SetWindowPos(root,{screen.x-24,screen.y-28});
            float footer=-1;
            for(const auto name:{"Start","Picture","Interface","Mouse","Keys","Advanced"}){
                auto* tabs=ImGui::GetCurrentContext()->TabBars.GetByKey(ImHashStr("##Tabs",0,root->ID));
                tabs->NextSelectedTabId=ImHashStr(name,0,tabs->ID);
                for(int n=0;n<6;++n)d.frame();
                require(root->Pos.x>=0 && root->Pos.y>=0 && root->Pos.x+root->Size.x<=screen.x &&
                    root->Pos.y+root->Size.y<=screen.y,"Settings escaped the screen");
                ImGuiWindow* body=nullptr;
                for(auto* child:ImGui::GetCurrentContext()->Windows)
                    if(child->Active && child->ParentWindow==root && (child->Flags&ImGuiWindowFlags_ChildWindow))body=child;
                require(body && body->Size.y>0,"Missing scrolling settings area");
                const auto gap=root->Pos.y+root->Size.y-body->Pos.y-body->Size.y;
                if(root->ScrollMax.y>1 || root->ScrollbarX || body->ScrollMax.x>2 ||
                    (footer>0 && std::abs(gap-footer)>2))
                    std::fprintf(stderr,"%s %.0fx%.0f @%.2f root scroll=%.0f options X=%.0f footer=%.0f wanted=%.0f\n",
                        name,screen.x,screen.y,scale,root->ScrollMax.y,body->ScrollMax.x,gap,footer);
                require(root->ScrollMax.y<=1 && !root->ScrollbarX,"Tabs or performance display can scroll off the screen");
                require(body->ScrollMax.x<=2,"A control was cut off horizontally");
                require(gap>60 && (footer<0 || std::abs(gap-footer)<=2),"Different footer on another page");
                footer=gap;
                if(!std::strcmp(name,"Interface") && screen.y<=768 && scale>=1.5f) {
                    require(body->ScrollMax.y>0,"Long list did not scroll");
                    io.MousePos={body->Pos.x+20,body->Pos.y+20};
                    ImGui::SetScrollY(body,0);d.frame();
                    io.MouseWheel=-2;d.frame();d.frame();
                    require(body->Scroll.y>0 && root->Scroll.y==0,"Wheel did not reach the settings body");
                    for(int n=0;n<4;++n){io.MouseWheel=-100;d.frame();}
                    d.frame();
                    if(std::abs(body->Scroll.y-body->ScrollMax.y)>=2)
                        std::fprintf(stderr,"%.0fx%.0f @%.2f Scroll %.1f of %.1f\n",screen.x,screen.y,scale,body->Scroll.y,body->ScrollMax.y);
                    require(std::abs(body->Scroll.y-body->ScrollMax.y)<2,"Last option isn't reachable");
                    io.MousePos={-1,-1};
                }
            }
        }
    }
}
void dragNumbers() {
    Desk d;
    d.open=false;d.floating=true;d.s.iconPlace=2;
    auto& io=ImGui::GetIO();
    d.frame();d.frame();
    auto* numbers=ImGui::FindWindowByName("##GW2VRMonitor");
    require(numbers && numbers->Active,"Missing floating numbers");
    const auto start=numbers->Pos;
    io.MousePos={start.x+23,start.y+10};d.frame();
    io.MouseDown[1]=true;d.frame();
    io.MousePos={1093,631};d.frame();
    require(d.wish.changed,"Right dragging the numbers didn't save their new home");
    io.MouseDown[1]=false;d.frame();d.frame();
    require(std::abs(numbers->Pos.x-1070)<2 && std::abs(numbers->Pos.y-621)<2,"Numbers jumped away from the grab point");
    const auto x=d.s.monitorX,y=d.s.monitorY;
    io.DisplaySize={1280,720};d.frame();d.frame();
    require(std::abs(numbers->Pos.x-x*(1280-numbers->Size.x))<2 &&
            std::abs(numbers->Pos.y-y*(720-numbers->Size.y))<2,"Numbers lost their position on resize");
    d.s.iconPlace=0;d.frame();
    require(numbers->Flags&ImGuiWindowFlags_NoInputs,"Automatic position blocked the game");
    d.s.iconPlace=2;d.frame();
    io.MousePos={numbers->Pos.x+20,numbers->Pos.y+5};d.frame();
    io.MouseDown[1]=true;d.frame();io.MousePos={2200,1400};d.frame();
    io.MouseDown[1]=false;d.frame();d.frame();
    require(d.s.monitorX==1 && d.s.monitorY==1 && numbers->Pos.x+numbers->Size.x<=1280 &&
        numbers->Pos.y+numbers->Size.y<=720,"Right drag can strand the floating window");
}
void menu() {
    Desk d;
    unsigned seen=0;
    for(auto m:playModes) {
        d.s.selectMode(m);d.frame();d.frame();
        const bool on=hybridMode(m)?d.s.orbitBeforeTrueDepth:orbits(m);
        require(d.click("GW2 VR",{"##Tabs","Start","True VR"}).mode==int(on?Mode::Orbit:Mode::Fixed) &&
                d.click("GW2 VR",{"##Tabs","Start","Depth"}).mode==int(on?Mode::DepthOrbit:Mode::Depth) &&
                d.click("GW2 VR",{"##Tabs","Start","True Depth"}).mode==int(hybridCamera(d.s.trueDepthOrbit)),
                "Primary mode lost Orbit or True Depth");
        const auto request=d.click("GW2 VR",{"##Tabs","Start","Orbit"});
        require(request.mode==-1 && request.prefer==int(withOrbit(m,!orbits(m))) &&
                hybridMode(Mode(request.prefer))==hybridMode(m),"Camera checkbox started VR or changed renderer");
        require(!(seen&(1u<<unsigned(m))),"Duplicate mode ID");
        seen|=1u<<unsigned(m);
    }
    require(seen==63 && validMode(0)==Mode::Depth && validMode(1)==Mode::Orbit &&
            validMode(2)==Mode::Fixed && validMode(3)==Mode::DepthOrbit && validMode(4)==Mode::TrueDepth &&
            validMode(5)==Mode::TrueDepthFixed && nextMode(5)==Mode::Fixed && validMode(6)==Mode::Fixed && runningMode(2,false,2)==Mode::Depth &&
            runningMode(3,false,0)==Mode::DepthOrbit && runningMode(3,true,2)==Mode::Orbit &&
            runningMode(4,true,2)==Mode::TrueDepth && runningMode(4,false,2)==Mode::Depth &&
            runningMode(5,true,0)==Mode::TrueDepthFixed && runningMode(5,false,0)==Mode::Depth &&
            !orbits(Mode::TrueDepthFixed) && renderingGeometry(5) && !theaterMode(Mode::TrueDepthFixed) &&
            orbits(Mode::TrueDepth) && !theaterMode(Mode::TrueDepth) && renderingGeometry(4) &&
            !renderingGeometry(3) && !renderingGeometry(-1) && !std::strcmp(modeName(Mode::TrueDepth),"True Depth"),
            "Mode ID, routing, or fallback changed");
    d.s.selectMode(Mode::TrueDepth);
    for(bool orbit:{false,true}) {
        const auto original=orbit?Mode::Orbit:Mode::Fixed;
        d.s.selectMode(original);
        d.s.selectMode(d.s.nextMode());
        require(d.s.mode==unsigned(orbit?Mode::DepthOrbit:Mode::Depth),"Next mode lost the shared Orbit choice");
        d.s.selectMode(d.s.nextMode());
        require(d.s.mode==4 && d.s.cameraOrigin==2 && restored(d.s).nextMode()==original,
                "True Depth lost the previous mode on reset");
        d.v.running=4;d.frame();
        const auto back=d.click("GW2 VR",{"##Tabs","Start","True VR"});
        require(back.mode==int(original) && d.s.nextMode()==original,"Returning from True Depth changed Orbit");
        d.v.running=int(Mode::Depth);d.frame();
        require(d.click("GW2 VR",{"##Tabs","Start","Depth"}).mode==int(Mode::Depth) &&
                d.click("GW2 VR",{"##Tabs","Start","True VR"}).mode==int(original),
                "Fallback enabled Depth steering or forgot the True VR camera");
        d.s.selectMode(d.s.nextMode());
        require(d.s.mode==unsigned(original) && d.s.cameraOrigin==(orbit?2u:0u),"Mode cycle changed the camera");
    }
    for(bool shared:{false,true}) {
        const auto base=playMode(false,shared);
        d.s.selectMode(base);d.s.selectMode(Mode::TrueDepth);
        d.v.running=4;d.frame();d.frame();
        auto toggle=d.click("GW2 VR",{"##Tabs","Start","Orbit"});
        require(toggle.prefer==5 && toggle.mode==-1 && !toggle.start && !toggle.stop,"Could not disable True Depth Orbit live");
        d.s.selectMode(Mode(toggle.prefer));d.v.running=5;d.frame();d.frame();
        require(!d.seen("GW2 VR",{"##Tabs","Start","True Depth orbit","Orbit sensitivity","##value"}) &&
                d.s.cameraOrigin==0 && d.s.nextMode()==base && restored(d.s).nextMode()==base,"Fixed True Depth changed primary choices");
        d.s.selectMode(d.s.nextMode());d.s.selectMode(d.s.nextMode());
        require(d.s.nextMode()==Mode::TrueDepthFixed && restored(d.s).nextMode()==Mode::TrueDepthFixed,
                "Switching away lost the separate hybrid preference");
        d.s.selectMode(d.s.nextMode());d.frame();d.frame();
        toggle=d.click("GW2 VR",{"##Tabs","Start","Orbit"});
        require(toggle.prefer==4 && !toggle.stop && !toggle.start,"True Depth could not restore Orbit");
        d.s.selectMode(Mode(toggle.prefer));d.v.running=4;d.frame();d.frame();
        require(d.s.nextMode()==base && d.s.cameraOrigin==2,"Hybrid checkbox leaked across modes");
    }
    d.liveSlider({"##Tabs","Start","True Depth orbit","Orbit sensitivity","##value"});
    require(d.s.trueDepthOrbitSensitivity!=100 && d.s.orbitSensitivity==100 && d.s.depthOrbitSensitivity==100 &&
            d.s.playerCamera().percent==d.s.trueDepthOrbitSensitivity,"Hybrid sensitivity leaked, or did not apply");
    d.v.running=3;d.frame();
    d.liveSlider({"##Tabs","Start","Depth orbit","Orbit sensitivity","##value"});
    const auto depthPercent=d.s.depthOrbitSensitivity;
    require(depthPercent!=100 && d.s.orbitSensitivity==100,"Theater sensitivity changed both");
    d.v.running=1;d.frame();
    d.liveSlider({"##Tabs","Start","True VR orbit","Orbit sensitivity","##value"});
    require(d.s.orbitSensitivity!=100 && d.s.depthOrbitSensitivity==depthPercent,"True VR sensitivity changed theater");
    d.v.running=-1;d.s.mode=2;d.frame();
    d.click("GW2 VR",{"##Tabs","Start","Start VR when a headset is connected"});
    require(d.s.autoStart,"Automatic start");
    d.click("GW2 VR",{"##Tabs","Start","Show these numbers while playing"});
    require(d.s.performance,"Performance display");
    d.v.busy=true;d.frame();
    require(d.click("GW2 VR",{"##Tabs","Start","Stop VR"}).stop && d.click("GW2 VR",{"##Tabs","Start","Recenter"}).recenter,"Running VR");
    d.v.busy=false;
    d.tab("Picture");
    d.s.mode=2;d.v.running=-1;d.frame();
    require(d.s.playerHeight==0 && d.s.playerPitch==0,"Nonzero initial camera");
    d.liveSlider({"##Tabs","Picture","Vertical offset","##value"});
    d.liveSlider({"##Tabs","Picture","Angle offset","##value"});
    require(d.s.playerHeight<0 && d.s.playerPitch<0,"Camera offset controls");
    for(auto mode:{Mode::TrueDepth,Mode::TrueDepthFixed}) {
        d.v.running=int(mode);d.frame();
        require(!d.seen("GW2 VR",{"##Tabs","Picture","Center camera offsets"}) &&
                !d.seen("GW2 VR",{"##Tabs","Picture","Match GW2 zoom"}) &&
                d.s.fullZoom && d.s.playerHeight<0 && d.s.playerPitch<0,
                "True Depth exposed or erased independent True VR camera options");
    }
    d.v.running=-1;d.frame();
    require(d.click("GW2 VR",{"##Tabs","Picture","Center camera offsets"}).changed &&
            d.s.playerHeight==0 && d.s.playerPitch==0,"Center camera");
    require(d.s.stereoDepth==100 && d.s.depthLayout.stereoDepth==100,"New user depth");
    d.s.stereoDepth=118;
    d.liveSlider({"##Tabs","Picture","##worldStereo"});
    require(d.s.stereoDepth<118 && d.s.depthLayout.stereoDepth==100,"World depth control changed the theater");
    d.s.stereoDepth=118;
    d.v.running=0;d.s.depthLayout.stereoDepth=115;d.frame();
    d.liveSlider({"##Tabs","Picture","##depthStereo"});
    require(d.s.stereoDepth==118 && d.s.depthLayout.stereoDepth<115,"Theater depth control changed True VR");
    d.v.running=int(Mode::DepthOrbit);d.s.depthLayout.stereoDepth=115;d.frame();
    d.liveSlider({"##Tabs","Picture","##depthStereo"});
    require(d.s.stereoDepth==118 && d.s.depthLayout.stereoDepth<115,"Depth Orbit selected a geometry stereo control");
    d.s.worldScale=2.f;
    d.liveSlider({"##Tabs","Picture","World size","##value"});
    require(d.s.worldScale<2.f,"World size did not respond to a drag");
    d.s.worldScale=1.f;
    d.v.running=-1;d.frame();
    d.click("GW2 VR",{"##Tabs","Picture","Match GW2 zoom"});
    require(!d.s.fullZoom,"Fixed Mode zoom switch ignored");
    d.v.running=1;d.frame();
    require(!d.seen("GW2 VR",{"##Tabs","Picture","Match GW2 zoom"}),"Orbit borrowed the Fixed Mode switch");
    // Every level of Dynamic resolution draws its page with its own note.
    for(unsigned level=0;level<DynamicLevel::count;++level) {
        d.s.adaptiveWorld=level!=0;if(level)d.s.dynamicLevel=level;
        d.frame();
        require(&d.s.level()==&DynamicLevel::of(level),"The menu and the eye pass must mean the same level");
    }
    d.tab("Interface");
    require(!d.seen("GW2 VR",{"##Tabs","Interface","Show add-on windows"}),"The removed switch is still present");
    d.v.running=1;d.s.mode=0;d.frame();
    d.click("GW2 VR",{"##Tabs","Interface","TrueVR","HUD curvature","##value"});
    require(d.seen("GW2 VR",{"##Tabs","Interface","TrueVR","Aspect ratio","##value"}),"Missing game aspect choice");
    d.s.hudAspect=ClientAspect::square;
    const float curve=d.s.hudCurve;
    require(curve!=HudPlacement::defaultCurve && !d.s.depthLayout.curve,"Editing the live Orbit HUD affected Depth");
    d.v.running=0;d.s.mode=2;d.frame();
    require(d.seen("GW2 VR",{"##Tabs","Interface","Depth","Size","##value"}),"Lost Depth layout");
    d.v.running=int(Mode::DepthOrbit);d.frame();
    d.click("GW2 VR",{"##Tabs","Interface","Show the game HUD"});
    require(!d.s.hud && d.s.gameHud && d.s.hudAspect==ClientAspect::square,"Theater toggle changed True VR");
    require(!d.seen("GW2 VR",{"##Tabs","Interface","Depth","Aspect ratio","##value"}),"Theater has a HUD-only control");
    for(const auto label:{"Size","Tilt","Height","Forward / back","HUD curvature","Bulge","Name size"})
        d.click("GW2 VR",{"##Tabs","Interface","Depth",label,"##value"});
    const auto edited=d.s.depthLayout;
    require(edited.size<100 && edited.down<0 && edited.lift<0 && edited.forward<0 && edited.curve<5 && edited.nameSize<100 &&
        d.s.hudSize==100 && d.s.hudCurve==curve && d.s.nameSize==100,"Depth controls must remain independent even without the game HUD");
    d.v.running=2;d.frame();
    d.click("GW2 VR",{"##Tabs","Interface","TrueVR","Reset HUD position"});
    require(!d.s.hudAspect && d.s.hudCurve==HudPlacement::defaultCurve && d.s.depthLayout.size==edited.size,"Fixed and Orbit must share just their own HUD");
    d.v.running=-1;d.s.mode=0;d.frame();
    d.click("GW2 VR",{"##Tabs","Interface","Depth","Reset HUD position"});
    require(d.s.depthLayout.size==100 && d.s.depthLayout.down==0 && d.s.depthLayout.curve==0 &&
        !d.s.depthLayout.lift && !d.s.depthLayout.bulge &&
        d.s.depthLayout.forward==0 && d.s.depthLayout.nameSize==edited.nameSize,"Stopped mode reset changed unrelated settings");
    d.s.mode=2;d.frame();
    d.click("GW2 VR",{"##Tabs","Interface","Say when the game is not in front"});
    require(!d.s.focusNotice,"Focus notice");
    // Windows of the PC: off, and nothing more to see until they are on.
    const std::vector<const char*> altTab{"##Tabs","Interface","Alt+Tab opens my windows in VR"},show{"##Tabs","Interface","Show my windows"};
    require(d.s.panes && d.s.paneAltTab,"The windows and their key start on");
    d.s.panes=d.s.paneAltTab=false;d.frame();
    require(!d.seen("GW2 VR",altTab) && !d.seen("GW2 VR",show),"Switched off, the page is short");
    require(d.click("GW2 VR",{"##Tabs","Interface","Windows in VR"}).changed && d.s.panes && !d.s.paneAltTab,"Switching the windows on");
    require(d.seen("GW2 VR",altTab) && !d.seen("GW2 VR",show),"The button needs a running session");
    d.v.busy=true;d.v.running=1;d.frame();
    require(d.click("GW2 VR",show).windows,"The button must open the row");
    d.v.running=0;d.frame();
    require(d.click("GW2 VR",show).windows,"The window row must work in Depth Mode");
    d.v.running=-1;d.v.state.stage=true;d.frame();
    require(d.click("GW2 VR",show).windows,"A held game screen must not disable Windows");
    d.v.running=1;d.v.state.stage=false;
    d.v.state.panes.failed=true;d.v.state.panes.reason="Test.";d.frame();
    require(!d.seen("GW2 VR",show),"No button after a failure");
    d.v.state.panes={};d.s.worldCursor=false;d.frame();
    require(!d.seen("GW2 VR",show),"No button without the 3D pointer");
    d.s.worldCursor=true;d.v.busy=false;d.v.running={};
    {
        // What lies in front of the windows: only what takes the mouse.
        pane::Menus boxes;
        d.frame();
        VrMenu::boxes(boxes);
        const auto* w=ImGui::FindWindowByName("GW2 VR");
        bool found=false;
        for(unsigned i=0;i<boxes.count;++i) {
            const auto& b=boxes.boxes[i];
            require(b.u0>=0 && b.v0>=0 && b.u1<=1 && b.v1<=1 && b.u0<b.u1 && b.v0<b.v1,"A box off the screen");
            found|=std::abs(b.u0*1920-w->Pos.x)<1 && std::abs(b.v1*1080-std::min(1080.f,w->Pos.y+w->Size.y))<1;
        }
        require(found,"The menu is not among the boxes");
    }
    d.click("GW2 VR",{"##Tabs","Interface","Windows in VR"});
    require(!d.s.panes,"Switching the windows off");
    d.tab("Mouse");
    require(d.s.controllerRay && d.click("GW2 VR",{"##Tabs","Mouse","Aim with VR controllers"}).changed &&
            !d.s.controllerRay,"Controller opt-out");
    d.click("GW2 VR",{"##Tabs","Mouse","Hold the camera while a right-click menu is open"});
    d.click("GW2 VR",{"##Tabs","Mouse","Settle the camera before a skill"});
    require(!d.s.menuGuard && d.s.aimSettle,"Click options");
    d.tab("Advanced");
    d.click("GW2 VR",{"##Tabs","Advanced","Other experiments"});
    d.click("GW2 VR",{"##Tabs","Advanced","Other experiments","Smooth head motion"});
    d.click("GW2 VR",{"##Tabs","Advanced","Other experiments","Smooth character motion"});
    require(!d.s.smoothMotion,"Character option did not move");
    d.click("GW2 VR",{"##Tabs","Advanced","Other experiments","Prepare the next scene early"});
    d.click("GW2 VR",{"##Tabs","Advanced","Other experiments","Keep scenery outside the view"});
    require(d.s.headThread && d.s.sceneSlots && d.s.keepScenery,"Experimental switches");
    d.click("GW2 VR",{"##Tabs","Advanced","Other experiments"});
    d.click("GW2 VR",{"##Tabs","Advanced","Restore defaults"});
    require(d.s.headThread && d.s.smoothMotion && d.s.autoStart && d.s.recommended(),"Restore defaults");

    // Rebinding, with the same messages as the game window sends.
    d.tab("Keys");
    const int start=int(KeyAction::StartStop);
    char row[8]="#i";
    std::memcpy(row+2,&start,4);
    const auto press=[&](unsigned code,uint8_t mods) {
        d.keys.message(WM_KEYDOWN,0,position(code),mods);
        d.keys.message(WM_KEYUP,0,position(code,false,false,true),0);
        d.frame();
    };
    d.click("GW2 VR",{"##Tabs","Keys",row,"Not set##key"});
    require(d.keys.listening(),"A click must ask for a key");
    press(0x25,KeyChord::ctrl);
    require(d.s.keys[start]==KeyChord{0x25,KeyChord::ctrl} && d.wish.changed,"The new key must be stored");
    d.click("GW2 VR",{"##Tabs","Keys",row,(Hotkeys::name(d.s.keys[start])+"##key").c_str()});
    press(0x2f,KeyChord::ctrl|KeyChord::alt);
    require(d.s.keys[start]==KeyChord{0x25,KeyChord::ctrl},"A key that is in use must not be taken silently");
    d.click("GW2 VR",{"##Tabs","Keys","Use it here"});
    require(d.s.keys[start]==KeyChord{0x2f,KeyChord::ctrl|KeyChord::alt} && !d.s.keys[0],"Taking it over must clear the other one");
    // The key of the windows shows and counts only while they are on.
    require(d.s.panes,"Windows start switched on");
    d.s.panes=false;d.frame();
    const int panes=int(KeyAction::Windows);
    char last[8]="#i";
    std::memcpy(last+2,&panes,4);
    const auto name=Hotkeys::name(d.s.keys[panes])+"##key";
    require(!d.seen("GW2 VR",{"##Tabs","Keys",last,name.c_str()}),"No row for a feature that is off");
    d.click("GW2 VR",{"##Tabs","Keys",row,(Hotkeys::name(d.s.keys[start])+"##key").c_str()});
    press(0x11,KeyChord::ctrl|KeyChord::alt);
    require(d.s.keys[start]==d.s.keys[panes],"A key of a feature that is off must be free to take");
    d.s.panes=true;d.frame();
    require(d.seen("GW2 VR",{"##Tabs","Keys",last,name.c_str()}),"The row shows once windows are on");
    require(d.click("GW2 VR",{"##Tabs","Keys",last,"Clear"}).changed && !d.s.keys[panes],"It works like the other rows");
    d.click("GW2 VR",{"##Tabs","Keys",row,(Hotkeys::name(d.s.keys[start])+"##key").c_str()});
    d.open=false;d.frame();
    require(!d.keys.listening(),"Closing the menu must end the question");

    require(d.click("##GW2VRIcon",{"##icon"}).toggle,"The icon must open the menu");
    d.quick=true;d.v.countdown=2;d.frame();d.frame();
    require(d.click("##GW2VRQuick",{"Cancel"}).stop,"Cancel");
    d.v.countdown=0;d.frame();d.frame();
    require(d.click("##GW2VRQuick",{"Start VR"}).start,"Quick start");
    d.s.selectMode(Mode::Fixed);d.frame();
    for(const auto label:{"True Depth","True VR"}){
        d.click("##GW2VRQuick",{"##mode"});
        auto& stack=ImGui::GetCurrentContext()->OpenPopupStack;
        require(stack.Size==1 && stack[0].Window,"Quick mode picker did not open");
        const auto choice=d.click(stack[0].Window->Name,{label});
        require(choice.prefer==int(d.s.mode==4?Mode::Fixed:Mode::TrueDepth) && choice.mode==-1 && !choice.start,
                "Quick selection changed Orbit or started VR");
        d.s.selectMode(Mode(choice.prefer));d.frame();d.frame();
        if(d.s.isTrueDepth()) {
            const auto fixed=d.click("##GW2VRQuick",{"Orbit"});
            require(fixed.prefer==5 && !fixed.start && !fixed.stop,"Quick Orbit failed");
            d.s.selectMode(Mode(fixed.prefer));d.frame();d.frame();
            const auto again=d.click("##GW2VRQuick",{"Orbit"});
            require(again.prefer==4 && !again.start && !again.stop,"Quick Orbit failed to re-enable");
            d.s.selectMode(Mode(again.prefer));d.frame();d.frame();
        }
    }
    d.click("##GW2VRQuick",{"x"});
    require(!ImGui::FindWindowByName("##GW2VRQuick")->Active,"The quick menu must close");
    d.menu.newWorld();d.frame();
    require(ImGui::FindWindowByName("##GW2VRQuick")->Active,"And come back after the next world");
    d.quick=false;

    // Shift and drag moves the icon and keeps it there.
    auto& io=ImGui::GetIO();
    io.KeyShift=true;io.MousePos={19,52};d.frame();
    io.MouseDown[0]=true;d.frame();
    for(int i=1;i<=10;++i) {
        io.MousePos={19.f+i*30,52.f+i*20};
        d.frame();
        IconInput in;in.width=1920;in.height=1080;in.scale=1.11f;in.place=d.s.iconPlace;in.x=d.s.iconX;in.y=d.s.iconY;
        d.iconAt=placeIcon(in);
    }
    io.MouseDown[0]=false;d.frame();
    require(!d.wish.toggle && d.s.iconPlace==2 && std::abs(d.iconAt.x-300)<3 && std::abs(d.iconAt.y-233)<3,"Dragging the icon");
    io.KeyShift=false;
}
// A click or a drag through the card belongs to the game. Only a still hold counts.
void card() {
    Desk d;
    FlatNotice n;
    n.draw(1920,1080,[](void*,const ImDrawData& data){require(data.TotalVtxCount>0,"An empty card");},nullptr);
    const auto b=n.button();
    require(b.has(960,b.t+1) && std::abs(n.card().l+n.card().r-1920)<2,"The card must be centred from left to right");
    // The game asks its own questions in a box in the very middle, about 150
    // pixels high at this size, and shows its target at the top.
    require(n.card().b<1080/2-75-20 && n.card().t>1080*.12f,"The card lies on the game's own boxes");
    FlatNotice::Input in;
    in.shown=in.ready=in.cursor=true;in.x=960;in.y=(b.t+b.b)/2;in.now=1000;
    const auto run=[&](bool down,unsigned ms,LONG move=0) {
        unsigned hits=0;
        in.down=down;
        for(unsigned t=0;t<ms;t+=20) {in.now+=20;hits+=n.step(in);n.moved(move,0);}
        return hits;
    };
    run(true,3000);
    require(!run(true,3000) && !run(false,100),"A button that was down before the card");
    require(!run(true,300) && !run(false,2000),"A click must not stop VR");
    require(!run(true,2500,5) && !run(false,100),"A camera drag must not stop VR, also with a hidden, resting cursor");
    in.other=true;require(!run(true,2000) && !run(false,100),"Running with both buttons");in.other=false;
    in.y=b.b+200;require(!run(true,500),"Outside");
    in.y=b.t+4;require(!run(true,2000) && !run(false,100),"A press from elsewhere");
    in.ready=false;require(!run(true,2000) && !run(false,100),"Another window or menu has the mouse");in.ready=true;
    require(run(true,1500)==1 && !run(true,3000),"A still hold stops VR once");
}
} // namespace

int main() {
    icon();
    hotkeys();
    phase();
    automatic();
    watch();
    monitor();
    defaults();
    menu();
    sceneryReports();
    experimentMenu();
    menuBounds();
    menuBounds(true);
    dragNumbers();
    card();
    std::puts("PASS: icon, keys, phase, automatic start, headset watch, numbers and menu.");
}
