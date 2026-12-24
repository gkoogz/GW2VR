// Exercise the same message queue, raw input filters and delayed body
// samples as gameplay. The OS and game boundaries live in StrafeTests.
namespace replay {
// Real queue, fake OS. Drop the original drag motion or both early
// motions. No right button, re-press, body turn or steering restart.
static void initialMoves() {
    for(int dt:{8,12,17,23,34}) for(int rejected:{1,2}) {
        Rig r({"missed free look"});
        r.interval=dt;
        while(r.next()<450) r.step(still,false,0,0);
        g.reject=true;
        const auto before=ax::orbitRepeats.load();
        const auto turned=[](float)->Pose {return {22,0};};
        while(r.next()<900 && !g.look) r.step(turned,false,0,0);
        check(g.look && !g.hidden && g.tries==1,"missing visible initial move");
        const auto since=g.time;
        const auto point=ax::orbitPoint.load();
        while(g.time-since<150 && !g.hidden) {
            g.reject=int(ax::orbitRepeats.load()-before)<rejected-1;
            r.step(turned,false,0,0);
        }
        check(g.hidden && g.time-since<135 && !g.downs && g.tries==1 &&
              ax::orbitPoint.load()==point && ax::orbitRepeats.load()-before==unsigned(rejected),
              "head-only look required a new drag or displaced the original point");
        r.finish();
    }
    for(int fault=0;fault<11;++fault) {
        Rig r({"withdrawn move"});
        check(ax::orbit(window,5,0,true),"missing in-memory camera request");
        g.reject=true;drain();
        check(g.look && !g.hidden,"lost wake-up test setup");
        const auto sent=ax::orbitRepeats.load();
        check(ax::repeatOrbitMove(window,0,g.time+110) && !ax::repeatOrbitMove(window,0,g.time+110),
              "a motion wake-up was lost or coalesced twice");
        switch(fault) {
        case 0:g.focus=false;break;
        case 1:g.escape=true;break;
        case 2:g.hidden=true;break;
        case 3:io.KeyShift=true;break;
        case 4:g.left=true;break;
        case 5:g.right=true;break;
        case 6:ax::endOrbit();break;
        case 7:g.time+=110;break;
        case 8:ax::pickDue=g.time+15;break;
        case 9:ax::physicalButtons=MK_LBUTTON;break;
        case 10:ax::aimUntil=g.time+20;break;
        }
        drain();
        check(ax::orbitRepeats==sent && !g.downs && g.tries==1,"retry escaped its original orbit");
        g.left=g.right=g.escape=io.KeyShift=false;g.focus=true;
        ax::physicalButtons=0;ax::pickDue=ax::aimUntil=0;
        r.finish();
    }
    std::puts("Missing first moves recovered without another press. All ownership withdrawals cancelled the retry.");
}
// A real pointer can move while GW2 processes the initial private press.
// A free hover is neither a click nor permission to turn the avatar.
static void pointerDuringCapture() {
    for(int dt:{8,12,17,23,34}) for(bool steering:{false,true}) {
        Rig r({"pointer in flight"});
        r.interval=dt;
        ax::hoverOpportunity={};
        while(r.next()<450) r.step(still,false,0,0);
        const auto turned=[](float)->Pose{return {22,0};};
        g.reject=true;
        while(r.next()<900 && !g.look) r.step(turned,false,0,0);
        check(g.look && !g.hidden && g.tries==1,"missing camera start");
        const auto since=g.time;
        g.reject=false;
        for(int j=0;g.time-since<132 && !g.hidden && j<25;++j) {
            const auto pointer=raw(2,-1);
            check(!pointer.lLastX && !pointer.lLastY,"visible pointer leaked into the camera");
            const auto hover=event(WM_MOUSEMOVE);
            check(hover.message==WM_NULL && !ax::releaseQueued && ax::orbitWindow.load()==window,
                  "pointer movement cancelled a pending head turn");
            r.step(turned,false,0,0);
        }
        check(g.hidden && g.tries==1 && !g.downs,"moving pointer required a second camera start");
        for(int j=0;j<16;++j) r.step(turned,steering,steering?7:0,1);
        check(g.tries==1 && bool(g.downs)==steering,"physical handoff or head movement lost the orbit");
        r.finish();
    }
}
// A real left orbit, then right steering with the head turning and A/D
// still held. The view moves by the counts alone. The body, left behind
// by the orbit, turns to the view as it would under GW2's own right drag.
static void switchHands() {
    float peak=0,finish=0,aim=0,spread=0;
    int routes=0,active=0;
    for(int sign:{-1,1}) for(int steer:{-1,1}) for(int phase:{0,10,20,30})
    for(int delay:{0,1,2}) for(int counts:{5,10,16}) {
        Rig r({"switch",60,80,0,delay,.335f,120,.2394f,60,40,phase,true});
        const auto look=[](float t)->Pose {return {18.f*std::sin(.003f*t),4.f*std::sin(.005f*t)};};
        const float begin=r.body;
        while(r.next()<1460) {
            const int t=r.next();
            r.step(look,t>=700 && t<1420,sign*counts,1,0,true);
        }
        const float diff=delta(r.desk.yaw/rad,r.body);
        check(r.body==begin && std::abs(diff)>30,"left orbit must move only the camera");
        float offset=0;
        int engaged=0,moved=0;
        while(r.next()<5700) {
            const int t=r.next();
            const bool pan=t<2770;
            const int dx=pan ? steer*(t%80<60?6:0):0;
            if(!moved)offset=r.desk.yaw/rad;
            r.step(look,true,dx,t%900<450?1:-1);
            if(!engaged && ax::grip.holding(window))engaged=t;
            moved+=dx;
            if(engaged && pan) {
                peak=std::max(peak,std::abs(delta(r.desk.yaw/rad,offset-.22f*moved)));
                if(t>1850) {
                    aim=std::max(aim,std::abs(delta(r.seenDesk+r.head,r.source)));
                    ++active;
                }
            }
            if(t<2770) spread=std::max(spread,std::abs(delta(r.desk.yaw/rad,r.body)));
        }
        check(engaged && engaged<=1600,"right grip failed after left orbit");
        finish=std::max(finish,std::abs(delta(r.desk.yaw/rad,r.body)));
        r.finish();
        ++routes;
    }
    std::printf("orbit then pan %d holds, %.1f deg separation, %.3f unrequested, %.3f at rest, %.2f peak aim on %d samples\n",
        routes,spread,peak,finish,aim,active);
    expect(routes==144 && active>5000 && spread>120,"short orbit coverage");
    expect(peak<.03f && finish<5.f,"right steering mixed in a second turn or left the body behind");
    expect(aim<12,"stopped tracking the headset during a right pan");
}
static void interruptions() {
    switchHands();
    initialMoves();
    pointerDuringCapture();
    enum Gap { duringTurn, loss, latePose, lateCapture, wheel, release, newPress, droppedMove };
    for(auto mode:{duringTurn,loss,latePose,lateCapture,wheel,release,newPress,droppedMove}) {
        int attempts=0,took=0,miss=0,drifted=0;
        std::vector<float> lag,errors,slip;
        for(int dt:{8,12,17,23,34,47}) for(int stall:{96,140,186,242})
        for(int delay:{0,1,2}) for(int phase=0;phase<40;phase+=5) {
            Rig r({"gap",60,80,0,delay,.335f,120,.22f,60,40,phase,true});
            r.interval=dt;
            auto pose=[](float t)->Pose {
                return {float(24*std::clamp((t-1250.)/500.,0.,1.)),0};
            };
            const bool firstGrip=mode==duringTurn || mode==loss || mode==release;
            const int start=firstGrip?500:1000;
            const int finish=mode==release?1030:mode==newPress?1500:2050;
            int first=0,answered=-1,resume=0;
            while(r.next()<2600) {
                if(!resume && r.next()>=1000) {
                    const bool hitch=mode==duringTurn || mode==newPress;
                    if(hitch) r.interval=stall;
                    if(mode==loss || mode==latePose || mode==release) {
                        r.published=false;
                        vr::headSample.invalidate();
                    }
                    if(mode==lateCapture || mode==droppedMove) g.reject=true;
                    if(mode==wheel) {event(WM_MOUSEWHEEL,MAKEWPARAM(0,120));drain();}
                    resume=r.next()+(hitch?0:mode==droppedMove?40:stall);
                }
                const int t=r.next();
                if(resume && t>=resume) {r.published=true;g.reject=false;}
                const bool down=t>=start && t<finish;
                if(down && !first) first=t;
                const bool moving=mode==release?t<1000:mode==newPress?t>=resume && t<resume+100:t<1750;
                r.step(pose,down,down && moving?std::max(1,dt/3):0,t%530<235?-1:1);
                if(!r.published || g.reject || t<start || t>finish+1650) check(!g.key,"key outlived permission");
                r.interval=dt;
                if(g.key && answered<0) answered=t-first;
                if(t>=1900) errors.push_back(std::abs(delta(r.source,r.desk.yaw/rad+r.head)));
            }
            const float drift=std::abs(delta(r.desk.yaw/rad,r.body));
            // Only a grip dropped inside a tracking gap may stop half way.
            drifted+=drift>(mode==release ? 25.f:7.f);
            slip.push_back(drift);
            if(answered>=0) lag.push_back(float(answered));
            else ++miss;
            attempts+=g.attempted;
            took+=g.received;
            r.finish();
        }
        const auto p95=quantile(lag,.95f);
        std::printf("gap %d accepted %d/%d missing %d drifted %d peak %.3f ms p50/95 %.0f %.0f late gaze %.2f\n",
            int(mode),took,attempts,miss,drifted,quantile(slip,1),quantile(lag,.5f),p95,quantile(errors,.95f));
        expect(attempts==576 && took==attempts && !miss && !drifted,"drag lost during frame or tracking gap");
        expect(quantile(errors,.95f)<.6f,"held camera failed to recover");
        expect(p95<=(mode==droppedMove?150:mode==lateCapture?360:mode==latePose?340:60),"slow capture recovery");
    }
}
static void expiry() {
    for(int stall:{110,150,240,280,450}) {
        Rig r({"fresh"});
        while(r.next()<700) r.step(still,false,0,1);
        g.time+=stall;
        right(true,11);
        const bool within=stall<=260;
        check(ax::grip.owns(window)==within,"physical receipt did not expire");
        check(!g.key && !ax::grip.canTurn(window,ax::grip.starts),"receipt permitted a stale turn");
        ax::grip.allow(false);
        check(!ax::grip.receiving(window) && !ax::grip.takeMotion(),"revocation left physical intent");
        r.finish();
    }
    // The follower crosses the signed yaw wrap the short way, ignores an
    // interval too long to measure, and stops with its permission.
    vr::SplitTurn turn{};
    const float body=175.f*rad,view=-165.f*rad;
    turn.engage();
    turn.update(1.,body,view,true,.3f);
    check(turn.update(1.02,body,view,true,.3f).direction==1,"missing turn over the wrap");
    check(!turn.update(1.04,body,view,false,0).direction,"key outlived its permission");
    turn.engage();turn.update(1.06,body,view,true,.1f);
    check(!turn.update(2.5,body,view,true,0).direction,"stale turn survived a stall");
}
}
