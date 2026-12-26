#include "panes/MouseGate.h"
#include "panes/Board.h"
#include <cstdio>
#include <cstdlib>
using namespace vr;
using namespace vr::pane;
namespace {
void expect(bool ok,const char* what) {
    if(ok)return;
    std::printf("FAILED: %s\n",what);
    std::exit(1);
}
// A window of 1000 x 500 pixels at 200,100 on the desktop, 40 units wide in
// front of the player, and a second one far to the right.
struct Desk{
    Scene scene{};
    Real real{};
    Focus focus{};
    MouseGate gate;
    POINT cursor{700,350};
    Event last{};
    MouseOut out{};
    uint64_t now{1000};
    bool lease{true};
    Desk() {
        scene.time=now;scene.sheet=Pane::hud(HudPlacement::fit(16.f/9,1,0,1,0));
        scene.count=2;
        scene.items[0].id=7;scene.items[0].place=Pane::window(0,.1f,1.5f,40,2,1);
        scene.items[1].id=8;scene.items[1].place=Pane::window(1.2f,.1f,1.5f,30,2,1);
        scene.user.id=7;
        real.id=7;real.time=now;real.bounds={200,100,1200,600};
        focus.mode=Mode::Using;focus.user=7;focus.serial=1;
    }
    bool send(UINT message,POINT to,MouseIn::From from=MouseIn::From::Player,int wheel=0) {
        ++now;
        out=gate.step({from,message,to,cursor,wheel,now},{scene,real,focus,lease,now},last);
        // What Windows does with an event that passes.
        if(message==WM_MOUSEMOVE && !out.swallow)cursor=to;
        if(out.place)cursor=out.at;
        return out.swallow;
    }
    bool by(int x,int y) {return send(WM_MOUSEMOVE,{cursor.x+x,cursor.y+y});}
    bool press(UINT message) {return send(message,cursor);}
};
bool close(float a,float b,float e) {return std::abs(a-b)<=e;}
}
int main() {
    {
        Desk d;
        while(!d.by(0,-30)) {}
        for(int i=0;i<30;++i)d.by(0,-20);
        expect(d.press(WM_LBUTTONDOWN) && !d.out.home,"the return does not start on press");
        HomeRequest ask{HomeCause::Click,d.focus.serial};
        HomeRequest closed{HomeCause::Closed,d.focus.serial};
        expect(ask.current(d.focus) && closed.current(d.focus),"current return lost");
        ++d.focus.serial;
        expect(!ask.current(d.focus) && !closed.current(d.focus) &&
               d.press(WM_LBUTTONUP) && !d.out.home && !d.gate.owns(),
               "a delayed click stole focus from a newer window");
        hub.xrLosses=0;hub.lastReturn=1000;
        hub.lostXR(1220);hub.lostXR(1330);
        hub.lastReturn=4000;hub.lostXR(5000);
        expect(hub.xrLosses==1,"unrelated or duplicate runtime focus loss counted");
    }
    {
        Desk d;
        expect(!d.by(100,50),"on the window the cursor moves by itself");
        expect(d.gate.hand().onContent && close(d.gate.hand().u,.6f,.002f) && close(d.gate.hand().v,.6f,.003f),"and the headset knows where");
        expect(!d.press(WM_LBUTTONDOWN) && !d.press(WM_LBUTTONUP) && !d.gate.owns(),"a click is the window's");
        expect(!d.send(WM_MOUSEWHEEL,d.cursor,MouseIn::From::Player,120),"so is the wheel");
        expect(!d.press(WM_RBUTTONDOWN) && !d.press(WM_RBUTTONUP),"and the right button");
        // Over the lower edge towards the bar.
        const auto edge=d.scene.items[0].place.point(.6f,1);
        while(!d.by(0,20)) {}
        const auto& h=d.gate.hand();
        expect(h.zone==Zone::Free && !h.onContent && h.serial>=0x80000000u,"at the rim the hand goes on by itself");
        float yaw,pitch;
        direction(edge,yaw,pitch);
        const auto s=pointerAt(d.scene,h);
        expect(close(s.yaw,yaw,.004f) && close(s.pitch,pitch,.02f),"from the place where the cursor stopped");
        const POINT rest=d.cursor;
        for(int i=0;i<200 && hit(d.scene,pointerAt(d.scene,h)).part!=Part::Bar;++i)d.by(i%2?-3:-2,2);
        expect(hit(d.scene,pointerAt(d.scene,h)).part==Part::Bar,"it reaches the bar");
        expect(d.cursor.x==rest.x && d.cursor.y==rest.y,"while the cursor stands still");
        expect(d.press(WM_LBUTTONDOWN) && d.last.kind==Event::Kind::Press && d.last.hit.part==Part::Bar && d.last.hit.id==7,"a press on it is ours");
        expect(d.gate.owns() && h.held==7,"and held");
        d.by(0,-200);
        expect(!h.onContent,"a drag across the window does not fall into it");
        expect(d.send(WM_MOUSEWHEEL,d.cursor,MouseIn::From::Player,-120) && d.last.kind==Event::Kind::Wheel && d.last.amount==-120,"the wheel moves it nearer");
        expect(d.press(WM_LBUTTONUP) && d.last.kind==Event::Kind::Release && !d.gate.owns() && !h.held,"and its release is ours");
        for(int i=0;i<400 && !h.onContent;++i)d.by(0,i<200?-2:2);
        expect(h.onContent && h.zone==Zone::Game,"back over the window the cursor takes over");
        expect(close(float(d.cursor.x-200)/1000,h.u,.002f) && close(float(d.cursor.y-100)/500,h.v,.003f),"at the same place of the picture");
        std::puts("  the window, its rim and its bar");
    }
    {
        Desk d;
        expect(!d.press(WM_LBUTTONDOWN),"a selection begins");
        expect(!d.by(900,0) && d.cursor.x==1600,"and runs past the edge");
        expect(!d.press(WM_LBUTTONUP),"its release is the window's");
        expect(d.by(5,0) && d.gate.hand().zone==Zone::Free,"after that the hand is outside");
        std::puts("  a selection past the edge");
    }
    {
        Desk d;
        while(!d.by(0,-30)) {}
        for(int i=0;i<30;++i)d.by(0,-20);
        expect(!hit(d.scene,pointerAt(d.scene,d.gate.hand())),"above there is nothing of ours");
        expect(d.press(WM_LBUTTONDOWN) && !d.out.home && d.last.kind==Event::Kind::None,"a press there is swallowed");
        expect(d.press(WM_LBUTTONUP) && d.out.home,"its release leads back to the game");
        d.focus.mode=Mode::Returning;++d.focus.serial;
        expect(d.by(5,5) && d.press(WM_LBUTTONDOWN),"on the way back nothing passes");
        d.focus.mode=Mode::Off;++d.focus.serial;
        expect(d.gate.owns() && d.press(WM_LBUTTONUP) && !d.out.home && !d.gate.owns(),"not even the release of such a press");
        expect(!d.by(5,5) && !d.press(WM_LBUTTONDOWN),"then everything passes");
        std::puts("  back to the game");
    }
    {
        Desk d;
        while(!d.by(30,0)) {}
        for(int i=0;i<4000 && hit(d.scene,pointerAt(d.scene,d.gate.hand())).id!=8;++i)d.by(8,0);
        expect(d.press(WM_LBUTTONDOWN) && d.last.kind==Event::Kind::Press && d.last.hit.id==8 && d.last.hit.part==Part::Content,"another window can be clicked");
        expect(d.press(WM_LBUTTONUP) && d.last.kind==Event::Kind::Release && d.last.hit.id==8,"which asks for its use");
        // The pointer waits at the rim of the lenses.
        d.scene.handSerial=d.gate.hand().serial;d.scene.ringSeen=false;
        expect(d.press(WM_LBUTTONDOWN) && d.last.kind==Event::Kind::None,"nobody clicks what he cannot see");
        expect(d.press(WM_LBUTTONUP) && !d.out.home,"and it leads nowhere");
        std::puts("  another window");
    }
    {
        Desk d;
        while(!d.by(0,-30)) {}
        expect(!d.send(WM_LBUTTONDOWN,d.cursor,MouseIn::From::Own) && !d.send(WM_LBUTTONUP,d.cursor,MouseIn::From::Own),"our own click always passes");
        d.lease=false;
        expect(!d.by(5,5) && !d.press(WM_LBUTTONDOWN) && !d.press(WM_LBUTTONUP),"when the headset or the helper hangs, the mouse is free");
        d.lease=true;
        d.focus.mode=Mode::Entering;++d.focus.serial;
        expect(d.by(5,5),"on the way in the mouse waits");
        d.focus.mode=Mode::Using;++d.focus.serial;d.cursor={300,200};
        expect(!d.by(1,0) && d.gate.hand().onContent,"a new use begins on the window");
        d.real.popupCount=1;d.real.popups[0]={1100,550,1400,900};d.cursor={1190,590};
        expect(!d.by(100,100) && close(d.gate.hand().u,1.09f,.002f),"a menu that hangs over the edge belongs to it");
        // Out of the window at the right, and into the menu from there.
        d.scene.items[0].popupCount=1;d.scene.items[0].popups[0]={.9f,.9f,1.2f,1.6f};
        d.cursor={1190,300};
        while(!d.by(20,0)) {}
        expect(d.gate.hand().zone==Zone::Free,"beside the menu the hand is outside");
        for(int i=0;i<400 && !d.gate.hand().onContent;++i)d.by(1,3);
        expect(d.gate.hand().onContent && d.cursor.x>=1200 && d.cursor.y>=550,"and it enters the menu beyond the edge");
        std::puts("  hangs, new uses and menus");
    }
    std::puts("PASS: use of a window.");
}
