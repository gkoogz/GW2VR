// The mouse with floating windows open, and exactly the old mouse without
// them. A hidden window, a pretended mouse and a clock of its own. No input
// is sent, no focus is taken.
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>
namespace {
uint64_t clockMs=1000000;
ULONGLONG testNow() {return clockMs;}
std::deque<MSG> gameQueue;             // the game's message queue
std::vector<MSG> *direct{};         // SendMessage goes straight to the window procedure
BOOL testPost(HWND w,UINT code,WPARAM a,LPARAM b) {gameQueue.push_back({w,code,a,b,0,{}});return TRUE;}
LRESULT testSend(HWND w,UINT code,WPARAM a,LPARAM b) {
    if(direct)direct->push_back({w,code,a,b,1,{}});
    return 0;
}
}
#include <intrin.h>
#include <psapi.h>
#define GetTickCount64 testNow
#define PostMessageW testPost
#define SendMessageW testSend
#include "MouseWindow.h"
#include "panes/Ring.h"
#include "panes/RoomEye.h"
#include "panes/Shelf.h"
#undef SendMessageW
#undef PostMessageW
#undef GetTickCount64

namespace {
using namespace vr;
using namespace vr::axis;
HWND w{};
constexpr int width=1280,height=743;
bool same(POINT a,POINT b) {return a.x==b.x && a.y==b.y;}
POINT screen(POINT p) {REQUIRE(ClientToScreen(w,&p));return p;}
POINT client(POINT p) {REQUIRE(ScreenToClient(w,&p));return p;}
BOOL WINAPI readOS(POINT* p) {*p=cursorPos;return TRUE;}
unsigned moved{};
BOOL WINAPI moveOS(int x,int y) {++moved;cursorPos={x,y};return TRUE;}
uint64_t pictures{};
std::shared_ptr<HudFrame> interfacePicture(uint8_t cell=16) {
    auto f=std::make_shared<HudFrame>();
    f->width=width;f->height=height;f->generation=21;f->sequence=++pictures;
    f->time=clockMs;f->lens={1.12f,.63f};
    f->coverage.resize(320*186,cell);f->skills=SkillArea::fallback(width,height);
    return f;
}
// What the add-on does once per frame of the game.
void publish(POINT p,bool panel) {
    const float feet[]{0,0,0},seat[]{0,8.35f,-9.54f};
    auto camera=PointerView::direction(0,-.39f).head;
    camera.position[1]=7.08f;camera.position[2]=-13.49f;
    HeadPoseSample pose{true,clockMs,7};
    pose.orientation[3]=1;
    const auto rig=PointerRig::locate(pose,{}, {},0,seat,feet,false,21);
    const auto projection=rig.projection(camera,{1.12f,.63f},.065f);
    auto request=PointerInput::bind({{0,0,(p.x+.5f)/width,(p.y+.5f)/height},projection},camera,rig);
    request.travel=hand.travel;
    pointerRig.store(rig);
    submitPointer(request,panel?interfacePicture():nullptr);
}
MSG through(MSG m) {
    cameraMessage(HC_ACTION,PM_REMOVE,LPARAM(&m));
    return m;
}
RAWMOUSE packet(int x,int y,USHORT buttons=0,USHORT data=0,USHORT flags=0,ULONG extraInfo=0) {
    RAWINPUT raw{};
    raw.header.dwType=RIM_TYPEMOUSE;raw.header.dwSize=sizeof(raw);raw.header.wParam=RIM_INPUT;
    auto& m=raw.data.mouse;
    m.lLastX=x;m.lLastY=y;m.usButtonFlags=buttons;m.usButtonData=data;m.usFlags=flags;m.ulExtraInformation=extraInfo;
    UINT bytes=sizeof(raw);
    REQUIRE(readMouse(nullptr,RID_INPUT,&raw,&bytes,sizeof(RAWINPUTHEADER))==sizeof(raw));
    return m;
}
void clean() {
    physicalRight=physicalLeft=hide=shiftDown=false;extra=0;tag=0;
    focus=w;enableFor(w);
    grip.native=false;grip.clear(w);grip.allow(false);
    endOrbit();gameQueue.clear();clearField();tap.clear();pendingMouse.clear();settle.clear();settleDue=0;popup.clear();
    manualDrag=false;physicalButtons=pressKeys=0;movedWhileHidden=false;
    finishOrbit(w);queuedMotion=0;queuedRepeat=0;hoverPending=nullptr;releaseQueued=false;
    manualUntil=aimUntil=lastOrbitEnd=turnUntil=retainUntil=0;pickDue=lastPickFrame=0;
    hoverOpportunity={};clickAnchor=ClickAnchor{};leftStart={};leftOrbit.clear();
    rawTravel=switchMotion={};pressClient=0;lastDragMotion=0;orbitCursor=POINT{};orbitPoint=0;
    hand.pace.speed=1.f;hand.pace.reset();hand.ignore();lastHover=POINT{-1,-1};
    worldPointer=true;actions.gameplay=true;level=true;
    wheelAt=0;startOffset=POINT{};
}

// ---------------------------------------------------------------------
// A long random session: buttons, strokes, clicks, casts, head steering,
// lost messages, lost focus. Everything the game receives goes into one
// number. It was taken from the mouse code before floating windows existed,
// so equal numbers mean an unchanged mouse. After a wanted change of the
// mouse code run this with --record and enter what it prints.
struct Record {
    uint64_t hash=14695981039346656037ull;
    unsigned messages{},moves{},lefts{},rights{},wheels{},keys{},packets{},polls{},hands{},casts{},turns{};
    void put(int64_t v) noexcept {
        for(int i=0;i<8;++i) {hash^=uint8_t(v>>(8*i));hash*=1099511628211ull;}
    }
    void game(const MSG& m) {
        if(m.message==WM_NULL)return;
        ++messages;
        moves+=m.message==WM_MOUSEMOVE;
        lefts+=m.message==WM_LBUTTONDOWN || m.message==WM_LBUTTONDBLCLK;
        rights+=m.message==WM_RBUTTONDOWN || m.message==WM_RBUTTONDBLCLK;
        wheels+=m.message==WM_MOUSEWHEEL;keys+=m.message==WM_KEYDOWN;
        put(m.message);put(int64_t(m.wParam));put(m.lParam);put(m.pt.x);put(m.pt.y);
    }
};
LRESULT sendGame(HWND,UINT code,WPARAM key,LPARAM);
Record* recording{};
LRESULT sendGame(HWND,UINT code,WPARAM key,LPARAM) {
    if(recording) {recording->put(code);recording->put(int64_t(key));++recording->turns;}
    return 0;
}
class Session {
    std::mt19937 dice;
    Record& out;
    std::vector<MSG> straight;
    bool look{};      // the game turns its camera and hides the cursor
    bool panel{};
    int any(int a,int b) {return a+int(dice()%unsigned(b-a+1));}
    bool chance(int percent) {return any(0,99)<percent;}
    WPARAM keys() const {return (physicalLeft?MK_LBUTTON:0)|(physicalRight?MK_RBUTTON:0)|(shiftDown?MK_SHIFT:0);}
    void receive(const MSG& m) {
        out.game(m);
        if(m.message==WM_LBUTTONDOWN || m.message==WM_RBUTTONDOWN)look=true;
        if(m.message==WM_MOUSEMOVE && look && (m.wParam&(MK_LBUTTON|MK_RBUTTON)) && !hide)hide=true;
        if((m.message==WM_LBUTTONUP || m.message==WM_RBUTTONUP) && !(m.wParam&(MK_LBUTTON|MK_RBUTTON))) {
            look=false;
            if(hide) {hide=false;const auto old=orbitCursor.load();out.put(restorePosition(old.x,old.y));}
        }
    }
    void push(UINT code,WPARAM k,LPARAM at) {receive(through({w,code,k,at,1,cursorPos}));flush();}
    void mouse(UINT code,WPARAM more=0) {
        const auto p=code==WM_MOUSEWHEEL?cursorPos:client(cursorPos);
        push(code,keys()|more,MAKELPARAM(p.x,p.y));
    }
    void flush() {
        for(const auto& m:straight)receive(m);
        straight.clear();
    }
    void raw(int x,int y,USHORT buttons=0,USHORT data=0,USHORT flags=0,ULONG own=0) {
        const auto m=packet(x,y,buttons,data,flags,own);
        ++out.packets;
        out.put(m.lLastX);out.put(m.lLastY);out.put(m.usButtonFlags);out.put(m.usButtonData);out.put(m.usFlags);
        flush();
    }
    void button(bool& down,USHORT rawDown,USHORT rawUp,UINT code) {
        down=!down;
        const USHORT edge=down?rawDown:rawUp;
        const UINT message=down?(chance(12)?code+2:code):code+1;
        const int lost=any(0,40);           // one of the two sometimes never comes
        const bool rawFirst=chance(60);
        const int dx=chance(20)?any(-6,6):0;
        if(rawFirst && lost)raw(dx,0,edge);
        if(chance(20))wait(any(1,60));
        if(lost!=1)mouse(message);
        if(!rawFirst && lost)raw(dx,0,edge);
    }
    void wait(int ms) {clockMs+=ms;}
    void frame() {
        wait(any(5,34));
        enableFor(w);grip.allow(chance(88));
        if(chance(2))panel=!panel;
        POINT p{};
        CURSORINFO ci{sizeof(ci)};
        fakeInfo(&ci);
        const bool shown=pointing(w,ci,p);
        out.put(shown);
        if(shown) {
            out.put(p.x);out.put(p.y);
            const auto c=client(p);
            if(worldPointer && c.x>=0 && c.y>=0 && c.x<width && c.y<height)publish(c,panel);
        }
        followTip(w);pickFrame(w,clockMs);actions.frame(clockMs);
        poll();
    }
    void poll() {
        POINT p{};
        out.put(gameCursor(&p));out.put(p.x);out.put(p.y);
        float u=0,v=0;
        const bool known=livePointerNow(21,u,v);
        out.put(known);out.put(std::lround(u*width*100));out.put(std::lround(v*height*100));
        out.put(hand.engaged()+2*hand.relative()+4*turning()+8*idleMouse()+16*manualDrag.load()+32*(orbitWindow.load()!=nullptr));
        ++out.polls;out.hands+=hand.relative();
    }
    void drain() {
        for(int i=0;!gameQueue.empty() && i<60;++i) {
            auto m=gameQueue.front();gameQueue.pop_front();
            m.time=1;m.pt=cursorPos;
            receive(through(m));flush();
        }
    }
    void head() {
        if(hide && orbitWindow && chance(85)) {
            tag=0;
            if(orbit(w,any(-20,20),any(-6,6),false) && tag)raw(0,0,0,0,0,ULONG(tag));
            if(chance(30)) {extra=LPARAM(tag);mouse(WM_MOUSEMOVE);extra=0;}
        } else if(chance(80))orbit(w,any(1,9),any(-3,3),true);
        else repeatOrbitMove(w,0,clockMs+60);
    }
public:
    Session(unsigned seed,Record& r):dice(seed),out(r) {
        clean();cursorPos=screen({600,350});publish({600,350},false);
        direct=&straight;recording=&out;grip.send=sendGame;
    }
    ~Session() {direct=nullptr;recording=nullptr;grip.send=nullptr;}
    void run(int steps) {
        for(int i=0;i<steps;++i) {
            const int what=any(0,999);
            if(what<430) {
                const int size=chance(8)?900:chance(30)?60:7;
                const int x=any(-size,size),y=any(-size,size);
                if(!hide || chance(30)) {
                    // Another monitor to the right, none on the other sides.
                    cursorPos.x=std::clamp<LONG>(cursorPos.x+x,0,2500);cursorPos.y=std::clamp<LONG>(cursorPos.y+y,0,1000);
                }
                raw(x,y);
                if(chance(70))mouse(WM_MOUSEMOVE);
            } else if(what<510)button(physicalLeft,RI_MOUSE_LEFT_BUTTON_DOWN,RI_MOUSE_LEFT_BUTTON_UP,WM_LBUTTONDOWN);
            else if(what<590)button(physicalRight,RI_MOUSE_RIGHT_BUTTON_DOWN,RI_MOUSE_RIGHT_BUTTON_UP,WM_RBUTTONDOWN);
            else if(what<610) {
                const int notch=chance(50)?120:-120;
                raw(0,0,RI_MOUSE_WHEEL,USHORT(notch));mouse(WM_MOUSEWHEEL,WPARAM(USHORT(notch))<<16);
            } else if(what<650) {
                const WPARAM key="E1WQ5"[any(0,4)];
                push(WM_KEYDOWN,key,0x120001);
                if(chance(50))poll();
                if(chance(20))push(WM_KEYDOWN,key,0x40120001);
                if(chance(80))drain();
                push(WM_KEYUP,key,LPARAM(0xc0120001));++out.casts;
            } else if(what<770)head();
            else if(what<800)endOrbit();
            else if(what<960)frame();
            else if(what<966) {worldPointer=!worldPointer;if(!worldPointer)clearField(true);}
            else if(what<969) {focus=nullptr;focusLost(w);wait(any(5,900));physicalLeft=physicalRight=false;look=hide=false;focus=w;frame();}
            else if(what<973)raw(any(0,65535),any(0,65535),0,0,MOUSE_MOVE_ABSOLUTE);
            else if(what<978) {shiftDown=!shiftDown;}
            else if(what<982) {push(WM_XBUTTONDOWN,keys()|MK_XBUTTON1|(XBUTTON1<<16),MAKELPARAM(300,300));push(WM_XBUTTONUP,keys()|(XBUTTON1<<16),MAKELPARAM(300,300));}
            else if(what<985)out.put(restorePosition(any(30,1200),any(40,700)));
            else if(what<988)push(WM_KEYDOWN,VK_ESCAPE,0x10001);
            else if(what<990)clearField(chance(50));
            else wait(any(10,300));
            if(chance(75))drain();
            if(chance(35))poll();
            if(!worldPointer && chance(20))worldPointer=true;
        }
    }
};
Record session() {
    Record r;
    std::destroy_at(&hand);
    new(&hand) PointerHand; // it has learned the player's pointer speed
    for(unsigned seed=1;seed<=40;++seed)Session(seed,r).run(5000);
    clean();
    return r;
}
constexpr uint64_t recorded=0xe8b8ef047c9036f5ull; // commit 455c032, without any code for floating windows

// ---------------------------------------------------------------------
// A room with the game's rectangle, a head and floating windows. frame()
// does what the headset thread does once per refresh.
using pane::Part;using pane::Event;using pane::Sight;using pane::Zone;
constexpr float rad=HudPlacement::rad;
unsigned failed{};
void expect(bool ok,const char* what) {
    if(ok)return;
    if(++failed<40)std::printf("FAIL: %s\n",what);
}
std::string during; // names the case in the messages
void expectIn(bool ok,const char* what) {if(!ok)expect(false,(during+": "+what).c_str());}
double apart(const Sight& a,const Sight& b) { // degrees
    const auto p=pane::along({{},a.yaw,a.pitch},1),q=pane::along({{},b.yaw,b.pitch},1);
    return 2*std::asin(std::min(1.,.5*std::hypot(double(p.x)-q.x,double(p.y)-q.y,double(p.z)-q.z)))/rad;
}
// What the game was given.
struct Given {
    int rawDown{},rawUp{},down{},up{},rawRight{},rawRightUp{},right{},rightUp{},wheelRaw{},wheel{},flagged{},moves{};
    LONG travel{};
    LPARAM rightAt{};
    std::vector<MSG> all;
    bool nothing() const {return !rawDown && !rawUp && !down && !up;}
    bool nothingRight() const {return !rawRight && !rawRightUp && !right && !rightUp;}
};
struct Room {
    HudPlacement hud=HudPlacement::fit(float(width)/height,100,51.5f,40);
    pane::Pane sheet=pane::Pane::hud(hud);
    pane::View view{};
    pane::Ring ring;
    pane::Shelf shelf;
    pane::Scene scene{};
    Given game;
    std::vector<Event> events;
    bool panelOpen{},pinned{},pointer{true},parks{true},panelPicture{};
    std::vector<pane::Item> tiles;
    float headYaw{},headPitch{-.2f};
    Room() {
        clean();hand.pace.speed=0;
        pane::hub.live=pane::hub.under=pane::hub.panel=false;
        surface.lost();clockMs+=2000;
        packet(0,0);through({w,WM_MOUSEMOVE,0,0,1,cursorPos}); // whatever was left over ends here
        clean();hand.pace.speed=0;
        Event e;
        while(pane::hub.play.events.pop(e)) {}
        cursorPos=screen({600,350});publish({600,350},false);grip.allow(true);
        raw(1,0);raw(-1,0);
        REQUIRE(hand.relative());
        startOffset=POINT{0,-64};
        game={};look(0,-.2f);frame();
    }
    ~Room() {
        pane::hub.roomEye=false;
        sheetInput=false;menuPointer=false;pane::hub.menuOpen=false;
        physicalLeft=physicalRight=hide=false;focus=w;worldPointer=true;
        pane::hub.live=pane::hub.under=pane::hub.panel=false;
        clockMs+=2000;
        for(int i=0;i<3;++i) {packet(0,0);through({w,WM_MOUSEMOVE,0,0,1,cursorPos});clockMs+=600;}
        expect(!surface.engaged(),"With every window closed nothing of the new code may stay awake");
    }
    void look(float yaw,float pitch) {
        headYaw=yaw;headPitch=pitch;
        Eye eye;
        const float a=-.5f*yaw,b=.5f*pitch;
        eye.orientation[0]=std::cos(a)*std::sin(b);eye.orientation[1]=std::sin(a)*std::cos(b);
        eye.orientation[2]=-std::sin(a)*std::sin(b);eye.orientation[3]=std::cos(a)*std::cos(b);
        view=pane::View::from(eye,eye,1,2125);
        REQUIRE(std::abs(std::remainder(view.yaw()-yaw,2*3.14159265f))<1e-3f);
    }
    // The game's hand. After a loss of focus that is the Windows cursor, until the mouse moves.
    POINT pixel() const {
        POINT p{};
        if(!hand.at(w,p))p=cursorPos;
        p=client(p);
        return {std::clamp<LONG>(p.x,0,width-1),std::clamp<LONG>(p.y,0,height-1)};
    }
    Sight shown() { // where the player sees the pointer
        if(surface.away())return ring.sight();
        const auto p=pixel();
        Sight s;
        pane::direction(sheet.point((p.x+.5f)/width,(p.y+.5f)/height),s.yaw,s.pitch);
        view.rim(s.yaw,s.pitch);
        return s;
    }
    void frame(int ms=12) {
        clockMs+=ms;
        enableFor(w,sheetMode);grip.allow(steer);
        pointerRigNow();
        pane::hub.lease.game=clockMs;
        pane::Hand now;
        handNow(now);
        ring.tick(now,view,sheet,shelf.dragging(),ms*.001f);
        Event e;
        while(pane::hub.play.events.pop(e)) {events.push_back(e);shelf.input(e,false,clockMs);}
        shelf.tick(ring.sight(),view,.4f,2.2f,clockMs,ms*.001f);
        scene={};
        scene.time=clockMs;scene.sheet=sheet;scene.pointer=pointer;scene.panel=panelOpen;scene.pinned=pinned;
        if(pane::hub.roomEye)scene.eye=pane::RoomEye::place(sheet);
        for(const auto& t:tiles)scene.items[scene.count++]=t;
        for(const auto& o:shelf.all()) {auto& i=scene.items[scene.count++];i.id=o.id;i.place=o.place;}
        ring.fill(scene);
        const auto p=pixel();
        pane::showGold(scene,view,(p.x+.5f)/width,(p.y+.5f)/height,true);
        pane::hub.scene.store(scene);
        pane::hub.live=scene.count!=0;pane::hub.panel=panelOpen;pane::hub.under=pane::underGold(scene);
        if(parks)parkCursor();
        const auto k=cursorPos;
        if(k.x!=lastOS.x || k.y!=lastOS.y)message(WM_MOUSEMOVE); // Windows reports its own move
        lastOS=cursorPos;
        run();
    }
    void pointerRigNow() {publish(pixel(),panelPicture);}
    bool steer{true},sheetMode{};
    POINT lastOS{};
    WPARAM keys() const {return (physicalLeft?MK_LBUTTON:0)|(physicalRight?MK_RBUTTON:0);}
    void receive(const MSG& m) {
        if(m.message==WM_NULL)return;
        game.all.push_back(m);
        game.down+=m.message==WM_LBUTTONDOWN;game.up+=m.message==WM_LBUTTONUP;
        game.right+=m.message==WM_RBUTTONDOWN;game.rightUp+=m.message==WM_RBUTTONUP;
        if(m.message==WM_RBUTTONDOWN)game.rightAt=m.lParam;
        game.wheel+=m.message==WM_MOUSEWHEEL;game.moves+=m.message==WM_MOUSEMOVE;
        if(m.message>=WM_MOUSEFIRST && m.message<=WM_MOUSELAST && m.message!=WM_LBUTTONDOWN && (m.wParam&MK_LBUTTON))++game.flagged;
    }
    void run() {
        for(int i=0;!gameQueue.empty() && i<60;++i) {auto m=gameQueue.front();gameQueue.pop_front();m.time=1;m.pt=cursorPos;receive(through(m));}
    }
    void message(UINT code,WPARAM more=0) {
        const auto p=code==WM_MOUSEWHEEL?cursorPos:client(cursorPos);
        receive(through({w,code,keys()|more,MAKELPARAM(p.x,p.y),1,cursorPos}));
        run();
    }
    void raw(int x,int y,USHORT buttons=0,USHORT data=0,USHORT flags=0) {
        const auto m=packet(x,y,buttons,data,flags);
        game.rawDown+=(m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_DOWN)!=0;game.rawUp+=(m.usButtonFlags&RI_MOUSE_LEFT_BUTTON_UP)!=0;
        game.rawRight+=(m.usButtonFlags&RI_MOUSE_RIGHT_BUTTON_DOWN)!=0;game.rawRightUp+=(m.usButtonFlags&RI_MOUSE_RIGHT_BUTTON_UP)!=0;
        game.wheelRaw+=(m.usButtonFlags&RI_MOUSE_WHEEL)!=0;
        game.travel+=std::abs(m.lLastX)+std::abs(m.lLastY);
        run();
    }
    void move(int x,int y) { // the real mouse: Windows' cursor, the raw counts, the message
        if(!hide) {cursorPos.x+=x;cursorPos.y+=y;}
        lastOS=cursorPos;
        raw(x,y);message(WM_MOUSEMOVE);
    }
    enum Loss{Whole,NoRawDown,NoDown,NoRawUp,NoUp};
    void left(bool down,bool rawFirst=true,Loss loss=Whole) {
        physicalLeft=down;
        for(int i=0;i<2;++i)if((i==0)==rawFirst) {
            if(loss!=(down?NoRawDown:NoRawUp))raw(0,0,down?RI_MOUSE_LEFT_BUTTON_DOWN:RI_MOUSE_LEFT_BUTTON_UP);
        } else if(loss!=(down?NoDown:NoUp))message(down?WM_LBUTTONDOWN:WM_LBUTTONUP);
    }
    void right(bool down,bool rawFirst=true,WPARAM more=0) {
        physicalRight=down;
        for(int i=0;i<2;++i)if((i==0)==rawFirst)raw(0,0,down?RI_MOUSE_RIGHT_BUTTON_DOWN:RI_MOUSE_RIGHT_BUTTON_UP);
            else message(down?WM_RBUTTONDOWN:WM_RBUTTONUP,more);
    }
    void wheel(int notch=120) {
        raw(0,0,RI_MOUSE_WHEEL,USHORT(notch));message(WM_MOUSEWHEEL,WPARAM(USHORT(notch))<<16);
    }
    // Puts the ordinary hand on a pixel, as a stroke would have.
    void handTo(POINT p) {
        hand.place(w,screen(p));lastHover=POINT{-1,-1};cursorPos=lastOS=screen({width/2,height/2});frame();
        REQUIRE(same(pixel(),p));
    }
    pane::Id window(float yaw,float pitch,float wide=40,float aspect=1.6f) {
        static uintptr_t next=100;
        pane::Entry e;
        e.window=reinterpret_cast<HWND>(++next);e.pid=DWORD(next);e.aspect=aspect;e.logicalWidth=wide*20;
        const auto head=view;
        const auto o=shelf.open(e,view,.4f,2.2f,clockMs);
        REQUIRE(o.id && !o.known);
        // Tests need it at an exact place.
        auto& all=const_cast<std::vector<pane::Shelf::Open>&>(shelf.all());
        all.front().place=pane::Pane::window(yaw,pitch,1.9f,wide,aspect,.4f).settled();
        view=head;frame();
        return o.id;
    }
    const pane::Pane& place(pane::Id id) const {
        for(const auto& o:shelf.all())if(o.id==id)return o.place;
        std::abort();
    }
    bool open(pane::Id id) const {for(const auto& o:shelf.all())if(o.id==id)return true;return false;}
    // From anywhere outside: pushes the pointer to a direction, the head turned there.
    void pointTo(float yaw,float pitch) {
        REQUIRE(surface.away());
        look(yaw,pitch);frame();
        for(int i=0;i<400;++i) {
            const auto now=pane::pointerAt(scene,surface.hand());
            const double dx=std::remainder(yaw-now.yaw,2*3.14159265f)*std::max(std::cos(now.pitch),.5f)/(.05*rad),dy=-(pitch-now.pitch)/(.05*rad);
            if(std::hypot(dx,dy)<1.5)break;
            move(int(std::clamp(dx,-60.,60.)),int(std::clamp(dy,-60.,60.)));
            if(!surface.away())return; // it came back to the game on the way
            frame();
        }
        REQUIRE(apart(pane::pointerAt(scene,surface.hand()),{{},yaw,pitch})<.15);
    }
    // Leaves through the right edge.
    void leave() {
        look(1,0);handTo({width-1,300});
        for(int i=0;i<18;++i)move(4,0);
        REQUIRE(surface.away());
        frame();
    }
    void pointAt(pane::Id id,Part part) {
        const auto& p=place(id);
        const float du=p.width(),dh=p.height();
        float u=.5f,v=.5f;
        if(part==Part::Bar)v=1+pane::Controls::down/dh;
        if(part==Part::Close) {u=.5f+pane::Controls::closeAt(du)/du;v=1+pane::Controls::down/dh;}
        if(part==Part::Corner)u=v=1;
        float yaw,pitch;
        pane::direction(p.point(u,v),yaw,pitch);
        if(!surface.away())leave();
        pointTo(yaw,pitch);frame();
        const auto got=pane::hit(scene,ring.sight());
        if(got.part!=part || got.id!=id)std::printf("%s: wanted part %d at %.1f %.1f, got %d at %.1f %.1f, away %d\n",during.c_str(),int(part),
            yaw/rad,pitch/rad,int(got.part),ring.sight().yaw/rad,ring.sight().pitch/rad,int(surface.away()));
        REQUIRE(got.part==part && got.id==id);
    }
    unsigned count(Event::Kind kind) const {return unsigned(std::count_if(events.begin(),events.end(),[&](const Event& e){return e.kind==kind;}));}
    void head() { // head steering runs
        manualUntil=turnUntil=aimUntil=0;hide=false;
        REQUIRE(orbit(w,4,1,true));run();REQUIRE(orbitWindow==w);
        hide=true;game={};
    }
};

void edges() {
    double worst=0;
    unsigned left=0,back=0;
    for(const float yaw:{0.f,60.f,90.f,120.f,180.f,-60.f,-120.f})for(int beyond=0;beyond<2;++beyond)for(int side=0;side<8;++side) {
        static constexpr int way[8][2]{{1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1}};
        const int x=way[side][0],y=way[side][1];
        Room r;
        r.window(3.0f,.9f,20); // far away, only so that one exists
        r.look(yaw*rad,-.2f);
        const POINT edge{x>0?width-1:x<0?0:700,y>0?height-1:y<0?0:300};
        r.handTo(edge);
        during="Edge "+std::to_string(side)+" head "+std::to_string(int(yaw));
        // Another monitor lies behind every edge. The Windows cursor runs onto it.
        if(beyond)cursorPos=r.lastOS=screen({edge.x+x*300,edge.y+y*300});
        const auto from=r.shown();
        for(int i=0;i<15;++i) {
            r.move(x,y);
            expectIn(!surface.away() && same(r.pixel(),edge) && hand.relative(),"15 pixels against the edge must stay inside");
        }
        const auto serial=surface.hand().serial;
        r.move(x,y);
        expectIn(surface.hand().serial==serial+1,"The 16th pixel must leave");
        const bool away=surface.away();
        if(away) {++left;expectIn(apart(pane::pointerAt(r.scene,surface.hand()),from)<.05,"The ring must not jump when it leaves");}
        r.frame();
        worst=std::max(worst,apart(r.shown(),from));
        expectIn(apart(r.shown(),from)<.07,"The ring must be shown where it was"); // a pixel of the game is up to .1 high
        // With the head aside the ring was seen on the rectangle, and there it is now.
        if(!away) {++back;expectIn(!same(r.pixel(),edge),"A ring that is seen on the rectangle belongs there");continue;}
        // Further out, and back in.
        for(int i=0;i<40;++i) {r.move(x*2,y*2);r.frame();}
        expectIn(surface.away() && (yaw || r.ring.red()>.99f),"Outside it is red");
        r.look(0,-.2f);r.frame();                     // the mouse alone cannot leave the view
        for(int i=0;i<400 && surface.away();++i) {r.move(-x*2,-y*2);r.frame();}
        expectIn(!surface.away(),"The way back must end in the game");
        r.frame(100);r.frame(100);
        expectIn(r.ring.red()==0,"Inside it is gold");
    }
    // A long stroke in one packet, with and without a window.
    for(int with=0;with<2;++with) {
        Room r;
        if(with)r.window(3.0f,.9f,20);
        r.handTo({width-100,300});
        during=with?"Long stroke":"Long stroke without a window";
        cursorPos.x=screen({width+900,0}).x;r.lastOS=cursorPos;
        r.raw(1000,0);r.message(WM_MOUSEMOVE);
        expectIn(surface.away()==(with==1) && hand.engaged()==(with==1),"Only an open window lets the hand live beyond the edge");
        if(with)expectIn(std::abs(surface.hand().x-(1000-99-16))<.5,"What the friction did not take is travel");
    }
    std::printf("Edges: %u ways out, %u to the seen place on the rectangle, largest step %.3f degrees.\n",left,back,worst);
    expect(left>30 && back>0,"Both kinds of way must have been tried");
}

void nothingOpen() {
    Room r;
    during="Nothing open";
    for(int i=0;i<400;++i) {
        r.move(i%7==0?-3:9,i%5-2);if(i%4==0)r.frame();
        expectIn(!surface.away() && !surface.engaged(),"The pointer must stay in its rectangle");
    }
    const auto p=r.pixel();
    expectIn(p.x>=0 && p.y>=0 && p.x<width && p.y<height,"The hand must stay in its rectangle");
}

// Every row of section 4.5, both orders, one sign lost, and every way the
// world can change between press and release.
void buttons() {
    enum Where{InGame,OnWindow,InGold,OverNothing,OnTile,BesidePinned,BesidePanel,Places};
    enum Then{Still,FocusGone,WindowGone,OldScene,PointerGone,MapOpens,Ends};
    unsigned cases=0;
    for(int where=0;where<Places;++where)for(int order=0;order<4;++order)for(int loss=0;loss<5;++loss)for(int then=0;then<Ends;++then) {
        Room r;
        ++cases;
        during="Place "+std::to_string(where)+" order "+std::to_string(order)+" loss "+std::to_string(loss)+" then "+std::to_string(then);
        const auto id=r.window(where==InGold?0.f:1.6f,where==InGold?-.1f:.2f);
        if(where==OnWindow)r.pointAt(id,Part::Content);
        if(where==OverNothing) {r.leave();r.pointTo(1.7f,-.9f);r.frame();}
        if(where==InGold)r.handTo({width/2,200});     // the window hangs in front of the hand
        if(where==InGame)r.handTo({100,300});
        if(where>=OnTile) {
            r.panelOpen=true;r.pinned=where==BesidePinned;
            r.handTo({width/2,200});
            const auto at=r.shown();
            pane::Item tile;
            tile.id=3;tile.whole=Part::Tile;tile.place=pane::Pane::window(at.yaw,at.pitch,1.5f,20,1.6f,.4f);
            r.tiles.push_back(tile);
            if(where!=OnTile)r.handTo({100,300});
            r.frame();
        }
        r.game={};r.events.clear();
        const auto lost=Room::Loss(loss);
        r.left(true,(order&1)==0,lost);
        r.move(2,1);r.move(-2,-1);
        Event e;
        while(pane::hub.play.events.pop(e))r.events.push_back(e);
        if(then==Still)r.frame();
        if(then==FocusGone) {focus=nullptr;focusLost(w);clockMs+=300;focus=w;enableFor(w);r.message(WM_MOUSEMOVE);}
        if(then==WindowGone) {r.shelf.close(id,clockMs);r.tiles.clear();r.panelOpen=false;r.frame();}
        if(then==OldScene) {clockMs+=700;enableFor(w);r.move(3,0);}
        if(then==PointerGone) {worldPointer=false;r.move(3,0);clockMs+=50;r.move(3,0);worldPointer=true;}
        if(then==MapOpens) {r.pointer=false;r.frame();r.move(3,0);}
        r.left(false,(order&2)==0,lost);
        while(pane::hub.play.events.pop(e))r.events.push_back(e);
        const auto& g=r.game;
        const bool gameOwns=where==InGame;
        if(gameOwns)expectIn(g.rawDown==(loss!=Room::NoRawDown) && g.down==(loss!=Room::NoDown) &&
                             g.rawUp==(loss!=Room::NoRawUp) && g.up==(loss!=Room::NoUp),"The game's own click must reach it whole");
        else expectIn(g.nothing(),"The game must not see any part of this click");
        if(!gameOwns)expectIn(!g.flagged,"No message may carry the button either");
        const bool mark=where==OnWindow || where==InGold || where==OnTile;
        expectIn(r.count(Event::Kind::Press)==(mark?1u:0u),"One press for what was hit");
        expectIn(r.count(Event::Kind::Release)+r.count(Event::Kind::Cancel)==(mark?1u:0u),"One end for each press");
        expectIn(r.count(Event::Kind::Close)==(where==BesidePinned?1u:0u),"A click beside a pinned panel closes it");
        // Afterwards the next click in the game is whole again.
        r.pointer=true;r.panelOpen=false;r.tiles.clear();
        if(r.open(id))r.shelf.close(id,clockMs);
        r.frame(500);r.move(1,0);r.frame(500);r.move(-1,0);r.frame();
        expectIn(!surface.away(),"With nothing open the pointer is at home");
        r.game={};
        r.left(true);r.frame();r.left(false);r.frame(80);r.frame(80);
        expectIn(r.game.rawDown==1 && r.game.rawUp==1 && r.game.down==1 && r.game.up==1,"The next click in the game must be whole");
    }
    std::printf("Buttons: %u cases.\n",cases);
    // Wheel, and the buttons that always belong to the game.
    {
        Room r;
        during="Wheel";
        const auto id=r.window(1.6f,.2f);
        r.game={};r.wheel();
        expectIn(r.game.wheel==1 && r.game.wheelRaw==1,"In the game the wheel zooms");
        r.pointAt(id,Part::Content);r.game={};wheelAt=0;r.wheel();
        expectIn(!r.game.wheel && !r.game.wheelRaw && !wheelAt,"On a window it does nothing in the game");
        r.pointTo(1.7f,-.9f);r.frame();r.game={};r.wheel();
        expectIn(r.game.wheel==1 && r.game.wheelRaw==1,"Over nothing it zooms");
        r.message(WM_XBUTTONDOWN,MK_XBUTTON1|(XBUTTON1<<16));r.message(WM_MBUTTONDOWN,MK_MBUTTON);
        expectIn(r.game.all.back().message==WM_MBUTTONDOWN && (r.game.all.end()-2)->message==WM_XBUTTONDOWN,"Middle and side buttons are the game's");
        r.message(WM_XBUTTONUP,XBUTTON1<<16);r.message(WM_MBUTTONUP);
        r.panelOpen=true;r.frame();r.events.clear();r.game={};r.wheel(-120);r.frame();
        expectIn(!r.game.wheel && r.count(Event::Kind::Wheel)==1 && r.events[0].amount==-120,"With the panel open it scrolls the panel once");
    }
    // The second half of a double click on the last X, and 250 ms later.
    {
        Room r;
        during="Last X";
        const auto id=r.window(1.6f,.2f);
        r.pointAt(id,Part::Close);r.game={};
        r.left(true);r.frame();expectIn(r.open(id),"The X acts on release");
        r.left(false);r.frame();
        expectIn(!r.open(id) && !pane::hub.live,"The X closes");
        r.left(true);r.left(false);
        expectIn(r.game.nothing() && !surface.away(),"The second half of a double click hits nothing");
        r.frame(300);r.left(true);r.left(false);r.frame(80);r.frame(80);
        expectIn(r.game.down==1 && r.game.up==1,"Then the click is the game's");
    }
    {
        Room r;
        during="Sliding off the X";
        const auto id=r.window(1.6f,.2f);
        r.pointAt(id,Part::Close);
        r.left(true);for(int i=0;i<20;++i)r.move(4,0);r.left(false);r.frame();
        expectIn(r.open(id),"Letting go elsewhere must not close");
    }
}

void rightButton() {
    unsigned steered=0,dragged=0,taps=0;
    for(int where=0;where<3;++where)for(int order=0;order<4;++order)for(int why=0;why<6;++why)for(int drag=0;drag<2;++drag) {
        Room r;
        during="Right, place "+std::to_string(where)+" order "+std::to_string(order)+" refusal "+std::to_string(why)+(drag?" drag":" tap");
        r.panelPicture=true;          // the hand lies on the game's interface
        const auto id=r.window(where==2?0.f:1.6f,where==2?-.1f:.2f);
        if(where==0)r.pointAt(id,Part::Content);
        if(where==1) {r.leave();r.pointTo(1.7f,-.9f);r.frame();}
        if(where==2)r.handTo({width/2,200});
        // Why begin() may refuse. 0: it does not.
        WPARAM more=0;
        if(why==1) {r.steer=false;r.frame();grip.allow(false);clockMs+=200;enableFor(w);r.frame(1);}
        if(why==2)more=MK_CONTROL;
        if(why==3)more=MK_XBUTTON1;
        if(why==4)pickDue=clockMs+100000;
        if(why==5) {r.parks=false;hide=true;lastOrbitEnd=1;}   // the game hides the cursor for a camera of its own
        r.game={};
        r.right(true,(order&1)==0,more);
        const auto rest=r.pixel();
        expectIn(surface.away(),"The pointer is outside for a right press too");
        expectIn(where==2 || same(rest,{width/2,height/2-64}),"The resting hand lies on the clear spot, not on the interface");
        expectIn(r.game.nothingRight() && grip.owns(w)==(why==0),"A right press outside is not for the game yet");
        const auto pointer=pane::pointerAt(r.scene,surface.hand());
        if(drag) {
            r.raw(1,0);r.message(WM_MOUSEMOVE,more);r.raw(1,1);r.message(WM_MOUSEMOVE,more);
            expectIn(r.game.nothingRight() && !grip.drag,"Three counts are still a tap");
            r.raw(3,0);r.message(WM_MOUSEMOVE,more);
            if(why==0) {expectIn(grip.drag && !grip.panel && r.game.nothingRight(),"Steering must start after three counts");++steered;}
            else {
                expectIn(r.game.right==1 && !r.game.rawRight && r.game.rightAt==MAKELPARAM(rest.x,rest.y),"The game's own drag must start at the resting hand");
                const auto was=r.game.travel;
                r.raw(20,0);
                expectIn(r.game.travel-was==20,"The drag's counts are the game's");
                ++dragged;
            }
        } else ++taps;
        expectIn(apart(pane::pointerAt(r.scene,surface.hand()),pointer)<.001,"The pointer must rest while right is held");
        r.right(false,(order&2)==0,more);
        if(why==4)pickDue=0;
        expectIn(r.game.right==r.game.rightUp && r.game.rawRight==r.game.rawRightUp && r.game.right==(drag && why?1:0),"The game sees a whole right drag, or nothing");
        hide=false;
        r.steer=true;r.frame();r.move(3,0);r.frame();
        expectIn(apart(pane::pointerAt(r.scene,surface.hand()),pointer)>.05 || where==2,"Afterwards the pointer moves again");
    }
    std::printf("Right button outside: steered %u, native drags %u, taps %u.\n",steered,dragged,taps);
    // The raw release is lost. Nothing may stay behind, see ~Room().
    for(int permit=0;permit<2;++permit) {
        Room r;
        during="Lost right release";
        r.pointAt(r.window(1.6f,.2f),Part::Content);
        r.steer=permit!=0;r.frame();r.game={};
        physicalRight=true;r.raw(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);r.message(WM_RBUTTONDOWN);
        physicalRight=false;r.message(WM_RBUTTONUP);
        expectIn(r.game.nothingRight(),"A tap out there is nobody's");
    }
    // Both buttons run, wherever the pointer is.
    Room r;
    during="Run chord";
    const auto id=r.window(1.6f,.2f);
    r.pointAt(id,Part::Content);r.game={};
    r.right(true);r.raw(9,0);r.message(WM_MOUSEMOVE);
    r.left(true);
    expectIn(r.game.right==1 && r.game.down==1 && r.game.rawDown==1,"Left while right is held belongs to the game");
    r.left(false);r.right(false);
    expectIn(r.game.up==1 && r.game.rawUp==1 && r.game.rightUp==1 && !r.count(Event::Kind::Press),"And so do the releases");
}

// A window is dragged while the head turns.
void steering() {
    Room r;
    during="Drag with head steering";
    const auto id=r.window(1.6f,.2f);
    r.pointAt(id,Part::Bar);
    r.head();
    const auto ends=orbitEnds.load();
    r.left(true);
    for(int i=0;i<100;++i) {
        r.move(i%5-2,i%3-1);
        extra=LPARAM(tag);r.message(WM_MOUSEMOVE);extra=0;
        if(i%10==0) {r.wheel();r.frame();REQUIRE(orbitWindow==w);}
        expectIn(orbitWindow==w && !releaseQueued,"Dragging a window must not end head steering");
        expectIn(!held(VK_LBUTTON) && idleMouse(),"The camera must not see the button");
        const auto had=inputs;
        if(i%7==0) {expectIn(orbit(w,3,1,false) && inputs==had+1,"Head steering must go on");const auto m=packet(0,0,0,0,0,ULONG(tag));expectIn(m.lLastX==3,"Its packets must pass");}
    }
    expectIn(orbitEnds==ends && r.game.nothing() && !r.game.flagged && !r.game.travel,"The game sees no button, no flag and no counts");
    expectIn(!r.game.wheel && r.count(Event::Kind::Wheel)==10,"The wheel belongs to the bar");
    // Right in the middle of the drag.
    r.right(true);r.raw(5,0);r.message(WM_MOUSEMOVE);
    expectIn(grip.owns(w) && grip.drag && r.game.nothingRight() && !r.game.flagged,"Right must steer during a window drag");
    r.right(false);r.left(false);r.frame();
    expectIn(r.game.nothing() && r.game.nothingRight() && !r.shelf.dragging(),"And end cleanly");
}

// A game drag that was held on for the head ends while a window is dragged.
void owedRelease() {
    Room r;
    during="Owed release";
    const auto id=r.window(1.6f,.2f);
    r.pointAt(id,Part::Bar);
    r.left(true);r.frame();r.game={};
    heldWindow=w;releasePoint=MAKELPARAM(300,301);
    std::thread([] {releaseLook();}).join();
    r.run();r.frame();
    expectIn(r.game.up==1 && r.shelf.dragging() && !r.count(Event::Kind::Release),"The game gets the release it is owed, the drag goes on");
    r.left(false);r.frame();
    expectIn(r.game.up==1 && !r.shelf.dragging(),"The player's own release ends the drag");
    // Such releases also come while no window is open. None may be left over
    // for the player's own release, even on the very same pixel.
    r.shelf.close(id,clockMs);
    for(int i=0;i<40;++i) {r.frame();r.move(i%2?1:-1,0);}
    during="Owed releases without a window";
    expectIn(!surface.engaged(),"The last window is closed");
    r.game={};
    for(int i=0;i<3;++i) {
        heldWindow=w;releasePoint=MAKELPARAM(300,301);
        std::thread([] {releaseLook();}).join();
        r.run();
    }
    expectIn(r.game.up==3,"The game gets each of them");
    const auto next=r.window(1.6f,.2f);
    r.pointAt(next,Part::Bar);
    r.left(true);r.frame();r.game={};
    const auto at=client(cursorPos);
    releasePoint=MAKELPARAM(at.x,at.y);
    physicalLeft=false;r.message(WM_LBUTTONUP);r.frame();
    expectIn(r.game.up==0 && !r.shelf.dragging(),"The player's own release is not one of them");
    r.raw(0,0,RI_MOUSE_LEFT_BUTTON_UP);r.frame();
}

// The hand does not move. A window opens under it, or glides there.
void stillHand() {
    for(const float yaw:{0.f,60.f,90.f,120.f})for(int order=0;order<2;++order)for(int panel=0;panel<2;++panel)for(int turn=0;turn<2;++turn) {
        Room r;
        during="Still hand, head "+std::to_string(int(yaw))+(panel?" panel":" window");
        r.handTo({700,300});
        r.look(yaw*rad,-.2f);r.frame();
        const auto at=r.shown();
        if(turn)r.head();
        if(panel) {
            pane::Item tile;
            tile.id=1;tile.whole=Part::Tile;tile.place=pane::Pane::window(at.yaw,at.pitch,1.5f,20,1.6f,.4f);
            r.tiles.push_back(tile);r.panelOpen=true;r.frame();
        } else r.window(at.yaw,at.pitch);
        expectIn(pane::hub.under && !surface.away(),"Something lies under the ring, the hand has not moved");
        r.game={};r.events.clear();
        physicalLeft=true;
        expectIn(idleMouse() && !held(VK_LBUTTON),"The camera must not take the coming press for the game's");
        r.run();
        r.left(true,order==0);
        expectIn(!turn || (orbitWindow==w && !releaseQueued),"Head steering must go on");
        r.left(false,order==0);r.frame();
        expectIn(r.game.nothing() && r.count(Event::Kind::Press)==1 && r.count(Event::Kind::Release)==1,"The first click is ours");
        hide=false;
    }
}

// A hidden, non-activating client through the production message hook
// and raw mouse reader. One button belongs to the slider and a completely
// separate left drag belongs to the game camera.
unsigned widgetDown{},widgetUp{},widgetWheel{};
bool acceptWidget(HWND owner,UINT m,WPARAM,LPARAM) {
    if(owner!=w || !panelInput.onWidget())return false;
    switch(m) {
    case WM_LBUTTONDOWN: panelInput.buttons|=1; ++widgetDown;return true;
    case WM_LBUTTONUP: panelInput.buttons&=~1u; ++widgetUp;return true;
    case WM_RBUTTONDOWN: panelInput.buttons|=2; ++widgetDown;return true;
    case WM_RBUTTONUP: panelInput.buttons&=~2u; ++widgetUp;return true;
    case WM_MOUSEWHEEL: ++widgetWheel;return true;
    default: return m==WM_MOUSEMOVE;
    }
}
void settingsLook() {
    for(bool rawFirst:{false,true})for(bool registered:{false,true})for(bool right:{false,true}) {
        Room r;
        during="Steering over Settings";
        worldPointer=false;actions.gameplay=false;menuPointer=true;
        if(!registered)clearField();
        panelInput.widget=nullptr;
        REQUIRE(!settingsCamera(w,true)); // no separate input channel
        panelInput.widget=&acceptWidget;
        REQUIRE(settingsCamera(w,true));
        POINT p{};
        REQUIRE(panelPoint(w,p) && same(p,{600,350}));
        widgetDown=widgetUp=widgetWheel=0;
        const auto down=right?WM_RBUTTONDOWN:WM_LBUTTONDOWN;
        const auto up=right?WM_RBUTTONUP:WM_LBUTTONUP;
        const USHORT rawDown=right?RI_MOUSE_RIGHT_BUTTON_DOWN:RI_MOUSE_LEFT_BUTTON_DOWN;
        const USHORT rawUp=right?RI_MOUSE_RIGHT_BUTTON_UP:RI_MOUSE_LEFT_BUTTON_UP;
        bool& heldButton=right?physicalRight:physicalLeft;
        heldButton=true;
        if(rawFirst)r.raw(0,0,rawDown);
        if(rawFirst)REQUIRE(idleMouse());
        r.message(down);
        REQUIRE(idleMouse());
        if(!rawFirst)r.raw(0,0,rawDown);
        REQUIRE(widgetDown==1 && !widgetUp && idleMouse() && !grip.owns(w));
        REQUIRE(r.game.nothing() && r.game.nothingRight());
        // Begin tracking with a slider held. The host sees no synthetic
        // press, even if the user is looking right through the panel.
        REQUIRE(orbit(w,5,0,true));
        auto dispatch=[&](UINT expected) {
            REQUIRE(!gameQueue.empty());
            auto m=gameQueue.front();gameQueue.pop_front();
            m=through(m);
            REQUIRE(m.message==expected && cameraDispatch.take(w,m.message,m.wParam,m.lParam));
            REQUIRE(!cameraDispatch.take(w,m.message,m.wParam,m.lParam));
        };
        dispatch(WM_LBUTTONDOWN);
        dispatch(WM_MOUSEMOVE);
        hide=true;
        cursorPos=screen({width/2,height/2});
        for(int i=0;i<40;++i) {
            clockMs+=8;enableFor(w);
            REQUIRE(settingsCamera(w,i<16)); // drag across the menu border
            clearField(true);
            REQUIRE(orbit(w,-3,2,false));
            const auto eye=packet(0,0,0,0,0,ULONG(tag));
            REQUIRE(eye.lLastX==-3 && eye.lLastY==2);
            r.raw(2,-1);r.message(WM_MOUSEMOVE);
            REQUIRE(panelPoint(w,p) && same(p,{602+2*i,349-i}) && orbitWindow==w && !releaseQueued);
        }
        heldButton=false;
        if(rawFirst)r.raw(0,0,rawUp);
        r.message(up);
        if(!rawFirst)r.raw(0,0,rawUp);
        REQUIRE(!panelInput.buttons && !panelInput.rawReleases);
        REQUIRE(settingsCamera(w,true));
        r.raw(0,0,RI_MOUSE_WHEEL,120);r.message(WM_MOUSEWHEEL,MAKEWPARAM(0,120));
        REQUIRE(widgetDown==1 && widgetUp==1 && widgetWheel==1);
        REQUIRE(r.game.nothing());
        REQUIRE(r.game.nothingRight());
        REQUIRE(!r.game.wheel && !r.game.wheelRaw && !r.game.travel);
        REQUIRE(idleMouse() && !wheelAt && orbitWindow==w && !releaseQueued);
        endOrbit();dispatch(WM_LBUTTONUP);
        // The release is dispatched but GW2's visible cursor can take
        // another presentation to return. Do not reset head tracking.
        clockMs+=35;
        REQUIRE(settingsCamera(w,true) && panelPoint(w,p) && same(p,{680,310}));
        REQUIRE(!orbitWindow && !releaseQueued);
        hide=false;
        REQUIRE(panelPoint(w,p) && same(p,{680,310}));
        REQUIRE(!settingsCamera(nullptr,false) && !panelPoint(w,p));
        worldPointer=true;menuPointer=false;
        publish({680,310},false);
        REQUIRE(hand.at(w,p) && same(client(p),{680,310}));
        REQUIRE(settingsCamera(w,true));
        focusLost(w);
        REQUIRE(!panelInput.active(w) && !hand.engaged());
        // A native hidden cursor after a focus change cannot open a new
        // hand on an arbitrary point left over from the previous world.
        hide=true;enableFor(w);
        REQUIRE(!settingsCamera(w,true));
        hide=false;
        for(int i=0;i<128;++i) {
            clearField();panelInput.leave();cursorPos=screen({133+i,112});
            REQUIRE(settingsCamera(w,false) && panelPoint(w,p) && same(p,{133+i,112}));
        }
        panelInput.leave();
        panelInput.widget=nullptr;
    }
    std::puts("PASS: camera and Settings split through 320 head packets, physical drags in both orders and cold starts.");
}
void theaterEye() {
    for(bool orbit:{false,true})for(bool rawFirst:{false,true}) {
        Room r;
        during="Theater room view, no desktop windows";
        r.hud=HudPlacement::shape(float(width)/height,.48f,0,0,0,2,false);
        r.sheet=pane::Pane::hud(r.hud);
        const auto eye=pane::RoomEye::place(r.sheet);
        REQUIRE(eye.valid());
        r.look(eye.yaw,eye.pitch());
        r.steer=false;r.sheetMode=!orbit;worldPointer=orbit;menuPointer=!orbit;
        pane::hub.roomEye=true;
        const POINT edge{96,height-1};
        if(!orbit) {
            clearField();cursorPos=r.lastOS=screen(edge);r.frame();
            r.raw(0,15);REQUIRE(!surface.away());r.raw(0,6);
        } else {
            r.handTo(edge);r.frame();
            r.move(0,15);REQUIRE(!surface.away());r.move(0,6);
        }
        expectIn(surface.away(),"Cannot leave the lower-left edge to reach the eye");
        r.frame();
        r.pointTo(eye.yaw,eye.pitch());
        for(int j=0;j<12;++j)r.frame();
        REQUIRE(r.ring.red()>.98f && pane::hit(r.scene,r.shown()).part==Part::RoomEye);
        r.game={};r.events.clear();
        r.left(true,rawFirst);r.left(false,rawFirst);r.frame();
        expectIn(r.game.nothing() && r.count(Event::Kind::Press)==1 && r.count(Event::Kind::Release)==1,
                 "Room click was lost, doubled or hit the game");
        pane::RoomEye toggle;
        for(const auto& e:r.events)toggle.take(e,true,clockMs);
        REQUIRE(toggle.on());
        r.frame(180);r.events.clear();
        r.left(true,!rawFirst);r.left(false,!rawFirst);r.frame();
        for(const auto& e:r.events)toggle.take(e,true,clockMs);
        REQUIRE(!toggle.on() && r.game.nothing());
        for(int j=0;j<32 && surface.away();++j) {r.move(0,-8);r.frame();}
        expectIn(!surface.away() && !gw2vr::hostlink::mouseAway,"Mouse trapped outside the game");
    }
}
void sheetRecovery() {
    for(auto loss:{Room::Whole,Room::NoRawUp,Room::NoUp})
    for(bool rawFirst:{false,true})for(bool eye:{false,true})for(int recovery=0;recovery<3;++recovery) {
        if(recovery==2 && loss!=Room::Whole)continue;
        Room r;
        during="Depth game click to pane, loss "+std::to_string(int(loss))+" recovery "+std::to_string(recovery);
        r.sheetMode=true;r.steer=false;worldPointer=false;menuPointer=true;
        pane::hub.roomEye=eye;
        clearField();
        cursorPos=r.lastOS=screen({600,350});r.frame();
        const auto at=r.shown();
        const auto id=r.window(at.yaw,at.pitch);
        cursorPos=r.lastOS=screen({64,350});r.frame();
        REQUIRE(!pane::hub.under);
        r.left(true,rawFirst);
        cursorPos=r.lastOS=screen({600,350});r.message(WM_MOUSEMOVE);r.frame();
        expectIn(!surface.away() && r.count(Event::Kind::Press)==0,"Desktop stole an ongoing game drag");
        if(recovery!=2)r.left(false,!rawFirst,loss);
        else {
            // Neither release reached the app. A tagged camera move is
            // not a hand movement and must not unlock a game drag.
            physicalLeft=false;
            extra=LPARAM(CameraPackets::prefix|1);
            r.message(WM_MOUSEMOVE);
            extra=0;
            expectIn(gameLeft!=0,"Camera motion ended the drag");
        }
        if(recovery)r.message(WM_MOUSEMOVE);
        r.frame();
        REQUIRE(pane::hub.under);
        r.events.clear();r.game={};
        r.left(true,!rawFirst);r.left(false,rawFirst);r.frame();
        expectIn(r.game.nothing() && r.count(Event::Kind::Press)==1 && r.count(Event::Kind::Release)==1,
                 "The next visible pane click went back to the game after a game drag");
        auto activated=r.shelf;
        for(const auto& e:r.events)activated.input(e,true,clockMs);
        pane::Request q;
        expectIn(activated.take(q) && q.id==id && q.kind==pane::Request::Kind::Use && !activated.take(q),
                 "The pane needs exactly one activation");
    }
}
// When one complete representation of the previous game click is missing,
// a real unheld stroke to a different surface still starts a new gesture.
void sheetSecondClick() {
    for(bool missingRaw:{false,true})for(bool rawFirst:{false,true})for(unsigned delay:{24u,160u,390u,420u}) {
        Room r;
        during="Sheet quick handoff "+std::to_string(delay)+(missingRaw?" absent raw":" absent message");
        r.sheetMode=true;r.steer=false;worldPointer=false;menuPointer=true;
        clearField();
        cursorPos=r.lastOS=screen({600,350});r.frame();
        const auto at=r.shown();
        const auto id=r.window(at.yaw,at.pitch);
        cursorPos=r.lastOS=screen({64,350});r.frame();
        REQUIRE(!pane::hub.under);
        r.left(true,true,missingRaw?Room::NoRawDown:Room::NoDown);
        r.left(false,true,missingRaw?Room::NoRawUp:Room::NoUp);
        r.frame(delay);
        r.move(536,0);r.frame();
        REQUIRE(pane::hub.under);
        r.events.clear();r.game={};
        r.left(true,rawFirst);r.left(false,!rawFirst);r.frame();
        expectIn(r.game.nothing() && r.count(Event::Kind::Press)==1 && r.count(Event::Kind::Release)==1,
                 "A missing input stream borrowed the next click");
        auto activated=r.shelf;
        for(const auto& e:r.events)activated.input(e,true,clockMs);
        pane::Request q;
        expectIn(activated.take(q) && q.id==id && q.kind==pane::Request::Kind::Use && !activated.take(q),
                 "Quick handoff lost its single activation");
    }
}
// The parked Windows mouse can move after a pane click and before the
// second representation of the same click. It cannot start another one.
void sheetLateCopy() {
    for(bool rawFirst:{false,true})for(bool interleaved:{false,true}) {
        Room r;
        during=std::string("Late copy of a pane click ")+(rawFirst?"raw first":"message first");
        r.sheetMode=true;r.steer=false;worldPointer=false;menuPointer=true;
        clearField();
        cursorPos=r.lastOS=screen({600,350});r.frame();
        const auto at=r.shown();
        const auto id=r.window(at.yaw,at.pitch);
        REQUIRE(pane::hub.under);
        r.game={};r.events.clear();
        r.left(true,true,rawFirst?Room::NoDown:Room::NoRawDown);
        r.left(false,true,rawFirst?Room::NoUp:Room::NoRawUp);
        clockMs+=15;
        if(interleaved)r.move(1,0);
        r.left(true,true,rawFirst?Room::NoRawDown:Room::NoDown);
        r.left(false,true,rawFirst?Room::NoRawUp:Room::NoUp);
        r.frame();
        expectIn(r.game.nothing() && r.count(Event::Kind::Press)==1 && r.count(Event::Kind::Release)==1,
                 "An extra copy leaked or activated the pane twice");
        auto activated=r.shelf;
        for(const auto& e:r.events)activated.input(e,true,clockMs);
        pane::Request q;
        expectIn(activated.take(q) && q.id==id && q.kind==pane::Request::Kind::Use && !activated.take(q),
                 "A click on a pane must never be duplicated");
    }
}
// A short headset stall must not make a visible window click through to
// GW2 or release a pending click into an unchecked destination.
void sheetGap() {
    for(bool rawFirst:{false,true})for(bool downFresh:{false,true})for(bool covered:{false,true}) {
        Room r;
        during=std::string("Sheet gap ")+(downFresh?"during":"before")+(covered?" on window":" on game");
        r.sheetMode=true;r.steer=false;worldPointer=false;menuPointer=true;
        clearField();
        cursorPos=r.lastOS=screen({600,350});r.frame();
        const auto at=r.shown();
        const auto id=r.window(at.yaw,at.pitch);
        if(!covered) {cursorPos=r.lastOS=screen({64,350});r.frame();}
        REQUIRE(pane::hub.under==covered);
        r.game={};r.events.clear();
        if(downFresh)r.left(true,rawFirst);
        clockMs+=150;enableFor(w,true);
        if(!downFresh)r.left(true,rawFirst);
        r.left(false,!rawFirst);r.frame();
        if(covered) {
            expectIn(r.game.nothing() && r.count(Event::Kind::Release)==0 &&
                     r.count(Event::Kind::Cancel)==unsigned(downFresh),"Stale click reached a destination");
        } else {
            expectIn(r.game.down==1 && r.game.rawDown==1 && r.game.up==1 && r.game.rawUp==1 &&
                     !r.count(Event::Kind::Press),"Uncovered game input blocked");
        }
        cursorPos=r.lastOS=screen({600,350});r.frame();r.events.clear();r.game={};
        r.left(true,!rawFirst);r.left(false,rawFirst);r.frame();
        auto activated=r.shelf;
        for(const auto& e:r.events)activated.input(e,true,clockMs);
        pane::Request q;
        expectIn(r.game.nothing() && activated.take(q) && q.id==id && q.kind==pane::Request::Kind::Use &&
                 !activated.take(q),"Next fresh click did not recover");
    }
}
void menuHand() {
    for(bool rawFirst:{false,true}){
        Room r;
        during="A Windows pane above the settings menu";
        r.handTo({600,350});
        const auto at=r.shown();
        r.window(at.yaw,at.pitch);
        r.steer=false;
        worldPointer=false;menuPointer=true;pane::hub.menuOpen=true;
        r.frame();
        cursorPos=screen({600,350});
        r.game={};r.events.clear();
        r.left(true,rawFirst);r.left(false,rawFirst);r.frame();
        expectIn(!worldPointer && r.game.nothing() && r.count(Event::Kind::Press)==1 &&
                 r.count(Event::Kind::Release)==1,"One physical click must go only to the front window");
    }
}
void menuEdges() {
    // Settings uses the actual client pixel. It must work before the first
    // world pickup, as well as with a registered game hand already parked.
    for(int sign:{-1,1})for(bool registered:{false,true})for(int route:{0,1,2}) {
        const bool painted=route==1,simultaneous=route==2;
        Room r;
        during=painted?"Through the map or loading picture to a Windows pane":"Through Settings edge to a Windows pane";
        r.hud=HudPlacement::fit(float(width)/height,100,32,81,1.33f,.38f,55);
        r.sheet=pane::Pane::hud(r.hud);
        const POINT edge{sign>0?width-1:0,height/2};
        const auto seam=r.sheet.point((edge.x+.5f)/width,(edge.y+.5f)/height);
        float yaw,pitch;
        pane::direction(seam,yaw,pitch);
        r.look(yaw,pitch);
        const auto id=r.window(yaw+sign*.55f,pitch,26);
        r.steer=false;
        worldPointer=false;menuPointer=true;pane::hub.menuOpen=!painted;r.sheetMode=painted;
        hide=painted;
        if(!registered)clearField();
        cursorPos=r.lastOS=screen(edge);
        if(simultaneous) {
            panelInput.widget=&acceptWidget;
            if(registered)hand.place(w,cursorPos);
            REQUIRE(settingsCamera(w,false));
            hide=true;
        }
        r.frame();
        r.raw(sign*15,0);
        expectIn(!surface.away() && same(cursorPos,screen(edge)),"A small menu edge bump must stay inside");
        r.raw(sign,0);
        expectIn(surface.away(),"The Settings pointer was trapped at the client boundary");
        const auto published=r.scene.gold;
        const auto initial=surface.hand();
        r.frame();
        if(apart(r.shown(),{{},yaw,pitch})>=.09)
            std::printf("edge sign=%d registered=%d route=%d wanted=(%.4f,%.4f) pixel=(%.5f,%.5f) gold=(%.4f,%.4f) free=(%.4f,%.4f) shown=(%.4f,%.4f)\n",
                sign,int(registered),route,yaw/rad,pitch/rad,published.u,published.v,published.sight.yaw/rad,published.sight.pitch/rad,
                initial.startYaw/rad,initial.startPitch/rad,r.shown().yaw/rad,r.shown().pitch/rad);
        expectIn(apart(r.shown(),{{},yaw,pitch})<.09,"The menu pointer jumped while leaving the sheet");
        r.pointAt(id,Part::Content);
        r.game={};r.events.clear();
        r.left(true,registered);r.left(false,registered);r.frame();
        expectIn(r.game.nothing() && r.count(Event::Kind::Press)==1 && r.count(Event::Kind::Release)==1,
                 "The click outside Settings did not go just to the window");
        if(painted) {
            // A right press out here must never open a GW2 context menu or
            // turn into a map drag at the parked client cursor.
            r.right(true,registered);r.raw(10,0);r.message(WM_MOUSEMOVE);
            r.right(false,!registered);r.frame();
            expectIn(r.game.nothingRight() && !grip.owns(w),"Right click on a window leaked through to the game");
        }
        r.look(yaw,pitch);r.frame();
        for(int n=0;n<180 && surface.away();++n){r.move(-sign*10,0);r.frame();}
        expectIn(!surface.away() && !gw2vr::hostlink::mouseAway,"The pointer did not reenter Settings");
        const auto p=simultaneous?r.pixel():client(cursorPos);
        expectIn(std::abs(p.x-edge.x)<width/15 && p.y>0 && p.y<height,
                 "The Settings cursor did not follow the ray back to the edge");
        const auto home=cursorPos;
        r.frame();r.frame();
        expectIn(same(home,cursorPos) && !worldPointer && !r.steer,"Return moved the menu hand a second time");
        if(simultaneous) {panelInput.leave();panelInput.widget=nullptr;}
    }
    std::puts("PASS: Settings and hidden game cursors reached Windows panes on both sides and returned at the hit pixel.");
}
void mapControls() {
    for(bool panel:{false,true})for(bool rawFirst:{false,true}) {
        Room r;
        during="Native map controls inside the sheet";
        r.sheetMode=true;r.steer=false;
        worldPointer=false;menuPointer=true;
        if(panel)r.window(1.5f,.1f,25);
        cursorPos=r.lastOS=screen({560,420});
        r.frame();r.game={};r.events.clear();
        r.wheel(-120);
        r.left(true,rawFirst);r.move(14,-25);r.left(false,!rawFirst);
        r.frame();
        r.right(true,rawFirst);r.move(-9,24);r.right(false,!rawFirst);
        r.frame();
        expectIn(r.game.down==1 && r.game.up==1 && r.game.rawDown==1 && r.game.rawUp==1 &&
                 r.game.right==1 && r.game.rightUp==1 && r.game.rawRight==1 && r.game.rawRightUp==1,
                 "Menu click was lost, delayed or sent twice");
        expectIn(r.game.wheel==1 && r.game.wheelRaw==1 && !wheelAt && r.game.travel==72 &&
                 r.game.rightAt==MAKELPARAM(574,395) && same(client(cursorPos),{565,419}),
                 "Map movement or zoom passed through camera steering");
        expectIn(!surface.away() && !grip.owns(w) && !gameLeft && !r.count(Event::Kind::Press),
                 "Native drag armed a second owner");
    }
}
void clearSpot() {
    for(int holding=0;holding<2;++holding) {
        Room r;
        during=holding?"Clear spot during a right hold":"Clear spot";
        r.panelPicture=true;
        r.window(0,-.1f);
        r.handTo({width/2,200});
        lastHover=POINT{width/2,200};hoverTravel=hand.travel.load();
        if(holding)r.right(true);else r.left(true);
        const POINT spot{width/2,height/2-64};
        POINT p{};
        expectIn(surface.away() && same(r.pixel(),spot),"The hand must leave the game's interface");
        expectIn(gameCursor(&p) && (holding || same(p,screen(spot))),"The game must read the new place at once");
        r.game={};
        r.receive(through({w,WM_KEYDOWN,'E',0x120001,1,cursorPos}));r.run();
        expectIn(r.game.all.size()>=1 && r.game.all.back().message==WM_KEYDOWN,"A skill key passes");
        const auto hover=lastHover.load();
        expectIn(gameCursor(&p) && same(p,screen(hover)) && !same(hover,{width/2,200}),"And aims at the new place");
        if(holding)r.right(false);else r.left(false);
    }
}

void waysHome() {
    for(int why=0;why<7;++why)for(int drag=0;drag<2;++drag) {
        Room r;
        during="Way home "+std::to_string(why)+(drag?" while dragging":"");
        const auto id=r.window(1.6f,.2f);
        r.pointAt(id,Part::Bar);
        const auto rest=r.pixel();
        if(drag) {r.left(true);r.move(20,0);r.frame();REQUIRE(r.shelf.dragging());}
        const auto place=r.place(id);
        r.events.clear();r.game={};
        if(why==0) {focus=nullptr;focusLost(w);}
        if(why==1) {r.pointer=false;r.frame();r.move(1,0);}
        if(why==2) {r.shelf.close(id,clockMs);r.frame();r.move(1,0);}
        if(why==3) {enableFor(nullptr);enableFor(w);}      // the hook's window is gone
        if(why==4) {clockMs+=90;enableFor(w);r.move(9,0);expectIn(surface.away(),"A scene of 90 ms is young enough");clockMs+=60;enableFor(w);
                    const auto x=surface.hand().x;r.move(9,0);expectIn(surface.away() && surface.hand().x==x,"With an old scene the pointer stands still");
                    clockMs+=400;enableFor(w);r.move(9,0);}
        if(why==5) {worldPointer=false;r.move(9,0);clockMs+=300;expectIn(surface.away(),"A short gap keeps it");enableFor(w);r.move(9,0);
                    expectIn(surface.away(),"Still a short gap");clockMs+=300;enableFor(w);r.message(WM_MOUSEMOVE);worldPointer=true;}
        if(why==6) {pane::hub.live=false;r.move(1,0);}
        Event e;
        while(pane::hub.play.events.pop(e))r.events.push_back(e);
        POINT now{};
        expectIn(!surface.away() && surface.hand().zone==Zone::Game && !gw2vr::hostlink::mouseAway,"The pointer must be home");
        expectIn(!hand.at(w,now) || std::abs(client(now).x-rest.x)<=10,"The hand is the resting one");
        expectIn(r.count(Event::Kind::Cancel)==unsigned(drag),"A drag ends once");
        focus=w;enableFor(w);
        if(drag)r.left(false);
        expectIn(r.game.nothing(),"The rest of that press is nobody's");
        if(why!=2 && why!=6)expectIn(apart({{},r.place(id).yaw,r.place(id).pitch()},{{},place.yaw,place.pitch()})<.01,"The window stays where it was dropped");
    }
}

void parking() {
    Room r;
    during="Parking";
    const auto id=r.window(1.6f,.2f);
    r.pointAt(id,Part::Content);
    const auto outside=[&] {cursorPos=screen({width+400,200});r.lastOS=cursorPos;};
    const POINT middle=screen({width/2,height/2});
    pane::hub.lease.game=clockMs;
    outside();expectIn(parkCursor() && same(cursorPos,middle),"Outside the cursor waits in the middle");
    outside();clockMs+=249;enableFor(w);pane::hub.lease.game=clockMs-249;expectIn(parkCursor(),"249 ms after the last game frame it still does");
    outside();pane::hub.lease.game=clockMs-251;expectIn(!parkCursor(),"A hanging game gets its cursor back");
    pane::hub.lease.game=clockMs;
    hide=true;expectIn(!parkCursor(),"Never a hidden cursor");hide=false;
    focus=nullptr;expectIn(!parkCursor(),"Never with another window in front");focus=w;
    physicalRight=true;expectIn(!parkCursor(),"Never during a right hold");physicalRight=false;
    expectIn(parkCursor(),"Then again");
    // The move of the Windows cursor is not travel of the hand, neither
    // before nor after the counts arrive.
    r.frame();
    for(int i=0;i<80;++i) {r.move(i%2?3:-3,0);r.frame();}
    r.frame();
    float x=0,y=0;
    for(int i=0;i<40;++i) {
        const double from=surface.hand().x;
        cursorPos.x+=3;                                   // Windows has moved, the game has not read it
        const bool seen=hand.fresh(w,x,y);
        pane::Hand now;handNow(now);
        expectIn(seen && std::abs(now.x-from-3)<1.6,"The headset shows fresh travel");
        r.raw(3,0);r.message(WM_MOUSEMOVE);
        handNow(now);
        expectIn(std::abs(now.x-surface.hand().x)<.01 && surface.hand().x==from+3,"Nothing may count twice");
        r.frame();
        if(i%2) {cursorPos.x-=6;r.raw(-6,0);r.frame();}
    }
    for(int i=0;i<40;++i) {
        r.move(3,0);
        cursorPos.x+=5;pane::Hand a,b;handNow(a);
        const POINT was=cursorPos,to{was.x-200,was.y+30};
        hand.parking(true);cursorPos=to;hand.parked(was,to);hand.parking(false);
        handNow(b);
        expectIn(std::abs(a.x-b.x)<.01 && std::abs(a.y-b.y)<.01,"A parked cursor must not move the ring");
        // The game thread took its anchor just before, and stores it just after.
        cursorPos.x-=5;r.lastOS=cursorPos;r.raw(0,0);r.frame();
    }
    // Back in the game its cursor returns to the hand, once.
    r.look(.9f,0);
    for(int i=0;i<600 && surface.away();++i) {r.move(-8,-1);r.parks=false;r.frame();}
    expectIn(!surface.away(),"Back in the game");
    r.move(-60,0);cursorPos=middle;moved=0;
    POINT at{};
    hand.at(w,at);
    parkCursor();
    expectIn(moved==1 && same(cursorPos,at),"The cursor comes to the hand");
    cursorPos=middle;expectIn(!parkCursor(),"Once");
    outside();expectIn(parkCursor() && same(cursorPos,middle),"Inside the game it stays off the border while a window is open");
    r.shelf.close(id,clockMs);r.frame();clockMs+=300;pane::hub.lease.game=clockMs;enableFor(w);r.message(WM_MOUSEMOVE);
    outside();expectIn(!parkCursor() && cursorPos.x>middle.x,"With no window nobody touches it");
}

void turns() {
    Room r;
    during="Turns";
    r.window(3.f,.9f,20);
    r.leave();
    double worst=0,yaw=pane::pointerAt(r.scene,surface.hand()).yaw;
    std::mt19937 dice(5);
    for(const int way:{1,-1})for(double done=0;done<3600;) {
        const int n=1+int(dice()%90);
        const auto at=pane::pointerAt(r.scene,surface.hand());
        yaw+=way*n*.05*rad/std::max(std::cos(at.pitch),.5f);
        done+=n*.05/std::max(std::cos(at.pitch),.5f);
        r.move(way*n,0);
        const auto now=pane::pointerAt(r.scene,surface.hand());
        worst=std::max(worst,std::abs(std::remainder(now.yaw-yaw,6.283185307179586))/rad);
        yaw=now.yaw;
        r.look(now.yaw,-.2f);r.frame();
        if(!surface.away()) {r.leave();yaw=pane::pointerAt(r.scene,surface.hand()).yaw;}
        worst=std::max(worst,apart(r.shown(),surface.away()?pane::pointerAt(r.scene,surface.hand()):r.shown()));
    }
    for(const int way:{1,-1}) {
        if(!surface.away())r.leave();
        r.pointTo(2.5f,0);
        for(int i=0;i<300;++i) {r.move(0,-way*20);const auto s=pane::pointerAt(r.scene,surface.hand());r.look(s.yaw,std::clamp(s.pitch,-1.3f,1.3f));r.frame();}
        const auto s=pane::pointerAt(r.scene,surface.hand());
        expectIn(std::abs(s.pitch-way*80*rad)<.002f && surface.away(),"Up and down end at 80 degrees");
    }
    std::printf("Turns: ten each way, largest error %.4f degrees.\n",worst);
    expect(worst<.05,"Turning around must not lose the pointer");
    // Out of view it waits at the rim, and a click does nothing.
    const auto id=r.window(2.5f,0);
    r.pointAt(id,Part::Close);
    const auto place=r.ring.sight();
    r.look(2.5f-1.9f,-.2f);r.frame();r.events.clear();r.game={};
    expectIn(!r.ring.seen() && surface.away(),"Out of view it waits");
    r.left(true);r.left(false);r.frame();
    expectIn(r.open(id) && r.events.empty() && r.game.nothing(),"Nobody closes a window he cannot see");
    r.look(2.5f,0);r.frame();
    expectIn(apart(r.ring.sight(),place)<.01,"Turning the head alone does not move the pointer");
    r.look(2.5f-1.2f,0);r.frame();
    const auto rim=r.ring.sight();
    r.move(1,0);r.frame();
    expectIn(r.ring.seen() && apart(r.ring.sight(),rim)<.06,"The first movement takes it from the rim");
}

void carrying() {
    Room r;
    during="Carrying";
    const auto id=r.window(1.6f,.2f);
    r.pointAt(id,Part::Bar);
    r.left(true);r.frame();
    float yaw=r.headYaw;
    double step=0;
    for(int i=0;i<800;++i) {
        const float before=r.place(id).yaw;
        yaw+=.5f*rad;r.look(yaw,0);r.frame();
        if(i>200)step=std::max(step,std::abs(std::abs(std::remainder(r.place(id).yaw-before,2*3.14159265f))/rad-.5));
        expectIn(r.place(id).inView(r.view)>.2f || i<4,"The window comes along with the head");
    }
    r.left(false);r.frame();
    std::printf("Carrying: one full turn by the head, uneven by %.3f degrees per frame.\n",step);
    expect(step<.05,"Being carried must be even");
    expectIn(!r.shelf.dragging() && r.game.nothing(),"And ends");
    // Corner: the opposite corner stays, the handle follows.
    r.pointAt(id,Part::Corner);
    const auto top=r.place(id).point(0,0);
    const float wide=r.place(id).width();
    r.left(true);
    for(int i=0;i<40;++i) {r.move(8,5);r.frame();}
    r.left(false);r.frame();
    const auto now=r.place(id).point(0,0);
    Sight a,b;
    pane::direction(top,a.yaw,a.pitch);pane::direction(now,b.yaw,b.pitch);
    expectIn(r.place(id).width()>wide+8 && apart(a,b)<.2,"The corner makes it larger and the other corner stays");
}

pane::Entry entry(unsigned n,float wide=1280,float aspect=1.6f) {
    pane::Entry e;
    e.window=reinterpret_cast<HWND>(uintptr_t(5000+n));e.pid=n;e.tid=n;e.aspect=aspect;e.logicalWidth=wide;
    return e;
}
void shelves() {
    during="Shelf";
    Room r;
    r.look(.4f,-.3f);
    pane::Shelf s;
    const auto a=s.open(entry(1),r.view,.4f,2.2f,1000);
    const auto& one=s.all()[0].place;
    float yaw,low;
    pane::direction(one.point(.5f,1),yaw,low);
    expectIn(a.id && !a.known && std::abs(one.yaw-.4f)<.001f && std::abs(low/rad+8)<.05f && std::abs(one.width()-64)<.1f &&
             std::abs(one.distance-1.9f)<.001f,"A new window opens in front of the view, 8 degrees below the horizon");
    // Small ones find a free place beside each other.
    pane::Shelf small;
    small.open(entry(1,300),r.view,.4f,2.2f,1000);small.open(entry(2,300),r.view,.4f,2.2f,1000);
    expectIn(std::abs(small.all()[0].place.yaw-small.all()[1].place.yaw)>25*rad && small.all()[0].place.inView(r.view)>.6f,"The second one goes beside the first");
    for(unsigned i=2;i<=6;++i)expectIn(s.open(entry(i),r.view,.4f,2.2f,1000).id!=0,"Six windows fit");
    expectIn(!s.open(entry(7),r.view,.4f,2.2f,1000).id && s.all().size()==6,"The seventh is refused");
    s.tick({},r.view,.4f,2.2f,1000,.1f);
    for(int i=0;i<60;++i)s.tick({},r.view,.4f,2.2f,1000,.1f);
    for(size_t i=1;i<6;++i)expectIn(std::abs(s.all()[i].place.distance-s.all()[i-1].place.distance-.02f)<.001f,"Older ones hang 2 cm further back");
    // Known, in view: pulses. Known, out of view: glides in.
    auto k=s.open(entry(1),r.view,.4f,2.2f,2000);
    expectIn(k.known && k.id==a.id && s.all()[0].id==a.id && s.all()[0].pulse && s.all().size()==6,"A known one comes to the front");
    s.tick({},r.view,.4f,2.2f,2700,.01f);expectIn(!s.all()[0].pulse,"The pulse ends");
    r.look(2.9f,0);
    s.open(entry(1),r.view,.4f,2.2f,3000);
    const float from=s.all()[0].place.yaw;
    float widest=0,last=from;
    for(int i=0;i<30;++i) {
        s.tick({},r.view,.4f,2.2f,3000,.0125f);
        widest=std::max(widest,std::abs(std::remainder(s.all()[0].place.yaw-last,6.2831853f)));last=s.all()[0].place.yaw;
    }
    expectIn(std::abs(std::remainder(last-2.9f,6.2831853f))<.01f && widest<.3f,"Out of view it glides to where he looks");
    // Double click on the bar: reading size and back, the bar stays under the pointer.
    const auto press=[&](Part part,float du,float dv,uint64_t at,bool up=true) {
        const auto& o=s.all()[0];
        Event e;
        e.kind=Event::Kind::Press;e.hit.id=o.id;e.hit.part=part;e.hit.u=du;e.hit.v=1+dv/o.place.height();
        pane::direction(o.place.point(e.hit.u,e.hit.v),e.yaw,e.pitch);
        s.input(e,true,at);
        const Sight p{{},e.yaw,e.pitch};
        if(up) {e.kind=Event::Kind::Release;s.input(e,true,at+20);}
        for(int i=0;i<40;++i)s.tick(p,r.view,.4f,2.2f,at,.0125f);
        return p;
    };
    const float opened=s.all()[0].place.width(),reading=pane::sizes(1280,1.6f,r.view.pixelsPerDegree).reading;
    press(Part::Bar,.6f,1.7f,5000);
    const auto p=press(Part::Bar,.6f,1.7f,5200);
    expectIn(std::abs(s.all()[0].place.width()-reading)<.1f && pane::hit([&]{pane::Scene c;c.count=1;c.items[0].id=1;c.items[0].place=s.all()[0].place;return c;}(),p).part==Part::Bar,
             "A double click on the bar makes it large enough to read");
    press(Part::Bar,.6f,1.7f,9000);expectIn(!s.dragging(),"One click is only one");
    press(Part::Bar,.6f,1.7f,9200);expectIn(std::abs(s.all()[0].place.width()-opened)<.1f,"And back");
    // Wheel during a bar drag, within its limits.
    press(Part::Bar,.5f,1.7f,20000,false);
    Event wheel;
    wheel.kind=Event::Kind::Wheel;wheel.hit.id=s.all()[0].id;wheel.hit.part=Part::Bar;wheel.amount=-WHEEL_DELTA*40;
    s.input(wheel,true,20000);
    const auto still=s.all()[0].place;
    for(int i=0;i<100;++i)s.tick(p,r.view,.4f,2.2f,20000,.0125f);
    expectIn(std::abs(s.all()[0].place.distance-.8f)<.001f && s.all()[1].place.distance>1.89f,"The wheel brings it to 0.8 m at most");
    wheel.amount=WHEEL_DELTA*40;s.input(wheel,true,20000);
    for(int i=0;i<100;++i)s.tick(p,r.view,.4f,2.2f,20000,.0125f);
    expectIn(std::abs(s.all()[0].place.distance-1.9f)<.001f && std::abs(s.all()[0].place.width()-still.width())<.01f,"And back to the normal distance at most, always equally wide");
    Event cancel;
    cancel.kind=Event::Kind::Cancel;s.input(cancel,true,20100);expectIn(!s.dragging() && s.all().size()==6,"A drag can be cancelled");
    // Every change ends settled, also of the real window and the curvature.
    std::mt19937 dice(9);
    const auto any=[&](float low,float high) {return std::uniform_real_distribution<float>(low,high)(dice);};
    for(int i=0;i<1500;++i) {
        const auto id=s.all()[dice()%s.all().size()].id;
        if(i%3==0)s.shape(id,any(.3f,14),any(200,4000));
        if(i%3==1) {
            Event e;
            e.kind=Event::Kind::Press;e.hit.id=id;e.hit.part=i%2?Part::Bar:Part::Corner;e.hit.u=i%2?.5f:1.f;e.hit.v=i%2?1.05f:1.f;
            s.input(e,true,30000+i*1000);
        }
        s.tick({{},any(-3,3),any(-1.4f,1.4f)},r.view,any(0,1),2.2f,30000+i*1000,.0125f);
        if(i%3==2) {Event e;e.kind=Event::Kind::Release;s.input(e,true,30000+i*1000);}
        for(const auto& o:s.all()) {
            const auto again=o.place.settled();
            expectIn(o.place.valid() && std::abs(again.pitch()-o.place.pitch())<.001f && std::abs(again.width()-o.place.width())<.02f,"Every change must leave the controls in reach");
        }
    }
    // Requests: a minimized window, and a click to use one.
    pane::Shelf m;
    auto e=entry(9);e.iconic=true;
    const auto id=m.open(e,r.view,.4f,2.2f,1).id;
    pane::Request q;
    expectIn(m.take(q) && q.kind==pane::Request::Kind::Restore && q.window==e.window && !m.take(q),"A minimized one is restored");
    Event c;
    c.kind=Event::Kind::Press;c.hit.id=id;c.hit.part=Part::Content;c.hit.u=.2f;c.hit.v=.3f;
    m.input(c,true,1);c.kind=Event::Kind::Release;m.input(c,true,2);
    expectIn(m.take(q) && q.kind==pane::Request::Kind::Use && q.id==id && q.u==.2f,"A click asks to use it");
    c.kind=Event::Kind::Press;m.input(c,true,1);c.kind=Event::Kind::Release;c.yaw+=4*.05f*rad;m.input(c,true,2);
    expectIn(!m.take(q),"Four pixels further is not a click");
    c.kind=Event::Kind::Press;m.input(c,false,1);c.kind=Event::Kind::Release;m.input(c,false,2);
    expectIn(!m.take(q),"Without the second milestone a click only brings it to the front");
    m.note(id,pane::Refusal::Hung,100);m.tick({},r.view,.4f,2.2f,200,.01f);expectIn(m.all()[0].note==pane::Refusal::Hung,"A note stays");
    m.tick({},r.view,.4f,2.2f,3200,.01f);expectIn(m.all()[0].note==pane::Refusal::None,"For three seconds");
    m.close(id,1);expectIn(m.all().empty() && m.take(q) && q.kind==pane::Request::Kind::Forget,"Closing gives it back");
    expectIn(m.open(entry(9),r.view,.4f,2.2f,1).id==id+1,"A number is never used twice");
}

// A tablet says where it is. It uses windows inside the rectangle.
void tablet() {
    Room r;
    during="Tablet";
    const auto id=r.window(0,-.1f,30);
    const auto to=[&](float u,float v) {
        const auto p=r.place(id).point(u,v);
        Sight s;
        float a,b;
        pane::direction(p,s.yaw,s.pitch);
        REQUIRE(pane::onSheet(r.scene,s,a,b));
        cursorPos=r.lastOS=screen({LONG(a*width),LONG(b*height)});
        r.raw(int(a*65535),int(b*65535),0,0,MOUSE_MOVE_ABSOLUTE);r.message(WM_MOUSEMOVE);
    };
    r.parks=false;
    to(.5f,1+pane::Controls::down/r.place(id).height());
    r.game={};r.events.clear();
    r.left(true);
    Event e;
    while(pane::hub.play.events.pop(e)) {r.events.push_back(e);r.shelf.input(e,false,clockMs);}
    expectIn(r.count(Event::Kind::Press)==1 && r.events[0].hit.part==Part::Bar && r.game.nothing(),"A tablet can take the bar");
    r.left(false);
    while(pane::hub.play.events.pop(e))r.events.push_back(e);
    expectIn(r.count(Event::Kind::Release)==1 && r.game.nothing(),"And let it go");
    cursorPos=r.lastOS=screen({60,700});
    r.raw(3000,60000,0,0,MOUSE_MOVE_ABSOLUTE);r.message(WM_MOUSEMOVE);
    expectIn(!surface.away() && r.game.moves>0,"Beside the window it is in the game again");
}

// The add-on is unloaded while the headset thread moves the cursor.
std::atomic<int> insideCall{},late{};
std::atomic<bool> hookGone{};
BOOL WINAPI slowMove(int,int) {
    ++insideCall;
    if(hookGone)++late;
    SwitchToThread();
    if(hookGone)++late;
    --insideCall;
    return TRUE;
}
EMHStatus __stdcall removed(void*) {if(insideCall)++late;hookGone=true;return MH_OK;}
EMHStatus __stdcall disabled(void*) {return MH_OK;}
bool parkSlowly() noexcept {return slowMove(0,0)!=FALSE;}
void unloading() {
    AddonAPI_t api{};
    api.MinHook_Disable=disabled;api.MinHook_Remove=removed;
    std::atomic<bool> end{};
    std::atomic<unsigned> calls{};
    std::thread headset([&] {while(!end)if(pane::hub.park())++calls;});
    const auto hooks=target;
    for(int i=0;i<1000;++i) {
        hookGone=false;
        positionTarget=reinterpret_cast<void*>(uintptr_t(2));readTarget=nullptr;target=nullptr;
        pane::hub.park.open(&parkSlowly);
        if(i%16==0)for(const auto from=calls.load();calls==from;)SwitchToThread();
        detach(&api);
        expect(!positionTarget && !pane::hub.park && !pane::hub.hand,"Unloading takes the hook away");
        for(int k=0;k<20;++k)SwitchToThread();
    }
    end=true;headset.join();
    target=hooks;
    std::printf("Unloading: 1000 times, %u calls, %d too late.\n",calls.load(),late.load());
    expect(!late && calls>50,"No call may use the hook after it is gone");
    enableFor(w);
}
void floating() {
    const auto position=previousPosition;
    settingsLook();
    theaterEye();
    sheetRecovery();
    sheetSecondClick();
    sheetLateCopy();
    sheetGap();
    nothingOpen();edges();buttons();rightButton();steering();owedRelease();stillHand();menuHand();menuEdges();mapControls();clearSpot();waysHome();parking();turns();carrying();shelves();tablet();
    unloading();
    previousPosition=position;
    REQUIRE(messages && hookThread==GetCurrentThreadId());
}
} // namespace

int main(int argc,char** argv) {
    w=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Offline floating windows",WS_POPUP,
        25,37,width,height,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(w);
    likeTheGame(w);
    first=0;limit=UINTPTR_MAX;original=mockRead;previousPosition=moveOS;
    previousRead=readOS;target=reinterpret_cast<void*>(uintptr_t(1));
    focus=w;enableFor(w);
    REQUIRE(messages && hookThread==GetCurrentThreadId());
    const bool record=argc==2 && std::string(argv[1])=="--record";
    // Preserve the original no-menu stream, with and without held ground
    // skills. The production path additionally suppresses *queued* head
    // starts over menus. Replay both paths with exactly the same seeds.
    uint64_t wanted=recorded;
    const auto same=[&](const char* when) {
        const auto r=session();
        if(!wanted)wanted=r.hash;
        std::printf("Session %s: %016llx. Messages %u, moves %u, left %u, right %u, wheel %u, keys %u, packets %u, "
                    "polls %u with a hand %u, casts %u. In total head drags %u, right holds %u, right clicks %u, waiting clicks %u.\n",
                    when,static_cast<unsigned long long>(r.hash),r.messages,r.moves,r.lefts,r.rights,r.wheels,r.keys,r.packets,
                    r.polls,r.hands,r.casts,orbitStarts.load(),grip.starts.load(),grip.taps.load(),deferredClicks.load());
        if(!record)expect(r.hash==wanted,"Without a window the game must receive exactly what it received before");
    };
    menuGuard=false;
    LiveSwitch::set("cast-keeps-point",false);
    same("without held ground skills");
    LiveSwitch::set("cast-keeps-point",true);
    wanted=0x26fe5c022e2de262ull; // unguarded, v0.9.51.27
    same("with held ground skills, no popup protection");
    menuGuard=true;
    LiveSwitch::set("cast-keeps-point",false);
    wanted=0x339bf11b0e41a0a2ull;
    same("with popup protection only");
    LiveSwitch::set("cast-keeps-point",true);
    wanted=0x5c00c2c21d3962d1ull;
    same("before any window");
    if(record)return 0;
    same("once more");
    floating();
    same("after windows were open");
    std::printf("%s\n",failed?"FAILED":"All pointer checks passed.");
    enableFor(nullptr);
    if(messages)UnhookWindowsHookEx(messages);
    DestroyWindow(w);
    return failed!=0;
}
