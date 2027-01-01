#include "MouseWindow.h"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>

// Each run begins with a good registered hand. A complete right turn
// carries the system pointer to the edge of the client. Repeat a turn
// before the two coordinates can meet. The hidden client sees the same
// raw messages and window hook as the add-on, with no desktop input.
namespace {
using namespace vr;
using namespace vr::axis;
HWND w{};
int width=1280,height=743;
bool same(POINT a,POINT b) {return a.x==b.x && a.y==b.y;}
POINT screen(POINT p) {REQUIRE(ClientToScreen(w,&p));return p;}
POINT client(POINT p) {REQUIRE(ScreenToClient(w,&p));return p;}
BOOL WINAPI readOS(POINT* p) {*p=cursorPos;return TRUE;}
std::vector<MSG> drain() {
    std::vector<MSG> result;
    MSG out{};
    while(PeekMessageW(&out,w,0,0,PM_REMOVE)) {
        REQUIRE(result.size()<32);
        if(out.message==WM_LBUTTONUP)hide=false;
        if(out.message!=WM_NULL)result.push_back(out);
    }
    return result;
}
std::vector<MSG> send(UINT code,WPARAM keys=0) {
    auto p=client(cursorPos);
    REQUIRE(PostMessageW(w,code,keys,MAKELPARAM(p.x,p.y)));
    return drain();
}
RAWMOUSE packet(int x,int y,USHORT buttons=0,ULONG flags=0) {
    RAWINPUT raw{};
    raw.header.dwType=RIM_TYPEMOUSE;raw.header.dwSize=sizeof(raw);raw.header.wParam=RIM_INPUT;
    auto& m=raw.data.mouse;
    m.lLastX=x;m.lLastY=y;m.usButtonFlags=buttons;m.usFlags=USHORT(flags);
    UINT bytes=sizeof(raw);
    REQUIRE(readMouse(nullptr,RID_INPUT,&raw,&bytes,sizeof(RAWINPUTHEADER))==sizeof(raw));
    return m;
}
POINT poll() {
    POINT p{-100,-100};
    CURSORINFO ci{sizeof(ci)};
    fakeInfo(&ci);
    if(!pointing(w,ci,p))return {-100,-100};
    return client(p);
}
void publish(POINT p,uint64_t epoch=7) {
    const float feet[]{0,0,0},seat[]{0,8.35f,-9.54f};
    auto camera=PointerView::direction(0,-.39f).head;
    camera.position[1]=7.08f;camera.position[2]=-13.49f;
    HeadPoseSample pose{true,GetTickCount64(),epoch};
    pose.orientation[3]=1;
    auto rig=PointerRig::locate(pose,{}, {},0,seat,feet,false,21);
    const auto projection=rig.projection(camera,{1.12f,.63f},.065f);
    const float u=(p.x+.5f)/width,v=(p.y+.5f)/height;
    auto request=PointerInput::bind({{0,0,u,v},projection},camera,rig);
    request.travel=hand.travel;
    pointerRig.store(rig);
    submitPointer(request);
}
void reset(POINT start) {
    physicalRight=physicalLeft=hide=false;
    grip.clear(w);grip.allow(false);
    endOrbit();drain();clearField();
    manualDrag=false;physicalButtons=pressKeys=0;
    manualUntil=aimUntil=lastOrbitEnd=turnUntil=retainUntil=0;
    hoverOpportunity={};clickAnchor=ClickAnchor{};
    focus=w;worldPointer=true;actions.gameplay=true;
    enableFor(w);grip.allow(true);
    cursorPos=screen(start);publish(start);
}
struct Stats {
    unsigned drags{},badStart{},during{},released{},after{},wrongStep{},wrongAim{},badTurn{};
    void report(const char* section)const{
        std::printf("%s %u drags. Wrong down %u, during %u, release %u, after %u, first motion %u, aim %u, steering %u.\n",
            section,drags,badStart,during,released,after,wrongStep,wrongAim,badTurn);
    }
    bool ok()const {return !badStart && !during && !released && !after && !wrongStep && !wrongAim && !badTurn;}
};
void repeat(Stats& out,int variation,bool frameGap) {
    const bool rawFirst=variation&1,upFirst=variation&2;
    const bool startHidden=variation&4,firstMotion=variation&8;
    const bool casting=variation&16,hasTail=variation&32;
    POINT expected{537+variation%17,337+variation%13};
    reset(expected);
    for(int turn=0;turn!=4;++turn) {
        const int sign=((variation&64)!=0)^(turn%2!=0)?-1:1;
        ++out.drags;
        grip.allow(true);
        if(startHidden && !orbitWindow) {
            actions.clear();manualUntil=turnUntil=aimUntil=0;
            REQUIRE(orbit(w,4,1,true));
            drain();REQUIRE(orbitWindow==w);hide=true;
        }
        if(frameGap && (turn%2))clearField(true);
        physicalRight=true;
        if(rawFirst)packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
        REQUIRE(send(WM_RBUTTONDOWN,MK_RBUTTON).empty() && grip.owns(w));
        if(!rawFirst)packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
        if(!same(poll(),expected))++out.badStart;
        bool shifted=false;
        for(int i=0;i!=16;++i) {
            POINT p=client(cursorPos);
            p.x=std::clamp<LONG>(p.x+sign*96,0,width-1);
            cursorPos=screen(p);
            const auto m=packet(sign*96,0);
            REQUIRE(!m.lLastX && !m.lLastY);
            send(WM_MOUSEMOVE,MK_RBUTTON);
            if(!same(poll(),expected))shifted=true;
            if(i%4==3)publish(poll());
        }
        if(shifted)++out.during;
        if(grip.takeMotion()!=sign*16*96)++out.badTurn;
        if(casting) {
            const auto aim=pointerField.load().updated(pointerRig.load(),GetTickCount64()).pixel(expected.x,expected.y,width,height);
            REQUIRE(PostMessageW(w,WM_KEYDOWN,'E',0x120001));
            const auto got=drain();
            REQUIRE(!got.empty() && got.back().message==WM_KEYDOWN && got.back().wParam=='E');
            const auto actual=lastHover.load();
            if(actual.x!=aim.x || actual.y!=aim.y)++out.wrongAim;
            REQUIRE(PostMessageW(w,WM_KEYUP,'E',0xc0120001));
            drain();
        }
        physicalRight=false;
        if(!upFirst)packet(hasTail?sign*12:0,0,RI_MOUSE_RIGHT_BUTTON_UP);
        send(WM_RBUTTONUP);
        if(upFirst)packet(hasTail?sign*12:0,0,RI_MOUSE_RIGHT_BUTTON_UP);
        if(!same(poll(),expected))++out.released;
        send(WM_MOUSEMOVE);
        if(!same(poll(),expected))++out.after;
        if(firstMotion) {
            const int dx=-2*sign;
            cursorPos.x+=dx;
            packet(dx,0);send(WM_MOUSEMOVE);
            expected.x+=dx;
            if(!same(poll(),expected))++out.wrongStep;
        }
        publish(poll());
    }
}
// Windows already includes the final camera movement when the release
// reaches the window. A stereo pair can land before the matching raw up.
void releasePreview() {
    unsigned jumps=0;
    float peak=0;
    for(int sign:{-1,1}) for(bool rawFirst:{false,true}) {
        const POINT start{552,336};
        reset(start);
        physicalRight=true;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
        REQUIRE(send(WM_RBUTTONDOWN,MK_RBUTTON).empty() && grip.owns(w));
        cursorPos.x+=sign*96;
        packet(sign*96,0);
        REQUIRE(grip.takeMotion()==sign*96 && hand.relative());
        const auto travel=hand.travel.load();
        auto preview=[&] {
            float u{},v{};
            REQUIRE(livePointerNow(21,u,v) && hand.travel==travel && same(poll(),start));
            const auto error=std::abs(u*width-.5f-start.x);
            peak=std::max(peak,error);
            if(error>.01f)++jumps;
        };
        cursorPos.x+=sign*72;
        preview();
        physicalRight=false;
        if(rawFirst)packet(sign*72,0,RI_MOUSE_RIGHT_BUTTON_UP);
        send(WM_RBUTTONUP);
        REQUIRE(!grip.owns(w));
        preview();
        if(!rawFirst)packet(sign*72,0,RI_MOUSE_RIGHT_BUTTON_UP);
        preview();
        cursorPos.x+=sign*3;
        packet(sign*3,0);
        REQUIRE(hand.travel==travel+1 && same(poll(),{start.x+sign*3,start.y}));
    }
    std::printf("Right release preview, both input orders: %u jumps, peak %.2f px.\n",jumps,peak);
    REQUIRE(!jumps);
}
// A fresh headset registration must invalidate the old world pick.
// A relative mouse still belongs to the same focused client rectangle.
// Check the second render as well as the first. A reset on submit used
// to leave one good pair, then fall through to the system edge.
void rebindTracking() {
    unsigned firstMiss{},second{},lost{},badKey{},wrongStep{},stale{};
    for(int variant=0;variant<128;++variant) {
        const bool releaseFirst=variant&1,clearFirst=variant&2;
        const int sign=variant&4?1:-1;
        const POINT p{493+(variant*31)%196,287+(variant*17)%94};
        reset(p);
        physicalRight=true;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
        send(WM_RBUTTONDOWN,MK_RBUTTON);
        cursorPos=screen({sign>0?width-1:0,p.y});
        for(int i=0;i<8;++i)packet(96*sign,0);
        REQUIRE(grip.takeMotion()==768*sign && hand.relative());
        auto release=[&] {
            physicalRight=false;
            packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);
            send(WM_RBUTTONUP);
        };
        if(releaseFirst)release();
        if(clearFirst)clearField(true);
        // A new epoch can appear before or after the next right up.
        auto rig=pointerRig.load();
        rig.epoch+=1+variant;
        pointerRig.store(rig);
        const auto old=pointerField.load();
        if(old.generation && old.updated(rig,GetTickCount64()).projection)++stale;
        if(!same(poll(),p))++firstMiss;
        publish(poll(),rig.epoch);
        if(!releaseFirst)release();
        if(!hand.relative())++lost;
        if(!same(poll(),p))++second;
        publish(poll(),rig.epoch);
        const auto aim=pointerField.load().updated(pointerRig.load(),GetTickCount64()).pixel(p.x,p.y,width,height);
        REQUIRE(PostMessageW(w,WM_KEYDOWN,'E',0x120001));drain();
        POINT cursor{};
        if(!gameCursor(&cursor) || !same(cursor,screen({aim.x,aim.y})))++badKey;
        if(variant&8) {
            // The XR worker saw a second reset before the next Present.
            // A direct game poll cannot keep the previous world pick.
            auto next=pointerRig.load();
            ++next.epoch;
            pointerRig.store(next);
            PointerAction::Target targetPoint{};
            if(actionTarget(w,targetPoint))++stale;
            pointerRig.store(rig);
        }
        REQUIRE(PostMessageW(w,WM_KEYUP,'E',0xc0120001));drain();
        cursorPos.x-=sign;
        packet(-sign,0);send(WM_MOUSEMOVE);
        if(!same(poll(),{p.x-sign,p.y}))++wrongStep;
    }
    std::printf("Tracking returns 128. First %u, second %u, lost registrations %u, "
                "wrong key %u, wrong next motion %u, stale projections %u.\n",
                firstMiss,second,lost,badKey,wrongStep,stale);
    REQUIRE(!firstMiss && !second && !lost && !badKey && !wrongStep && !stale);
}
// The headset shows travel that Windows already has and the game has not
// read yet. When the queued counts arrive, the hand is already there.
void headsetRate() {
    reset({400,360});
    hand.pace.speed=1.f;
    float u,v;
    packet(0,1);send(WM_MOUSEMOVE);
    double worst=0,travelled=0,slowGain=0;
    unsigned frames=0;
    // A steady stroke: Windows moves the cursor every step, the game
    // reads its queue on every fourth.
    for(int i=0;i<120;++i) {
        POINT due{};
        for(int k=0;k<4;++k) {cursorPos.x+=(i<60?2:-2);due.x+=(i<60?2:-2);}
        Sleep(8);enableFor(w);
        REQUIRE(livePointerNow(21,u,v));
        const double shown=u*width-.5;
        const auto before=poll();
        packet(due.x,0);
        const auto now=poll();
        send(WM_MOUSEMOVE);
        if(i>8 && i!=60) {
            worst=std::max(worst,std::abs(shown-now.x));
            travelled+=std::abs(now.x-before.x);++frames;
        }
        REQUIRE(livePointerNow(21,u,v) && std::abs(u*width-.5-poll().x)<1.01);
    }
    // At rest nothing drifts, and a grip or another world shows no guess.
    Sleep(30);enableFor(w);
    REQUIRE(livePointerNow(21,u,v) && std::abs(u*width-.5-poll().x)<1.01 && !livePointerNow(22,u,v));
    physicalRight=true;
    cursorPos.x+=70;
    REQUIRE(livePointerNow(21,u,v) && std::abs(u*width-.5-poll().x)<1.01);
    physicalRight=false;cursorPos.x-=70;
    // A game warp is not travel.
    cursorPos.x-=90;hand.warped(cursorPos);
    REQUIRE(livePointerNow(21,u,v) && std::abs(u*width-.5-poll().x)<1.01);
    // Pace alone: exact for slow aim, further for a quick stroke.
    PointerPace pace;pace.speed=1.f;
    long sum=0;uint64_t t=1000;
    for(int i=0;i<400;++i) {long x=i%4==0,y=0;pace.scale(t+=5,x,y);sum+=x;}
    slowGain=sum/100.;
    pace.reset();sum=0;
    for(int i=0;i<40;++i) {long x=40,y=0;pace.scale(t+=8,x,y);sum+=x;}
    std::printf("Headset-rate pointer. %u frames, %.0f px, prediction error max %.2f px. Slow gain %.2f, quick gain %.2f.\n",
                frames,travelled,worst,slowGain,sum/1600.);
    REQUIRE(worst<4 && travelled>700 && std::abs(slowGain-1)<.02 && sum/1600.>2 && sum/1600.<=2.41);
    long x=-1,y=3;PointerPace still;still.scale(5,x,y);
    REQUIRE(x==-1 && y==3);
    hand.pace.speed=0;hand.pace.reset();
}
// Only the registered hand survives a pose reset. The next camera
// and its new generation must still provide a valid world contact.
void registrationLimits() {
    const POINT p{494,316};
    for(int i=0;i<6;++i) {
        reset(p);
        REQUIRE(hand.track(w));
        auto input=pointerField.load();
        if(i==0)++input.generation;
        if(i==1)input.orbit=!input.orbit;
        if(i==2)input.epoch=0;
        if(i<=2)submitPointer(input);
        if(i==3)SendMessageW(w,WM_KILLFOCUS,0,0);
        if(i==4)packet(0,0,0,MOUSE_MOVE_ABSOLUTE);
        if(i==5)clearField();
        REQUIRE(!hand.engaged());
    }
    reset(p);
    REQUIRE(hand.anchor(w) && !hand.relative());
    publish(p,8);
    REQUIRE(!hand.engaged());
}
// After steering at the edge, the next interaction must use the
// logical hand even if Windows is still against the edge. Exercise
// both directions of lateral travel, click, wheel and raw coalescing.
void afterDrag() {
    unsigned tapMiss=0,rightMiss=0,queryMiss=0,wheelMiss=0,afterWheel=0,afterClick=0,afterSkill=0;
    unsigned wrongPan=0,shakyMiss=0,afterLeft=0,postLeft=0,missedPanel=0,preKey=0;
    for(int k=0;k!=64;++k) {
        POINT p{517+LONG(k),377-LONG(k)};
        reset(p);
        physicalRight=true;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
        send(WM_RBUTTONDOWN,MK_RBUTTON);
        const int sign=k&1?1:-1;
        const POINT edge{sign>0?width-1:0,p.y};
        cursorPos=screen(edge);
        packet(sign*1152,0);
        send(WM_MOUSEMOVE,MK_RBUTTON);
        physicalRight=false;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);
        send(WM_RBUTTONUP);
        REQUIRE(same(poll(),p));
        publish(p);
        auto button=[&](UINT code,WPARAM flags) {
            const auto out=send(code,flags);
            for(const auto& m:out)if(m.message==code)
                return m.lParam==MAKELPARAM(p.x,p.y) && same(m.pt,screen(p));
            return false;
        };
        POINT query{};
        if(!gameCursor(&query) || !same(query,screen(p)))++queryMiss;
        packet(0,0,RI_MOUSE_WHEEL);
        const auto wheel=screen(edge);
        REQUIRE(PostMessageW(w,WM_MOUSEWHEEL,MAKEWPARAM(0,120),MAKELPARAM(wheel.x,wheel.y)));
        const auto scrolled=drain();
        if(scrolled.size()!=1 || scrolled[0].message!=WM_MOUSEWHEEL ||
           scrolled[0].lParam!=MAKELPARAM(screen(p).x,screen(p).y))++wheelMiss;
        if(!same(poll(),p))++afterWheel;
        const bool panel=k&2;
        if(panel) {
            auto ui=std::make_shared<HudFrame>();
            ui->width=width;ui->height=height;ui->generation=21;
            ui->time=GetTickCount64();ui->lens={1.12f,.63f};
            ui->coverage.resize(320*186,16);ui->skills=SkillArea::fallback(width,height);
            submitPointer(pointerField.load(),ui);
        }
        const auto pix=pointerField.load().updated(pointerRig.load(),GetTickCount64()).pixel(p.x,p.y,width,height);
        const POINT aim=panel?p:POINT{pix.x,pix.y};
        physicalLeft=true;
        packet(0,0,RI_MOUSE_LEFT_BUTTON_DOWN);
        if(!button(WM_LBUTTONDOWN,MK_LBUTTON))++tapMiss;
        if(!same(lastHover.load(),aim))++missedPanel;
        physicalLeft=false;
        packet(0,0,RI_MOUSE_LEFT_BUTTON_UP);
        if(!button(WM_LBUTTONUP,0))++tapMiss;
        if(!same(poll(),p))++afterClick;
        physicalRight=true;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
        send(WM_RBUTTONDOWN,MK_RBUTTON);
        physicalRight=false;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);
        // The hover carries the projected point, the buttons the hand.
        const auto menuAt=[&](const std::vector<MSG>& r) {
            return r.size()==3 && r[0].message==WM_MOUSEMOVE && !r[0].wParam && same(lastHover.load(),aim) &&
                r[1].message==WM_RBUTTONDOWN && r[2].message==WM_RBUTTONUP &&
                r[1].lParam==MAKELPARAM(p.x,p.y) && r[2].lParam==r[1].lParam;
        };
        if(!menuAt(send(WM_RBUTTONUP)))++rightMiss;
        // The hand is rarely still. A click on an item must open its menu
        // all the same. In the world this much travel is a turn.
        physicalRight=true;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
        send(WM_RBUTTONDOWN,MK_RBUTTON);
        packet(9,4);packet(-6,-3);
        physicalRight=false;
        packet(0,0,RI_MOUSE_RIGHT_BUTTON_UP);
        if(menuAt(send(WM_RBUTTONUP))!=panel)++shakyMiss;
        REQUIRE(PostMessageW(w,WM_KEYDOWN,'E',0x120001));drain();
        if(!gameCursor(&query) || !same(query,screen(aim)))++preKey;
        REQUIRE(PostMessageW(w,WM_KEYUP,'E',0xc0120001));drain();
        if(!same(poll(),p))++afterSkill;
        actions.clear();publish(p);
        // A real left pan still belongs to the game. Its physical
        // motion must never become the next free cursor location.
        physicalLeft=true;
        packet(0,0,RI_MOUSE_LEFT_BUTTON_DOWN);
        send(WM_LBUTTONDOWN,MK_LBUTTON);
        hide=true;
        const auto m=packet(-sign*64,9);
        if(!manualDrag || m.lLastX!=-sign*64 || m.lLastY)++wrongPan;
        send(WM_MOUSEMOVE,MK_LBUTTON);
        clearField(true); // no usable world pick during a native drag
        packet(-sign*96,0);
        physicalLeft=false;
        packet(0,0,RI_MOUSE_LEFT_BUTTON_UP);
        send(WM_LBUTTONUP);
        hide=false;turnUntil=0;
        if(!same(poll(),p))++afterLeft;
        cursorPos.x-=sign;
        p.x-=sign;
        packet(-sign,0);
        send(WM_MOUSEMOVE);
        if(!same(poll(),p))++postLeft;
    }
    std::printf("After 64 drags. Bad left edges %u, right taps %u, game reads %u, wheel %u, after wheel %u, after click %u, "
                "hover %u, E query %u, after E %u, lost native pan %u, after left %u, first motion %u, unsteady menu click %u.\n",
                tapMiss,rightMiss,queryMiss,wheelMiss,afterWheel,afterClick,missedPanel,preKey,afterSkill,wrongPan,afterLeft,postLeft,shakyMiss);
    REQUIRE(!tapMiss && !rightMiss && !queryMiss && !wheelMiss && !afterWheel && !afterClick &&
            !missedPanel && !preKey && !afterSkill && !wrongPan && !afterLeft && !postLeft && !shakyMiss);
}
// Optional local 2560 x 1440 trace from an existing input audit. Only
// mouse rows are read. Reconstruct the button edges from the raw flags.
// The original window timing and output of the headset are not replayed.
void replay(const char* path) {
    std::ifstream file(path);
    REQUIRE(file.good());
    std::string line;
    bool watching=false;
    POINT expected{};
    int held=0,drift=0,observations=0,arm=0,peak=0,downErr=0,releaseErr=0;
    int maxDx=0,maxCut=0,missing=0,firstError=0,vertical=0;
    while(std::getline(file,line)){
        long long at;
        std::string kind;
        long x,y,flags,btn,sx,sy,visible,active,queued,left,right;
        std::istringstream row(line);
        if(!(row>>at>>kind>>x>>y>>flags>>btn>>sx>>sy>>visible>>active>>queued>>left>>right))continue;
        if(kind!="raw")continue;
        const bool down=btn&RI_MOUSE_RIGHT_BUTTON_DOWN,up=btn&RI_MOUSE_RIGHT_BUTTON_UP;
        if(!watching && !down)continue;
        REQUIRE(sx>=0 && sy>=0 && sx<width && sy<height && !(flags&MOUSE_MOVE_ABSOLUTE) &&
                !(btn&~(RI_MOUSE_RIGHT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_UP)) &&
                std::abs(int64_t(x))<=4096 && std::abs(int64_t(y))<=4096);
        if(!watching){expected={sx,sy};reset(expected);watching=true;}
        enableFor(w);grip.allow(true);
        if(active && !orbitWindow) {
            manualUntil=turnUntil=aimUntil=0;hide=false;
            REQUIRE(orbit(w,3,2,true));drain();
        }
        if(orbitWindow && !active){endOrbit();drain();}
        if(!visible&&!orbitWindow)lastOrbitEnd=GetTickCount64();
        hide=!visible;
        const auto previous=cursorPos;
        cursorPos=screen({sx,sy});
        if(down){physicalRight=true;++arm;}
        if(up)physicalRight=false;
        packet(x,y,USHORT(btn),ULONG(flags));
        if(down){send(WM_RBUTTONDOWN,MK_RBUTTON);REQUIRE(grip.owns(w));}
        if(up){send(WM_RBUTTONUP);REQUIRE(!grip.owns(w));}
        if(physicalRight)++held;
        if(!physicalRight && !up){
            maxDx=std::max(maxDx,int(std::abs(cursorPos.x-previous.x)));
            expected.x=std::clamp<LONG>(expected.x+x,0,width-1);
            expected.y=std::clamp<LONG>(expected.y+y,0,height-1);
        }
        const POINT read=poll();
        if(read.x<0||read.y<0) {++missing;continue;}
        ++observations;
        const int err=int(std::max(std::abs(read.x-expected.x),std::abs(read.y-expected.y)));
        if(err) {
            ++drift;
            if(down)++downErr;
            if(up)++releaseErr;
            if(!firstError)firstError=observations;
            peak=std::max(peak,err);
            if(physicalRight)maxCut=std::max(maxCut,err);
            vertical=std::max(vertical,int(std::abs(read.y-expected.y)));
        }
        if(observations%12==0)publish(read);
    }
    std::printf("raw contacts %d, grips %d, steering samples %d, max free OS jump %d px, missed %d. drift events %d, at down %d, at up %d, max hand error %d, vertical %d, during turns %d, first failed ordinal %d.\n",
        observations,arm,held,maxDx,missing,drift,downErr,releaseErr,peak,vertical,maxCut,firstError);
    REQUIRE(observations && !drift && !missing && !physicalRight);
}
} // namespace
int main(int argc,char** argv){
    const bool recorded=argc==3 && std::string(argv[1])=="--trace";
    REQUIRE(recorded || argc==1);
    if(recorded){width=2560;height=1440;}
    w=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Offline steering and hand",WS_POPUP,
        25,37,width,height,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(w);
    likeTheGame(w);
    first=0;limit=UINTPTR_MAX;original=mockRead;previousPosition=mockPosition;
    previousRead=readOS;target=reinterpret_cast<void*>(uintptr_t(1));
    focus=w;enableFor(w);
    REQUIRE(messages && hookThread==GetCurrentThreadId());
    if(recorded)replay(argv[2]);
    else {
        Stats normal,gap;
        for(int variant=0;variant!=128;++variant) {
            repeat(normal,variant,false);
            repeat(gap,variant,true);
        }
        normal.report("Continuous.");
        gap.report("Registration gap.");
        REQUIRE(normal.ok() && gap.ok());
        releasePreview();
        afterDrag();
        rebindTracking();
        registrationLimits();
        headsetRate();
    }
    enableFor(nullptr);
    if(messages)UnhookWindowsHookEx(messages);
    DestroyWindow(w);
}
