// Use the shared in-memory Rig with native left button delivery. Never
// exercise this path against a system window or real input device.
namespace replay {
static void leftRelease() {
    Rig r({"left taps"});
    for(int i=0;i<90;++i) r.step(gaze,false,0,0);
    for(int i=0;i<32;++i) {
        const auto valid=[](unsigned id) {
            const auto marker=ax::packets.put(5,-4,id);
            const auto old=raw(0,0,0,marker);
            check(!old.lLastX && !old.lLastY,"movement reached an unverified left gesture");
        };
        r.dragLeft(true,0,0);
        const auto id=ax::leftOrbit.id.load();
        const int before=g.moves;
        valid(id);
        for(int j=0;j<4;++j) r.step(gaze,true,0,0,0,true);
        check(!r.control.handlesLeft() && !ax::leftOrbit.permitted && g.moves==before,"left click turned into an orbit");
        const auto marker=ax::packets.put(10,8,id);
        r.dragLeft(false,0,0);
        r.dragLeft(true,6,0);
        for(int j=0;j<7;++j) r.step(gaze,true,4,1,0,true);
        check(r.control.handlesLeft(),"missed drag after a tap");
        const auto old=raw(0,0,0,marker);
        check(!old.lLastX && !old.lLastY,"movement survived into second press");
        valid(id);
        const auto current=ax::leftOrbit.id.load();
        const auto out=raw(0,0,0,ax::packets.put(3,2,current));
        check(out.lLastX==3 && out.lLastY==2,"valid extra movement ignored");
        const auto elapsed=ax::packets.put(3,2,current);
        g.time+=90;
        ax::leftOrbit.confirm(current,true,true);
        const auto expired=raw(0,0,0,elapsed);
        check(!expired.lLastX && !expired.lLastY,"delivery window renewed an expired movement");
        r.interval=92;
        r.step(gaze,false,0,0,0,true);
        r.interval=17;
        check(!g.left && !r.control.handlesLeft() && !ax::leftOrbit.permitted,"capture outlasted physical release");
        const auto prior=g.downs;
        for(int j=0;j<18;++j) r.step(gaze,true,7,-1);
        if(g.downs<=prior)std::printf("round %d, starts %d %d claimed %d key %d state %s\n",i,g.received,g.attempted,ax::grip.owns(window),g.key,r.control.message());
        check(g.downs>prior && g.right && ax::grip.owns(window),"right regrip after left drag");
        r.step(gaze,false,0,0);
        check(!g.right,"right turn did not release");
        for(int j=0;j<40;++j) r.step(gaze,false,0,0);
        check(!g.key && std::abs(delta(r.body,r.desk.yaw/rad))<5,"right turn did not finish");
    }
    r.finish();
}

static void leftInterruptions() {
    for(int which=0;which<12;++which) {
        Rig r({"left drop",60,80,1,1,.45f,120,.24f,65,40,0,true});
        while(r.next()<1450) r.step(gaze,r.next()>850,4,1,0,true);
        check(g.look && g.hidden && g.left && r.control.handlesLeft() && ax::leftOrbit.permitted &&
              !ax::orbitWindow && !ax::grip.owns(window),"left drag not shared");
        const auto id=ax::leftOrbit.id.load();
        const auto starts=g.tries;
        const auto pending=ax::packets.put(7,-5,id);
        const auto autoPacket=ax::packets.put(5,6);
        const auto foreign=raw(0,0,0,autoPacket);
        check(!foreign.lLastX && !foreign.lLastY,"automatic camera packet crossed into a native drag");
        switch(which) {
        case 0: r.ui|=1;break;
        case 1: io.WantTextInput=true;break;
        case 2: io.WantCaptureMouse=true;break;
        case 3: g.focus=false;event(WM_KILLFOCUS);break;
        case 4: r.published=false;vr::headSample.invalidate();break;
        case 5: g.escape=true;event(WM_KEYDOWN,VK_ESCAPE);break;
        case 6: r.ui|=32;break;
        case 7: r.ui&=~8u;break;
        case 8: right(true);break;
        case 9: io.KeyCtrl=true;break;
        case 10: ++r.map;break;
        case 11: r.dragLeft(false,0,0);r.dragLeft(true,8,0);break;
        }
        const auto prior=g.moves;
        for(int i=0;i<12;++i) {
            r.step(gaze,true,6,-1,0,true);
            if(which!=11)
                check(!g.key && !ax::leftOrbit.permitted && g.moves==prior,"assistance survived interruption");
        }
        const auto stale=raw(0,0,0,pending);
        check(!stale.lLastX && !stale.lLastY,"headset movement crossed capture boundary");
        if(which==11) check(id!=ax::leftOrbit.id && r.control.handlesLeft(),"second native drag did not engage");
        else check(g.tries==starts,"new synthetic press under physical capture");
        if(which==8) right(false);
        r.dragLeft(false,0,0);
        io={};g.escape=false;g.focus=true;
        r.finish();
    }
    {
        // Crossing -180 degrees must not be interpreted as a character
        // turn. A genuinely linked camera must stop receiving corrections.
        vr::LeftTurn turn;
        vr::HeadPoseSample h{};
        h.valid=true;h.epoch=5;h.yaw=.8f;
        h.orientation[1]=std::sin(.4f);h.orientation[3]=std::cos(.4f);
        bool linked=false;
        for(int i=0;i<35 && !linked;++i) {
            const auto t=1000+uint64_t(17*i);
            h.sequence=i+1;h.stamp=t;h.displayTimeNs=int64_t(t)*1000000;
            float a=std::remainder((177.f+1.55f*i)*rad,360.f*rad);
            const auto step=turn.sample({1,0,t,uint32_t(i+1),t*.001,a,a,0,177*rad,.22f*rad,.22f*rad,-.22f*rad,40,true},h,{},{});
            linked=step.coupled;
            if(linked) check(!step.dx && !step.dy && !step.steering,"coupled turn was sent");
        }
        check(linked,"missed linked body motion");
    }
}

static void leftDisplay() {
    for(int type=0;type<4;++type) {
        std::vector<float> error,gaze,age,centres,ends,pointing,same;
        int attempts=0,visible=0;
        for(int seed=1;seed<=12;++seed) {
            std::vector<float> path;
            for(int moving=0;moving<2;++moving) {
                Rig r({"left cadence",60,80,0,0,.335f,120,.2394f,57,40,0,true});
                r.ui|=64;
                r.control.splitSteering((seed&1)==0);
                uint32_t rnd=1151*seed;
                auto draw=[&](int n){rnd=1664525u*rnd+1013904223u;return int((rnd>>8)%unsigned(n));};
                auto pose=[&](float time)->Pose {
                    const auto u=std::clamp(time-1500.f,0.f,6300.f)*.0062831853f;
                    return {std::min(28.f,time*.060f)+(moving?40*std::sin(u/2.1f):0),
                            -9.f+(moving?13*std::sin(u/3.15f):0)};
                };
                int prior=0,nextDisplay=0,index=0,now=0;
                size_t eyeIndex=0;
                float desired=r.body;
                std::deque<ViewSample> ready;
                while(r.previousTime<9100) {
                    if(type>=2) r.interval=9+draw(13)+(index%78==42?42:0);
                    const int t=r.next();
                    while(nextDisplay*1000<t*r.c.xr) {
                        const float at=float(nextDisplay++)*1000.f/r.c.xr;
                        if(at<1500 || at>7830)continue;
                        const auto seen=r.tracker.at(1,at);
                        check(seen.valid && !ready.empty(),"missing display or scene");
                        const float view=seen.desk/rad;
                        if(!moving) {path.push_back(view);continue;}
                        const auto p=pose(at);
                        const auto& src=ready.front();
                        const auto i=eyeIndex++;
                        check(i<path.size(),"clock mismatch");
                        same.push_back(std::abs(delta(path[i],view)));
                        pointing.push_back(std::abs(delta(desired,view)));
                        error.push_back(std::abs(delta(src.yaw,view+p[0])));
                        gaze.push_back(std::abs(delta(r.source,view+p[0])));
                        centres.push_back(overlap(src,view,p[0],p[1]).mid);
                        age.push_back(at-src.ms);
                    }
                    int holdback=50;
                    if(type==1) {
                        check(size_t(index)<std::size(fieldCadence),"cadence ended");
                        const auto sample=fieldCadence[index];
                        now+=sample.dt;
                        r.eventMs=now+12;
                        r.fresh=sample.ticks!=0;
                        if(sample.ticks>1) ++r.tick;
                        holdback=sample.age;
                    }
                    if(type>=2) {
                        r.c.response=type==2?1-std::exp(-.024f*r.interval):std::min(1.f,.020f*r.interval);
                        holdback=32+draw(33)+(index%78==43?48:0);
                    }
                    const int preparation=type==3?50:20;
                    while(ready.size()>1 && ready[1].ms+preparation<=t-holdback) ready.pop_front();
                    if(!ready.empty()) {
                        const auto& v=ready.front();
                        r.c.age=float(std::max(0,t-v.ms-preparation));
                        r.delivered={r.clock(v.ms+preparation),v.yaw*rad,v.pitch*rad};
                    }
                    const float u=std::clamp(t-1100,0,6800)*.0062831853f;
                    const int pos=int(std::lround(((seed%2)?1:-1)*
                        (103*std::sin(.54f*u)+10*std::sin(1.32f*u+.31f*seed)*std::clamp(u,0.f,1.f))));
                    const bool held=t>=1000 && t<8200;
                    const int dx=held?pos-prior:0;
                    desired-=dx*r.c.gain;
                    prior=pos;
                    r.step(pose,held,dx,t%885<425?1:-1,0,true);
                    if(held && t>1400) {++attempts;visible+=!g.hidden;}
                    ready.push_back({t,r.source,r.pitch,r.x,r.z});
                    ++index;
                }
                ends.push_back(std::abs(delta(desired,r.desk.yaw/rad)));
                r.finish();
            }
        }
        expect(!visible && error.size()==6084,"left display samples missing");
        expect(quantile(error,.95f)<12 && quantile(centres,.05f)>.98f,"delivered left-drag coverage");
        expect(quantile(pointing,.95f)<2.5f && quantile(ends,.95f)<1.f,"left-drag response lagged");
        expect(quantile(same,1)<.05f,"head motion influenced the desk heading");
        std::printf("left %d samples %zu uncaptured %d/%d age %.0f source %.2f scene p50/95 %.2f %.2f centre p05 %.2f aim %.2f end %.2f head delta %.2f peak %.2f\n",
            type,error.size(),visible,attempts,quantile(age,.95f),quantile(gaze,.95f),quantile(error,.5f),quantile(error,.95f),
            quantile(centres,.05f)*100,quantile(pointing,.95f),quantile(ends,.95f),quantile(same,.95f),quantile(same,1));
    }
}
static void leftMatrix(bool save) {
    leftDisplay();
    leftRelease();
    leftInterruptions();
    FILE* fp=nullptr;if(save)fopen_s(&fp,"left.csv","w");
    if(fp)std::fprintf(fp,"mode,hz,lag,sensitivity,response,ms,active,hidden,head,yaw,desk,target,error,lagAim,tilt,pitch,x,game,pass\n");
    // Level, pre-turned, counter-pan, held still, Shift, co-pan,
    // fast reversal, late head turn, wrap, tremor, sweep and lost pose.
    for(int mode=0;mode<12;++mode) {
        int trials=0,missed=0,broke=0,vert=0;
        std::vector<float> v,e,p,ve,ce,late,pause,ls;
        for(int hz:{30,48,60,80,120}) for(int lag:{0,1,2}) for(float sensitivity:{.155f,.22f,.30f}) for(float response:{.34f,.62f,1.f}) {
            Rig r({"L",hz,80,lag,0,response,120,sensitivity,54,40,0,true});
            float target=0,base=0;int prev=0,first=0,firstResponse=0;
            bool dropped=false;
            for(;r.next()<5200;) {
                const int t=r.next();
                auto pose=[&](float ms)->Pose {
                    const float turn=std::clamp((ms-1000)/2800.f,0.f,1.f);
                    float yaw=mode==0?0:std::min(28.f,ms*.068f)+(mode==1?0:44.f*std::sin(turn*6.2831853f));
                    if(mode==6) yaw=std::min(28.f,ms*.068f)+65.f*std::sin(turn*11.4f);
                    if(mode==7) yaw=ms<1700 ? 0.f:42*std::sin((ms-1700)*.0028f);
                    if(mode==8) yaw=56.f*std::sin((ms-850)*.0028f);
                    if(mode==9) yaw=std::min(28.f,ms*.068f)+8.f*std::sin(turn*24.4f);
                    if(mode==10) yaw=std::min(28.f,ms*.068f)+87.f*std::sin(turn*7.f);
                    return {yaw,mode==4?std::sin(turn*3.14159f)*22.f:-5.f};
                };
                const bool down=t>=1000 && t<3910;
                const float sec=.001f*(std::clamp(t,1000,3900)-1000);
                const int pos=mode==3?int(std::min(75.f,sec*400.f)):int((mode==5 || mode==10?-130.f:mode==8?290.f:130.f)*std::sin(sec*2.1666f));
                const int dx=down?pos-prev:0;
                prev=pos;
                if(mode==11 && t>=2120 && t<=2350) {r.published=false;vr::headSample.invalidate();}
                else r.published=true;
                io.KeyShift=down && mode==4;
                r.step(pose,down,dx,t%650>325?1:-1,0,true);
                check(!g.key && !g.downs,"left click turned character");
                if(t<1000){target=base=r.desk.yaw/rad;continue;}
                if(down) {
                    if(dx && !first)first=t;
                    if(first && !firstResponse && std::abs(delta(r.desk.yaw/rad,base))>.3f)firstResponse=t;
                    if(first && t>first+150 && !g.hidden)dropped=true;
                    target-=dx*sensitivity;
                }
                const float deskErr=delta(r.desk.yaw/rad,target);
                const float srcErr=delta(r.source,r.desk.yaw/rad+r.head);
                if(fp)std::fprintf(fp,"%d,%d,%d,%.4f,%.4f,%d,%d,%d,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,%.4f,%d,%d,%s\n",mode,hz,lag,sensitivity,response,t,int(down),int(g.hidden),r.head,r.source,r.desk.yaw/rad,target,deskErr,srcErr,r.tilt,r.pitch,dx,g.lastX,r.control.message());
                if(t>1180 && down) {
                    v.push_back(std::abs(srcErr));e.push_back(std::abs(deskErr));p.push_back(std::abs(r.tilt-r.pitch));
                    if(hz==60 && lag==0 && sensitivity==.22f && response==.34f) {ve.push_back(std::abs(srcErr));ce.push_back(std::abs(deskErr));}
                }
                if(t>4600){late.push_back(std::abs(srcErr));pause.push_back(std::abs(deskErr));}
            }
            if(!firstResponse)++missed;
            else ls.push_back(float(firstResponse-first));
            ++trials;
            vert+=g.vert;
            broke+=dropped;
            r.finish();
        }
        expect(!missed && !broke && !vert && trials==135,"physical drag disrupted");
        const bool uncalibrated=mode==0 || mode==7;
        expect(quantile(v,.95f)<(mode==6 || mode==10 ? 15.f:12.f),"source stopped following left drag");
        expect(quantile(e,.95f)<(uncalibrated?5.2f:.05f),"headset contaminated mouse travel");
        expect(quantile(ls,.95f)<(uncalibrated?150.f:34.f),"left drag slow to engage");
        expect(quantile(p,.95f)<3.f,"pitch escaped horizon lock");
        std::printf("L%d trials %d miss %d drops %d vert %d d95 %.2f src50/95 %.2f %.2f tilt95 %.2f field %.2f %.2f lag ms %.f/%.f settled d %.2f src %.2f\n",mode,trials,missed,broke,vert,quantile(e,.95f),quantile(v,.5f),quantile(v,.95f),quantile(p,.95f),quantile(ce,.95f),quantile(ve,.95f),quantile(ls,.5f),quantile(ls,.95f),quantile(pause,.95f),quantile(late,.95f));
    }
    if(fp)std::fclose(fp);
}
}
