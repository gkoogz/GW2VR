// Included by HeadHoldTests under GW2VR_OFFLINE_HEAD_TEST. Both paths
// below operate on local copies, never a window, cursor or game process.
struct ReturnFixture {
    vr::PitchStep pipe;
    vr::LockedPitch lock;
    using Event=vr::LockedPitch::Event;
    vr::LockedPitch::World world{38,12,90,0};
    uint64_t clock=1000;
    float pitch=-13.f,gain=-.15f;
    Event sample(bool drag=false,unsigned dt=16) {
        clock+=dt;
        require(lock.scope(pipe,vr::Mode::TrueDepthFixed,true,world),"Rejected live lock");
        return lock.observe(pipe,clock,pitch,drag,gain);
    }
    void wait(float value,unsigned ms=240) {
        pitch=value;
        for(unsigned i=0;i<=ms;i+=16)sample();
    }
    void trigger(float base=-13.f,float forced=-45.f) {
        wait(base);wait(forced);
        require(lock.anchored() && lock.anchor()==base && lock.returning() && !pipe.offered(),
            "Forced view overwrote lock or produced input at rest");
    }
    struct Motion {int raw,client;};
    Motion move(bool right,int x,int y) {
        RAWINPUT data{};
        data.header.dwType=RIM_TYPEMOUSE;
        data.header.dwSize=sizeof(data);
        data.data.mouse.lLastX=x;data.data.mouse.lLastY=y;
        const auto before=data;
        vr::horizontalDrag(&data,sizeof(data),RID_INPUT,sizeof(RAWINPUTHEADER),
                           true,right,!right,true,&pipe,clock);
        auto expected=before;expected.data.mouse.lLastY=data.data.mouse.lLastY;
        require(!std::memcmp(&expected,&data,sizeof(data)),"Recovery modified non-Y data");
        MSG msg{};
        msg.hwnd=reinterpret_cast<HWND>(uintptr_t(1));
        msg.message=WM_MOUSEMOVE;
        msg.wParam=(right?MK_RBUTTON:MK_LBUTTON)|MK_SHIFT;
        msg.lParam=MAKELPARAM(1280+x,720+y);
        const RECT rect{-2560,-1440,0,0};
        auto same=msg;same.lParam=MAKELPARAM(1280,720);
        require(!vr::levelCameraMove(same,msg.hwnd,true,true,rect,&pipe,clock),
                "Recenter message moved camera");
        const auto original=msg;
        vr::levelCameraMove(msg,msg.hwnd,true,true,rect,&pipe,clock);
        require(LOWORD(msg.lParam)==LOWORD(original.lParam) && msg.wParam==original.wParam,
                "Horizontal pan changed");
        return {int(data.data.mouse.lLastY),int(HIWORD(msg.lParam))-720};
    }
};

void pitchReturn() {
    using namespace vr;
    using Event=LockedPitch::Event;
    for(auto mode:playModes)for(bool locked:{false,true})
        require(LockedPitch::owns(mode,locked)==(mode==Mode::TrueDepthFixed && locked),
            "Recovery competed with a native or headset owner");
    unsigned cases=0,worst=0;
    float largest=0;
    for(const auto& angles:{std::pair{-13.f,-45.f},std::pair{-25.63f,-44.78f},
                      std::pair{-22.14f,-44.84f},std::pair{-14.23f,-44.98f},
                      std::pair{-5.58f,-70.f},std::pair{-17.f,38.f},std::pair{0.f,22.f}}) {
        for(auto dt:{7u,11u,16u,33u,65u,100u})for(bool right:{true,false})
        for(auto step:{-.15f,.15f,-.05f,-.32f})for(auto path:{1,2,3}) {
            ReturnFixture f;
            f.gain=step;
            f.trigger(angles.first,angles.second);
            f.pipe.edge();
            unsigned elapsed=0;
            while(f.lock.returning() && elapsed<9000) {
                elapsed+=dt;
                const auto ev=f.sample(true,dt);
                require(ev!=Event::Blocked,"Converging pan stalled");
                const auto got=f.move(right,7,0);
                require(got.raw==got.client,"Raw/client pitch step disagreed");
                const auto more=f.move(right,-2,35);
                require(!more.raw && !more.client,"Extra packet received the same adjustment");
                const float old=f.pitch;
                if(path&1) f.pitch+=step*got.raw;
                if(path&2) f.pitch+=step*got.client;
                require(std::abs(f.pitch-angles.first)<=std::abs(old-angles.first)+.0001f,
                        "Recovery diverged");
                require(std::abs(f.pitch-old)<=6.4f,"Frame jump exceeded limit");
            }
            require(!f.lock.returning() && std::abs(f.pitch-angles.first)<=.55f,
                    "Pan did not reacquire original lock");
            largest=std::max(largest,std::abs(f.pitch-angles.first));
            worst=std::max(worst,elapsed);++cases;
        }
    }
    std::printf("PASS: %u locked pitch returns, max error %.3f deg, slowest %u ms including 10 Hz at low sensitivity.\n",
                cases,largest,worst);
}

void pitchBoundaries() {
    using namespace vr;
    using Event=LockedPitch::Event;
    PitchTravel travel;
    for(int i=0;i<12;++i)require(!travel.add(17,i%2?1:-1,i%2?-1:1,3),
        "Button wobble counted as a turn");
    for(int i=0;i<3;++i)require(!travel.add(17,1,0,3),"Short click became drag");
    require(travel.add(17,1,0,3) && travel.add(17,-1,0,3),"Slow pan did not qualify");
    require(!travel.add(18,-1,0,3) && travel.add(18,0,INT_MIN,3),"Stroke inherited previous motion");
    ReturnFixture f;
    f.wait(-13.f);
    f.wait(-14.f);f.wait(-11.f);f.wait(-18.7f);
    require(!f.lock.returning() && f.lock.anchor()==-13.f,"Ordinary drift moved anchor");
    for(int i=0;i<100;++i) {
        f.pitch-=.26f;f.sample(true);
        require(!f.pipe.offered(),"Fought moving cutscene");
    }
    f.wait(-45.f);
    require(f.lock.returning(),"Slow scripted change was missed");
    f.wait(-13.f);
    require(!f.lock.returning() && !f.pipe.sent(),"Game returned itself");
    f.wait(-45.f);
    f.sample(true);
    require(f.pipe.offered(),"Drag did not start a return");
    f.lock.suspend(f.pipe);
    require(!f.pipe.physical(f.clock) && !f.pipe.client(f.clock),"Focus leaked pitch");
    f.wait(-45.f);
    require(f.lock.anchor()==-13.f && f.lock.returning(),"Map retained wrong pitch");
    f.sample(true);
    f.pipe.edge();
    require(!f.pipe.physical(f.clock),"Release leaked a return");
    f.sample(true);
    require(!f.pipe.physical(f.clock+81),"Delayed drag consumed stale pitch");
    f.sample(true);
    require(f.pipe.physical(f.clock)!=0 && !f.pipe.client(f.clock+33),"Stale mirror survived");
    f.pipe.edge();
    f.sample(true);
    require(f.pipe.physical(f.clock)!=0,"Regrip failed");
    f.pipe.edge();
    require(!f.pipe.client(f.clock),"Mirror survived release");
    const auto stroke=f.pipe.stroke();
    f.pipe.edge();f.pipe.publish(f.clock,stroke,-9);
    require(!f.pipe.physical(f.clock),"Late producer crossed a press");
    f.sample(true);
    f.lock.observe(f.pipe,f.clock,NAN,true,f.gain);
    require(!f.pipe.offered(),"Bad camera did not revoke motion");
    f.wait(-45.f);
    const auto old=f.pipe.sent();
    bool blocked=false;
    for(int i=0;i<150;++i) {
        if(f.sample(true)==Event::Blocked)blocked=true;
        f.move(false,7,-5);
    }
    require(blocked && f.pipe.sent()==old+2,"Fought an unresponsive camera");
    f.lock.suspend(f.pipe);
    f.wait(-45.f);
    f.sample(true);
    require(!f.pipe.offered(),"Lost frame overrode the stop for this grip");
    f.pipe.edge();
    f.sample(true);
    require(f.move(false,4,5).raw<0,"Fresh drag failed to retry");
    f.pitch-=2;
    require(f.sample(true)==Event::Blocked && !f.pipe.offered(),"Failed to stop reversed pitch");
    for(int field=0;field<4;++field) {
        if(field==0)++f.world.mount;
        if(field==1)++f.world.shard;
        if(field==2)++f.world.instance;
        if(field==3)++f.world.map;
        f.sample(true);
        require(!f.lock.anchored() && !f.lock.returning() && !f.pipe.offered(),"World reused lock");
        f.wait(-4.f);f.wait(-40.f);
        f.sample(true);
    }
    require(!f.lock.scope(f.pipe,Mode::TrueDepthFixed,false,f.world) && !f.pipe.offered() &&
            !f.lock.anchored(),"Unlock kept stale reference");
    f.wait(12.f);f.wait(-45.f);f.sample(true);
    require(!f.lock.scope(f.pipe,Mode::TrueDepth,true,f.world) && !f.pipe.offered() &&
            !f.lock.anchored(),"Orbit inherited stale pitch");
    std::puts("PASS: game return, pause, map, release, regrip, expiry, reversed response, mount and mode.");
}

void forcedPitchDuringPlay() {
    using namespace vr;
    unsigned cases=0;
    for(const auto mode:{Mode::Orbit,Mode::Fixed,Mode::TrueDepth})
    for(bool moving:{false,true})for(bool paused:{false,true})for(float forced:{-45.f,-70.f,35.f}) {
        Run r;
        w.nexus.IsMoving=moving;
        r.input.automaticAim();
        r.input.depthCamera(depthDrive(mode));
        r.input.levelMouse(true);r.input.splitSteering(true);
        r.input.heading(0);
        auto tick=[&](const char* block=nullptr) {
            if(!block && r.input.needsPatch())r.input.patch(true);
            r.frame(0,-13,block);
        };
        for(int i=0;i<120;++i)tick();
        const float base=w.pitch;
        require(std::abs(base+13)<1,"No starting headset pitch");
        w.pitch=forced;
        if(paused)for(int i=0;i<30;++i)tick("Map open.");
        for(int i=0;i<150;++i)tick();
        if(std::abs(w.pitch-base)>1)
            std::printf("Head recovery mode %u moving %d pause %d, %.2f -> %.2f, expected %.2f. %s\n",
                unsigned(mode),int(moving),int(paused),forced,w.pitch,base,r.input.message());
        require(std::abs(w.pitch-base)<=1 && !w.keyPresses && !w.arrow,
                "Forced pitch stuck in head-steered mode");
        ++cases;
    }
    std::printf("PASS: %u active headset returns after a camera jump with and without a map pause.\n",cases);
}

// A new player session has no measured mouse response in Fixed. Exercise
// the default estimator with different actual game settings and latencies.
void pitchFeedback() {
    using Event=vr::LockedPitch::Event;
    unsigned failed=0,jumped=0,total=0,representative=0;
    float peak=0,remaining=0;
    for(float actual:{.04f,.10f,.15f,.2394f,.38f,.50f})for(unsigned dt:{8u,16u,33u})
    for(unsigned delay:{0u,1u,2u})for(int path:{1,2,3}) {
        ReturnFixture f;
        f.trigger();
        float due[3]{};
        unsigned elapsed=0;
        for(unsigned i=0;i*dt<12000;++i) {
            elapsed+=dt;
            const auto slot=i%3;
            const float change=due[slot];
            due[slot]=0;
            f.pitch+=change;
            peak=std::max(peak,std::abs(change));
            if(std::abs(change)>3.1f)++jumped;
            const auto event=f.sample(true,dt);
            const auto v=f.move(true,3,9);
            due[(i+1+delay)%3]=-actual*((path&1?v.raw:0)+(path&2?v.client:0));
            if(event==Event::Restored || event==Event::Blocked)break;
        }
        if(dt==16 && delay==0 && path==1 && actual==.2394f)representative=elapsed;
        remaining=std::max(remaining,std::abs(f.pitch+13.f));
        if(f.lock.returning() || std::abs(f.pitch+13.f)>.55f)++failed;
        ++total;
    }
    std::printf("Feedback %u cases, %u incomplete, %u jumps, peak %.3f deg, worst residual %.3f deg, representative %u ms.\n",
                total,failed,jumped,peak,remaining,representative);
    require(!failed && !jumped,"Unknown camera sensitivity broke recovery");
}

// A game can keep integrating previous counts after a release. Include
// that tail when grading the result, even after the controller has exited.
void pitchCoast() {
    unsigned total=0,miss=0,worstTime=0;
    float peak=0,worst=0;
    for(float blend:{.29f,.335f,.46f,.70f})for(float gain:{.10f,.15f,.2394f,.35f})
    for(unsigned dt:{11u,16u,33u})for(unsigned delay:{0u,1u,2u}) {
        ReturnFixture f;
        f.trigger();
        float due[3]{},pending=0;
        unsigned done=0;
        for(unsigned i=0;i*dt<10000;++i) {
            pending+=due[i%3];due[i%3]=0;
            const float step=blend*pending;
            peak=std::max(peak,std::abs(step));
            f.pitch+=step;pending-=step;
            f.sample(true,dt);
            const auto move=f.move(true,9,0);
            due[(i+1+delay)%3]=-gain*move.raw;
            if(!f.lock.returning() && !done)done=i+1;
            if(done && i>done+50)break;
        }
        ++total;
        worstTime=std::max(worstTime,done*dt);
        const float residual=std::abs(f.pitch+13.f);
        worst=std::max(worst,residual);
        if(!done || residual>.85f)++miss;
    }
    std::printf("Coast %u cases, %u incomplete, peak %.3f deg, max final error %.3f deg, longest %u ms.\n",
                total,miss,peak,worst,worstTime);
    require(!miss && peak<3.5f,"Camera coast escaped the lock");
}

void pitchInterrupted() {
    unsigned total=0,miss=0;
    float peak=0,worst=0;
    for(float gain:{.1f,.15f,.2394f,.35f})for(float blend:{.29f,.335f,.46f,1.f})
    for(unsigned cut:{3u,7u,17u})for(bool paused:{false,true}) {
        ReturnFixture f;
        f.trigger();
        float pitch=f.pitch,pending=0;
        unsigned frames=0;
        for(unsigned i=0;i<500;++i) {
            const bool down=i<cut || i>=cut+28;
            const unsigned time[]={16,16,21,11,12,19,26,12};
            const unsigned dt=time[i%8];
            const auto previous=pitch;
            pitch+=pending*blend;pending*=1-blend;
            peak=std::max(peak,std::abs(previous-pitch));
            f.pitch=pitch+((i%2)?.005f:-.005f);
            if(i==cut || i==cut+28)f.pipe.edge();
            if(paused && !down) {
                f.clock+=dt;f.lock.suspend(f.pipe);
            } else f.sample(down,dt);
            if(down)pending-=gain*f.move(true,(i%9)?6:-7,1).raw;
            else require(!f.pipe.mirrored() && !f.pipe.offered(),"Leaked step after a short drag");
            if(i>cut+28 && !f.lock.returning() && ++frames>48)break;
        }
        ++total;
        const auto error=std::abs(pitch+13.f);
        worst=std::max(worst,error);
        if(f.lock.returning() || error>1.f) {
            std::printf("Failed regrip: gain %.4f blend %.3f cut %u pause %d pitch %.3f steps %u\n",
                gain,blend,cut,int(paused),pitch,f.pipe.sent());
            ++miss;
        }
    }
    std::printf("Interrupted %u cases, %u incomplete, peak %.3f deg, max final error %.3f deg.\n",
                total,miss,peak,worst);
    require(!miss && peak<3.5f,"Regrip lost camera under uneven timing");
}
