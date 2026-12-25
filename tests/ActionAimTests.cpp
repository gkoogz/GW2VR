#include "MouseWindow.h"
#include "GroundAim.inl"
#include "GroundPan.inl"
#include "PresentedPick.inl"
#include <string>

static BOOL WINAPI sampleOS(POINT* p) { *p=cursorPos; return TRUE; }
static bool same(POINT a,POINT b) {return a.x==b.x && a.y==b.y;}

int main(){
    using namespace vr::axis;
    const HWND w=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Offline instant skill",WS_POPUP,
        25,37,1280,743,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(w);

    using namespace vr;
    first=0;limit=UINTPTR_MAX;original=mockRead;previousPosition=mockPosition;
    target=reinterpret_cast<void*>(uintptr_t(1));
    focus=w;enableFor(w);
    REQUIRE(messages && hookThread==GetCurrentThreadId());
    actions.gameplay=true;
    previousRead=sampleOS;
    worldPointer=true;
    auto drain=[&]() {
        MSG m{};std::vector<MSG> result;
        while(PeekMessageW(&m,w,0,0,PM_REMOVE)) {
            REQUIRE(result.size()<40);
            if(m.message==WM_LBUTTONUP)hide=false;
            if(m.message!=WM_NULL)result.push_back(m);
        }
        return result;
    };
    const auto place=[&](POINT pt) {REQUIRE(ClientToScreen(w,&pt));return pt;};
    const auto coords=[](POINT pt) {return MAKELPARAM(pt.x,pt.y);};
    const auto key=[&](WPARAM code,bool up=false) {
        const auto data=LPARAM((up?0xc0000000u:0u)|(0x12u<<16)|1u);
        REQUIRE(PostMessageW(w,up?WM_KEYUP:WM_KEYDOWN,code,data));
    };
    const POINT other{139,111};
    const auto aim=[&](POINT handPixel,bool behind,bool panel=false) {
        const auto tick=GetTickCount64();
        const float feet[]{0,0,0},seat[]{0,6,-10};
        auto camera=PointerView::direction(0,-.33f).head;
        camera.position[0]=behind?.8f:-.5f;
        camera.position[1]=4;camera.position[2]=-6;
        HeadPoseSample pose{true,tick,5};
        pose.orientation[3]=1;
        auto rig=PointerRig::locate(pose,{}, {},0,seat,feet,false,29);
        auto projection=rig.projection(camera,{1,.65f},.061f);
        const float u=(handPixel.x+.5f)/1280,v=(handPixel.y+.5f)/743;
        auto request=PointerInput::bind({{0,0,u,v},projection},camera,rig);
        request.travel=hand.travel.load();
        pointerRig.store(rig);
        std::shared_ptr<HudFrame> ui;
        if(panel) {
            ui=std::make_shared<HudFrame>();
            ui->width=1280;ui->height=743;ui->generation=29;ui->time=tick;ui->lens={1,.65f};
            ui->coverage.resize(320*186,16);ui->skills=SkillArea::fallback(1280,743);
        }
        submitPointer(request,ui);
        const auto contact=projection.contact(u,v);
        REQUIRE(contact.z>0);
        return panel ? handPixel:POINT{LONG(contact.x*1280),LONG(contact.y*743)};
    };
    auto reset=[&]{
        physicalRight=physicalLeft=hide=shiftDown=false;
        grip.clear(w);grip.allow(false);
        endOrbit();drain();clearField();
        manualDrag=false;physicalButtons=pressKeys=0;
        manualUntil=aimUntil=lastOrbitEnd=turnUntil=retainUntil=0;
        lastHover=other;
        focus=w;worldPointer=true;
        enableFor(w);
    };
    auto camera=[&] {
        REQUIRE(orbit(w,5,0,true));
        auto start=drain();
        REQUIRE(start.size()==2 && start[0].message==WM_LBUTTONDOWN && start[1].message==WM_MOUSEMOVE);
        hide=true;
        REQUIRE(orbit(w,3,2,false));
    };
    unsigned hiddenKeys=0,badHover=0,badQuery=0,displaced=0,badOrder=0,native=0;
    constexpr unsigned total=256;
    for(unsigned i=0;i!=total;++i) {
        reset();
        const POINT client{LONG(616+i%17*12),LONG(360+i%13*8)};
        const auto real=place(client),warp=place(other);
        cursorPos=real;
        const auto expected=aim(client,(i&16)!=0);
        REQUIRE(!same(expected,client));
        const bool automatic=i&1,right=i&2,preWarp=i&4;
        if(automatic)camera();
        if(right) {
            grip.allow(true);physicalRight=true;
            REQUIRE(PostMessageW(w,WM_RBUTTONDOWN,MK_RBUTTON,coords(client)));
            REQUIRE(drain().empty() && grip.owns(w));
            grip.since=GetTickCount64()-170;
        }
        if(i&8)lastHover=expected;
        if(preWarp)cursorPos=warp;
        if(automatic && (i&32))endOrbit();
        key('E');
        if(i&64)key('E',true); // the complete press is already waiting
        unsigned count=0;
        bool captured=automatic;
        MSG msg{};
        while(PeekMessageW(&msg,w,0,0,PM_REMOVE)) {
            if(msg.message==WM_LBUTTONUP) {captured=false;hide=false;}
            if(msg.message!=WM_KEYDOWN && msg.message!=WM_KEYUP)continue;
            if(msg.wParam!='E' || msg.message!=UINT(count?WM_KEYUP:WM_KEYDOWN) ||
               msg.lParam!=LPARAM((count?0xc0000000u:0u)|(0x12u<<16)|1u))++badOrder;
            if(count++==0) {
                if(captured || orbitWindow)++hiddenKeys;
                if(!same(lastHover.load(),expected))++badHover;
                POINT query{};
                REQUIRE(gameCursor(&query));
                if(!same(query,place(expected)))++badQuery;
                // Simulate the late GW2 cursor restore and an independent
                // Windows poll that can already see the displaced point.
                if(!restorePosition(warp.x,warp.y))++native;
                cursorPos=warp;
                CURSORINFO ci{sizeof(ci),CURSOR_SHOWING,nullptr,warp};
                POINT heldPoint{};
                if(!pointing(w,ci,heldPoint) || !same(heldPoint,real))++displaced;
            }
        }
        if(count!=((i&64)?2u:1u))++badOrder;
        if(!(i&64)){key('E',true);drain();}
        if(right) {
            REQUIRE(grip.owns(w));
            physicalRight=false;
            REQUIRE(PostMessageW(w,WM_RBUTTONUP,0,coords(client)));
            drain();
        }
    }
    std::printf("%u E presses. Camera owned %u, mismatched hover %u, mismatched Windows query %u, moved hand %u, "
                "restores accepted %u, key order errors %u.\n",total,hiddenKeys,badHover,badQuery,displaced,native,badOrder);
    REQUIRE(!hiddenKeys && !badHover && !badQuery && !displaced && !native && !badOrder);
    REQUIRE(actions.starts==total && actions.mismatch==0);
    // Keyboard input and the mouse arrive on different clocks. Keep
    // movement and physical controls in order, including queued key up.
    for(const bool panel:{false,true}) {
        reset();
        const POINT p{791,410};
        cursorPos=place(p);
        const auto pick=aim(p,false,panel);
        REQUIRE(same(p,pick)==panel);
        camera();
        REQUIRE(restorePosition(place(other).x,place(other).y));
        const unsigned edges=actions.panels,faint=actions.panelWhy[4];
        key('E');key('W');key('E',true);key('W',true);
        auto messagesOut=drain();
        // The log's "panel" counts edges, and says once per key why the
        // interface took it: here an even, faint cover and no ink.
        REQUIRE(actions.panelWhy[4]-faint==unsigned(panel) && (actions.panels-edges>0)==panel);
        REQUIRE(messagesOut.size()==6 && messagesOut[0].message==WM_LBUTTONUP &&
                messagesOut[1].message==WM_MOUSEMOVE && messagesOut[1].lParam==coords(pick));
        for(int n=0;n<4;++n) {
            const auto& m=messagesOut[n+2];
            REQUIRE(m.message==UINT(n<2?WM_KEYDOWN:WM_KEYUP) && m.wParam==WPARAM(n%2?'W':'E'));
            if(!(n%2))REQUIRE(same(m.pt,place(pick)));
        }
        POINT q{};
        REQUIRE(gameCursor(&q) && same(q,place(pick)));
        REQUIRE(same(cursorPos,place(p)));
        focus=nullptr;
        REQUIRE(gameCursor(&q) && same(q,cursorPos));
        focus=w;
        limit=0; // another add-on must always see the desktop
        REQUIRE(gameCursor(&q) && same(q,cursorPos));
        limit=UINTPTR_MAX;
        auto outdated=actions.target.load();
        outdated.until=GetTickCount64()-1;actions.target=outdated;
        REQUIRE(gameCursor(&q) && same(q,cursorPos));
    }
    // Start moving again before the next render and use the next
    // physical position, even if a restore follows immediately.
    {
        reset();
        const POINT p{703,408},shifted{712,406};
        cursorPos=place(p);
        aim(p,false);
        const auto latest=pointerField.load().updated(pointerRig.load(),GetTickCount64());
        const auto desired=latest.pixel(shifted.x,shifted.y,1280,743);
        key('E');drain();
        POINT q{};
        auto move=[&](LONG dx,LONG dy) {
            RAWINPUT raw{};
            raw.header.dwType=RIM_TYPEMOUSE;raw.header.dwSize=sizeof(raw);raw.header.wParam=RIM_INPUT;
            raw.data.mouse.lLastX=dx;raw.data.mouse.lLastY=dy;
            UINT bytes=sizeof(raw);
            REQUIRE(readMouse(nullptr,RID_INPUT,&raw,&bytes,sizeof(RAWINPUTHEADER))==sizeof(raw));
        };
        cursorPos=place(shifted);
        move(9,-2);
        // The new hand wins at once, at the point its hover will carry.
        REQUIRE(gameCursor(&q) && same(q,place({desired.x,desired.y})));
        key('E',true);
        drain();
        REQUIRE(gameCursor(&q) && same(q,place({desired.x,desired.y})));
        REQUIRE(restorePosition(place(other).x,place(other).y));
        cursorPos=place(other);
        CURSORINFO ci{sizeof(ci),CURSOR_SHOWING,nullptr,cursorPos};
        REQUIRE(pointing(w,ci,q) && same(q,place(shifted)));
        cursorPos.x+=2;
        move(2,0);
        ci.ptScreenPos=cursorPos;
        REQUIRE(pointing(w,ci,q) && same(q,place({shifted.x+2,shifted.y})));
        clearField();
        REQUIRE(gameCursor(&q) && same(q,cursorPos));
    }
    // E arrives after GW2 moved its camera laterally and before the next
    // submitted pair. The same physical hand still owns the old point.
    for(bool ui:{false,true})for(bool hidden:{false,true})for(bool right:{false,true}) {
        reset();
        const POINT p{764,393};
        cursorPos=place(p);
        aim(p,false);
        const auto prior=pointerField.load();
        const auto& map=prior.original;
        const float u=map.field.sourceX,v=map.field.sourceY;
        const auto hit=map.projection.contact(u,v);
        pick_test::Frame f{};
        f.camera=prior.source.camera();f.lens=map.projection.game;
        f.grid=map.projection.grid(hit,u,v,1280,743);
        f.grid.travel=prior.travel;f.grid.epoch=prior.epoch;
        f.cursorContact=hit;f.cursorX=(int(hit.x*1280)+.5f)/1280;f.cursorY=(int(hit.y*743)+.5f)/743;
        const auto future=aim(p,true,ui);
        const auto tick=GetTickCount64();
        PointerPresentation pair{};
        pair.observe(0,&f,tick);pair.observe(1,&f,tick);
        presentedPick.store(pair.take(true));
        const POINT pixel=ui?p:POINT{LONG((f.cursorX-.65f/hit.z)*1280),LONG(f.cursorY*743)};
        if(!ui)REQUIRE(!same(future,pixel));
        if(hidden)camera();
        if(right) {
            grip.allow(true);physicalRight=true;
            REQUIRE(PostMessageW(w,WM_RBUTTONDOWN,MK_RBUTTON,coords(p)));
            REQUIRE(drain().empty() && grip.owns(w));
            grip.since=GetTickCount64()-170;
        }
        const auto count=actions.presented.load();
        key('E');
        const auto received=drain();
        REQUIRE(received.back().message==WM_KEYDOWN && received.back().wParam=='E');
        REQUIRE(actions.presented==count+unsigned(!ui));
        REQUIRE(same(lastHover.load(),pixel));
        POINT q{};
        REQUIRE(gameCursor(&q) && same(q,place(pixel)));
        key('E',true);drain();
        if(right) {
            physicalRight=false;
            REQUIRE(PostMessageW(w,WM_RBUTTONUP,0,coords(p)));
            drain();
        }
    }
    // No late target may leak to chat, movement, a native drag,
    // stale tracking, an inactive session or another application.
    for(int reason=0;reason<10;++reason) {
        reset();actions.gameplay=true;
        const POINT p{812,381};
        cursorPos=place(p);
        aim(p,true);
        WPARAM code='E';
        switch(reason) {
        case 0: actions.gameplay=false;break;
        case 1: worldPointer=false;break;
        case 2: focus=nullptr;break;
        case 3: fieldThrough=GetTickCount64()-1;break;
        case 4: pointerRig.store({});break;
        case 5: physicalLeft=true;break;
        case 6: physicalRight=true;break;
        case 7: manualDrag=true;break;
        case 8: code='D';break;
        case 9: code=VK_SHIFT;break;
        }
        key(code);key(code,true);
        const auto keys=drain();
        if(keys.size()!=2)std::fprintf(stderr,"Inactive context %d reported %zu events.\n",reason,keys.size());
        REQUIRE(keys.size()==2 && keys[0].message==WM_KEYDOWN && keys[1].message==WM_KEYUP &&
                keys[0].wParam==code && keys[1].wParam==code);
        POINT q{};
        REQUIRE(!actions.current(w,GetTickCount64()) && gameCursor(&q) && same(q,cursorPos));
    }
    for(WPARAM k:{WPARAM('E'),WPARAM('1'),WPARAM('Q'),WPARAM(VK_F4),WPARAM(VK_NUMPAD6)}) {
        reset();
        const POINT p{721,458};
        cursorPos=place(p);
        const auto goal=aim(p,false);
        key(k);
        const auto keys=drain();
        REQUIRE(keys.size()==2 && keys[0].message==WM_MOUSEMOVE && keys[0].lParam==coords(goal));
        REQUIRE(keys[1].message==WM_KEYDOWN && keys[1].wParam==k);
        const auto totalStarts=actions.starts.load();
        REQUIRE(PostMessageW(w,WM_KEYDOWN,k,0x40120001));
        const auto repeat=drain();
        REQUIRE(repeat.size()==1 && repeat.front().message==WM_KEYDOWN &&
                repeat.front().lParam==0x40120001 && totalStarts==actions.starts);
        key(k,true);drain();
    }
    // With the optional wait the game sees our button come up one frame
    // before the key. The ring stays on the same ground meanwhile, and
    // nothing the player does may overtake the key or get lost.
    const auto turnCamera=[&](POINT p,float yaw) {
        auto view=PointerView::direction(yaw,-.33f).head;
        view.position[0]=-.5f;view.position[1]=4;view.position[2]=-6;
        const auto rig=pointerRig.load();
        const auto projection=rig.projection(view,{1,.65f},.061f);
        auto request=PointerInput::bind({{0,0,(p.x+.5f)/1280,(p.y+.5f)/743},projection},view,rig);
        request.travel=hand.travel.load();
        fieldThrough=0;submitPointer(request);
        return request;
    };
    const auto spell=[](const std::vector<MSG>& all) {
        std::string s;
        for(const auto& m:all)switch(m.message) {
        case WM_KEYDOWN:s+=char(m.wParam);break;case WM_KEYUP:s+=char(m.wParam+32);break;
        case WM_LBUTTONUP:s+="^";break;case WM_MOUSEMOVE:s+=".";break;
        case WM_LBUTTONDOWN:s+="<";break;case WM_MOUSEWHEEL:s+="~";break;
        }
        return s;
    };
    const POINT spot{737,416};
    LiveSwitch::set("cast-after-pick",false);
    const auto cast=[&](bool wait) {
        reset();aimSettle=wait;
        cursorPos=place(spot);
        const auto goal=aim(spot,false);
        camera();
        pickFrame(w,GetTickCount64());
        key('E');key('E',true);key('Q');key('Q',true);
        return goal;
    };
    {
        cast(false);
        REQUIRE(spell(drain())=="^.EeQq" && !settleDue);
        const auto goal=cast(true);
        const auto early=drain();
        REQUIRE(spell(early)=="^." && early[1].lParam==coords(goal) && settleDue && !orbitWindow);
        REQUIRE(!orbit(w,4,0,true) && drain().empty()); // no new drag in between
        const auto next=turnCamera(spot,.03f);
        PointerMap::Pixel follow{};
        REQUIRE(settle.point.project(next,1280,743,follow) && std::abs(follow.x-goal.x)>8);
        // The camera still glides: the key waits. At rest it goes.
        pickFrame(w,settleDue+CastSettle::rest-1);
        REQUIRE(drain().empty() && settleDue);
        cameraRests=true;
        pickFrame(w,GetTickCount64());
        const auto late=drain();
        REQUIRE(spell(late)==".EeQq" && late[0].lParam==MAKELPARAM(follow.x,follow.y) && !settleDue && !settle.size());
        POINT q{};
        REQUIRE(gameCursor(&q) && same(q,place({follow.x,follow.y})));
        pickFrame(w,GetTickCount64());
        REQUIRE(drain().empty());
    }
    { // a camera that never comes to rest does not keep the key for good
        cast(true);
        REQUIRE(spell(drain())=="^." && !cameraRests);
        pickFrame(w,settleDue+CastSettle::rest);
        REQUIRE(spell(drain())==".EeQq" && !settleDue);
    }
    // The game places a skill where its cursor pointed a frame earlier. The
    // pixel goes ahead, the key follows after one drawn frame.
    LiveSwitch::set("cast-after-pick",true);
    {   // with a camera drag to end and the camera to come to rest first
        cast(true);
        REQUIRE(spell(drain())=="^.");
        cameraRests=true;
        pickFrame(w,GetTickCount64());
        REQUIRE(spell(drain())=="." && settleDue && settleSent);
        POINT q{};
        REQUIRE(gameCursor(&q) && same(q,place(lastHover.load())));
        REQUIRE(drain().empty());
        pickFrame(w,GetTickCount64());
        REQUIRE(spell(drain())=="EeQq" && !settleDue && !settleSent && !settle.size());
        pickFrame(w,GetTickCount64());
        REQUIRE(drain().empty());
    }
    {   // with a free pointer that moved since the last frame
        reset();aimSettle=false;
        cursorPos=place(spot);
        const auto goal=aim(spot,false);
        lastHover=POINT{goal.x+40,goal.y};
        pickFrame(w,GetTickCount64());
        key('E');key('E',true);key('Q');key('Q',true);
        const auto early=drain();
        REQUIRE(spell(early)=="." && early[0].lParam==coords(goal) && settleDue && settleSent);
        pickFrame(w,GetTickCount64());
        REQUIRE(spell(drain())=="EeQq" && !settleDue);
        // The same pixel again needs no wait.
        reset();cursorPos=place(spot);
        const auto still=aim(spot,false);
        lastHover=still;
        pickFrame(w,GetTickCount64());
        key('E');key('E',true);
        const auto now=spell(drain());
        REQUIRE(now.find('E')!=std::string::npos && now.find('e')!=std::string::npos && !settleDue);
    }
    for(const bool keep:{false,true}) { // seen in the game: a body under the pointer, and a stray move right behind our pixel
        LiveSwitch::set("cast-after-pick",keep);
        reset();cursorPos=place(spot);
        const auto body=aim(spot,false);
        auto input=pointerField.load();
        const auto hit=input.updated(pointerRig.load(),GetTickCount64()).projection.contact((spot.x+.5f)/1280,(spot.y+.5f)/743);
        const auto pick=PresentedPick::aimed(input,hit,GetTickCount64());
        REQUIRE(pick.time);
        input.drop.metres=1.2f;input.drop.generation=input.generation;
        std::copy_n(pick.local,3,input.drop.local);
        std::copy_n(input.source.position,3,input.drop.position);
        std::copy_n(input.source.front,3,input.drop.front);std::copy_n(input.source.up,3,input.drop.up);
        pointerField=input;
        lastHover=body;
        pickFrame(w,GetTickCount64());
        const auto stray=[&] {REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,coords(spot)));};
        const auto last=[&](const std::vector<MSG>& all) {
            LPARAM at=0;
            for(const auto& m:all)if(m.message==WM_MOUSEMOVE)at=m.lParam;
            return POINT{short(LOWORD(at)),short(HIWORD(at))};
        };
        key('E');stray();
        auto all=drain();
        const POINT feet{short(LOWORD(all[0].lParam)),short(HIWORD(all[0].lParam))};
        REQUIRE(all[0].message==WM_MOUSEMOVE && feet.y>body.y+10);
        if(!keep) { // the old way: the game ends up on the body again
            REQUIRE(last(all).y==body.y);
            key('E',true);drain();
            continue;
        }
        REQUIRE(spell(all)==".." && last(all).y==feet.y);
        pickFrame(w,GetTickCount64());
        REQUIRE(spell(drain())=="E" && !settleDue);
        stray();
        REQUIRE(last(drain()).y==feet.y);
        // The game has drawn with the key: the hand is free again.
        for(unsigned i=0;i<CastPoint::frames;++i)pickFrame(w,GetTickCount64());
        stray();
        REQUIRE(last(drain()).y==body.y);
        key('E',true);drain();
    }
    {   // a frame that never comes does not swallow the key
        reset();cursorPos=place(spot);
        const auto goal=aim(spot,false);
        lastHover=POINT{goal.x+40,goal.y};
        pickFrame(w,GetTickCount64());
        key('E');
        REQUIRE(spell(drain())=="." && settleDue);
        settle.due-=CastSettle::limit+1;settleDue=settle.due;
        key('R');
        const auto late=spell(drain());
        REQUIRE(late=="ER" && !settleDue && !settle.size());
    }
    LiveSwitch::set("cast-after-pick",false);
    for(int reason=0;reason<5;++reason) {
        cast(true);
        auto all=drain();
        REQUIRE(spell(all)=="^.");
        const char* wanted="";
        switch(reason) {
        case 0: // a click
            physicalLeft=true;REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,coords(spot)));
            wanted="EeQq<";break;
        case 1:
            REQUIRE(PostMessageW(w,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0));
            wanted="EeQq~";break;
        case 2: // more keys than there is room for
            for(WPARAM k:{'A','B','C'}) {key(k);key(k,true);}
            wanted="EeQqAaBbCc";break;
        case 3: // the frame is late
            settle.due-=CastSettle::limit+1;settleDue=settle.due;
            key('R');wanted="EeQqR";break;
        case 4: // map, loading screen
            enableFor(nullptr);wanted="EeQq";break;
        }
        all=drain();
        if(!reason) { // the click has its own wait for the camera release
            Sleep(70);enableFor(w);pickFrame(w,GetTickCount64());
            for(const auto& m:drain())all.push_back(m);
        }
        std::string order;
        for(const char c:spell(all))if(c!='.' && c!='^')order+=c;
        if(order!=wanted)std::fprintf(stderr,"Held cast %d gave %s.\n",reason,order.c_str());
        REQUIRE(order==wanted && !settleDue && !settle.size());
        physicalLeft=false;
        if(!reason) {REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,coords(spot)));drain();}
    }
    LiveSwitch::set("cast-after-pick",true);
    aimSettle=false;
    std::puts("PASS: a held cast follows the ground, keeps every key in order and ends on a click, a full queue, a late frame and a map.");
    std::puts("PASS: unchanged keys, moving hand, control pixels, game-only reads and inactive contexts.");
    // GW2's Normal ground targeting: the key shows the ring, a click places
    // it. With the option our camera press stays away while the ring is up.
    for(const bool hold:{false,true}) {
        reset();
        ringHold.enabled=hold;ringHold.clear();
        ringHold.armed=ringHold.placed=ringHold.repeated=ringHold.refused=0;
        const POINT spot{640,380};
        cursorPos=place(spot);
        aim(spot,false);
        const auto ring=[&](WPARAM code) {
            key(code);key(code,true);drain();
            Sleep(60); // the key's own hover has gone, the head drive would start again
            aim(spot,false);
            enableFor(w);
        };
        const auto cameraPress=[&] {
            REQUIRE(orbit(w,5,0,true));
            bool pressed=false;
            for(const auto& m:drain())pressed|=m.message==WM_LBUTTONDOWN;
            REQUIRE(pressed==(orbitWindow.load()==w));
            if(pressed) {endOrbit();drain();hide=false;}
            return pressed;
        };
        // In play, with the head camera dragging when the key arrives.
        actions.gameplay=true;
        camera();
        key('5');key('5',true);
        bool let=false;
        for(const auto& m:drain())let|=m.message==WM_LBUTTONUP;
        REQUIRE(let && !orbitWindow.load());
        hide=false;
        Sleep(140); // the pause a skill key gets from a turning camera is over
        aim(spot,false);
        REQUIRE(ringHold.holds(GetTickCount64())==hold);
        REQUIRE(cameraPress()==!hold && ringHold.refused==unsigned(hold));
        if(!hold)continue;
        // Letting the key go, its repeat and the right button place nothing.
        key('5',true);
        REQUIRE(PostMessageW(w,WM_KEYDOWN,'5',LPARAM((1u<<30)|(0x12u<<16)|1u)));
        drain();
        REQUIRE(ringHold.holds(GetTickCount64()+RingHold::after+1) && !ringHold.placed && !ringHold.repeated);
        // The player's click places it. The camera goes on right after.
        physicalLeft=true;
        REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,coords(spot)));
        drain();
        REQUIRE(ringHold.placed==1 && ringHold.until.load()<=GetTickCount64()+RingHold::after);
        physicalLeft=false;
        REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,coords(spot)));
        drain();
        Sleep(DWORD(RingHold::after)+20);
        reset();aim(spot,false);
        REQUIRE(cameraPress());
        // Another key shows another ring. The same key again casts it.
        reset();aim(spot,false);
        ring('5');ring('6');
        REQUIRE(ringHold.armed==3 && ringHold.holds(GetTickCount64()) && !cameraPress());
        key('6');drain();
        REQUIRE(ringHold.repeated==1 && ringHold.until.load()<=GetTickCount64()+RingHold::after);
        key('6',true);drain();
        // Escape drops it, and a ring nobody placed lets go by itself.
        ring('7');
        REQUIRE(ringHold.holds(GetTickCount64()));
        key(VK_ESCAPE);drain();
        REQUIRE(ringHold.repeated==2 && ringHold.until.load()<=GetTickCount64()+RingHold::after);
        ring('8');
        REQUIRE(ringHold.holds(GetTickCount64()) && !ringHold.holds(GetTickCount64()+RingHold::limit));
        // Strafe, use and dodge keys show no ring, nor does a letter typed
        // into the chat. Only the left button places one.
        const auto rested=ringHold.armed.load();
        ringHold.clear();
        for(const WPARAM code:{WPARAM('Q'),WPARAM('E'),WPARAM('F'),WPARAM('V'),WPARAM('W')})ring(code);
        actions.gameplay=false;
        ring('5');
        actions.gameplay=true;
        REQUIRE(ringHold.armed==rested && !ringHold.holds(GetTickCount64()));
        ring('5');
        const auto placed=ringHold.placed.load();
        physicalRight=true;
        REQUIRE(PostMessageW(w,WM_RBUTTONDOWN,MK_RBUTTON,coords(spot)));drain();
        physicalRight=false;
        REQUIRE(PostMessageW(w,WM_RBUTTONUP,0,coords(spot)));drain();
        REQUIRE(ringHold.placed==placed && ringHold.holds(GetTickCount64()+RingHold::after+1));
        std::printf("Ring hold. Skill keys %u, placed by click %u, by key or Escape %u, camera presses held back %u.\n",
            ringHold.armed.load(),ringHold.placed.load(),ringHold.repeated.load(),ringHold.refused.load());
    }
    ringHold.enabled=false;ringHold.clear();
    std::puts("PASS: with the option no camera press reaches a ring that waits for a click, without it nothing changes.");
    { // A tapped skill key keeps the head camera's press away until it is up.
        reset();
        const POINT spot{640,380};
        cursorPos=place(spot);
        aim(spot,false);
        actions.gameplay=true;
        keyTap.clear();
        camera();
        key('5');drain();
        REQUIRE(keyTap.holds(GetTickCount64()) && keyTap.waited==1 && !keyTap.holds(GetTickCount64()+KeyTap::limit));
        REQUIRE(LiveSwitch::set("tap-wait",false) && !keyTap.holds(GetTickCount64()) && LiveSwitch::set("tap-wait",true));
        key('5',true);drain();
        REQUIRE(!keyTap.holds(GetTickCount64()) && keyTap.released==1);
        hide=false;
        // A movement key and a key typed outside play are no skill keys.
        key('W');drain();
        REQUIRE(!keyTap.holds(GetTickCount64()));
        key('W',true);drain();
        actions.gameplay=false;
        key('5');drain();
        REQUIRE(!keyTap.holds(GetTickCount64()) && keyTap.keys==1);
        key('5',true);drain();
        actions.gameplay=true;
        // A key held longer twice running is a strafe: no wait the third
        // time, until it is tapped once.
        KeyTap t;
        t.down('Q',1000);REQUIRE(t.holds(1100) && !t.holds(1250));t.up('Q',1400);
        t.down('Q',2000);REQUIRE(t.holds(2001));t.up('Q',2600);
        t.down('Q',3000);REQUIRE(!t.holds(3001) && t.known==1);t.up('Q',3900);
        t.down('5',4000);REQUIRE(t.holds(4001));t.up('Q',4050);REQUIRE(t.holds(4051));t.up('5',4100);
        t.down('Q',5000);REQUIRE(!t.holds(5001));t.up('Q',5100);
        t.down('Q',6000);REQUIRE(t.holds(6001));t.up('Q',6100);
        REQUIRE(t.waited==4 && t.released==2 && t.keys==6);
        keyTap.clear();
        std::puts("PASS: the head camera waits for a tapped skill key to come up, not for a movement key, a typed key or a key that is held as a rule.");
    }
    reset();worldPointer=false;enableFor(nullptr);
    checkGround();
    checkPan();
    pick_test::run();
    if(messages)UnhookWindowsHookEx(messages);
    DestroyWindow(w);
    return 0;
}
