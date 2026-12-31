// Same fake window, tagged raw input, XR producer and delayed Mumble camera
// as StrafeTests. Never install a hook or issue an OS event from a test.
namespace replay::theater_orbit {
using vr::DepthOrbitRoute;
using vr::TheaterPicture;
using vr::Mode;
using vr::DepthOrbitLook;
constexpr auto mode=Mode::DepthOrbit;
static void authority(){
    constexpr TheaterPicture picture{5,1020,1040};
    constexpr vr::TheaterSubmission ok{mode,true,true,true,true,true};
    check(ok.issue(picture).current(1060,5),"Submitted theater refused input");
    for(auto key:{&vr::TheaterSubmission::seated,&vr::TheaterSubmission::world,
                  &vr::TheaterSubmission::presenting,&vr::TheaterSubmission::foreground,
                  &vr::TheaterSubmission::source}){
        auto bad=ok;bad.*key=false;
        check(!bad.issue(picture).generation,"A fallback projection or paused source acquired the camera");
    }
    auto offer=[](TheaterPicture pair,Mode id=mode,bool geometry=false,bool active=true,bool live=true,
                  uint64_t generation=5,uint64_t last=1050,uint64_t now=1060){
        return DepthOrbitRoute::match(id,geometry,active,live,pair,now,generation,last);
    };
    check(offer(picture).live && offer(picture).age==40,"Theater did not accept its own world");
    vr::TheaterHand mouse;
    check(mouse.use(offer(picture),true,5,1060) && mouse.use(offer({}),true,5,1100) &&
          !mouse.use(offer({}),true,5,1360),"Hand changed route on a single late stereo frame or waited too long");
    check(mouse.use(offer(picture),true,5,1060) && !mouse.use(offer({}),false,5,1100) &&
          !mouse.use(offer({}),true,5,1130),"An overlay did not retire the theater hand");
    check(mouse.use(offer(picture),true,5,1060) && !mouse.use(offer({}),true,6,1100),
          "A new generation inherited the previous hand");
    for(auto other:{Mode::Depth,Mode::Fixed,Mode::Orbit})
        check(!offer(picture,other).selected,"Non-orbit mode borrowed a camera");
    check(!offer(picture,mode,true).selected && !offer(picture,mode,false,false).selected,
          "Geometry or flat view borrowed a theater camera");
    check(!offer(picture,mode,false,true,false).live && !offer({}).live &&
          !offer(picture,mode,false,true,true,8).live && !offer({5,1020,1061}).live &&
          !offer({5,1041,1040}).live && !offer({5,800,1059}).live &&
          !offer({5,850,900}).live && !offer(picture,mode,false,true,true,5,905).live,
          "Missing, future, stale or repeated source acquired input");
    DepthOrbitLook pivot;
    vr::HeadPoseSample pose{};
    pose.valid=true;pose.epoch=9;
    pivot.observe(1,.13f,-.32f,1060,false,false);
    check(pivot.place(pose) && pose.yaw==0 && pose.pitch==-.32f &&
          pivot.baseYaw==.13f,"First pose flattened the native elevation");
    pose.yaw=rad;pose.pitch=-rad;
    check(pivot.place(pose) && pose.yaw==0 && pose.pitch==-.32f,"Resting motion armed input");
    pose.yaw=1.7f;
    check(!pivot.place(pose),"Looking behind a fixed screen must not steer");
    pose.yaw=.25f;pose.pitch=-.27f;++pose.epoch;
    check(pivot.place(pose) && pose.yaw>0 && pose.pitch<-.32f &&
          pivot.baseYaw==.13f,"Tracking pause changed the seat");
    auto slow=pivot,fast=pivot;
    auto low=pose,high=pose;
    low.yaw=high.yaw=.25f; low.pitch=high.pitch=-.27f;
    low.yawRate=high.yawRate=.22f;
    check(slow.place(low,0,25) && fast.place(high,0,200) &&
          high.yaw>low.yaw && high.pitch<low.pitch && high.yawRate>low.yawRate &&
          high.yaw<=36*rad && high.pitch>=-.32f-24*rad,"Depth orbit sensitivity ignored or unbounded");
    pivot.observe(55,.6f,-.6f,1090,false,false);
    pose.yaw=.25f;pose.pitch=-.27f;
    check(pivot.place(pose) && std::abs(pivot.baseYaw+pose.yaw-.6f)<1.e-6f &&
          std::abs(pose.pitch+.6f)<1.e-6f,"New map kept the old pivot");
}
struct Run : Rig {
    bool depth=true,ready=true,menu=false,flat=false;
    float screenDegrees=0;
    float playerFacing=171;
    vr::TheaterHand mouseRoute;
    uint64_t gen=7;
    POINT pixel{500,400};
    explicit Run(Config cfg,bool orbit=true):Rig(cfg),depth(orbit){
        pitch=-17;
        check(ax::gameWindow==window,"No sentinel window");
        ax::hand.reset();
        control.stop();
        ax::actions.clear();
        if(depth)control.automaticAim(true);
        theaterStep=[](Rig& r){static_cast<Run&>(r).advance();};
    }
    void advance(){
        const auto pair=TheaterPicture{gen,g.time-unsigned(c.age),g.time,screenDegrees*rad};
        const auto route=DepthOrbitRoute::match(depth?mode:Mode::Depth,false,!flat,ready,pair,g.time,gen,g.time);
        const bool hand=mouseRoute.use(route,!menu && ui==8 && g.focus && !io.WantCaptureMouse &&
                                      !io.WantTextInput,gen,g.time);
        check(ax::gameWindow==window,"Unexpected target in queue fixture");
        // Same sentinel window throughout. enableFor takes its route
        // change path without entering window registration.
        ax::worldPointer=hand;
        ax::level=false;
        ax::enableFor(window,!hand,hand);
        if(depth) {
            auto sample=[&]{control.theaterTick(&api,route,!hand);};
            sample();
            if(control.needsPatch() && control.patch(clear))sample();
        }
        ax::actions.gameplay=hand;
        ax::pickFrame(window,g.time);
        if(hand){
            CURSORINFO ci{sizeof(CURSORINFO)};cursor(&ci);
            if(ax::pointing(window,ci,pixel)){
                const auto input=vr::PointerInput::screen(gen,(pixel.x+.5f)/2560,(pixel.y+.5f)/1440,ax::hand.travel);
                ax::submitPointer(input);
                ax::followTip(window);
            }
        }
        check(!control.takeDeskMotion() && !g.key && !g.downs && body==playerFacing && !ax::grip.owns(window),
              "Theater turned the desk or body");
    }
    void hold(int ms,float yaw=0,float up=0,int side=0) {
        const int through=previousTime+ms;
        while(previousTime<through)step([&](float){return Pose{yaw,up};},false,0,side);
    }
    void finish(){
        Rig::finish();
        check(ax::gameWindow==window,"Window changed on stop");
        ax::enableFor(window,false,false);
        ax::worldPointer=false;ax::actions.gameplay=false;
        drain();
    }
};

static void sweep(Config cfg){
    Run r(cfg);
    r.hold(420);
    check(g.tries==0 && r.source==171 && r.pitch==-17,"Idle theater moved the opening camera");
    const int start=r.previousTime;
    float peak=0,low=100,returnHigh=0,liftError=0;
    int attempts=0;
    while(r.previousTime-start<4900) {
        const int now=r.next()-start;
        auto pose=[&](float t){
            const auto a=std::clamp(std::min(t-start,3200.f-(t-start))/600.f,0.f,1.f);
            return Pose{a*33,a*17};
        };
        r.step(pose,false,0,0);
        if(now>660 && now<2550) {
            peak=std::max(peak,r.source-171);
            if(now>=1750){
                low=std::min(low,r.source-171);
                liftError=std::max(liftError,std::abs(r.pitch+10));
            }
        }
        if(now<1750)attempts=g.tries;
        if(now>1750 && now<2550) {
            expect(g.tries==attempts,"A held pose restarted the camera");
            if(now>2280)expect(!g.look && !g.hidden,"Quiet pose did not return mouse");
        }
        if(now>4180)returnHigh=std::max(returnHigh,std::max(std::abs(r.source-171),std::abs(r.pitch+17)));
    }
    std::printf("Depth Orbit %d/%d, delay %d, %.2f gain. Hold low %.2f, peak %.2f, return %.2f deg, presses %d, commands %d.\n",
                cfg.hz,cfg.xr,cfg.responseDelay,cfg.gain,low,peak,returnHigh,g.tries,g.moves);
    expect(peak>14 && peak<20 && low>14 && low<19,"Game yaw missed the turn or ran on");
    expect(liftError<1.f,"Game elevation drifted on a steady turn");
    expect(g.tries>=2 && g.tries<=4 && g.moves>0 && returnHigh<1.6f,"Did not return to the initial camera");
    r.finish();
}
static void interruptions(){
    float worst=0;
    for(unsigned i=0;i<12;++i){
        Run r({"lost",60,90,1});
        r.hold(330);
        r.hold(i%2?100:240,28,18,1);
        check(g.look && g.hidden && g.moves,"No native camera to interrupt");
        const int starts=g.tries;
        switch(i){
            case 0:g.focus=false;break;
            case 1:r.ready=false;break;
            case 2:r.menu=true;break;
            case 3:r.published=false;break;
            case 4:r.ui=9;break; // world map
            case 5:io.WantTextInput=true;break;
            case 6:r.fresh=false;break;
            case 7:io.KeyAlt=true;break;
            case 8:io.KeyShift=true;break;
            case 9:io.KeyCtrl=true;break;
            case 10:break; // outside the fixed screen
            case 11:r.control.retireGeometry();r.ready=false;break;
        }
        r.hold(450,i==10?105.f:30.f,16);
        check(!g.look && !ax::orbitWindow && starts==g.tries,"Interrupted camera left a press or retried");
        g.focus=r.ready=r.published=r.fresh=true;
        r.ui=8;r.menu=io.WantTextInput=io.KeyAlt=io.KeyCtrl=io.KeyShift=false;
        r.clear=false;
        r.hold(390,i==10?84.f:30.f,16);
        r.hold(300,-24,-10);
        check(!g.look && starts==g.tries,"Covered start accepted old clearance");
        r.clear=true;
        r.hold(480,-24,-10);
        check(g.tries>starts,"Valid swing did not resume after interruption");
        r.hold(1800);
        const auto err=std::max(std::abs(delta(r.source,171)),std::abs(r.pitch+17));
        if(err>1.6f)std::printf("Pause %u returned to %.2f/%.2f instead of 171/-17.\n",i,r.source,r.pitch);
        expect(err<1.6f,"Pause changed the forward direction");
        worst=std::max(worst,err);
        r.finish();
    }
    std::printf("12 interruptions, largest return error %.2f deg.\n",worst);
}
static void nativeTurns(){
    for(const auto tilt:{0.f,20.f}){
        Run r({"native",60,90,1});
        r.hold(420);
        r.hold(1700,tilt);
        const auto yaw=r.source;
        const int start=g.tries;
        for(int i=0;i<60;++i){
            r.body=r.playerFacing+=1.5f;r.source+=1.5f;
            r.step([&](float){return Pose{tilt,0};},false,0,0);
        }
        r.hold(620,tilt);
        expect(g.tries==start && std::abs(delta(r.source,yaw+90))<.1f,"Took back a native camera turn");
        r.hold(1800);
        const auto err=std::abs(delta(r.source,261));
        std::printf("Native +90 at %.0f deg head. Final heading %.2f, error %.2f.\n",tilt,r.source,err);
        expect(err<1.6f,"Returning to center canceled the player's own steering");
        r.finish();
    }
}
static void clicks(){
    Run r({"clicks",60,90,2});
    r.hold(420);
    for(int i=0;i<20;++i){
        const float head=1.7f*(i+1);
        r.hold(120,head,.5f*head);
        r.step([&](float){return Pose{head,.5f*head};},true,0,0);
        r.hold(60,head,.5f*head);
    }
    check(g.rightDown==20 && g.rightUp==20,"Right click was doubled or lost");
    r.hold(1300,34,17);
    const auto target=std::abs(delta(r.source,171+.55f*31));
    r.hold(1800);
    const auto err=std::max(std::abs(delta(r.source,171)),std::abs(r.pitch+17));
    std::printf("20 clicks during turn. Hold error %.2f, return error %.2f.\n",target,err);
    expect(target<1.6f && err<1.6f,"Click without a drag changed the orbit center");
    r.finish();
}
static void limits(){
    for(const float pitch:{-72.f,65.f}){
        Run r({"steep",60,90,2});
        r.pitch=pitch;
        r.hold(2100);
        std::printf("Resting camera %.1f, kept %.2f after %d starts.\n",pitch,r.pitch,g.tries);
        expect(!g.tries && std::abs(r.pitch-pitch)<.4f,"Changed a steep native camera at rest");
        const float inward=pitch<0?26.f:-26.f;
        r.hold(1700,20,inward);
        expect(std::abs((r.pitch-pitch)-(inward>0?11.5f:-11.5f))<1.6f,"Cannot tilt in from a steep view");
        r.hold(1600);
        expect(std::abs(r.pitch-pitch)<1.6f,"Lost steep angle on return");
        r.finish();
    }
    for(const int sign:{1,-1}){
        Run r({"pitch stop",60,90,2});
        r.pitch=0;r.pitchMin=-14;r.pitchMax=14;
        r.hold(400);r.hold(5500,0,sign*60.f);
        std::printf("Pitch limit %+.0f, ended %.2f, %d presses and %d moves.\n",sign*14.f,r.pitch,g.tries,g.moves);
        expect(g.tries>=1 && g.tries<=3 && !g.look && std::abs(r.pitch-sign*14)<.6f,
               "Kept dragging against a native pitch stop");
        r.hold(1600,30,sign*60.f);
        expect(std::abs(delta(r.source,171+14.85f))<1.6f,"Pitch stop also blocked yaw");
        r.hold(1800);
        expect(std::abs(r.pitch)<1.6f && std::abs(delta(r.source,171))<1.6f,"Did not leave pitch stop");
        r.finish();
    }
}
static void keysDuringTurn(bool strafeBinding,int tail){
    Run r({"native turn key",60,90,2});
    r.hold(400);
    for(int run=0;run<5;++run){
        const float before=r.source;
        r.hold(155,30,5);
        expect(g.look && g.hidden,"Keyboard turn did not start inside borrowed look");
        g.physicalArrow=!strafeBinding;
        const auto start=g.tries;
        for(int step=0;step<60+tail;++step){
            if(step<60){r.body+=2.75f;r.playerFacing=r.body;}
            else g.physicalArrow=false;
            if(step>=tail) r.source+=2.75f;
            r.step([](float){return Pose{30,5};},false,0,strafeBinding && step<60?-1:0);
        }
        g.physicalArrow=false;
        expect(!g.look && g.tries==start,"Head fought a held turn key");
        r.hold(1600,30,5);
        const float yaw=std::abs(delta(r.source,before+165+14.85f));
        r.hold(1600);
        const float middle=std::abs(delta(r.source,before+165));
        std::printf("Held turn %d %s, tail %d, tilted error %.2f, neutral %.2f.\n",
                    run,strafeBinding?"A":"arrow",tail,yaw,middle);
        expect(yaw<1.6f && middle<1.6f,"Turn key lost ground or disabled subsequent orbit");
    }
    r.finish();
}
static void slowLook(){
    Run r({"slow",60,90,2});
    r.hold(410);
    const float start=float(r.previousTime);
    float worst=0,drift=0,history[6]{};
    std::fill(std::begin(history),std::end(history),r.source);
    for(int i=0;i<720;++i){
        r.step([&](float ms){return Pose{(ms-start)*.002f,0};},false,0,0);
        worst=std::max(worst,std::abs(delta(r.source,history[i%6])));
        history[i%6]=r.source;
        drift=std::max(drift,std::abs(r.pitch+17));
    }
    std::printf("Slow scan 2 deg/s, largest 100 ms step %.2f, tilt drift %.2f, %d presses.\n",worst,drift,g.tries);
    expect(worst<1 && drift<.25f,"Visible horizontal steps during a slow look");
    r.hold(1500);r.finish();
}
static void tiltedScreens(){
    check(DepthOrbitRoute::parked(mode,false,true,false) &&
          !DepthOrbitRoute::parked(mode,false,false,false) &&
          !DepthOrbitRoute::parked(Mode::Depth,false,true,false) &&
          !DepthOrbitRoute::parked(mode,true,true,false),"Parked a stopped or different mode");
    for(float center:{-32.f,0.f,18.f}){
        Run r({"tilted screen",60,90,2});
        r.screenDegrees=center;
        r.hold(500,0,center);r.hold(400,1,center+1);
        expect(!g.tries,"Nodding near the screen center acquired the camera");
        r.hold(1600,30,center+15);
        expect(std::abs(r.pitch+11)<1.25f,"Tilted screen distorted the head gesture");
        const int before=g.tries;
        r.flat=true;r.hold(570,0,center);
        expect(!g.look && !g.hidden && before==g.tries && !ax::worldPointer,
               "Whole-screen pause retained the hand or camera");
        r.flat=false;r.hold(1700,0,center);
        expect(std::abs(delta(r.source,171))<1.3f && std::abs(r.pitch+17)<1.3f,
               "Whole-screen pause changed the neutral heading");
        r.finish();
    }
}
static void actionsDuringLook(){
    // U at the start is the borrowed camera release. Sample the delivered
    // edge stream. Enqueuing an edge does not prove GW2 got it in order.
    for(int scenario=0;scenario<5;++scenario){
        for(const int pause:{0,10,50,70}){
            Run r({"skill",60,90,1});
            r.hold(400);r.hold(160,30,10,1);
            check(g.look && g.hidden && g.moves,"Missing borrowed turn before action");
            g.traceEdges=true;
            const auto click=[](bool on){
                g.left=on;
                raw(0,0,on?RI_MOUSE_LEFT_BUTTON_DOWN:RI_MOUSE_LEFT_BUTTON_UP);
                event(on?WM_LBUTTONDOWN:WM_LBUTTONUP,on?MK_LBUTTON:0);
            };
            const bool early=scenario==2 || scenario==4;
            const bool complete=scenario==1 || scenario==2;
            if(scenario){
                click(true);
                if(!early)drain();
                if(complete)click(false);
                if(!early)drain();
            }
            g.time+=pause;
            event(WM_KEYDOWN,'E');event(WM_KEYUP,'E');
            drain();
            if(scenario && !complete){click(false);drain();}
            g.time+=80;
            ax::pickFrame(window,g.time);drain();
            const char* want=!scenario?"UEe":complete?"UDUEe":"UDEeU";
            if(g.deliveredEdges!=want)std::printf("Combo %d pause %d: got %s, wanted %s.\n",
                                                  scenario,pause,g.deliveredEdges.c_str(),want);
            expect(g.deliveredEdges==want,"Skill or click crossed the other in the game queue");
            expect(g.beforeE.x==500 && g.beforeE.y==400,"Skill inherited a stale cursor position");
            expect(!ax::pickDue && !ax::pendingMouse.first.hwnd,"Click or skill was retained");
            g.traceEdges=false;
            r.finish();
        }
    }
    std::puts("20 click and E overlaps, with and without an intervening queue drain.");
}
static void takeOver(){
    for(const int kind:{0,1,2,3,4}){
        Run r({"player",60,90,1});
        r.hold(420);
        r.hold(155,30,10,1);
        check(g.look && g.hidden && g.moves,"No borrowed drag for player takeover");
        const bool left=kind==3,mouse=left || kind==4,walking=kind==0;
        io.KeyShift=kind==1;
        r.menu=kind==2;
        const auto step=[&](bool pressed,int dx) {
            r.step([](float){return Pose{30,10};},pressed,dx,1,0,left);
        };
        // Camera movement seen by the game during a pause is still
        // the player's. The stationary head must not undo it on return.
        for(int i=0;i<(walking?105:16);++i)step(mouse,0);
        const auto camera=g.moves;
        if(walking)expect(!g.look && !g.hidden,"No native controls during a steady walk");
        const float initialYaw=r.source,initialPitch=r.pitch;
        for(int i=0;i<36;++i){
            if(kind==4)r.ready=i!=8;
            if(!left) {
                r.body=r.playerFacing+=1.5f;
                r.source+=1.5f;
                if(mouse)r.pitch+=.25f;
            }
            step(mouse,mouse?-2:0);
            if(kind==4)check(ax::theaterInput && ax::physicalButtons==MK_RBUTTON,
                             "One late world frame broke the native right drag");
        }
        for(int i=0;i<16;++i)step(mouse,0);
        expect(g.moves==camera,"Head input fought a native turn");
        const float yaw=r.source,up=r.pitch;
        if(!left)expect(std::abs(delta(yaw,initialYaw+54))<.2f,"Native 54-degree motion was lost");
        if(left)check(g.physicalLeft==1 && yaw>initialYaw+12 && up>initialPitch+24,"No native free look");
        if(kind==4)check(g.rightDown==1,"Missing native right press");
        if(mouse)step(false,0);
        if(kind==4)check(g.rightUp==1,"Missing native right release");
        io.KeyShift=r.menu=false;
        r.hold(1550,30,10,1);
        const auto lost=std::max(std::abs(delta(r.source,yaw)),std::abs(r.pitch-up));
        r.hold(1600);
        const auto aim=std::abs(delta(r.source,171+yaw-initialYaw));
        std::printf("Player turn %d, yaw %.2f, lift %.2f, remaining %.2f, return %.2f.\n",
                    kind,yaw-initialYaw,up-initialPitch,lost,aim);
        expect(aim<1.6f,"Player's motion disappeared on resume");
        if(walking)expect(lost<1.6f,"Head took back walking direction");
        r.finish();
    }
}
static void run(){
    authority();
    {
        Run r({"plain"},false);
        r.hold(500);r.hold(640,45,-16,1);r.hold(400,-45,25,-1);
        check(!g.tries && !g.moves && !vr::headSample.enabled(),"Plain Depth was changed");
        r.finish();
    }
    for(const auto cfg:{Config{"normal",60,90,1},Config{"slow",30,80,1},
                        Config{"quick",90,120,2},Config{"coarse",48,72,2,0,.66f,145,.145f},
                        Config{"delayed",60,90,3,0,.62f,150,.29f}})
        sweep(cfg);
    interruptions();
    nativeTurns();
    clicks();
    actionsDuringLook();
    tiltedScreens();
    limits();
    slowLook();
    for(bool letter:{false,true})for(int lag:{0,5})keysDuringTurn(letter,lag);
    takeOver();
    std::puts("Depth Orbit route, measured turns, release and recovery checks complete.");
}
} // namespace replay::theater_orbit
