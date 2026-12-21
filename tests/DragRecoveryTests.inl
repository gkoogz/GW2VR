// Exercise the same message queue, raw input filters and delayed body
// samples as gameplay. The OS and game boundaries live in StrafeTests.
namespace replay {
static void interruptions() {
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
                if(!r.published || g.reject || !down) check(!g.key,"key outlived permission");
                r.interval=dt;
                if(g.key && answered<0) answered=t-first;
                if(t>=1900) errors.push_back(std::abs(delta(r.source,r.desk.yaw/rad+r.head)));
            }
            const float drift=std::abs(delta(r.desk.yaw/rad,r.body));
            drifted+=drift>.05f;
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
        expect(p95<=(mode==droppedMove?150:mode==lateCapture?360:mode==latePose?320:60),"slow capture recovery");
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
    // Two ticks across the signed yaw wrap. Ignore another direction,
    // a stale sample, a reorientation, and all unconfirmed motion.
    for(int scenario=0;scenario<4;++scenario) {
        vr::SplitTurn turn{};
        const float heading=175.f*rad;
        const auto step=turn.update(1000,heading,true,-24,.22f);
        check(step.direction==1,"missing initial turn");
        const float travel=scenario==1?-9.6f:scenario==2?63.f:9.6f;
        const auto late=turn.update(scenario==3?1400:1210,
            std::remainder(heading+travel*rad,360.f*rad),false,0,.22f);
        check(!late.direction && std::abs(late.desk/rad-(scenario==0?9.6f:0.f))<.01f,"unrelated body turn credited");
    }
}
}
