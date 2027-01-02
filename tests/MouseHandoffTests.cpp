#include "MouseWindow.h"
int main(){
    using namespace vr::axis;
    const HWND w=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Offline mouse queue",WS_POPUP,
        25,37,1280,743,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(w);
    likeTheGame(w);
    focus=w;enableFor(w);target=reinterpret_cast<void*>(uintptr_t(1));
    REQUIRE(messages && hookThread==GetCurrentThreadId());
    auto drain=[&](){
        MSG m{};std::vector<MSG> result;
        for(int n=0;PeekMessageW(&m,w,0,0,PM_REMOVE);++n) {
            REQUIRE(n<100);
            if(m.message>=WM_MOUSEFIRST && m.message<=WM_MOUSELAST) result.push_back(m);
        }
        return result;
    };
    auto begin=[&](){
        physicalRight=hide=false;manualUntil=turnUntil=0;
        enableFor(w);
        REQUIRE(orbit(w,5,0,true));
        auto start=drain();
        REQUIRE(start.size()==2 && start[0].message==WM_LBUTTONDOWN && start[1].message==WM_MOUSEMOVE);
        REQUIRE(!orbit(w,3,1,false));
        hide=true;
        REQUIRE(orbit(w,3,2,false) && CameraPackets::tagged(tag));
    };
    original=mockRead;first=0;limit=UINTPTR_MAX;
    const auto deliver=[&](ULONG packet,LONG x,LONG y,USHORT flags=0u,USHORT data=0u,USHORT mode=0u) {
        RAWINPUT raw{};
        raw.header.dwType=RIM_TYPEMOUSE;raw.header.dwSize=sizeof(raw);raw.header.wParam=RIM_INPUT;
        raw.data.mouse.lLastX=x;raw.data.mouse.lLastY=y;raw.data.mouse.usButtonFlags=flags;
        raw.data.mouse.usButtonData=data;raw.data.mouse.usFlags=mode;
        raw.data.mouse.ulExtraInformation=packet;
        UINT bytes=sizeof(raw);
        REQUIRE(readMouse(nullptr,RID_INPUT,&raw,&bytes,sizeof(RAWINPUTHEADER))==sizeof(raw));
        return raw.data.mouse;
    };
    for(unsigned i=0;i<256;++i) {
        begin();
        const auto command=deliver(ULONG(tag),0,0);
        REQUIRE(command.lLastX==3 && command.lLastY==2);
        const auto duplicate=deliver(ULONG(tag),0,0);
        REQUIRE(!duplicate.lLastX && !duplicate.lLastY);
        const UINT button=i%2 ? WM_RBUTTONDOWN : WM_RBUTTONDBLCLK;
        physicalRight=true;
        if(i%4==0) endOrbit();                       // render poll wins
        if(i%4==1) REQUIRE(PostMessageW(w,WM_NULL,0,0)); // async button first
        REQUIRE(PostMessageW(w,button,MK_RBUTTON,MAKELPARAM(51,63)));
        REQUIRE(PostMessageW(w,WM_MOUSEMOVE,MK_RBUTTON,MAKELPARAM(72,130)));
        REQUIRE(PostMessageW(w,WM_RBUTTONUP,0,MAKELPARAM(80,140)));
        if(i%4==2) endOrbit();                       // press already queued
        REQUIRE(!orbit(w,-6,0,false));
        const auto got=drain();
        REQUIRE(got.size()==4 && got[0].message==WM_LBUTTONUP);
        REQUIRE(got[1].message==button && got[1].wParam==MK_RBUTTON && got[1].lParam==MAKELPARAM(51,63));
        REQUIRE(got[2].message==WM_MOUSEMOVE && got[2].wParam==MK_RBUTTON && got[2].lParam==MAKELPARAM(72,371));
        REQUIRE(got[3].message==WM_RBUTTONUP && got[3].lParam==MAKELPARAM(80,140));
        physicalRight=false;
        REQUIRE(!orbitWindow && !releaseQueued && !pendingMouse.first.hwnd && manualRecent());
        REQUIRE(!orbit(w,4,0,true));
        endOrbit();REQUIRE(drain().empty());
    }
    REQUIRE(inputs==256 && rightPresses==256 && orbitStarts==orbitEnds && handoffs>0);
    begin();
    physicalRight=true;
    REQUIRE(PostMessageW(w,WM_RBUTTONDOWN,MK_RBUTTON,0));
    auto single=drain();
    REQUIRE(single.size()==2 && single[0].message==WM_LBUTTONUP && single[1].message==WM_RBUTTONDOWN);
    extra=LPARAM(tag);
    REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,MAKELPARAM(647,368)));
    REQUIRE(drain().empty() && staleMoves==1);
    extra=0;
    REQUIRE(PostMessageW(w,WM_MOUSEMOVE,MK_RBUTTON,MAKELPARAM(663,360)));
    auto physical=drain();
    REQUIRE(physical.size()==1 && LOWORD(physical[0].lParam)==663);
    begin();
    physicalRight=true;
    REQUIRE(PostMessageW(w,WM_RBUTTONDOWN,MK_RBUTTON,0));
    REQUIRE(PostMessageW(w,WM_MOUSEMOVE,MK_RBUTTON,MAKELPARAM(676,214)));
    auto lastMove=drain();
    REQUIRE(lastMove.size()==3 && lastMove.back().message==WM_MOUSEMOVE && lastMove.back().lParam==MAKELPARAM(676,371));
    physicalRight=hide=false;manualUntil=turnUntil=0;
    REQUIRE(orbit(w,4,0,true));endOrbit();REQUIRE(drain().empty());
    begin();
    focus=nullptr;
    REQUIRE(!orbit(w,4,0,false));
    endOrbit();
    auto release=drain();
    REQUIRE(release.size()==1 && release[0].message==WM_LBUTTONUP);
    focus=w;
    // Ctrl goes down while the game has our drag (it shows names there and
    // is held for seconds). As before, the drag ends with the key.
    begin();
    REQUIRE(deliver(ULONG(tag),0,0).lLastX==3);
    ctrlDown=true;
    REQUIRE(!orbit(w,3,1,false));
    REQUIRE(PostMessageW(w,WM_KEYDOWN,VK_CONTROL,0));
    auto rested=drain();
    REQUIRE(rested.size()==1 && rested[0].message==WM_LBUTTONUP && !orbitWindow);
    ctrlDown=false;
    // With the rest switched off the drag goes on: counts still arrive, the
    // key and its repeats end nothing.
    REQUIRE(vr::LiveSwitch::set("ctrl-rest",false));
    begin();
    REQUIRE(deliver(ULONG(tag),0,0).lLastX==3);
    ctrlDown=true;
    for(int i=0;i<8;++i) {
        REQUIRE(PostMessageW(w,WM_KEYDOWN,VK_CONTROL,i?LPARAM(1)<<30:0));
        REQUIRE(drain().empty() && orbitWindow.load()==w && !releaseQueued);
        REQUIRE(orbit(w,3,1,false) && CameraPackets::tagged(tag));
        const auto moved=deliver(ULONG(tag),0,0);
        REQUIRE(moved.lLastX==3 && moved.lLastY==1);
    }
    // A mouse button under Ctrl still takes the drag away in order.
    physicalRight=true;
    REQUIRE(PostMessageW(w,WM_RBUTTONDOWN,MK_RBUTTON|MK_CONTROL,MAKELPARAM(51,63)));
    auto taken=drain();
    REQUIRE(taken.size()==2 && taken[0].message==WM_LBUTTONUP && taken[1].message==WM_RBUTTONDOWN && !orbitWindow);
    physicalRight=false;
    REQUIRE(PostMessageW(w,WM_RBUTTONUP,MK_CONTROL,MAKELPARAM(51,63)));
    drain();
    // And nothing presses for the camera while the key is down.
    hide=false;manualUntil=turnUntil=0;enableFor(w);
    REQUIRE(!orbit(w,5,0,true) && drain().empty() && !orbitWindow);
    ctrlDown=false;
    begin();
    endOrbit();
    REQUIRE(drain().size()==1 && !orbitWindow);
    REQUIRE(vr::LiveSwitch::set("ctrl-rest",true));
    std::puts("PASS: Ctrl ends the camera drag as before; with the rest off the drag goes on under it and no press starts under it.");
    hide=shiftDown=true;
    original=mockRead;first=0;limit=UINTPTR_MAX;
    for(int i=0;i<384;++i) {
        enableFor(w);
        physicalRight=i%3!=0;physicalLeft=i%3!=1;shiftDown=(i&4)!=0;
        const WPARAM buttons=(shiftDown?MK_SHIFT:0)|(physicalRight?MK_RBUTTON:0)|(physicalLeft?MK_LBUTTON:0);
        const LONG dy=(i&2)?98:-154;
        REQUIRE(PostMessageW(w,WM_MOUSEMOVE,buttons,MAKELPARAM(689,371+dy)));
        const auto motion=drain();
        REQUIRE(motion.size()==1 && motion[0].wParam==buttons && motion[0].lParam==MAKELPARAM(689,371));
        RAWINPUT raw{};
        raw.header.dwType=RIM_TYPEMOUSE;raw.header.dwSize=sizeof(raw);raw.header.wParam=RIM_INPUT;
        raw.data.mouse.lLastX=49;raw.data.mouse.lLastY=dy;
        UINT bytes=sizeof(raw);
        REQUIRE(readMouse(nullptr,RID_INPUT,&raw,&bytes,sizeof(RAWINPUTHEADER))==sizeof(raw));
        REQUIRE(raw.data.mouse.lLastX==49 && !raw.data.mouse.lLastY);
    }
    REQUIRE(filtered==384);
    physicalLeft=physicalRight=shiftDown=false;
    begin();
    CURSORINFO ci{sizeof(ci)};ci.ptScreenPos={790,600};
    POINT point{};
    REQUIRE(pointing(w,ci,point) && point.x==320 && point.y==270);
    const auto hardware=deliver(0,4,-3);
    REQUIRE(!hardware.lLastX && !hardware.lLastY && aiming() && releaseQueued);
    cursorPos={600,210};
    REQUIRE(pointing(w,ci,point) && point.x==790 && point.y==600);
    auto end=drain();
    REQUIRE(end.size()==1 && end[0].message==WM_LBUTTONUP && !orbitWindow);
    previousPosition=mockPosition;
    REQUIRE(!restorePosition(610,500) && passedThrough==1);
    focus=nullptr;
    REQUIRE(!restorePosition(320,270) && passedThrough==2);
    focus=w; cursorPos={2220,1100};
    REQUIRE(!restorePosition(320,270) && passedThrough==3);
    cursorPos={600,210};
    REQUIRE(restorePosition(320,270) && passedThrough==3 && keptPoints==1);
    REQUIRE(!restorePosition(320,270) && passedThrough==4);
    REQUIRE(pointing(w,ci,point) && point.x==790 && point.y==600);
    const auto stale=deliver(ULONG(tag),0,0);
    REQUIRE(!stale.lLastX && !stale.lLastY && !orbit(w,2,2,true));
    focus=nullptr;
    REQUIRE(!pointing(w,ci,point));
    focus=w;aimUntil=0;
    begin();
    physicalLeft=true; // poll sees the later press before the queue
    RAWINPUT tablet{};
    tablet.header.dwType=RIM_TYPEMOUSE;tablet.header.dwSize=sizeof(tablet);tablet.header.wParam=RIM_INPUT;
    tablet.data.mouse.usFlags=MOUSE_MOVE_ABSOLUTE|MOUSE_VIRTUAL_DESKTOP;
    tablet.data.mouse.lLastX=34316;tablet.data.mouse.lLastY=17305;
    UINT bytes=sizeof(tablet);
    REQUIRE(readMouse(nullptr,RID_INPUT,&tablet,&bytes,sizeof(RAWINPUTHEADER))==sizeof(tablet));
    REQUIRE(!tablet.data.mouse.usFlags && !tablet.data.mouse.lLastX && !tablet.data.mouse.lLastY);
    cursorPos={874,319};
    REQUIRE(releaseQueued && aiming() && drain().size()==1);
    REQUIRE(restorePosition(600,210) && keptPoints==2);
    physicalLeft=false;
    aimUntil=0;
    begin();
    REQUIRE(PostMessageW(w,WM_MOUSEWHEEL,MAKEWPARAM(0,120),MAKELPARAM(322,272)));
    end=drain();
    REQUIRE(end.size()==2 && end[0].message==WM_LBUTTONUP && end[1].message==WM_MOUSEWHEEL);
    REQUIRE(HIWORD(end[1].wParam)==120 && end[1].lParam==MAKELPARAM(322,272));
    REQUIRE(!orbitWindow && manualRecent());
    // The raw transition can precede, race or follow the corresponding
    // window message. The transient fake up must precede the true down.
    for(unsigned i=0;i<128;++i) {
        const bool left=i&1;
        physicalLeft=physicalRight=hide=false;aimUntil=0;
        begin();
        const UINT press=left?WM_LBUTTONDOWN:WM_RBUTTONDOWN,upMessage=left?WM_LBUTTONUP:WM_RBUTTONUP;
        const WPARAM key=left?MK_LBUTTON:MK_RBUTTON;
        const USHORT flag=left?RI_MOUSE_LEFT_BUTTON_DOWN:RI_MOUSE_RIGHT_BUTTON_DOWN;
        if(i&2) REQUIRE(PostMessageW(w,press,key,MAKELPARAM(101,205)));
        const auto rawPress=deliver(0,0,0,flag);
        REQUIRE(rawPress.usButtonFlags==flag && manualRecent() && releaseQueued);
        REQUIRE(!deliver(ULONG(tag),0,0).lLastX);
        physicalLeft=left;physicalRight=!left;
        if(!(i&2)) REQUIRE(PostMessageW(w,press,key,MAKELPARAM(101,205)));
        const auto pressQueue=drain();
        REQUIRE(pressQueue.size()==2 && pressQueue[0].message==WM_LBUTTONUP && pressQueue[1].message==press);
        REQUIRE(pressQueue[1].lParam==MAKELPARAM(101,205));
        auto delta=deliver(0,35,-15);
        REQUIRE(delta.lLastX==35 && !delta.lLastY && turning());
        if(i&4) lastDragMotion=GetTickCount64()-100;
        REQUIRE(PostMessageW(w,upMessage,0,MAKELPARAM(136,190)));
        const auto releaseQueue=drain();
        REQUIRE(releaseQueue.size()==1 && releaseQueue[0].message==upMessage);
        physicalLeft=physicalRight=false;
        REQUIRE(!orbitWindow && !releaseQueued && !manualDrag && !pendingMouse.first.hwnd);
        if(i&4) REQUIRE(!turning());
    }
    std::puts("PASS: 128 interleaved raw and window presses on both buttons, one ordered release and no retained movement.");
    worldPointer=true;
    for(unsigned pass=0;pass<2;++pass) {
        cursorPos={133,145};
        begin();
        const auto old=sharedMoves.load();
        for(int k=0;k<512;++k) {
            cursorPos={133+k,145+k/2};
            const auto motion=deliver(0,3,2);
            REQUIRE(!motion.lLastX && !motion.lLastY);
            REQUIRE(orbitWindow.load()==w && !releaseQueued && !aiming());
            CURSORINFO f{sizeof(f)};f.ptScreenPos=cursorPos;
            REQUIRE(pointing(w,f,point) && point.x==cursorPos.x && point.y==cursorPos.y);
            if(k%8==2) {
                REQUIRE(orbit(w,7,-6,false));
                const auto reply=deliver(ULONG(tag),0,0);
                REQUIRE(reply.lLastX==7 && reply.lLastY==-6);
            }
        }
        REQUIRE(sharedMoves==old+512);
        const UINT down=pass?WM_LBUTTONDOWN:WM_RBUTTONDOWN,up=pass?WM_LBUTTONUP:WM_RBUTTONUP;
        physicalLeft=pass!=0;physicalRight=!physicalLeft;
        const WPARAM key=pass?MK_LBUTTON:MK_RBUTTON;
        const LPARAM loc=MAKELPARAM(cursorPos.x-25,cursorPos.y-37);
        REQUIRE(PostMessageW(w,down,key,loc));
        const auto press=drain();
        REQUIRE(press.size()==2 && press[0].message==WM_LBUTTONUP && press[1].message==down && press[1].lParam==loc);
        REQUIRE(restorePosition(133,145));
        const auto drag=deliver(0,9,4);
        REQUIRE(drag.lLastX==9 && drag.lLastY==0);
        REQUIRE(PostMessageW(w,up,0,loc));
        REQUIRE(drain().size()==1);
        physicalLeft=physicalRight=false;
        for(int j=0;j<120;++j) {
            const auto postRelease=deliver(0,3,1);
            REQUIRE(postRelease.lLastX==3 && postRelease.lLastY==1 && !aiming());
        }
    }
    for(bool left:{false,true}) {
        cursorPos={665,407};
        const auto loc=MAKELPARAM(640,370);
        const auto mapped=MAKELPARAM(vr::PointerField::pixel(640,1280,.117f),
                                     vr::PointerField::pixel(370,743,-.143f));
        const auto button=left?WM_LBUTTONDOWN:WM_RBUTTONDOWN;
        const auto up=left?WM_LBUTTONUP:WM_RBUTTONUP;
        begin();
        submitField({.117f,-.143f});
        physicalLeft=left;physicalRight=!left;
        REQUIRE(PostMessageW(w,button,left?MK_LBUTTON:MK_RBUTTON,loc));
        const auto down=drain();
        REQUIRE(down.size()==3 && down[0].message==WM_LBUTTONUP);
        REQUIRE(down[1].message==WM_MOUSEMOVE && down[1].wParam==0 && down[1].lParam==mapped);
        REQUIRE(down.back().message==UINT(button) && down.back().lParam==loc);
        REQUIRE(PostMessageW(w,up,0,loc));
        auto clicks=drain();
        REQUIRE(clicks.size()==1 && clicks[0].lParam==loc);
        physicalLeft=physicalRight=false;
        MSG msg{w,WM_MOUSEMOVE,0,loc,37,cursorPos};
        focus=nullptr;
        REQUIRE(!mapHover(w,msg) && msg.lParam==loc);
        focus=w;
        msg.wParam=left?MK_LBUTTON:MK_RBUTTON;
        REQUIRE(!mapHover(w,msg) && msg.lParam==loc);
        msg.wParam=0;
        REQUIRE(mapHover(w,msg) && msg.lParam==mapped);
        REQUIRE(msg.pt.x==cursorPos.x && msg.pt.y==cursorPos.y && msg.time==37);
        msg.lParam=loc;
        fieldThrough=0;
        REQUIRE(!mapHover(w,msg) && msg.lParam==loc);
        clearField();
    }
    hide=physicalLeft=physicalRight=false;
    cursorPos={665,407};
    for(bool left:{true,false}) {
        const auto down=left?WM_LBUTTONDOWN:WM_RBUTTONDOWN;
        const auto up=left?WM_LBUTTONUP:WM_RBUTTONUP;
        const auto dbl=left?WM_LBUTTONDBLCLK:WM_RBUTTONDBLCLK;
        const auto at=MAKELPARAM(640,370);
        const auto key=WPARAM(left?MK_LBUTTON:MK_RBUTTON);
        submitField({-.0625f,.09f});
        const auto expected=MAKELPARAM(560,437);
        REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,at));
        REQUIRE(PostMessageW(w,down,key,at));
        REQUIRE(PostMessageW(w,up,0,at));
        REQUIRE(PostMessageW(w,dbl,key,at));
        REQUIRE(PostMessageW(w,up,0,at));
        const auto stream=drain();
        REQUIRE(stream.size()==5 && stream[0].message==WM_MOUSEMOVE && stream[0].lParam==expected);
        for(int j=1;j<5;++j) REQUIRE(stream[j].lParam==at && stream[j].wParam==((j&1)?key:0));
        REQUIRE(stream[1].message==UINT(down) && stream[2].message==UINT(up) &&
                stream[3].message==UINT(dbl) && stream[4].message==UINT(up));
        clearField();
    }
    // A full angular projection is published once. Move from one
    // physical edge to the other between frames. The first button
    // gets its own hover, with the raw button and screen point intact.
    for(bool right:{false,true}) {
        vr::PointerProjection projector{};
        projector.bounds={1.2f,1.15f,1.1f,1.15f};
        projector.game={1,.6f};projector.desk={.6f,.45f};
        projector.inverseMetres=.05f;
        for(int k:{0,4,8}) projector.head.rotation[k]=projector.seat.rotation[k]=1;
        lastOrbitEnd=0;physicalButtons=0;manualDrag=false;turnUntil=0;
        const auto prev=MAKELPARAM(right?0:1279,371);
        const auto pos=MAKELPARAM(right?1279:0,371);
        submitField({0,0,right?0.f:1.f,.5f},projector);
        REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,prev));
        const auto old=drain();
        REQUIRE(old.size()==1 && old[0].lParam==MAKELPARAM(right?256:1023,371));
        REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,pos));
        REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,pos));
        const auto events=drain();
        REQUIRE(events.size()==3 && events[0].message==WM_MOUSEMOVE &&
                events[0].lParam==MAKELPARAM(right?1023:256,371));
        REQUIRE(events[1].message==WM_LBUTTONDOWN && events[1].lParam==pos &&
                events[2].message==WM_LBUTTONUP && events[2].lParam==pos);
        clearField();
    }
    // An XR pair can move the seat between the last free motion and
    // button down. Use its exact projection with the game camera that
    // owns the window. Never update the actual press coordinates.
    {
        using namespace vr;
        const auto pos=MAKELPARAM(640,371);
        const float feet[]{0,0,0},old[]{0,2,-6},now[]{1,2,-6};
        auto camera=PointerView::direction(0,0).head;
        std::copy_n(old,3,camera.position);
        const HeadPoseSample pose{true,GetTickCount64(),5};
        const auto initialRig=PointerRig::locate(pose,{}, {},0,old,feet,false,29);
        const auto moved=PointerRig::locate(pose,{}, {},0,now,feet,false,29);
        const auto origin=initialRig.projection(camera,{1,.75f},.25f);
        const auto request=PointerInput::bind({{},origin},camera,initialRig);
        pointerRig.store(initialRig);
        submitPointer(request);
        REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,pos));
        const auto previous=drain();
        REQUIRE(previous.size()==1 && previous[0].lParam==pos);
        pointerRig.store(moved);
        REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,pos));
        REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,pos));
        const auto events=drain();
        const auto p=moved.projection(camera,{1,.75f},.25f);
        const auto tip=p.contact(640.5f/1280,.5f);
        REQUIRE(tip.x>.62f && events.size()==3 && events[0].message==WM_MOUSEMOVE &&
                events[0].lParam==MAKELPARAM(int(tip.x*1280),int(tip.y*743)));
        REQUIRE(events[1].message==WM_LBUTTONDOWN && events[1].lParam==pos &&
                events[2].message==WM_LBUTTONUP && events[2].lParam==pos);
        // A real HUD target has a different coordinate system. A new
        // XR pose between hover and press must not pull it onto the
        // newly exposed world behind it. Test unequal UI/client grids.
        auto ui=std::make_shared<HudFrame>();
        ui->width=640;ui->height=360;ui->generation=initialRig.generation;
        ui->time=GetTickCount64();ui->lens={1,.75f};
        ui->coverage.resize(160*90);
        ui->coverage[45*160+80]=16;
        ui->coverage[84*160+80]=16;
        ui->skills=SkillArea::fallback(640,360);
        submitPointer(request,ui);
        REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,pos));
        REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,pos));
        const auto clicked=drain();
        REQUIRE(clicked.size()==3 && clicked[0].message==WM_MOUSEMOVE && clicked[0].lParam==pos);
        REQUIRE(clicked[1].message==WM_LBUTTONDOWN && clicked[1].lParam==pos &&
                clicked[2].message==WM_LBUTTONUP && clicked[2].lParam==pos);
        // While an input button is in the Windows queue the physical
        // button poll may already say up. The game's camera-origin
        // cursor is neither a new click nor user motion. Simulate a
        // press, polling gap, button up, then fresh physical motion.
        {
            const POINT saved=cursorPos;
            const auto keep=orbitCursor.load();
            const auto last=lastHover.load();
            const auto pass=passedThrough,kept=keptPoints.load();
            lastOrbitEnd=0;manualDrag=false;physicalButtons=0;
            hide=false;physicalRight=false;
            previousPosition=mockPosition;
            unsigned displaced=0,restores=0;
            for(unsigned i=0;i!=64;++i) {
                const auto originPixel=i&1?POINT{91,88}:POINT{1188,696};
                physicalLeft=true;
                cursorPos={665,408};
                orbitCursor=originPixel;
                retainUntil=GetTickCount64()+90;
                ui->time=GetTickCount64();
                submitPointer(request,ui);
                REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,pos));
                const auto before=drain();
                REQUIRE(!before.empty() && before.back().message==WM_LBUTTONDOWN &&
                        before.back().lParam==pos);
                CURSORINFO wrongCursor{sizeof(CURSORINFO),i&2?CURSOR_SHOWING:0u,nullptr,originPixel};
                auto here=[&]{
                    POINT where{};
                    return pointing(w,wrongCursor,where) && where.x==cursorPos.x && where.y==cursorPos.y;
                };
                if(!here())++displaced;
                if(i&4) {
                    submitPointer(request);
                    MSG same{w,WM_MOUSEMOVE,0,pos},other{w,WM_MOUSEMOVE,0,MAKELPARAM(652,371)};
                    REQUIRE(mapHover(w,same) && same.lParam==pos);
                    REQUIRE(mapHover(w,other) && other.lParam!=MAKELPARAM(652,371));
                    REQUIRE(pointerRoute(request,640.5f/1280,.5f,1280,743,GetTickCount64(),
                                         clickAnchor.load())==PointerRoute::Panel);
                }
                physicalLeft=false; // up pending, not delivered yet
                if(!here())++displaced;
                for(int retry=0;retry<2;retry++)
                    if(restorePosition(originPixel.x,originPixel.y))++restores;
                REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,pos));
                auto after=drain();
                REQUIRE(!after.empty() && after.back().message==WM_LBUTTONUP && after.back().lParam==pos);
                if(!here())++displaced;
                // A single real count, a new target or a loss of focus
                // always ends protection. Do not add a mouse dead zone.
                deliver(0,i&1?1:-1,0);
                CURSORINFO fresh{sizeof(CURSORINFO),CURSOR_SHOWING,nullptr,{cursorPos.x+1,cursorPos.y}};
                POINT where{};
                REQUIRE(pointing(w,fresh,where) && where.x==fresh.ptScreenPos.x && where.y==fresh.ptScreenPos.y);
            }
            std::printf("64 panel clicks, %u/192 displaced samples, %u/128 stale restores caught.\n",displaced,restores);
            REQUIRE(!displaced && restores==128);
            cursorPos=saved;orbitCursor=keep;lastHover=last;
            passedThrough=pass;keptPoints=kept;retainUntil=0;
        }
        // Polling can see a camera recenter before, during or well after
        // a click. A stalled presenter must never turn it into hand travel.
        // Model both SetCursorPos requests and an already displaced OS
        // sample. Neither fixture touches the actual desktop.
        {
            const POINT saved=cursorPos,keep=orbitCursor.load(),last=lastHover.load();
            const auto pass=passedThrough,kept=keptPoints.load();
            previousPosition=mockPosition;
            unsigned displaced=0,restores=0,wrongNext=0;
            for(unsigned i=0;i!=96;++i) {
                clearField();manualDrag=false;physicalButtons=0;lastOrbitEnd=0;
                turnUntil=retainUntil=0;
                physicalRight=physicalLeft=hide=false;
                cursorPos={665,408};
                const POINT wrong=(i%3)==0?POINT{78,140}:(i%3)==1?POINT{1233,708}:POINT{324,594};
                orbitCursor=i%3==0?wrong:POINT{99,125};
                ui->time=GetTickCount64();
                submitPointer(request,ui);
                physicalLeft=true;
                deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_DOWN);
                REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,pos));
                const auto before=drain();
                REQUIRE(!before.empty() && before.back().message==WM_LBUTTONDOWN &&
                        before.back().lParam==pos);
                physicalLeft=false;
                deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_UP);
                REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,pos));
                auto after=drain();
                REQUIRE(!after.empty() && after.back().message==WM_LBUTTONUP && after.back().lParam==pos);
                auto expired=clickAnchor.load();
                expired.through=GetTickCount64()-1;
                clickAnchor=expired;
                if(i&1)orbitWindow=w; // the next automatic camera step
                for(int retry=0;retry!=2;retry++)
                    if(restorePosition(wrong.x,wrong.y))++restores;
                // A late sample can already be at the camera's position
                // even if a later reset request was intercepted.
                cursorPos=wrong;
                CURSORINFO warpedOs{sizeof(CURSORINFO),CURSOR_SHOWING,nullptr,wrong};
                POINT picked{};
                if(!pointing(w,warpedOs,picked) || picked.x!=665 || picked.y!=408) ++displaced;
                orbitWindow=nullptr;
                REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,MAKELPARAM(wrong.x-25,wrong.y-37)));
                drain();
                if(!pointing(w,warpedOs,picked) || picked.x!=665 || picked.y!=408) ++displaced;
                const int step=(i&2)?1:-1;
                cursorPos.x+=step;
                deliver(0,step,0);
                warpedOs.ptScreenPos=cursorPos;
                if(!pointing(w,warpedOs,picked) || picked.x!=665+step || picked.y!=408)++wrongNext;
            }
            std::printf("96 delayed restores: %u/192 displaced, %u/192 prevented, %u/96 first counts lost.\n",
                        displaced,restores,wrongNext);
            REQUIRE(!displaced && restores==192 && !wrongNext);
            clearField();cursorPos=saved;orbitCursor=keep;lastHover=last;
            passedThrough=pass;keptPoints=kept;retainUntil=0;
        }
        // Real raw packets, window events and XR polling are independent.
        // Exercise the actual hand coordinates for both subsequent clicks
        // and deliberate steering, including raw input arriving first.
        {
            const auto saved=cursorPos;
            const auto pass=passedThrough,kept=keptPoints.load();
            previousPosition=mockPosition;
            const POINT real{665,408},reset{1188,694};
            const auto wrong=MAKELPARAM(reset.x-25,reset.y-37);
            auto button=[&](UINT message,WPARAM keys,LPARAM position,LPARAM expected){
                REQUIRE(PostMessageW(w,message,keys,position));
                const auto events=drain();
                REQUIRE(!events.empty() && events.back().message==message && events.back().lParam==expected);
            };
            auto pointAt=[&](POINT screen,POINT expected){
                CURSORINFO os{sizeof(CURSORINFO),CURSOR_SHOWING,nullptr,screen};
                POINT selected{};
                const bool found=pointing(w,os,selected);
                if(!found || selected.x!=expected.x || selected.y!=expected.y)
                    std::fprintf(stderr,"Expected %ld %ld, got %ld %ld, registered %d, click %d.\n",
                        expected.x,expected.y,selected.x,selected.y,int(hand.engaged()),int(clickAnchor.load().released));
                REQUIRE(found && selected.x==expected.x && selected.y==expected.y);
            };
            for(unsigned mode=0;mode<32;++mode) {
                clearField();physicalButtons=pressKeys=0;manualDrag=hide=physicalRight=false;
                turnUntil=retainUntil=lastOrbitEnd=0;
                ui->time=GetTickCount64();
                auto visible=request;
                visible.original.field.sourceX=640.5f/1280;
                visible.original.field.sourceY=371.5f/743;
                visible.travel=hand.travel.load();
                submitPointer(visible,ui);
                if(mode&16)clearField(true); // late source before down
                physicalLeft=true;
                cursorPos=real;
                if(mode&1) {
                    button(WM_LBUTTONDOWN,MK_LBUTTON,pos,pos);
                    deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_DOWN);
                } else {
                    deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_DOWN);
                    cursorPos=reset;
                    pointAt(reset,real);
                    button(WM_LBUTTONDOWN,MK_LBUTTON,wrong,pos);
                }
                cursorPos=reset;
                if(mode&2)deliver(0,1,-1);
                if(mode&4)clearField(true); // missed projection deadline
                if(mode&8)deliver(ULONG(tag),0,0);
                REQUIRE(hand.engaged() && restorePosition(reset.x,reset.y));
                REQUIRE(PostMessageW(w,WM_MOUSEMOVE,MK_LBUTTON,wrong));
                drain();
                REQUIRE(!manualDrag);
                pointAt(reset,real);
                physicalLeft=false;
                deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_UP);
                button(WM_LBUTTONUP,0,wrong,pos);
                submitPointer(visible,ui);
                if(mode&16){
                    // A fast second click at that UI position is still
                    // the same control. A camera warp is not a drag.
                    physicalLeft=true;
                    deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_DOWN);
                    button(WM_LBUTTONDBLCLK,MK_LBUTTON,wrong,pos);
                    physicalLeft=false;
                    deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_UP);
                    button(WM_LBUTTONUP,0,wrong,pos);
                }
                pointAt(reset,real);
                switch(mode%8) {
                case 0:
                    cursorPos={real.x+2,real.y};
                    deliver(0,1,0);
                    pointAt(cursorPos,cursorPos);
                    break;
                case 1:
                    deliver(0,0,0,0,0,MOUSE_MOVE_ABSOLUTE);
                    pointAt(reset,reset);
                    break;
                case 2:
                    ++visible.epoch;submitPointer(visible);
                    pointAt(reset,reset);
                    break;
                case 3:
                    ++visible.generation;submitPointer(visible);
                    pointAt(reset,reset);
                    break;
                case 4:
                    focus=nullptr;
                    REQUIRE(!restorePosition(reset.x,reset.y));
                    SendMessageW(w,WM_KILLFOCUS,0,0);
                    drain();focus=w;
                    pointAt(reset,reset);
                    break;
                case 5:
                    physicalLeft=true;
                    deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_DOWN);
                    button(WM_LBUTTONDOWN,MK_LBUTTON,wrong,pos);
                    hide=true;
                    for(int i=0;i<4;++i)deliver(0,1,0);
                    REQUIRE(manualDrag && !hand.engaged());
                    physicalLeft=hide=false;
                    deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_UP);
                    button(WM_LBUTTONUP,0,wrong,wrong);
                    break;
                case 6:
                    deliver(0,0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
                    REQUIRE(!hand.engaged());
                    break;
                case 7:
                    clearField();
                    REQUIRE(!restorePosition(reset.x,reset.y));
                    pointAt(reset,reset);
                    break;
                }
                REQUIRE(!hand.engaged());
            }
            // Only complete right taps may retain their original menu
            // position. A right drag still belongs to the grip.
            for(bool rawFirst:{true,false}) {
                clearField();turnUntil=manualUntil=aimUntil=0;
                physicalButtons=0;physicalLeft=physicalRight=hide=manualDrag=false;
                enableFor(w);cursorPos=real;
                submitPointer(request,ui);
                grip.allow(true);physicalRight=true;
                if(rawFirst)deliver(0,0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
                REQUIRE(PostMessageW(w,WM_RBUTTONDOWN,MK_RBUTTON,pos));
                REQUIRE(drain().empty() && grip.owns(w));
                if(!rawFirst)deliver(0,0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
                cursorPos=reset;physicalRight=false;
                deliver(0,0,0,RI_MOUSE_RIGHT_BUTTON_UP);
                REQUIRE(PostMessageW(w,WM_RBUTTONUP,0,wrong));
                const auto menu=drain();
                // Its own hover first, like a left tap.
                REQUIRE(menu.size()==3 && menu[0].message==WM_MOUSEMOVE && !menu[0].wParam &&
                        menu[0].lParam==pos && menu[1].message==WM_RBUTTONDOWN &&
                        menu[2].message==WM_RBUTTONUP && menu[1].lParam==pos && menu[2].lParam==pos);
                REQUIRE(!grip.owns(w) && hand.engaged());
                pointAt(reset,real);
                grip.allow(false);
            }
            clearField();cursorPos=saved;passedThrough=pass;keptPoints=kept;
            std::puts("PASS: both orders of raw right taps preserved the menu point.");
            std::puts("PASS: 32 press sequences with recentering, lost frames, repeats, first motion and drag takeover.");
        }
        // A jump from the skill bar to the ground has a depth
        // measurement in flight. Update the hover before the original
        // press reaches the game. Never follow an unrelated pixel,
        // a new panel, a map change or a recentered pose.
        for(unsigned variant=0;variant<7;variant++){
            lastOrbitEnd=GetTickCount64();
            pickFrame(w,GetTickCount64());
            auto fresh=request;
            pointerRig.store(initialRig);
            submitPointer(request,variant==4?ui:nullptr);
            REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,pos));
            if(variant!=6)REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,pos));
            const auto held=drain();
            REQUIRE(tap.live(w,GetTickCount64()) && held.size()==(variant==6?1u:2u) && tap.pick==pos);
            pointerRig.store(moved);
            fresh.original.field={0,0,variant==1?.62f:640.5f/1280,.5f};
            if(variant==3)++fresh.epoch;
            submitPointer(fresh,variant==2?ui:nullptr);
            if(variant<5) followTip(w);
            auto updated=drain();
            if(!variant) {
                REQUIRE(updated.size()==1 && updated[0].message==WM_MOUSEMOVE &&
                        updated[0].lParam==events[0].lParam && updated[0].lParam==tap.pick);
            }else REQUIRE(updated.empty() && tap.pick==pos);
            lastOrbitEnd=GetTickCount64()-64;
            tap.due=GetTickCount64()-1;pickDue=tap.due;
            pickFrame(w,GetTickCount64());
            const auto sent=drain();
            const size_t buttonAt=variant>=5 ? 1 : 0;
            REQUIRE(sent.size()==buttonAt+(variant==6?1:2));
            if(buttonAt)REQUIRE(sent[0].message==WM_MOUSEMOVE && sent[0].lParam==events[0].lParam);
            REQUIRE(sent[buttonAt].message==WM_LBUTTONDOWN && sent[buttonAt].lParam==pos);
            if(variant!=6){
                REQUIRE(sent[buttonAt+1].message==WM_LBUTTONUP && sent[buttonAt+1].lParam==pos);
            } else {
                REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,pos));
                const auto released=drain();
                REQUIRE(released.size()==1 && released[0].message==WM_LBUTTONUP && released[0].lParam==pos);
            }
            REQUIRE(!pendingMouse.first.hwnd && !pendingMouse.second.hwnd && !pickDue);
        }
        lastOrbitEnd=0;
        submitPointer(request,ui);
        const auto skill=MAKELPARAM(640,695);
        MSG onBar{w,WM_MOUSEMOVE,0,skill};
        REQUIRE(mapHover(w,onBar) && onBar.lParam==skill);
        const auto outside=MAKELPARAM(625,695);
        MSG inWorld{w,WM_MOUSEMOVE,0,outside};
        REQUIRE(mapHover(w,inWorld) && inWorld.lParam!=outside);
        auto oldUI=std::make_shared<HudFrame>(*ui);
        ++oldUI->generation;
        submitPointer(request,oldUI);
        REQUIRE(mapHover(w,onBar) && onBar.lParam!=skill);
        pointerRig.store({});
        // No current pose. Raw inventory slots must still win while
        // projection of world coordinates is unavailable.
        auto slots=std::make_shared<HudFrame>(*ui);
        for(int i=-5;i<=5;++i)for(int j=-5;j<=5;++j)
            slots->coverage[(45+j)*160+80+i]=(std::max(std::abs(i),std::abs(j))>2)?0x50:0;
        submitPointer(request,slots);
        MSG onSlot{w,WM_MOUSEMOVE,0,pos};
        REQUIRE(mapHover(w,onSlot) && onSlot.lParam==pos);
        submitPointer(request,oldUI);
        MSG expiredMove{w,WM_MOUSEMOVE,0,pos};
        REQUIRE(!mapHover(w,expiredMove) && expiredMove.lParam==pos);
        clearField();
    }
    {
        // Keep a keyboard ground skill aligned when the headset moves
        // between physical mouse events. Exercise the real message hook.
        const POINT saved=cursorPos;
        const auto inputsBefore=inputs;
        cursorPos={640,370};
        REQUIRE(ClientToScreen(w,&cursorPos));
        lastOrbitEnd=0;
        physicalButtons=0;
        manualDrag=false;
        turnUntil=0;
        hide=physicalLeft=physicalRight=false;
        auto poll=[&](){followTip(w);return drain();};
        auto hover=[&](int x,int y){
            auto got=poll();
            REQUIRE(got.size()==1 && got[0].message==WM_MOUSEMOVE);
            REQUIRE(got[0].lParam==MAKELPARAM(x,y) && got[0].pt.x==cursorPos.x &&
                    got[0].pt.y==cursorPos.y && !got[0].wParam);
        };
        clearField();
        REQUIRE(poll().empty());
        submitField({-.0625f,0});hover(560,370);
        REQUIRE(poll().empty());
        submitField({-.04f,0});followTip(w);
        submitField({.0625f,0});followTip(w);
        hover(720,370);
        REQUIRE(poll().empty());
        submitField({0,0});
        followTip(w);physicalLeft=true;
        REQUIRE(drain().empty());physicalLeft=false;
        followTip(w);physicalRight=true;
        REQUIRE(drain().empty());physicalRight=false;
        followTip(w);hide=true;REQUIRE(drain().empty());hide=false;
        followTip(w);focus=nullptr;REQUIRE(drain().empty());focus=w;
        followTip(w);physicalButtons=MK_LBUTTON;
        REQUIRE(drain().empty());physicalButtons=0;
        followTip(w);pickDue=GetTickCount64()+50;
        REQUIRE(drain().empty());pickDue=0;
        followTip(w);clearField();
        REQUIRE(drain().empty());
        submitField({0,0});
        hover(640,370);
        REQUIRE(!hoverPending && inputsBefore==inputs);
        // Keep GW2's absolute hover current through our own hidden
        // orbit. The head packet survives and no extra drag is sent.
        begin();
        const auto motion=ULONG(tag);
        const auto steering=inputs;
        submitField({-.0625f,0});
        hover(560,370);
        REQUIRE(orbitWindow==w && !releaseQueued && poll().empty());
        const auto delta=deliver(motion,0,0);
        REQUIRE(delta.lLastX==3 && delta.lLastY==2);
        submitField({.0625f,0});
        hide=false;
        REQUIRE(poll().empty());
        hide=true;
        followTip(w);physicalRight=true;
        REQUIRE(drain().empty());physicalRight=false;
        hover(720,370);
        REQUIRE(!hoverPending && inputs==steering);
        clearField();
        endOrbit();drain();hide=false;
        cursorPos=saved;
        clearField();
    }
    // The mouse hasn't moved since the last visible hover, but a head
    // turn changed the corresponding GW2 pixel. Refresh it before the
    // original press without changing either physical button record.
    {
        const auto at=MAKELPARAM(640,370);
        lastOrbitEnd=0;
        physicalButtons=0;
        manualDrag=false;
        turnUntil=0;
        submitField({-.0625f,0});
        REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,at));
        const auto old=drain();
        REQUIRE(old.size()==1 && old[0].lParam==MAKELPARAM(560,370));
        submitField({.0625f,0});
        REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,at));
        REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,at));
        const auto events=drain();
        REQUIRE(events.size()==3 && events[0].message==WM_MOUSEMOVE &&
                events[0].wParam==0 && events[0].lParam==MAKELPARAM(720,370));
        REQUIRE(events[1].message==WM_LBUTTONDOWN && events[1].lParam==at &&
                events[2].message==WM_LBUTTONUP && events[2].lParam==at && !pendingMouse.holding(w));
        clearField();
    }
    // A real press can arrive in the short gap between ending the head
    // orbit and a new source frame. Keep the most recent valid map even if
    // the last pick tick is already too old to defer a tap. A modifier or
    // a second press must not send an old hover to a different target.
    {
        constexpr auto pos=MAKELPARAM(640,370);
        unsigned staleHovers=0,wrong=0,unexpected=0,cases=0;
        for(const UINT down:{UINT(WM_LBUTTONDOWN),UINT(WM_LBUTTONDBLCLK)})
        for(const WPARAM mods:{WPARAM(0),WPARAM(MK_SHIFT),WPARAM(MK_CONTROL),WPARAM(MK_SHIFT|MK_CONTROL)})
        for(int phase=0;phase<3;++phase) {
            enableFor(w);
            physicalLeft=physicalRight=hide=false;
            manualDrag=false;turnUntil=manualUntil=0;
            clearField();tap.clear();pendingMouse.clear();
            REQUIRE(drain().empty());
            const auto now=GetTickCount64();
            lastPickFrame=phase==1 ? now-78:now;
            lastOrbitEnd=phase ? now:0;
            submitField({-.25f,0});
            REQUIRE(PostMessageW(w,WM_MOUSEMOVE,mods,pos));
            const auto old=drain();
            REQUIRE(old.size()==1 && old[0].lParam==MAKELPARAM(320,370));
            // A new render sample changed the mapped hover while the
            // physical device was stationary. The prior hover is wrong.
            submitField({.25f,0});
            physicalLeft=true;
            REQUIRE(PostMessageW(w,down,MK_LBUTTON|mods,pos));
            const auto stream=drain();
            const bool wait=phase==2 && down==WM_LBUTTONDOWN && !mods;
            if(stream.empty() || stream[0].message!=WM_MOUSEMOVE ||
               stream[0].wParam!=mods || stream[0].lParam!=MAKELPARAM(960,370)) ++staleHovers;
            POINT held{};
            CURSORINFO covered{sizeof(CURSORINFO),CURSOR_SHOWING,nullptr,{345,407}};
            if(!pointing(w,covered,held) || held.x!=665 || held.y!=407) ++wrong;
            auto native=[&](const MSG& m) {
                return m.message==down && m.wParam==(MK_LBUTTON|mods) && m.lParam==pos;
            };
            if(wait ? (stream.size()!=1 || !tap.down.hwnd) : (stream.empty() || !native(stream.back()))) ++unexpected;
            physicalLeft=false;
            REQUIRE(PostMessageW(w,WM_LBUTTONUP,mods,pos));
            auto finish=drain();
            if(wait && tap.down.hwnd) {
                tap.due=GetTickCount64()-1;pickDue=tap.due;
                pickFrame(w,GetTickCount64());
                finish=drain();
                REQUIRE(finish.size()==2 && native(finish[0]));
            } else REQUIRE(finish.size()==1);
            REQUIRE(finish.back().message==WM_LBUTTONUP && finish.back().wParam==mods &&
                    finish.back().lParam==pos && !pendingMouse.first.hwnd && !tap.down.hwnd);
            ++cases;
        }
        std::printf("Press phases %u, stale hovers %u, displaced tips %u, unexpected buttons %u.\n",
                    cases,staleHovers,wrong,unexpected);
        REQUIRE(!staleHovers && !wrong && !unexpected);
        clearField();lastPickFrame=lastOrbitEnd=0;
    }
    // During a long Present the old map can expire briefly. GW2
    // receives the raw position during the gap. The returning field
    // can be exactly the same as the last *mapped* hover. Its effect
    // must still be sent to GW2 before the next physical click.
    {
        enableFor(w);
        const auto pos=MAKELPARAM(640,370),targetPos=MAKELPARAM(960,370);
        submitField({.25f,0});
        REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,pos));
        const auto valid=drain();
        REQUIRE(valid.size()==1 && valid[0].lParam==targetPos);
        fieldThrough=0;
        REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,pos));
        const auto gap=drain();
        REQUIRE(gap.size()==1 && gap[0].lParam==pos);
        submitField({.25f,0});
        REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,pos));
        REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,pos));
        const auto back=drain();
        REQUIRE(back.size()==3 && back[0].message==WM_MOUSEMOVE && back[0].lParam==targetPos);
        REQUIRE(back[1].message==WM_LBUTTONDOWN && back[1].lParam==pos &&
                back[2].message==WM_LBUTTONUP && back[2].lParam==pos);
        clearField();
    }
    // The first X movement may be packaged with the raw left button,
    // before its queued window down. Mirror it into the shared desk
    // turn once, only after genuine drag + capture, never into a tap.
    {
        const auto oldLevel=level.load();
        level=true;worldPointer=true;physicalButtons=0;
        tiltRoute.set(vr::Mode::Fixed,50,vr::ElevationRoute::Steered);
        pitchCounts.enable(true);
        int dropped=0;
        for(unsigned n=0;n<64;++n) {
            physicalLeft=true;physicalRight=hide=false;
            const int dx=(n&1)?-9:9;
            const int early=(n&2)?0:dx;
            if(early) {
                const auto down=deliver(0,early,0,RI_MOUSE_LEFT_BUTTON_DOWN);
                REQUIRE(down.lLastX==early && down.usButtonFlags==RI_MOUSE_LEFT_BUTTON_DOWN);
                REQUIRE(deliver(0,dx,0).lLastX==dx);
            }
            const auto pos=MAKELPARAM(446,319);
            REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,pos));
            drain();
            if(!early) {
                const auto down=deliver(0,dx,0,RI_MOUSE_LEFT_BUTTON_DOWN);
                REQUIRE(down.lLastX==dx && down.usButtonFlags==RI_MOUSE_LEFT_BUTTON_DOWN);
                REQUIRE(deliver(0,dx,0).lLastX==dx);
            }
            int stroke=0;
            REQUIRE(!leftOrbit.read(w,stroke)); // no game capture yet
            if(n&4) {
                hide=true;
                REQUIRE(deliver(0,dx,0).lLastX==dx);
                const auto id=leftOrbit.read(w,stroke);
                if(!id || stroke!=3*dx)++dropped;
                REQUIRE(leftOrbit.read(w,stroke)==id && !stroke);
                const auto up=deliver(0,0,-15);
                REQUIRE(!up.lLastY && pitchCounts.take(GetTickCount64())==-2);
                REQUIRE(pitchCounts.take(GetTickCount64())==0);
            }
            physicalLeft=hide=false;
            deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_UP);
            REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,pos));
            drain();
            REQUIRE(!leftOrbit.read(w,stroke) && !leftOrbit.horizontal && !physicalButtons);
            REQUIRE(!pitchCounts.take(GetTickCount64()));
            manualUntil=turnUntil=0;
        }
        pitchCounts.enable(false);
        tiltRoute.set(vr::Mode::Depth,0,vr::ElevationRoute::Theater);
        level=oldLevel;
        std::printf("32 fast left drags, %d short first strokes. 32 unclaimed taps.\n",dropped);
        REQUIRE(dropped==0);
    }
    HoverOpportunity interval{};
    REQUIRE(interval.begin(5000,true));
    for(unsigned t=5001;t<6050;++t) REQUIRE(!interval.begin(t,true));
    REQUIRE(interval.begin(6200,true));
    REQUIRE(!interval.begin(6400,true));
    REQUIRE(!interval.begin(6800,false));
    REQUIRE(!interval.begin(6801,true));
    REQUIRE(interval.begin(7000,true));
    // End the orbit before a genuine move turns into a click. A
    // window move repeating the down point is not a camera drag,
    // even when the camera cursor is still hidden during release.
    cursorPos={100,107};
    begin();
    submitField({-.0625f,0});
    hoverOpportunity={};
    cursorPos={665,407};
    deliver(0,5,-3);
    REQUIRE(releaseQueued && aiming());
    const auto hover=drain();
    REQUIRE(hover.size()==2 && hover[0].message==WM_LBUTTONUP &&
            hover[1].message==WM_MOUSEMOVE && hover[1].lParam==MAKELPARAM(560,370));
    REQUIRE(restorePosition(100,107));
    physicalLeft=true;
    const auto lower=MAKELPARAM(640,675);
    REQUIRE(PostMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,lower));
    REQUIRE(PostMessageW(w,WM_MOUSEMOVE,MK_LBUTTON,lower));
    const auto still=drain();
    REQUIRE(still.size()==3 && still[0].message==WM_MOUSEMOVE &&
            still[0].lParam==MAKELPARAM(560,675) && !still[0].wParam);
    REQUIRE(still[1].message==WM_LBUTTONDOWN && still[1].lParam==lower && still[1].wParam==MK_LBUTTON);
    REQUIRE(still[2].message==WM_MOUSEMOVE && still[2].lParam==lower && still[2].wParam==MK_LBUTTON);
    REQUIRE(!manualDrag && !turning() && !pendingMouse.holding(w));
    physicalLeft=false;
    REQUIRE(PostMessageW(w,WM_LBUTTONUP,0,lower));
    const auto released=drain();
    REQUIRE(released.size()==1 && released[0].message==WM_LBUTTONUP && released[0].lParam==lower);
    REQUIRE(!turning());
    clearField();
    std::puts("PASS: first real hover gets one input window, zero-distance clicks never steer.");
    // A 1568px move and press at First Haven reached the raw reader
    // first. The old origin was restored between physical down and up.
    for(unsigned i=0;i<256;i++) {
        const bool left=!!(i&1);
        physicalLeft=physicalRight=false;
        cursorPos={100,107};
        begin();
        submitField({-.0625f,0});
        hoverOpportunity.last=GetTickCount64();
        cursorPos={665,407};
        deliver(0,5,-3);
        const UINT down=left?WM_LBUTTONDOWN:WM_RBUTTONDOWN,up=left?WM_LBUTTONUP:WM_RBUTTONUP;
        const auto key=left?MK_LBUTTON:MK_RBUTTON;
        const auto at=MAKELPARAM(640,370);
        if(i&2) deliver(0,0,0,left?RI_MOUSE_LEFT_BUTTON_DOWN:RI_MOUSE_RIGHT_BUTTON_DOWN);
        physicalLeft=left;physicalRight=!left;
        REQUIRE(PostMessageW(w,down,key,at));
        REQUIRE(PostMessageW(w,up,0,at));
        auto stream=drain();
        REQUIRE(stream.size()==4 && stream[0].message==WM_LBUTTONUP);
        REQUIRE(stream[1].message==WM_MOUSEMOVE && stream[1].lParam==MAKELPARAM(560,370));
        REQUIRE(stream[2].message==down && stream[3].message==up);
        REQUIRE(stream[2].lParam==at && stream[3].lParam==at && !pendingMouse.first.hwnd && !pendingMouse.second.hwnd);
        REQUIRE(restorePosition(100,107));
        REQUIRE(!restorePosition(100,107));
        clearField();
    }
    physicalLeft=physicalRight=false;
    std::puts("PASS: 256 live-motion handoff orderings, no old cursor restoration between down and up.");
    std::puts("PASS: only GW2 hover changes, both click origins, releases and double clicks stay physical.");
    // The hardware can report a single count as the button goes down,
    // before GW2 tries to return to the origin of our previous orbit.
    cursorPos={100,107};begin();
    submitField({-.0625f,0});
    hoverOpportunity.last=GetTickCount64();
    cursorPos={665,407};
    deliver(0,5,-3);
    physicalLeft=true;
    CURSORINFO covered{sizeof(CURSORINFO),0,nullptr,cursorPos};
    REQUIRE(pointing(w,covered,point) && point.x==665 && point.y==407);
    deliver(0,0,0,RI_MOUSE_LEFT_BUTTON_DOWN);
    drain();
    MSG shortDown{w,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(640,370),1,cursorPos};
    cameraMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&shortDown));
    // GW2's polled cursor can briefly report the camera's old origin.
    covered.ptScreenPos={100,107};
    for(DWORD flags:{0u,unsigned(CURSOR_SHOWING)}) {
        covered.flags=flags;
        REQUIRE(pointing(w,covered,point) && point.x==665 && point.y==407);
    }
    deliver(0,1,0);
    REQUIRE(restorePosition(100,107));
    REQUIRE(!turning());
    // Real travel can consist entirely of one-count packets.
    deliver(0,1,0);deliver(0,1,0);
    REQUIRE(!turning());
    deliver(0,1,0);
    covered.flags=0;
    REQUIRE(turning() && !pointing(w,covered,point));
    physicalLeft=false;
    MSG shortUp{w,WM_LBUTTONUP,0,MAKELPARAM(640,370),2,cursorPos};
    cameraMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&shortUp));
    drain();tap.clear();clearField();turnUntil=0;
    std::puts("PASS: one count during a press cannot restore the old camera cursor.");
    // The raw down and the final position may arrive together. There
    // is then no standalone move to set movedWhileHidden. Never display
    // the entry point when the physical press has already been released.
    for(int pass=0;pass<4;++pass) {
        cursorPos={100,107};begin();
        submitField({.03f,0});
        cursorPos={1088,708};
        physicalLeft=true;
        covered.ptScreenPos=cursorPos;
        REQUIRE(pointing(w,covered,point) && point.x==1088 && point.y==708);
        if(pass&1) {
            deliver(0,1,1,RI_MOUSE_LEFT_BUTTON_DOWN);
            drain();
        }
        MSG hit{w,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(1063,671),1,cursorPos};
        cameraMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&hit));
        drain();
        if(pass&2) {
            deliver(0,-11,0);
            REQUIRE(turning());
        }
        REQUIRE(restorePosition(100,107));
        physicalLeft=false;
        MSG lift{w,WM_LBUTTONUP,0,MAKELPARAM(1063,671),2,cursorPos};
        cameraMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&lift));
        drain();
        covered.ptScreenPos=cursorPos;
        REQUIRE(pointing(w,covered,point) && point.x==1088 && point.y==708);
        clearField();tap.clear();turnUntil=0;
    }
    // A genuine click held back through the orbit's final hover must
    // reach the host once, even if the OS released it in the same tick.
    for(int pass=0;pass<6;++pass) {
        enableFor(w);worldPointer=true;manualUntil=turnUntil=0;
        physicalButtons=0;manualDrag=false;hide=false;
        submitField({.0625f,0});
        lastOrbitEnd=GetTickCount64()-(pass==1?47:0);
        pickFrame(w,GetTickCount64());
        const auto loc=MAKELPARAM(640,580);
        cursorPos={665,617};
        const auto emit=[&](UINT id,WPARAM state,LPARAM at,POINT pt) {
            MSG m{w,id,state,at,1,pt};
            cameraMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&m));
            return m;
        };
        auto heldPress=emit(WM_LBUTTONDOWN,MK_LBUTTON,loc,cursorPos);
        REQUIRE(heldPress.message==WM_MOUSEMOVE && heldPress.lParam==MAKELPARAM(720,580));
        REQUIRE(!idleMouse() && tap.down.hwnd==w);
        auto repeated=emit(WM_MOUSEMOVE,MK_LBUTTON,loc,cursorPos);
        REQUIRE(repeated.message==WM_MOUSEMOVE && !repeated.wParam && !turning());
        if(!pass) {
            const auto jitter=emit(WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(641,579),{666,616});
            REQUIRE(jitter.message==WM_MOUSEMOVE && !jitter.wParam &&
                    jitter.lParam==MAKELPARAM(720,580) && tap.down.hwnd==w && !turning());
            // The camera can move before the queued release.
            submitField({-.25f,.25f});
        }
        if(pass!=2) {
            auto upResult=emit(WM_LBUTTONUP,0,loc,cursorPos);
            REQUIRE(upResult.message==WM_MOUSEMOVE && tap.up.hwnd==w);
            if(!pass) {
                auto echo=emit(WM_MOUSEMOVE,0,loc,cursorPos);
                REQUIRE(echo.message==WM_MOUSEMOVE && !echo.wParam &&
                        echo.lParam==MAKELPARAM(720,580) && tap.up.hwnd==w);
                REQUIRE(lastHover.load().x==720 && lastHover.load().y==580);
            }
        }
        if(pass==1 || pass==2) {
            // A real drag or a move just after the click is never lost.
            auto next=emit(WM_MOUSEMOVE,pass==2?MK_LBUTTON:0,MAKELPARAM(733,624),{758,661});
            REQUIRE(next.message==WM_LBUTTONDOWN && next.lParam==loc);
            auto follow=drain();
            REQUIRE(follow.size()==(pass==2?1:2) && follow.back().message==WM_MOUSEMOVE);
            if(pass==1) REQUIRE(follow.front().message==WM_LBUTTONUP && follow.front().lParam==loc);
            else {
                REQUIRE(LOWORD(follow[0].lParam)==733 && manualDrag);
                REQUIRE(emit(WM_LBUTTONUP,0,loc,cursorPos).message==WM_LBUTTONUP);
            }
        } else {
            tap.due=GetTickCount64()-1;pickDue=tap.due;
            if(pass==3) focus=nullptr;
            if(pass==4) worldPointer=false;
            if(pass==5) {tap.due-=250;pickDue=tap.due;}
            pickFrame(w,GetTickCount64());
            pickFrame(w,GetTickCount64());
            auto result=drain();
            // Only another window in front may cancel. A lost pointer or a
            // game frame that came too late still owes the player a click.
            if(pass!=3) REQUIRE(result.size()==2 && result[0].message==WM_LBUTTONDOWN &&
                              result[1].message==WM_LBUTTONUP && result[0].lParam==result[1].lParam);
            else REQUIRE(result.empty());
            focus=w;
        }
        REQUIRE(!pickDue && !pendingMouse.first.hwnd);
        tap.clear();clearField();lastPickFrame=0;
    }
    std::puts("PASS: one click across the hover frame, immediate travel, focus change, lost pointer and late frame.");
    begin();cursorPos={1800,1300};
    deliver(0,5,1);
    REQUIRE(releaseQueued && drain().size()==1 && !orbitWindow);
    worldPointer=false;
    std::puts("PASS: 1024 shared pointer updates, HMD motion isolated, both drags, continued aiming and leaving the client.");
    std::puts("PASS: refused only the stale return to the pre-aim pixel, including fast tablet press and focus change.");
    std::puts("PASS: private camera counts, no desktop travel, genuine pointer takeover, wheel and late packets.");
    std::puts("PASS: Left, right and overlapping buttons with and without Shift, 384 raw and 384 cursor moves kept X and blocked Y.");
    // Split right input has no physical button state on the game side.
    // Replay a complete active orbit handoff at the actual message and
    // raw hooks. Left+right must never overlap, even for a short tap.
    static std::vector<MSG> keys;
    grip.send=[](HWND win,UINT m,WPARAM k,LPARAM p)->LRESULT {
        keys.push_back(MSG{win,m,k,p});
        return 0;
    };
    auto push=[&](UINT id,WPARAM key) {
        MSG m{w,id,key,MAKELPARAM(430,223),1,POINT{455,260}};
        cameraMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&m));
        return m;
    };
    cursorPos={455,260};physicalButtons=pressKeys=0;
    aimUntil=0;manualDrag=false;
    for(int pass=0;pass<96;++pass) {
        focus=w;physicalLeft=shiftDown=physicalRight=false;manualUntil=turnUntil=aimUntil=0;
        keys.clear();
        const bool midTurn=pass%2==0;
        hide=false;enableFor(w);
        if(midTurn) begin();
        grip.allow(true);
        physicalRight=true;
        if(midTurn) {
            // Poll and raw input can both beat WM_RBUTTONDOWN. A radio
            // mouse often sends one last unpressed packet at this point.
            REQUIRE(grip.arriving(w) && !grip.confirmed(w));
            push(WM_INPUT,0);
            const auto beforeDown=deliver(0,1,1);
            REQUIRE(!beforeDown.lLastX && idleMouse() && !releaseQueued);
        }
        const auto button=deliver(0,0,0,RI_MOUSE_RIGHT_BUTTON_DOWN);
        REQUIRE(!button.usButtonFlags);
        REQUIRE(push(WM_RBUTTONDOWN,MK_RBUTTON).message==WM_NULL);
        REQUIRE(grip.holding(w) && !grip.confirmed(w) && idleMouse());
        if(pass%6<2) {
            if(midTurn) {
                // A cursor recenter can look like a huge untagged move.
                // No physical counts have arrived during this press.
                MSG recenter{w,WM_MOUSEMOVE,MK_RBUTTON,MAKELPARAM(700,510),1,POINT{725,547}};
                cameraMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&recenter));
                REQUIRE(recenter.message==WM_NULL && !grip.confirmed(w));
            }
            physicalRight=false;
            auto tapUp=push(WM_RBUTTONUP,0);
            const auto pending=drain();
            if(midTurn) REQUIRE(tapUp.message==WM_LBUTTONUP && pending.size()==2 &&
                    pending[0].message==WM_RBUTTONDOWN && pending[1].message==WM_RBUTTONUP);
            else REQUIRE(tapUp.message==WM_RBUTTONDOWN && pending.size()==1 && pending[0].message==WM_RBUTTONUP);
            REQUIRE(keys.empty() && !grip.owns(w) && !orbitWindow);
            continue;
        }
        shiftDown=pass%4<2;
        grip.since=GetTickCount64()-140;
        REQUIRE(grip.confirmed(w));
        if(!midTurn) {
            REQUIRE(orbit(w,5,0,true));
            auto world=drain();
            REQUIRE(world.size()==2 && world[0].message==WM_LBUTTONDOWN && world[1].message==WM_MOUSEMOVE);
            hide=true;
        }
        REQUIRE(orbitWindow==w && !releaseQueued && grip.horizontal==0);
        REQUIRE(orbit(w,5,-2,false));
        grip.allow(false);
        REQUIRE(grip.claimed(w) && !grip.holding(w) && !orbit(w,5,-2,false));
        const auto late=deliver(ULONG(tag),0,0);
        REQUIRE(!late.lLastX && !late.lLastY);
        grip.allow(true);
        REQUIRE(grip.confirmed(w));
        wheelAt=0;
        REQUIRE(deliver(0,0,0,RI_MOUSE_HWHEEL,120).usButtonData==120 && !wheelAt);
        const auto rawWheel=deliver(0,0,0,RI_MOUSE_WHEEL,USHORT(-120));
        REQUIRE(rawWheel.usButtonFlags==RI_MOUSE_WHEEL && rawWheel.usButtonData==USHORT(-120));
        REQUIRE(wheelAt.exchange(0)!=0 && grip.confirmed(w));
        MSG peek{w,WM_MOUSEWHEEL,MAKEWPARAM(MK_RBUTTON,120)};
        cameraMessage(HC_ACTION,PM_NOREMOVE,reinterpret_cast<LPARAM>(&peek));
        REQUIRE(!wheelAt);
        const auto side=push(WM_MOUSEHWHEEL,MAKEWPARAM(MK_RBUTTON,120));
        REQUIRE(side.message==WM_MOUSEHWHEEL && HIWORD(side.wParam)==120 && !wheelAt);
        auto wheel=push(WM_MOUSEWHEEL,MAKEWPARAM(MK_RBUTTON,120));
        REQUIRE(wheelAt.exchange(0)!=0);
        REQUIRE(wheel.message==WM_MOUSEWHEEL && HIWORD(wheel.wParam)==120 && !LOWORD(wheel.wParam));
        REQUIRE(grip.confirmed(w) && orbitWindow==w && !releaseQueued);
        tiltRoute.set(vr::Mode::Fixed,50,vr::ElevationRoute::Steered);
        pitchCounts.enable(true);
        for(int i=0;i<64;++i) {
            REQUIRE(orbit(w,7,-4,false));
            const auto hmd=deliver(ULONG(tag),0,0);
            REQUIRE(hmd.lLastX==7 && hmd.lLastY==-4 && grip.horizontal==0 && keys.empty());
            REQUIRE(pitchCounts.take(GetTickCount64())==0);
            const auto user=deliver(0,(i%2)?-5:13,11);
            REQUIRE(!user.lLastX && !user.lLastY && grip.horizontal.exchange(0)==((i%2)?-5:13));
            REQUIRE(pitchCounts.take(GetTickCount64())==0);
            REQUIRE(push(WM_MOUSEMOVE,MK_RBUTTON).message==WM_NULL && !releaseQueued && !turning());
        }
        REQUIRE(!deliver(0,12,0).lLastX && grip.horizontal.exchange(0)==12);
        REQUIRE(!deliver(0,0,28).lLastY && pitchCounts.take(GetTickCount64())==12);
        pitchCounts.enable(false);
        tiltRoute.set(vr::Mode::Depth,0,vr::ElevationRoute::Theater);
        grip.turn(w,1);grip.turn(w,1);grip.turn(w,-1);
        REQUIRE(keys.size()==3 && keys[0].message==WM_KEYDOWN && keys[0].wParam==VK_LEFT &&
            keys[1].message==WM_KEYUP && keys[2].message==WM_KEYDOWN && keys[2].wParam==VK_RIGHT);
        if(pass%6>=4) {
            focus=nullptr;
            SendMessageW(w,WM_KILLFOCUS,0,0);
            focus=w;physicalRight=false;
        } else {
            physicalRight=false;
            REQUIRE(!deliver(0,0,0,RI_MOUSE_RIGHT_BUTTON_UP).usButtonFlags);
            REQUIRE(push(WM_RBUTTONUP,0).message==WM_NULL);
        }
        REQUIRE(keys.size()==4 && keys[3].message==WM_KEYUP && keys[3].wParam==VK_RIGHT);
        for(const auto& key:keys) REQUIRE(key.hwnd==w && (key.lParam&(1<<24)));
        REQUIRE(!grip.pressed && !grip.owns(w));
        grip.allow(false);endOrbit();drain();
    }
    for(int chord=0;chord<16;++chord) {
        focus=w;physicalLeft=physicalRight=shiftDown=hide=false;
        manualUntil=turnUntil=aimUntil=0;manualDrag=false;
        physicalButtons=pressKeys=0;
        enableFor(w);
        if(chord&1) begin();
        grip.allow(true);
        physicalRight=true;
        REQUIRE(push(WM_RBUTTONDOWN,MK_RBUTTON).message==WM_NULL);
        shiftDown=(chord&2)!=0;
        physicalLeft=true;
        const WPARAM both=MK_LBUTTON|MK_RBUTTON|(shiftDown?MK_SHIFT:0);
        const auto edge=push(WM_LBUTTONDOWN,both);
        const auto pair=drain();
        if(chord&1) REQUIRE(edge.message==WM_LBUTTONUP && pair.size()==2 &&
            pair[0].message==WM_RBUTTONDOWN && pair[1].message==WM_LBUTTONDOWN);
        else REQUIRE(edge.message==WM_RBUTTONDOWN && pair.size()==1 && pair[0].message==WM_LBUTTONDOWN);
        REQUIRE(!grip.owns(w) && !orbitWindow && !grip.pressed && pair.back().wParam==both);
        hide=true;
        auto raw=deliver(0,-23,175);
        REQUIRE(raw.lLastX==-23 && !raw.lLastY);
        auto drag=push(WM_MOUSEMOVE,both);
        REQUIRE(drag.wParam==both && HIWORD(drag.lParam)==371);
        physicalLeft=(chord&4)!=0;physicalRight=!physicalLeft;
        const auto firstUp=physicalLeft?WM_RBUTTONUP:WM_LBUTTONUP;
        const auto lastUp=physicalLeft?WM_LBUTTONUP:WM_RBUTTONUP;
        REQUIRE(push(firstUp,physicalLeft?MK_LBUTTON:MK_RBUTTON).message==UINT(firstUp));
        physicalLeft=physicalRight=false;
        REQUIRE(push(lastUp,0).message==UINT(lastUp));
        REQUIRE(!grip.native && !physicalButtons && drain().empty());
    }
    std::puts("PASS: split hold to native two-button movement, both release orders, free look released first.");
    enableFor(w);shiftDown=false;physicalLeft=false;physicalRight=true;hide=true;
    lastOrbitEnd=GetTickCount64()-32;grip.allow(true);
    REQUIRE(push(WM_RBUTTONDOWN,MK_RBUTTON).message==WM_NULL && grip.owns(w));
    // Longer than any click, even one that never moved.
    grip.since=GetTickCount64()-1600;physicalRight=false;
    REQUIRE(push(WM_RBUTTONUP,0).message==WM_NULL);
    lastOrbitEnd=0;physicalRight=true;
    REQUIRE(push(WM_RBUTTONDOWN,MK_RBUTTON).message==WM_RBUTTONDOWN && !grip.owns(w));
    REQUIRE(!grip.arriving(w) && !idleMouse());
    physicalRight=false;REQUIRE(push(WM_RBUTTONUP,0).message==WM_RBUTTONUP);
    std::puts("PASS: right hold before down delivery, repeated raw, late cursor restore, wheel, foreign capture.");
    std::puts("PASS: right grip isolated 4096 headset and physical moves, 32 taps, turn reversals, releases and focus loss.");
    enableFor(nullptr);
    REQUIRE(UnhookWindowsHookEx(messages));
    DestroyWindow(w);
    std::printf("PASS: 256 rapid drags, %u direct handoffs, stale movement and focus loss. All input mocked.\n",handoffs.load());
}
