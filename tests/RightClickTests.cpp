// A right click on a chat name or a party member, from the hand to the
// game's message queue. Mocked mouse and focus, the shipping window hook.
#include "MouseWindow.h"
#include <algorithm>
#include <memory>
#include <string>
#if __has_include("PopupGuard.h")
#define GW2VR_RIGHT_CLICK 1
#endif

namespace {
using namespace vr;
using namespace vr::axis;
HWND w{};
constexpr int width=1280,height=743;
unsigned failed{};
POINT screen(POINT p) {REQUIRE(ClientToScreen(w,&p));return p;}
POINT client(POINT p) {REQUIRE(ScreenToClient(w,&p));return p;}
bool same(POINT a,POINT b) {return a.x==b.x && a.y==b.y;}
BOOL WINAPI readOS(POINT* p) {*p=cursorPos;return TRUE;}
void expect(bool ok,const char* what) {
    if(ok)return;
    ++failed;std::printf("FAIL: %s\n",what);
}
std::vector<MSG> drain() {
    std::vector<MSG> result;
    MSG out{};
    while(PeekMessageW(&out,w,0,0,PM_REMOVE)) {
        REQUIRE(result.size()<40);
        if(out.message==WM_LBUTTONUP)hide=false;
        if(out.message!=WM_NULL)result.push_back(out);
    }
    return result;
}
// PostMessage would fill in the real cursor of this PC. Windows records
// the pretended one, so call the hook with it.
std::vector<MSG> push(UINT code,WPARAM keys=0,LPARAM at=0) {
    const auto c=client(cursorPos);
    MSG m{w,code,keys,at?at:MAKELPARAM(c.x,c.y),1,cursorPos};
    cameraMessage(HC_ACTION,PM_REMOVE,LPARAM(&m));
    std::vector<MSG> result;
    if(m.message==WM_LBUTTONUP)hide=false;
    if(m.message!=WM_NULL)result.push_back(m);
    for(const auto& next:drain())result.push_back(next);
    return result;
}
std::vector<MSG> key(UINT code,WPARAM k,bool repeat=false) {
    return push(code,k,code==WM_KEYUP?LPARAM(0xc0120001):repeat?0x40120001:0x120001);
}
void packet(int x,int y,USHORT buttons=0,bool absolute=false) {
    RAWINPUT raw{};
    raw.header.dwType=RIM_TYPEMOUSE;raw.header.dwSize=sizeof(raw);raw.header.wParam=RIM_INPUT;
    auto& m=raw.data.mouse;
    m.lLastX=x;m.lLastY=y;m.usButtonFlags=buttons;
    m.usFlags=absolute?USHORT(MOUSE_MOVE_ABSOLUTE|MOUSE_VIRTUAL_DESKTOP):USHORT(0);
    UINT bytes=sizeof(raw);
    REQUIRE(readMouse(nullptr,RID_INPUT,&raw,&bytes,sizeof(RAWINPUTHEADER))==sizeof(raw));
}
uint64_t pictures{};
// A name in the chat: strokes two cells apart on two rows, nothing behind.
bool thinText{};
std::shared_ptr<HudFrame> interfacePicture(uint8_t cell=16) {
    auto f=std::make_shared<HudFrame>();
    f->width=width;f->height=height;f->generation=21;f->sequence=++pictures;
    f->time=GetTickCount64();f->lens={1.12f,.63f};
    f->coverage.resize(320*186,thinText?uint8_t(0):cell);f->skills=SkillArea::fallback(width,height);
    if(thinText)for(int y=90;y<92;++y)for(int x=96;x<120;x+=2)f->coverage[size_t(y)*320+x]=9;
    return f;
}
void publish(POINT p,bool panel,float yaw=0) {
    const float feet[]{0,0,0},seat[]{0,8.35f,-9.54f};
    auto camera=PointerView::direction(yaw,-.39f).head;
    camera.position[1]=7.08f;camera.position[2]=-13.49f;
    HeadPoseSample pose{true,GetTickCount64(),7};
    pose.orientation[3]=1;
    const auto rig=PointerRig::locate(pose,{}, {},0,seat,feet,false,21);
    const auto projection=rig.projection(camera,{1.12f,.63f},.065f);
    auto request=PointerInput::bind({{0,0,(p.x+.5f)/width,(p.y+.5f)/height},projection},camera,rig);
    request.travel=hand.travel;
    pointerRig.store(rig);
    submitPointer(request,panel?interfacePicture():nullptr);
}
void reset(POINT start,bool panel) {
    focus=w;
    physicalRight=physicalLeft=hide=shiftDown=false;
    grip.native=false;grip.clear(w);grip.allow(false);
    endOrbit();drain();clearField();tap.clear();pendingMouse.clear();
    popup.clear(); // A new case starts with no prior menu on screen.
    manualDrag=false;physicalButtons=pressKeys=0;
    manualUntil=aimUntil=lastOrbitEnd=turnUntil=retainUntil=0;
    hoverOpportunity={};clickAnchor=ClickAnchor{};
    worldPointer=true;actions.gameplay=true;
    enableFor(w);grip.allow(true);
    cursorPos=screen(start);publish(start,panel);
    pickFrame(w,GetTickCount64());drain();
}
void camera() {
    manualUntil=turnUntil=aimUntil=0;
    REQUIRE(orbit(w,4,1,true));drain();
    REQUIRE(orbitWindow==w);
    hide=true;
}
struct Click {unsigned downs{},ups{},hovers{},releases{};bool ordered{true},placed{true},hoverFirst{};};
Click inspect(const std::vector<MSG>& all,POINT at) {
    Click c;
    bool hovered=false;
    for(const auto& m:all) {
        if(m.message==WM_LBUTTONUP)++c.releases;
        if(m.message==WM_MOUSEMOVE && !m.wParam) {++c.hovers;hovered=true;}
        if(m.message!=WM_RBUTTONDOWN && m.message!=WM_RBUTTONUP)continue;
        c.placed&=m.lParam==MAKELPARAM(at.x,at.y);
        if(m.message==WM_RBUTTONDOWN) {c.hoverFirst=hovered;c.ordered&=c.downs==c.ups;++c.downs;}
        else {++c.ups;c.ordered&=c.downs==c.ups;}
    }
    return c;
}
void add(std::vector<MSG>& to,const std::vector<MSG>& from) {to.insert(to.end(),from.begin(),from.end());}
// Render frames of the game, 33 ms apart, until the click has settled.
void frames(std::vector<MSG>& got,int count=5) {
    for(int i=0;i<count;++i) {
        Sleep(33);
        enableFor(w);grip.allow(true);
        pickFrame(w,GetTickCount64());
        add(got,drain());
    }
}
const POINT hand0{430,360};
// Give the relative hand its registration, then part it from the Windows
// cursor, as every earlier camera drag does in play.
void relativeHand(bool panel,bool apart=true) {
    reset(hand0,panel);
    packet(0,1);push(WM_MOUSEMOVE);
    packet(0,-1);push(WM_MOUSEMOVE);
    REQUIRE(hand.relative());
    if(apart) {cursorPos.x-=150;cursorPos.y+=60;}
    publish(hand0,panel);
    push(WM_MOUSEMOVE);
}
struct Move {int raw{};int pixels{};int holdMs{80};bool stray{true};};
std::vector<MSG> click(const Move& move,bool absolute) {
    physicalRight=true;
    // Either order happens. A tablet button carries a position of its own.
    if(!absolute)packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
    auto got=push(WM_RBUTTONDOWN,MK_RBUTTON);
    if(absolute)packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN,true);
    REQUIRE(grip.owns(w));
    if(!absolute)for(int i=0;i<move.raw;++i)packet(i%2?-1:1,0);
    cursorPos.x+=move.pixels;
    if(move.stray)add(got,push(WM_MOUSEMOVE,MK_RBUTTON));
    if(grip.holding(w))grip.since=GetTickCount64()-move.holdMs;
    grip.allow(true);
    physicalRight=false;
    packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP,absolute);
    add(got,push(WM_RBUTTONUP));
    frames(got);
    return got;
}
void classification() {
    struct Case {const char* name;bool panel,absolute,owned;Move move;bool clicks;bool text{};};
    const Case cases[]{
        {"relative mouse, chat, camera idle",true,false,false,{},true},
        {"relative mouse, world, camera idle",false,false,false,{},true},
        {"relative mouse, chat, camera held",true,false,true,{},true},
        {"relative mouse, world, camera held",false,false,true,{},true},
        {"relative mouse, chat, 20 counts of wobble",true,false,false,{20},true},
        {"relative mouse, chat, 60 counts is steering",true,false,false,{60},false},
        {"relative mouse, world, 12 counts is steering",false,false,false,{12},false},
        {"relative mouse, world, still for 300 ms",false,false,false,{0,0,300},true},
        {"relative mouse, world, 5 counts for 300 ms is steering",false,false,false,{5,0,300},false},
        {"relative mouse, world, still for 700 ms",false,false,false,{0,0,700},true},
        {"relative mouse, world, still for 2 s is a hold",false,false,false,{0,0,2000},false},
        {"relative mouse, chat, 700 ms",true,false,false,{0,0,700},true},
        {"relative mouse, chat, 20 counts of wobble in 3 s",true,false,false,{20,0,3000},true},
        {"relative mouse, chat, 60 counts in 3 s is steering",true,false,false,{60,0,3000},false},
        {"relative mouse, between the letters of a name, 20 counts of wobble",true,false,false,{20},true,true},
        {"relative mouse, between the letters of a name, 700 ms",true,false,false,{0,0,700},true,true},
        {"relative mouse, between the letters of a name, camera held",true,false,true,{},true,true},
        // It may also be the ground between two names. A long still hold
        // steers by the head there, as anywhere in the world.
        {"relative mouse, between the letters of a name, 20 counts of wobble in 1 s",true,false,false,{20,0,1000},true,true},
        {"relative mouse, between the letters of a name, still for 2 s is a hold",true,false,false,{0,0,2000},false,true},
        {"absolute device, chat, repeated position",true,true,false,{},true},
        {"absolute device, world, repeated position",false,true,false,{},true},
        {"absolute device, chat, camera held",true,true,true,{},true},
        {"absolute device, world, camera held",false,true,true,{},true},
        {"absolute device, chat, 30 pixels is steering",true,true,false,{0,30},false},
        {"absolute device, world, 30 pixels is steering",false,true,false,{0,30},false},
    };
    for(const auto& c:cases) {
        POINT at=hand0;
        thinText=c.text;
        const auto watched=popup.armed.load();
        if(c.absolute) {
            // The game has put the Windows cursor back at an old camera
            // site. The ring, and so the click, is still at the hand.
            reset(hand0,c.panel);
            cursorPos.x-=150;cursorPos.y+=60;
        } else relativeHand(c.panel);
        if(c.owned) {camera();grip.allow(true);}
        const auto got=inspect(click(c.move,c.absolute),at);
        expect(got.downs==unsigned(c.clicks) && got.ups==got.downs && got.ordered && got.placed,c.name);
        expect(!orbitWindow && !grip.owns(w) && !pickDue && !pendingMouse.first.hwnd,"State left behind");
        if(c.text && c.clicks)expect(popup.armed==watched+1,"No watch for a menu after a click on a name");
        thinText=false;
    }
}
// GW2 has to see our camera button come up, take a tick, and find the
// hover at the name before the click, as it already did for left clicks.
void settling() {
    for(bool panel:{true,false})for(int wobble=0;wobble<3;++wobble) {
        relativeHand(panel);
        camera();grip.allow(true);
        physicalRight=true;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);push(WM_RBUTTONDOWN,MK_RBUTTON);
        physicalRight=false;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);
        auto got=push(WM_RBUTTONUP);
        const auto released=lastOrbitEnd.load();
        const auto start=inspect(got,hand0);
        expect(!got.empty() && got[0].message==WM_LBUTTONUP && start.releases==1 && start.hovers>=1 && !start.downs,
               "Right click in the same tick as our camera release");
        const auto aim=lastHover.load();
        if(panel)expect(same(aim,hand0),"Hover beside the name");
        for(int i=0;i<wobble*3;++i) {
            packet(i%2?-1:1,i%3-1);
            const auto moved=push(WM_MOUSEMOVE);
            expect(!inspect(moved,hand0).downs && same(lastHover.load(),aim),"Hand wobble ended the wait");
        }
        ULONGLONG at=0;
        for(int i=0;i<8 && !at;++i) {
            Sleep(16);enableFor(w);pickFrame(w,GetTickCount64());
            const auto next=drain();
            if(inspect(next,hand0).downs)at=GetTickCount64();
            add(got,next);
        }
        const auto all=inspect(got,hand0);
        expect(all.downs==1 && all.ups==1 && all.ordered && all.placed && all.hoverFirst && at>=released+62 && at<released+130,
               "Settled right click");
        expect(!pickDue && !pendingMouse.first.hwnd,"Wait left behind");
    }
}
// The wait must never cost a click, nor let anything overtake it.
void nothingLost() {
    const auto pending=[&](bool left) {
        relativeHand(true);
        camera();grip.allow(true);
        std::vector<MSG> got;
        if(left) {
            endOrbit();add(got,drain());manualUntil=0;
            pickFrame(w,GetTickCount64());
            physicalLeft=true;add(got,push(WM_LBUTTONDOWN,MK_LBUTTON));
            physicalLeft=false;add(got,push(WM_LBUTTONUP));
        } else {
            physicalRight=true;
            packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);push(WM_RBUTTONDOWN,MK_RBUTTON);
            physicalRight=false;
            packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);add(got,push(WM_RBUTTONUP));
        }
        got.erase(std::remove_if(got.begin(),got.end(),[](const MSG& m){return m.message==WM_MOUSEMOVE;}),got.end());
        // Our camera release comes first, everything after it is real.
        if(!got.empty())got.erase(got.begin());
        return got;
    };
    const auto real=[](std::vector<MSG> all) {
        std::string s;
        for(const auto& m:all)switch(m.message) {
        case WM_RBUTTONDOWN:s+="R";break;case WM_RBUTTONUP:s+="r";break;
        case WM_LBUTTONDOWN:s+="L";break;case WM_LBUTTONUP:s+="l";break;
        case WM_MOUSEWHEEL:s+="w";break;case WM_KEYDOWN:s+=char(m.wParam);break;case WM_KEYUP:s+="^";break;
        }
        return s;
    };
    for(bool left:{false,true}) {
        const std::string whole=left?"Ll":"Rr";
        const char* name=left?"left":"right";
        char text[120];
        const auto compare=[&](const std::vector<MSG>& got,const std::string& wanted,const char* why) {
            snprintf(text,sizeof text,"%s click, %s: %s instead of %s",name,why,real(got).c_str(),wanted.c_str());
            expect(real(got)==wanted,text);
            REQUIRE(!pendingMouse.first.hwnd || (pendingMouse.clear(),true));
        };
        auto got=pending(left);
        Sleep(200);enableFor(w);pickFrame(w,GetTickCount64());add(got,drain());frames(got,2);
        compare(got,whole,"game frame 200 ms late");
        got=pending(left);
        worldPointer=false;
        enableFor(w);pickFrame(w,GetTickCount64());add(got,drain());frames(got,2);
        compare(got,whole,"pointer lost");
        got=pending(left);
        enableFor(nullptr);add(got,drain());
        pickFrame(nullptr,GetTickCount64());
        enableFor(w);worldPointer=true;frames(got,2);
        compare(got,whole,"map opened");
        got=pending(left);
        focus=nullptr;pickFrame(w,GetTickCount64());SendMessageW(w,WM_KILLFOCUS,0,0);focus=w;frames(got,3);
        compare(got,"","another window in front");
    }
    auto got=pending(false);
    physicalLeft=true;add(got,push(WM_LBUTTONDOWN,MK_LBUTTON));
    physicalLeft=false;add(got,push(WM_LBUTTONUP));frames(got,3);
    expect(real(got)=="RrLl","Left press overtook a waiting right click");
    got=pending(false);
    add(got,push(WM_MOUSEWHEEL,MAKEWPARAM(0,120)));frames(got,3);
    expect(real(got)=="Rrw","Wheel overtook a waiting right click");
    got=pending(false);
    add(got,key(WM_KEYDOWN,'I'));add(got,key(WM_KEYUP,'I'));frames(got,3);
    expect(real(got)=="RrI^","Key overtook a waiting right click");
    got=pending(false);
    const auto before=got.size();
    add(got,key(WM_KEYDOWN,'W',true));add(got,key(WM_KEYDOWN,'D'));
    expect(got.size()==before+2 && real(got)=="WD","Walking ended the wait");
    frames(got,3);
    expect(real(got)=="WDRr","Walking changed a right click");
}
// The headset can revoke its permit while the button is down. The game
// has never seen this press, so the click is still due.
void revoked() {
    relativeHand(true);
    physicalRight=true;
    packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
    auto got=push(WM_RBUTTONDOWN,MK_RBUTTON);
    grip.allow(false);
    physicalRight=false;
    packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);
    add(got,push(WM_RBUTTONUP));frames(got,3);
    const auto c=inspect(got,hand0);
    expect(c.downs==1 && c.ups==1 && c.placed,"Click lost with the steering permit");
}
// GW2 can read the cursor itself when a button arrives.
void cursorPolls() {
    for(bool owned:{true,false}) {
        relativeHand(true);
        if(owned) {camera();grip.allow(true);}
        physicalRight=true;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);push(WM_RBUTTONDOWN,MK_RBUTTON);
        physicalRight=false;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);
        const auto c=client(cursorPos);
        MSG up{w,WM_RBUTTONUP,0,MAKELPARAM(c.x,c.y),1,cursorPos};
        cameraMessage(HC_ACTION,PM_REMOVE,LPARAM(&up));
        unsigned wrong=0,polls=0,edges=0;
        for(int i=0;i<6;++i) {
            MSG m{};
            while(PeekMessageW(&m,w,0,0,PM_REMOVE)) {
                if(m.message!=WM_RBUTTONDOWN && m.message!=WM_RBUTTONUP)continue;
                ++edges;
                for(bool hidden:{true,false}) {
                    hide=hidden;
                    POINT q{};
                    ++polls;wrong+=!gameCursor(&q) || !same(q,screen(hand0));
                }
                hide=false;
            }
            Sleep(20);enableFor(w);pickFrame(w,GetTickCount64());
        }
        expect(edges==2 && polls==4 && !wrong,"Cursor poll during the click is not at the hand");
        Sleep(70);hide=true;
        POINT q{};
        expect(gameCursor(&q) && same(q,cursorPos),"Hidden cursor still replaced after the click");
        hide=false;
        limit=0;
        expect(gameCursor(&q) && same(q,cursorPos),"Another add-on saw a changed cursor");
        limit=UINTPTR_MAX;
    }
    // Between casts and clicks over the world a poll repeats the hover.
    relativeHand(false);
    packet(3,0);push(WM_MOUSEMOVE);
    const auto hover=lastHover.load();
    POINT q{};
    expect(!same(client(cursorPos),hover) && gameCursor(&q) && same(client(q),hover),"Free poll disagrees with the hover");
    const POINT from{hand0.x+3,hand0.y};
    expect(!same(hover,from),"Test needs a projected hover");
    // A press reads the hand, as the button messages do.
    physicalLeft=true;
    expect(gameCursor(&q) && same(client(q),from),"Poll during a left press left the hand");
    physicalLeft=false;
    // With a chat line open the game owns the click. Same place.
    relativeHand(true);
    actions.gameplay=false;grip.allow(false);
    REQUIRE(gameCursor(&q));
    expect(same(q,cursorPos),"Free poll changed outside play");
    physicalRight=true;
    packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
    const auto down=push(WM_RBUTTONDOWN,MK_RBUTTON);
    expect(down.size()==1 && down[0].lParam==MAKELPARAM(hand0.x,hand0.y) && gameCursor(&q) && same(q,screen(hand0)),
           "Native right press at the wrong place");
    physicalRight=false;
    packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);
    const auto up=push(WM_RBUTTONUP);
    expect(up.size()==1 && up[0].lParam==MAKELPARAM(hand0.x,hand0.y) && gameCursor(&q) && same(q,screen(hand0)),
           "Native right release at the wrong place");
}
// Alt-tab with a button down. It comes up over another window, so the game's
// window never hears of it, and the player returns without a click.
void leave(UINT code,bool twice) {
    focus=nullptr;
    SendMessageW(w,code,0,0);
    if(twice) {
        SendMessageW(w,code,0,0);
        REQUIRE(PostMessageW(w,code,0,0)); // a posted copy goes past the hook
    }
    pickFrame(w,GetTickCount64());drain();
    physicalRight=physicalLeft=hide=false;
}
void comeBack() {
    focus=w;enableFor(w);grip.allow(true);
    publish(client(cursorPos),false);
    manualUntil=turnUntil=aimUntil=0;
}
// The pointer, the raw counts and the head's own camera all work again.
void usable(const char* what) {
    char text[160];
    const auto also=[&](bool ok,const char* detail) {
        snprintf(text,sizeof text,"%s: %s",what,detail);expect(ok,text);
    };
    also(!grip.owns(w) && !grip.native && !manualDrag && !physicalButtons && !pressKeys,"a button is still held");
    also(!orbitWindow && !releaseQueued && !pendingMouse.first.hwnd && !tap.down.hwnd,"the camera or a click is still held");
    cursorPos.x+=9;publish(client(cursorPos),false);
    const auto moved=push(WM_MOUSEMOVE);
    also(moved.size()==1 && moved[0].message==WM_MOUSEMOVE && !same(lastHover.load(),client(cursorPos)),"hover is not projected");
    also(orbit(w,4,1,true),"the head cannot turn the camera");
    const auto turned=drain();
    also(turned.size()==2 && turned[0].message==WM_LBUTTONDOWN,"the head camera did not start");
    endOrbit();drain();
}
void focusLoss() {
    for(UINT code:{UINT(WM_KILLFOCUS),UINT(WM_CANCELMODE)})for(bool twice:{false,true}) {
        // The add-on keeps this press for itself, see splitMessage.
        for(bool owned:{false,true}) {
            reset(hand0,false);
            if(owned) {camera();grip.allow(true);}
            physicalRight=true;
            packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
            REQUIRE(push(WM_RBUTTONDOWN,MK_RBUTTON).empty() && grip.owns(w));
            leave(code,twice);comeBack();
            usable(owned?"reserved right hold with the head camera":"reserved right hold");
        }
        // An ordinary camera drag, which belongs to the game.
        for(bool left:{false,true}) {
            reset(hand0,false);
            grip.allow(false);
            (left?physicalLeft:physicalRight)=true;
            push(left?WM_LBUTTONDOWN:WM_RBUTTONDOWN,left?MK_LBUTTON:MK_RBUTTON);
            hide=true;
            for(int i=0;i<4;++i)packet(9,0);
            REQUIRE(manualDrag && physicalButtons);
            leave(code,twice);comeBack();
            usable(left?"left drag":"right drag");
        }
    }
}
// The map opens in the middle of a drag and the button comes up there. No
// focus is lost, only the next free move can tell. The same must hold if
// the release is missed in any other way.
void lostRelease() {for(bool map:{true,false}) {
    reset(hand0,false);
    grip.allow(false);physicalRight=true;
    push(WM_RBUTTONDOWN,MK_RBUTTON);
    hide=true;
    for(int i=0;i<4;++i)packet(9,0);
    REQUIRE(manualDrag);
    // Our own camera packets carry no button and prove nothing.
    extra=LPARAM(CameraPackets::prefix|1);push(WM_MOUSEMOVE);extra=0;
    expect(manualDrag && physicalButtons==MK_RBUTTON,"A camera packet ended the player's drag");
    physicalRight=hide=false;
    if(map) {enableFor(nullptr);push(WM_RBUTTONUP);}
    comeBack();
    cursorPos.x+=5;publish(client(cursorPos),false);
    push(WM_MOUSEMOVE);
    expect(!same(lastHover.load(),client(cursorPos)),"The first free move after a lost release is not projected");
    usable(map?"release on the map":"missed release");
}}
// A press that had to wait behind the end of the head camera, one queue
// record at a time.
void reserved() {
    std::vector<MSG> got;
    const auto one=[&] {
        MSG m{};
        REQUIRE(PeekMessageW(&m,w,0,0,PM_REMOVE));
        if(m.message!=WM_NULL)got.push_back(m);
    };
    const auto real=[&] {
        std::string s;
        for(const auto& m:got)if(m.message==WM_RBUTTONDOWN)s+="R";else if(m.message==WM_RBUTTONUP)s+="r";
        return s;
    };
    const auto start=[&](bool up) {
        got.clear();
        reset(hand0,false);camera();
        grip.allow(false);
        const auto at=client(cursorPos);
        const auto take=[&](UINT code,WPARAM keys) {
            MSG m{w,code,keys,MAKELPARAM(at.x,at.y),1,cursorPos};
            cameraMessage(HC_ACTION,PM_REMOVE,LPARAM(&m));
            got.push_back(m);
        };
        physicalRight=true;take(WM_RBUTTONDOWN,MK_RBUTTON);
        REQUIRE(got[0].message==WM_LBUTTONUP && pendingMouse.first.hwnd);
        hide=false;
        if(up) {physicalRight=false;take(WM_RBUTTONUP,0);}
    };
    // The game let go of the window first. It is still owed both events.
    start(true);
    enableFor(nullptr);
    for(const auto& m:drain())got.push_back(m);
    expect(real()=="Rr" && !pendingMouse.first.hwnd,"A reserved click was stranded when the map opened");
    comeBack();
    const auto next=push(WM_MOUSEMOVE);
    expect(next.size()==1 && next[0].message==WM_MOUSEMOVE,"The mouse stayed one message behind");
    // Another window comes to the front. Either the focus message or the
    // queued wake-up can be the first to notice.
    for(bool told:{true,false})for(bool seen:{true,false}) {
        start(true);
        if(seen)while(real()!="R")one();
        else REQUIRE(real().empty());
        focus=nullptr;
        if(told) {SendMessageW(w,WM_KILLFOCUS,0,0);SendMessageW(w,WM_KILLFOCUS,0,0);}
        for(const auto& m:drain())got.push_back(m);
        char text[120];
        snprintf(text,sizeof text,"%s, press %s: the game saw %s",told?"focus message":"wake-up only",
                 seen?"delivered":"still waiting",real().c_str());
        expect(real()==(seen?"Rr":"") && !pendingMouse.first.hwnd && !physicalButtons,text);
        focus=w;
    }
    // Keys wait in the same two places. Only the one the game saw go down
    // comes up.
    reset(hand0,false);
    const MSG q{w,WM_KEYDOWN,'Q',0x100001},qUp{w,WM_KEYUP,'Q',LPARAM(0xc0100001)},eUp{w,WM_KEYUP,'E',LPARAM(0xc0120001)};
    REQUIRE(pendingMouse.reserve(w,q) && pendingMouse.reserve(w,qUp));
    focus=nullptr;SendMessageW(w,WM_KILLFOCUS,0,0);
    expect(drain().empty(),"A key the game never saw came up");
    focus=w;enableFor(w);
    REQUIRE(pendingMouse.reserve(w,q) && pendingMouse.reserve(w,eUp));
    focus=nullptr;SendMessageW(w,WM_KILLFOCUS,0,0);
    const auto keys=drain();
    expect(keys.size()==1 && keys[0].message==WM_KEYUP && keys[0].wParam=='E',"A held key stayed down for the game");
    focus=w;
}
#ifdef GW2VR_RIGHT_CLICK
void menus() {
    const auto tapNow=[&](bool panel) {
        relativeHand(panel);
        auto got=click({},false);
        REQUIRE(inspect(got,hand0).ups==1);
    };
    popup.clear();menuGuard=true;
    tapNow(true);
    expect(popup.blocks(GetTickCount64()),"No guard after a click on the interface");
    const auto before=popup.armed.load();
    push(WM_KEYDOWN,VK_ESCAPE,1);
    expect(!popup.blocks(GetTickCount64()),"Escape kept the guard");
    tapNow(false);
    expect(popup.armed==before,"Guard for a click on the open world");
    menuGuard=false;tapNow(true);
    expect(popup.armed==before,"Guard although it is switched off");
    menuGuard=true;tapNow(true);
    physicalLeft=true;push(WM_LBUTTONDOWN,MK_LBUTTON);physicalLeft=false;push(WM_LBUTTONUP);
    expect(popup.blocks(GetTickCount64()) && !popup.blocks(GetTickCount64()+260),"Press did not end the guard");
    popup.clear();
}
void reasons() {
    const auto& g=grip;
    const auto raw=g.movedRaw.load(),cursor=g.movedCursor.load(),slow=g.slow.load();
    relativeHand(false);click({12},false);
    reset(hand0,true);click({0,30},true);
    relativeHand(false);click({0,0,2000},false);
    expect(g.movedRaw==raw+1 && g.movedCursor==cursor+1 && g.slow==slow+1 && g.longest>=2000,"Reasons for refused clicks");
    // A still hold that was already turning the character is not a click.
    const auto turned=g.steered.load();
    relativeHand(false);
    physicalRight=true;
    packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);push(WM_RBUTTONDOWN,MK_RBUTTON);
    ++grip.turns;grip.since=GetTickCount64()-300;
    physicalRight=false;
    packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);
    expect(push(WM_RBUTTONUP).empty(),"Click at the end of a turn");
    expect(g.steered==turned+1 && g.slow==slow+1 && g.movedRaw==raw+1,"Turn attributed to a timeout or mouse drift");
}
#endif
// Depth Orbit has a genuine native right drag. A tap on a panel must
// reach its physical pixel after a borrowed left release. Drags and
// ordinary world presses must remain immediate.
void theaterClick(){
    for(int kind=0;kind<6;++kind){
        const bool panel=kind!=2,drag=kind==1,live=kind<3;
        const bool absolute=kind==4,wobble=kind==5;
        reset(hand0,panel);enableFor(w,false,true);grip.allow(false);actions.gameplay=true;
        const auto sample=[&]{
            submitPointer(PointerInput::screen(21,(hand0.x+.5f)/width,(hand0.y+.5f)/height,hand.travel),
                          panel?interfacePicture():nullptr);
            pickFrame(w,GetTickCount64());
        };
        sample();
        if(!absolute){
            packet(0,1);push(WM_MOUSEMOVE);packet(0,-1);push(WM_MOUSEMOVE);
            REQUIRE(hand.relative());
            cursorPos.x-=220;cursorPos.y+=60;
        }
        sample();push(WM_MOUSEMOVE);
        if(live)camera();
        physicalRight=true;packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN,absolute);
        const auto watched=popup.armed.load();
        auto got=push(WM_RBUTTONDOWN,MK_RBUTTON);
        const auto start=inspect(got,hand0);
        expect(start.releases==unsigned(live) && !grip.owns(w),"Theater took ownership of the physical right button");
        if(live && panel)expect(!start.downs && start.hovers,"Same-tick panel down inherited the old hover");
        else expect(start.downs==1,"Delayed a native world press or an idle panel press");
        if(drag) {
            packet(17,4);add(got,push(WM_MOUSEMOVE,MK_RBUTTON));
            expect(inspect(got,hand0).downs==1 && !pickDue,"First physical drag did not cut the wait short");
        }
        if(wobble){packet(5,0);add(got,push(WM_MOUSEMOVE,MK_RBUTTON));}
        physicalRight=false;packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP,absolute);
        add(got,push(WM_RBUTTONUP));
        if(pickDue){
            Sleep(78);sample();add(got,drain());
        }
        const auto seen=inspect(got,hand0);
        expect(seen.downs==1 && seen.ups==1 && seen.ordered && (drag || wobble || seen.placed),
               "Physical theater click moved or lost an edge");
        if(panel && !drag) {
            expect(popup.armed==watched+1 && popup.blocks(GetTickCount64()),"Theater right click left a menu exposed");
            expect(!popup.blocks(GetTickCount64()+800),"An unconfirmed panel stalled the orbit for seconds");
        }
        expect(!pickDue && !pendingMouse.first.hwnd && !orbitWindow,"Theater retained an input");
    }
    enableFor(w);
}
} // namespace
int main() {
    w=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Offline right click",WS_POPUP,
        25,37,width,height,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(w);
    likeTheGame(w);
    first=0;limit=UINTPTR_MAX;original=mockRead;previousPosition=mockPosition;previousRead=readOS;
    target=reinterpret_cast<void*>(uintptr_t(1));
    focus=w;enableFor(w);
    REQUIRE(messages && hookThread==GetCurrentThreadId());
    classification();settling();nothingLost();revoked();cursorPolls();focusLoss();lostRelease();reserved();
#ifdef GW2VR_RIGHT_CLICK
    menus();reasons();theaterClick();
#endif
    enableFor(nullptr);
    if(messages)UnhookWindowsHookEx(messages);
    DestroyWindow(w);
    if(failed) {std::printf("%u checks failed.\n",failed);return 1;}
    std::puts("PASS: right clicks with a relative and an absolute mouse, camera idle and held, wobble, late frames, order, cursor polls, lost focus, lost releases and menus.");
}
