// The world on its own thread, with the real Session, both software devices
// and a fake headset. Included by LabTests.cpp for its scene fixtures.
namespace head {
struct Shot {
    int token{};
    std::vector<uint8_t> eye[2];
    unsigned width{},height{};
};
std::mutex shotLock;
std::vector<Shot> firsts; // first picture of every head pose
Shot last;
void look(unsigned eye,const uint8_t* p,unsigned w,unsigned h,unsigned pitch) noexcept {
    const int token=fake::currentToken();
    std::vector<uint8_t> copy(size_t(w)*h*4);
    for(unsigned y=0;y<h;++y)std::memcpy(&copy[size_t(y)*w*4],p+size_t(y)*pitch,size_t(w)*4);
    std::lock_guard guard(shotLock);
    if(!eye)last={};
    last.token=token;last.width=w;last.height=h;last.eye[eye]=std::move(copy);
    if(eye && (firsts.empty() || firsts.back().token!=token))firsts.push_back(last);
}
Shot at(int token,bool first) {
    std::lock_guard guard(shotLock);
    if(!first)return last.token==token?last:Shot{};
    for(const auto& s:firsts)if(s.token==token)return s;
    return {};
}
// Mean difference per channel over both eyes, in steps of 255.
double difference(const Shot& a,const Shot& b) {
    expect(a.width && a.width==b.width && a.height==b.height && a.eye[1].size()==b.eye[1].size(),"Missing picture");
    double sum=0;size_t n=0;
    // Stay clear of the outer border. The old picture ends there.
    const unsigned mx=a.width/12,my=a.height/12;
    for(int e=0;e<2;++e)for(unsigned y=my;y<a.height-my;++y)for(unsigned x=mx;x<a.width-mx;++x)
        for(int c=0;c<3;++c) {const size_t i=(size_t(y)*a.width+x)*4+c;sum+=std::abs(int(a.eye[e][i])-b.eye[e][i]);++n;}
    return sum/n;
}
// Recover the virtual baseline from the *submitted* pictures. The 2.8 m
// panel has 16 alternating bands. Fit all 15 transitions in tangent space
// so asymmetric lenses, the distance of the boom and pixel rounding do not
// turn the result into an estimate from the requested camera settings.
float separation(const Shot& s) {
    float center[2]{},span[2]{};
    for(unsigned eye=0;eye<2;++eye) {
        const auto& image=s.eye[eye];
        expect(image.size()==size_t(s.width)*s.height*4,"Incomplete stereo readback");
        int lastSign=0;
        unsigned count=0,previous=0;
        float lastValue=0;
        for(unsigned x=0;x<s.width;++x) {
            const auto* p=&image[(size_t(s.height/2)*s.width+x)*4];
            const float value=float(p[0])-float(p[2]);
            if(p[1]<85 || std::abs(value)<8)continue;
            const int sign=value<0?-1:1;
            if(lastSign && lastSign!=sign) {
                const float pixel=previous+.5f+(x-previous)*lastValue/(lastValue-value);
                const float slope=fake::horizontalRay(eye,pixel/s.width);
                center[eye]+=slope/15.f;
                span[eye]+=slope*(float(count)-7.f)*(16.f/280.f);
                ++count;
            }
            lastSign=sign;lastValue=value;previous=x;
        }
        std::printf("Eye %u, %u edges, centre %.6f, width %.6f.\n",eye,count,center[eye],span[eye]);
        expect(count==15 && span[eye]>.1f,"The calibration panel was not visible in both eyes");
    }
    const float mm=2800*(center[0]-center[1])/(.5f*(span[0]+span[1]));
    std::printf("World separation measured from the two submitted images %.2f mm.\n",mm);
    return mm;
}
struct World {
    ID3D11DeviceContext* ctx;
    ReferenceFrame& frame;
    Lens lens;
    unsigned next=1;
    void publish(unsigned id) {
        auto p=panel(lens,id,1.f);
        p->camera.position[1]=1.65f;
        p->avatar={{0.f,0.f,.85f},true};
        publishBatch(std::move(p));
    }
    // What LabControl does between two visits.
    void restart(Session& session,bool wait) {
        if(wait) {
            lab::retired=false;lab::discard=true;
            waitFor(session,[]{return lab::retired.load();},"The world did not give its images back");
        }
        lab::mapThrough=consumedBatch=importedBatch=0;lab::mapPauseTime=0;
        lab::failed=0;lab::shown=0;
        lab::panorama=lab::liveFront=lab::followPosition=lab::shadowScenery=false;
        lab::show=lab::continuous=lab::rememberTurns=lab::followAvatar=true;
        lab::staleAfterMs=60000;
        lab::retired=lab::discard=false;
        next=1;
    }
    void scene(Session& session) {
        const auto id=next++;
        publish(id);
        waitFor(session,[&]{return consumedBatch==id && lab::shown==id && session.status().projected;},"A scene was not shown");
    }
};
const fake::Head poses[]{{},{.05f,0,0,0,0},{0,0,.03f,0,0},{0,0,-.02f,.03f,.02f},{-.04f,.03f,.02f,.01f,-.03f},{0,0,0,0,-.05f}};

std::vector<Shot> visit(Session& session,bool first,unsigned settle) {
    std::vector<Shot> out;
    for(const auto& pose:poses) {
        const int token=fake::setHead(pose);
        waitFor(session,[&]{return at(token,true).token==token;},"No picture for a pose");
        Sleep(settle);
        Shot s;
        waitFor(session,[&]{s=at(token,first);return s.token==token && !s.eye[1].empty();},"No settled picture for a pose");
        out.push_back(std::move(s));
    }
    return out;
}
void start(Session& session,LUID id,Settings& settings,World& world,bool threaded) {
    settings.headThread=threaded;
    session.start(id,settings);
    session.selectGeometry(true);
    waitFor(session,[&]{return session.capturing();},"Session did not start");
    waitFor(session,[&]{return world.frame.submit(world.ctx,session.bridge);},"World was not received");
    world.restart(session,false);
    world.scene(session);world.scene(session);
    Sleep(500); // the opening room fades away
}
void stop(Session& session) {
    session.requestStop();session.join();
    const auto s=session.status();
    if(s.error)throw std::runtime_error(s.message);
    expect(fake::valid() && fake::clean(),"The session did not stop cleanly");
}

// Keep the session, scene, camera, optics and head pose fixed. Only change
// the settings a player can move in Picture. A restarted renderer or a
// differently placed observer could mask a stale settings snapshot.
void liveSliders(Session& session,Settings settings) {
    const auto id=lab::shown.load();
    const auto still=[&] {
        int token=fake::setHead(poses[0]);
        waitFor(session,[&]{return at(token,true).token==token;},"No stationary slider picture");
    };
    still();
    const auto measure=[&](float size,unsigned depth) {
        settings.worldScale=size;
        settings.stereoDepth=depth;
        session.configure(settings);
        // The rate report updates only every two seconds and can disable
        // a thread without a speed gain. Count submitted pictures instead.
        for(unsigned n=0;n<(settings.headThread?8u:2u);++n)still();
        const auto token=fake::setHead(poses[0]);
        waitFor(session,[&]{return at(token,true).token==token;},"Missing updated eye pair");
        expect(lab::shown.load()==id && session.status().head.active==settings.headThread,"Slider restarted the scene");
        const float expected=64.f/size*(depth*.01f);
        std::printf("Live world %.2f, stereo %u%%, expected %.2f mm. ",size,depth,expected);
        expect(std::abs(separation(at(token,true))-expected)<4.f,"World size or stereo depth did not apply live");
    };
    measure(1.f,100);
    measure(1.f,120);
    measure(2.f,120);
    measure(.5f,100);
    measure(1.f,118);
}

void pace() {
    HeadPace p;
    double now=1000;
    // 80 pictures and 27 worlds per second.
    for(int i=0;i<2000;++i,now+=12.5)expect(p.shown(now,now,12.5f,i%3==0),"A useful thread was given up");
    expect(!p.ease() && !p.missed(),"A steady display asked for room");
    // Every world costs a refresh.
    double display=now;
    for(int i=0;i<400;++i,now+=12.5)p.shown(now,display+=i%3?12.5:25,12.5f,i%3==0);
    expect(p.ease()==2 && p.missed()>50,"Missed refreshes were not answered");
    HeadPace same;
    bool useful=true;
    for(int i=0;i<900 && useful;++i,now+=25)useful=same.shown(now,now,12.5f,true);
    expect(!useful,"A thread without a gain was kept");
    // The same while another program has the graphics card proves nothing,
    // but the headset still gets its room. Judge again after the return.
    HeadPace busy;
    now=display=1000;
    for(int i=0;i<900;++i,now+=25)
        expect(busy.shown(now,display+=25,12.5f,true,false),"Another program's load ended the thread");
    expect(busy.ease()==2,"The headset got no room under another program's load");
    int left=0;
    while(left<900 && busy.shown(now,display+=25,12.5f,true)) {++left;now+=25;}
    expect(left>390 && left<410,"The thread was not judged on its own time after the return");
}

// Depth Mode with a capture on its way, as LabControl parks True VR. The
// producer resumes at once only if that capture is still taken. The picture
// from before must not come back as the live world.
void park(Session& session,World& world) {
    lab::staleAfterMs=650;
    for(int i=0;i<3;++i) {
        lab::show=false;
        session.selectGeometry(false);
        waitFor(session,[&]{return session.status().projected && !lab::shown;},"Depth Mode did not start");
        Sleep(60); // the last request for True VR is long gone
        const auto id=world.next++;
        world.publish(id);
        waitFor(session,[&]{return canRecapture(id);},"Depth Mode left a capture behind");
        Sleep(700);
        const auto next=world.next++;
        lab::show=true;
        session.selectGeometry(true);
        world.publish(next);
        waitFor(session,[&] {
            const auto shown=lab::shown.load();
            expect(!shown || shown==next,"The world from before Depth Mode came back");
            return shown==next && session.status().projected;
        },"A scene was not shown after Depth Mode");
        expect(session.status().head.active && !session.status().head.failed,
               "Switching to Depth Mode retired the stereo worker");
    }
    lab::staleAfterMs=60000;
}
// The world stops for a while. The age that steering uses goes on.
void age(Session& session,World& world) {
    const auto published=GetTickCount64();
    world.scene(session);
    // Hold the CPU before it queues the completion fence, longer than the
    // driver's entire timeout. This must not count as a hung graphics card.
    WorldThread::testDelayMs=2150;
    unsigned most=0;
    waitFor(session,[&] {
        const unsigned started=lab::ageMs,now=lab::steeringAge();
        const auto real=unsigned(GetTickCount64()-published);
        expect(now<=real+50,"Steering uses an age before the scene was made");
        if(lab::ageMs==started && now>started)most=std::max(most,now-started);
        // The age is only published while the pair is on display. At one
        // second the headset switches to holding the room and stops steering.
        return most>=400;
    },"The age of the shown scene stood still with the world");
    WorldThread::testDelayMs=0;
    std::printf("A scene grew %u ms older on display within one world pair.\n",most);
    world.scene(session);
    expect(WorldThread::testLongestDelayMs>=2150,"The intended CPU stall was not exercised");
    expect(session.status().head.active && !session.status().head.failed,
           "Slow CPU preparation was mistaken for GPU failure");
}
// Pairs overtaken by the next one while the headset thread is held up. The
// scenes that came in with them must still be reported, each one once.
void overtaken(Session& session,World& world) {
    unsigned serial=session.status().pacing.serial,imports=0,scenes=0,unread=0;
    const auto window=[&] {
        const auto p=session.status().pacing;
        if(!p.serial || p.serial==serial)return false;
        unread+=p.serial-serial-1; // reports this thread was too late for
        serial=p.serial;imports+=p.imports;
        return true;
    };
    waitFor(session,window,"No pacing report");
    imports=unread=0;
    const unsigned before=WorldThread::testSkipped;
    WorldThread::testDelayMs=100;
    for(;scenes<12;++scenes) {
        const auto id=world.next++;
        world.publish(id);
        waitFor(session,[&]{window();return importedBatch==id || consumedBatch==id;},"A scene was not taken");
        // The pair with this scene is under way. Ask for the next one, then
        // look away until both are finished.
        fake::onNextPair([]{fake::onNextPair([]{Sleep(450);});});
        waitFor(session,[&]{window();return consumedBatch==id;},"A scene was not drawn");
    }
    WorldThread::testDelayMs=0;
    const unsigned lost=WorldThread::testSkipped-before;
    Sleep(200);
    window();
    // One scene is reported per refresh, so a slow display may need another report.
    for(int i=0;i<3 && (!i || imports<scenes);++i)waitFor(session,window,"No pacing report after the scenes");
    std::printf("%u scenes, %u pairs overtaken, %u imports reported, %u reports unread.\n",scenes,lost,imports,unread);
    expect(lost>0,"No pair was overtaken");
    expect(imports==scenes || (unread && imports<scenes),"The report misses scenes of overtaken pairs");
}

void step(const char* what) {
    static const auto began=GetTickCount64();
    std::printf("%6.1f s  %s\n",double(GetTickCount64()-began)*.001,what);
    std::fflush(stdout);
}
// A worker can be displaying a pair from before the latest mouse count.
// Both stereo origins, the camera arm and the angle given to aiming must
// still describe the same pose. Neither lag nor a headset turn is input.
void fromDesk() {
    auto storage=std::make_unique<WorldPair>();
    auto& pair=*storage;
    const WalkAvatar player{{4,3,7},true};
    auto& c=pair.seat.source;
    c.aspect=16.f/9;c.fov=1.1f;c.front[2]=c.up[1]=1;
    c.position[0]=4;c.position[1]=5;c.position[2]=-7;
    WalkAnchor boom;
    for(int i=0;i<2;++i) {
        auto& eye=pair.seats[i];
        eye.position[0]=i?.03776f:-.03776f;eye.orientation[3]=1;
    }
    for(unsigned mode:{0u,2u}) for(float sign:{-1.f,1.f}) {
        constexpr float pi=3.14159265f;
        const float start=sign*(pi-.003f),delta=.012f*sign;
        const auto heading=std::remainder(start+delta,2*pi);
        pair.seat.desk=start;
        pair.seat.observer=boom.measure(c,player,14.f,2.f,start,mode);
        pair.seat.orbit=mode?OrbitSample{14,2,.21f,true}:OrbitSample{};
        pair.seat.turn={120,150,145};
        auto before=pair.seat.observer;
        if(mode)expect(before.orbit(c,pair.seat.orbit,pair.seats[0],pair.seats[1]),"Original pivot");
        Eye fresh[2]{pair.seats[0],pair.seats[1]},out[2]{};
        for(unsigned i=0;i<2;++i) {
            pair.seat.placed[i]=pair.seats[i];
            expect(before.apply(c,pair.seat.placed[i]),"Original eye");
            fresh[i].orientation[1]=.014f;
            fresh[i].orientation[3]=std::sqrt(1-.014f*.014f);
            fresh[i].position[1]=.04f;
        }
        auto reference=boom.measure(c,player,14.f,2.f,heading,mode);
        if(mode)expect(reference.orbit(c,pair.seat.orbit,fresh[0],fresh[1]),"Reference pivot");
        float yaw=0;
        WalkObserver observer{};
        TrackedView view;
        view.valid=true;view.desk=heading;view.turn={120,179,175};
        expect(HeadView::place(pair,fresh,out,observer,view,&yaw)==bool(mode),"Wrong permission for orbit");
        expect(std::abs(yaw-heading)<2.e-6f,"Pointer followed the old yaw");
        for(unsigned i=0;i<2;++i) {
            auto test=fresh[i];
            expect(reference.apply(c,test),"Reference eye");
            for(int j=0;j<3;++j)
                expect(std::abs(test.position[j]-out[i].position[j])<.0001f,"Mouse turn lost the pivot");
            float dot=0;
            for(int j=0;j<4;++j)dot+=test.orientation[j]*out[i].orientation[j];
            expect(std::abs(dot)>.999999f,"Head turn was applied twice");
        }
        const auto untouched=[&] {
            HeadView::place(pair,fresh,out,observer,view,&yaw);
            expect(yaw==start,"Turn crossed a cut, expired, held or delayed pair");
        };
        pair.held=true;untouched();pair.held=false;
        if(!mode) {
            pair.seat.turn.turnArc=.04f;
            HeadView::place(pair,fresh,out,observer,view,&yaw);
            expect(std::abs(std::remainder(yaw-heading,2*pi))<.00001f,"Allowed turn did not follow the pointer");
            for(unsigned i=0;i<2;++i) {
                fresh[i].position[1]=.41f;
                untouched();
                auto unchanged=fresh[i];
                expect(before.apply(c,unchanged),"Large lean reference");
                for(int k=0;k<3;++k)
                    expect(std::abs(out[i].position[k]-unchanged.position[k])<1.e-4f,"Contact changed headset translation");
                fresh[i].position[1]=.04f;
            }
            pair.seat.turn.turnArc=1.f;
        }
        pair.seat.delayed=true;untouched();pair.seat.delayed=false;
        view.turn.clock=170;untouched();view.turn.clock=120;
        view.turn.sample=280;untouched();view.turn.sample=179;
        view.turn.drag=0;pair.seat.turn.drag=0;untouched();
    }
}
// Put just one eye over the ordinary travel limit. Direction still
// updates, but placement and pointer eligibility must be decided as a pair.
void travelLimit() {
    auto storage=std::make_unique<WorldPair>();
    auto& pair=*storage;
    const WalkAvatar player{{0,0,0},true};
    auto& c=pair.seat.source;
    c.aspect=16.f/9;c.fov=1.1f;c.front[2]=c.up[1]=1;
    c.position[1]=1.9f;c.position[2]=-14;
    const auto dist=[](const Eye& l,const Eye& r) {
        return std::hypot(l.position[0]-r.position[0],l.position[1]-r.position[1],l.position[2]-r.position[2]);
    };
    for(unsigned mode:{0u,2u})for(float sign:{-1.f,1.f})for(float ipd:{.052f,.064f,.07552f})
    for(float z:{.02f,.3f,1.5f,1.75f}) {
        WalkAnchor boom;
        pair.seat.desk=0;
        pair.seat.observer=boom.measure(c,player,14,1.9f,0,mode);
        pair.seat.orbit=mode?OrbitSample{14,1.9f,0,true}:OrbitSample{};
        Eye fresh[2]{},out[2]{};
        const auto yaw=sign*.10617f;
        for(unsigned i=0;i<2;++i) {
            const auto x=i?.5f*ipd:-.5f*ipd;
            pair.seats[i].position[0]=x;
            pair.seats[i].orientation[3]=1;
            fresh[i].position[0]=x*std::cos(yaw);
            fresh[i].position[2]=z-x*std::sin(yaw);
            fresh[i].orientation[1]=std::sin(yaw*.5f);
            fresh[i].orientation[3]=std::cos(yaw*.5f);
        }
        auto drawn=pair.seat.observer;
        if(mode)expect(drawn.orbit(c,pair.seat.orbit,pair.seats[0],pair.seats[1]),"Missing original boom");
        Eye predicted[2]{fresh[0],fresh[1]};
        for(unsigned i=0;i<2;++i) {
            pair.seat.placed[i]=pair.seats[i];
            expect(drawn.apply(c,pair.seat.placed[i]) && drawn.apply(c,predicted[i]),"Missing eye");
        }
        if(z==1.5f)expect(EyeWarp::withinTravel(predicted[0],pair.seat.placed[0],false)!=
                          EyeWarp::withinTravel(predicted[1],pair.seat.placed[1],false),"Need asymmetric refusal");
        WalkObserver observer{};
        float heading=1;
        const bool wide=HeadView::place(pair,fresh,out,observer,{},&heading);
        expect(wide==(mode && z<.28f) && heading==0,"Lost orbit permission or picked up desk motion");
        expect(observer.valid==(z<1.5f),"Wrong ray authority on recenter");
        expect(std::abs(dist(out[0],out[1])-ipd)<1.e-5f,"Warp split the stereo pair");
        for(unsigned i=0;i<2;++i) {
            expect(EyeWarp::withinTravel(out[i],pair.seat.placed[i],wide),"Retained only one eye");
            float dot=0;
            for(int k=0;k<4;++k)dot+=out[i].orientation[k]*predicted[i].orientation[k];
            expect(std::abs(dot)>.99999f,"Lost fresh head turn");
            for(int k=0;k<3;++k){
                if(!wide && observer.valid)expect(std::abs(out[i].position[k]-predicted[i].position[k])<.00001f,
                                                   "Dropped a legal lean or applied an unverified orbit");
                if(z>=1.5f)expect(std::abs((out[1].position[k]-out[0].position[k])-
                                 (predicted[1].position[k]-predicted[0].position[k]))<.00001f,
                                 "Recenter used old binocular axis");
            }
        }
    }
}
// Synthetic display pairs with the original 14 m GW2 zoom and a very
// different Fixed observer. Stereo, cursor and the Depth query must end
// up at the same native position even after a turn/lean and a newer post.
void fromNativeDepth() {
    auto storage=std::make_unique<WorldPair>();
    auto& pair=*storage;
    auto& source=pair.seat.source;
    source.aspect=16.f/9;source.fov=1.12f;source.front[2]=source.up[1]=1;
    const WalkAvatar player{{-653,37,406},true};
    source.position[0]=-653;source.position[1]=39;source.position[2]=392;
    pair.generation=87;
    WalkAnchor boom;
    auto detached=boom.measure(source,player,2.8f,1.9f,0,0);
    expect(detached.valid && detached.pos[2]-source.position[2]>11,"Need the detached control");
    float peak=0,rayError=0;
    unsigned count=0;
    for(const float pitch:{0.f,-.23f,.38f})
    for(auto drive:{DepthDrive::Mouse,DepthDrive::Head})
    for(const float ipd:{.052f,.064f,.07552f})
    for(const float head:{-3.08f,-1.57f,-.08f,0.f,.04f,1.4f,3.01f})
    for(const float yawDelta:{-.63f,.01f,.75f})
    for(const float lean:{0.f,.125f}) {
        const bool orbit=drive==DepthDrive::Head;
        auto& base=pair.seat.observer;
        base=detached;
        pair.seat.desk=0;
        expect(base.depthPosition(source,source,pair.seat.desk,drive),"No native initial camera");
        FrameInfo packet;
        packet.generation=87;
        packet.trueDepth=packet.cameraOnly=true;
        packet.deskYaw=.023f;
        packet.mousePitch=pitch*57.295779513f;
        auto& cam=packet.camera;
        cam=source;
        cam.position[0]+=.44f;cam.position[1]-=.15f;cam.position[2]+=.63f;
        const float u=std::sin(yawDelta),f=std::cos(yawDelta),v=std::sin(.23f),h=std::cos(.23f);
        cam.front[0]=-u*h;cam.front[1]=-v;cam.front[2]=f*h;
        cam.up[0]=-u*v;cam.up[1]=h;cam.up[2]=f*v;
        const float expectedYaw=orbit?packet.deskYaw:yawDelta;
        Eye fresh[2]{},out[2]{};
        for(int i=0;i<2;++i) {
            const float half=(i?.5f:-.5f)*ipd;
            Eye e;
            e.position[0]=half;
            pair.seats[i]=e;
            expect(base.apply(source,e),"No initial eye");
            pair.seat.placed[i]=e;
            auto& eye=fresh[i];
            eye.left=i?-.97f:-1.21f;eye.right=i?1.21f:.97f;
            eye.down=-.91f;eye.up=1.05f;
            eye.position[0]=lean+half*std::cos(head);
            eye.position[1]=.2f*lean;
            eye.position[2]=-half*std::sin(head)-.37f*lean;
            const float a=.5f*(head+(i?.04f:-.04f));
            eye.orientation[0]=std::sin(a)*std::sin(.06f);
            eye.orientation[1]=std::sin(a)*std::cos(.06f);
            eye.orientation[2]=std::cos(a)*std::sin(.06f);
            eye.orientation[3]=std::cos(a)*std::cos(.06f);
        }
        WalkObserver at{};
        float yaw=0;
        TrackedView preview;
        preview.valid=true;preview.desk=.06f;preview.turn={120,179,175};
        const bool wide=HeadView::place(pair,fresh,out,at,preview,&yaw,{},&packet);
        expect(wide==orbit && at.follows(cam,drive),"Desk boom still controls native position");
        expect(std::abs(yaw-expectedYaw)<.00001f,"New packet yaw and tracking yaw combined twice");
        EyeWarp::Center live{};
        live.lens={1.1f,.71f};live.zFar=500;live.weight=1;
        expect(relativeCamera(source,cam,live.toGame),"No camera registration");
        auto identity=live;
        expect(relativeCamera(cam,cam,identity.toGame),"Missing identity");
        for(int i=0;i<2;++i) {
            auto ref=fresh[i];
            // Rotate the reference eye about desk right, independently
            // of the renderer. Include lean, binocular cant and roll.
            auto q=ref.orientation;
            const float cp=std::cos(.5f*pitch),sp=std::sin(.5f*pitch);
            const float x=q[0],y=q[1],z=q[2],w=q[3];
            q[0]=cp*x+sp*w;q[1]=cp*y-sp*z;q[2]=cp*z+sp*y;q[3]=cp*w-sp*x;
            const float py=ref.position[1],pz=ref.position[2];
            ref.position[1]=std::cos(pitch)*py-std::sin(pitch)*pz;
            ref.position[2]=std::sin(pitch)*py+std::cos(pitch)*pz;
            expect(Heading::desk(cam,expectedYaw,ref),"Missing direct view");
            EyeWarp::Projection a{},b{};
            expect(EyeWarp::project(out[i],live,a) && EyeWarp::project(ref,identity,b),"Projection failed");
            for(auto vpair : {std::pair{a.right,b.right},std::pair{a.up,b.up},std::pair{a.forward,b.forward}}) {
                for(int k=0;k<3;++k)rayError=std::max(rayError,std::abs(vpair.first[k]-vpair.second[k]));
                peak=std::max(peak,std::abs(vpair.first[3]-vpair.second[3]));
            }
        }
        HeadPoseSample pose;pose.valid=true;pose.stamp=100;pose.epoch=1;pose.yaw=head;
        const auto rig=PointerRig::locate(pose,fresh[0],fresh[1],yaw,at.pos,at.avatar,orbit,87,at.tuning);
        expect(rig.current(100,orbit,87,1)!=nullptr,"Lost the hand during camera alignment");
        expect(std::abs(rig.deskPitch-pitch)<.00001f,"Hand used a different pitch from the center");
        // Source above has world-aligned axes. The physical eye midpoint
        // must equal the independently reconstructed world ray origin.
        for(int k=0;k<3;++k) {
            const float p=.5f*(out[0].position[k]+out[1].position[k])*(k==2?-1.f:1.f);
            expect(std::abs((rig.origin[k]-source.position[k])-p)<.0001f,"Ray no longer shares origin");
        }
        ++count;
        const auto refuse=[&](FrameInfo bad) {
            HeadView::place(pair,fresh,out,at,preview,&yaw,{},&bad);
            expect(at.follows(source,drive) && !at.follows(cam,drive) && yaw==0 && !at.tuning.drag,
                   "Stale packet moved either eye");
        };
        auto bad=packet;bad.camera.position[0]+=7;refuse(bad);
        bad=packet;++bad.generation;refuse(bad);
        bad=packet;bad.trueDepth=false;refuse(bad);
        bad=packet;bad.camera.front[0]=NAN;refuse(bad);
        bad=packet;bad.mousePitch=NAN;refuse(bad);
        bad=packet;bad.panel=GamePanel::Loading;refuse(bad);
    }
    std::printf("Shared native camera. %u pairs. Peak origin error %.8f m, axis error %.8f.\n",count,peak,rayError);
    expect(count==756 && peak<.001f && rayError<.00001f,"Eyes do not match native depth camera");
}
void turnCuts() {
    auto storage=std::make_unique<WorldPair>();
    auto& pair=*storage;
    pair.generation=88;
    auto& source=pair.seat.source;
    source.aspect=16.f/9;source.fov=1.12f;source.front[2]=source.up[1]=1;
    source.position[1]=2;source.position[2]=-14;
    FrameInfo first{};
    first.camera=source;
    first.trueDepth=first.cameraOnly=true;
    first.pivot.clock=935;first.capturedMs=1000;first.sequence=100;
    first.generation=pair.generation;first.map=350;
    pair.nativeTurn=DepthTurn::read(first);
    auto next=first;
    ++next.sequence;
    next.capturedMs+=55;
    const float a=.36f;
    next.camera.front[0]=-std::sin(a);next.camera.front[2]=std::cos(a);
    next.camera.position[0]=-14*next.camera.front[0];
    next.camera.position[2]=-14*next.camera.front[2];
    for(const auto drive:{DepthDrive::Mouse,DepthDrive::Head}) {
        auto& base=pair.seat.observer;
        base={};base.valid=true;pair.seat.desk=0;
        expect(base.depthPosition(source,source,pair.seat.desk,drive),"No initial camera for cut check");
        for(unsigned i=0;i<2;++i) {
            auto& room=pair.seats[i];
            room.position[0]=i?.032f:-.032f;
            pair.seat.placed[i]=room;
            expect(base.apply(source,pair.seat.placed[i]),"Eyes could not be placed at start");
        }
        auto check=[&](const FrameInfo& image,bool continuous,bool roomJump=false) {
            Eye fresh[2]{pair.seats[0],pair.seats[1]},out[2]{};
            if(roomJump)fresh[1].position[2]+=.30f;
            EyeWarp::Surround shift{{9,9,9}};
            WalkObserver placed;
            float yaw=0;
            const bool wide=HeadView::place(pair,fresh,out,placed,{},&yaw,{},&image,&shift);
            expect(shift.limited()==continuous,"Leaked surround offset or lost a continuous turn");
            expect(placed.follows(continuous?next.camera:source,drive),"Incorrect turn across a cut");
            for(int i=0;i<2;++i)
                expect(EyeWarp::withinTravel(shift.sample(out[i]),pair.seat.placed[i],wide),"Unsafe turn sample");
        };
        check(next,true);
        check(next,false,true);
        auto bad=next;bad.pivot.clock=0;check(bad,false);
        bad=next;++bad.pivot.clock;check(bad,false);
        bad=next;++bad.map;check(bad,false);
        bad=next;++bad.generation;check(bad,false);
        bad=next;bad.sequence=first.sequence;check(bad,false);
        bad=next;bad.capturedMs=first.capturedMs+251;check(bad,false);
        bad=next;bad.capturedMs=first.capturedMs-1;check(bad,false);
        bad=next;bad.pivot.feet[0]=NAN;check(bad,false);
        bad=next;bad.camera.position[1]+=7;check(bad,false);
        bad=next;bad.camera.position[0]+=7;bad.pivot.feet[0]+=7;check(bad,false);
        bad=next;bad.cameraOnly=false;check(bad,false);
        bad=next;bad.panel=GamePanel::WorldMap;check(bad,false);
        pair.held=true;check(next,false);pair.held=false;
    }
    // Walk over the transfer limit in both directions in 1 mm increments.
    // Changing only the old sampling origin must never move the IPD.
    Eye from[2]{},to[2]{};
    from[0].position[0]=-.065f;from[1].position[0]=.065f;
    for(float sign:{-1.f,1.f}) {
        float prev=0;
        for(unsigned step=0;step<15001;++step) {
            const float x=step*.001f*sign;
            to[0].position[0]=x-.02f;to[1].position[0]=x+.02f;
            EyeWarp::Surround s;
            expect(DepthTurn::surround(from,to,s),"Bounded sample rejected");
            const float l=s.sample(to[0]).position[0],r=s.sample(to[1]).position[0];
            const float sample=.5f*(l+r);
            const float diff=sign*(sample-prev);
            expect(std::abs(r-l-.04f)<.00001f && diff>-.00001f && diff<.00101f,
                   "Changed binocular axis or snapped to a different surround");
            prev=sample;
        }
    }
    std::puts("Native turn: cuts, one-eye discontinuity, both drives and continuous travel limit passed.");
}
// Replay native turns against an intentionally slower stereo surround.
// No input driver, device or desktop. A reversal means the submitted desk
// angle stepped against an advancing native camera, not just a missed tick.
void nativeTurns() {
    turnCuts();
    auto storage=std::make_unique<WorldPair>();
    auto& pair=*storage;
    auto& source=pair.seat.source;
    source.aspect=16.f/9;source.fov=1.12f;source.front[2]=source.up[1]=1;
    source.position[0]=-653;source.position[1]=39;source.position[2]=392;
    pair.generation=87;
    constexpr float rad=.01745329252f;
    struct Totals {unsigned views{},lost{},reverse{},limited{};float peak{};};
    Totals all;
    for(const int speed:{0,30,60,120,200,320}) {
        Totals band;
        for(const int hz:{72,90,120})
        for(const float boom:{6.f,14.f,22.f})
        for(const int gap:{2,4,6}) // up to 100 ms between completed pairs
        for(const float side:{-1.f,1.f})
        for(const bool walk:{false,true}) {
            const auto angle=[&](int tick) {
                // First hold, turn, release, reverse, stop. Cross the yaw wrap.
                return 3.08f+side*speed*rad/60*float(std::clamp(tick-10,0,23)-std::clamp(tick-41,0,23));
            };
            const auto frame=[&](int tick,FrameInfo& packet,float (&feet)[3]) {
                const float a=angle(tick);
                const float tilt=walk && speed?.2f+.13f*std::sin(.15f*tick):.2f;
                const float u=std::sin(a),f=std::cos(a),v=std::sin(tilt),h=std::cos(tilt);
                feet[0]=-653+(walk?tick*.075f:0.f);feet[1]=37;feet[2]=406;
                packet.generation=87;packet.sequence=tick+1;packet.map=350;
                packet.capturedMs=1000+tick*1000/60;
                packet.trueDepth=packet.cameraOnly=true;
                packet.deskYaw=std::remainder(a,2*3.14159265f);
                auto& c=packet.camera;
                c=source;
                c.position[0]=feet[0]+boom*h*u+.13f*f;
                c.position[1]=feet[1]+2+boom*v;
                c.position[2]=feet[2]-boom*h*f+.13f*u;
                c.front[0]=-u*h;c.front[1]=-v;c.front[2]=f*h;
                c.up[0]=-u*v;c.up[1]=h;c.up[2]=f*v;
            };
            float shown=angle(0),game=shown;
            const auto locate=[&](Eye& eye,int i,float tick) {
                const float head=walk?.35f*std::sin(tick*.21f):0.f;
                const float half=(i?.5f:-.5f)*(walk?.07552f:.064f);
                eye.left=i?-.97f:-1.21f;eye.right=i?1.21f:.97f;eye.down=-.91f;eye.up=1.05f;
                eye.position[0]=half*std::cos(head)+(walk?.12f*std::sin(.05f*tick):0.f);
                eye.position[2]=-half*std::sin(head);
                eye.orientation[1]=std::sin(.5f*head);eye.orientation[3]=std::cos(.5f*head);
            };
            CameraTrack track;
            double clocks[80]{};
            for(int tick=0;tick<80;++tick) {
                FrameInfo f;
                float feet[3]{};
                frame(tick,f,feet);
                track.record(f.generation,1000+tick*1000./60.,f.camera.position,f.deskYaw,0,0,
                             feet,f.capturedMs,f.camera.front,false);
                clocks[tick]=track.sourceClock();
            }
            for(int step=0;step<hz*4/3;++step) {
                const int tick=step*60/hz;
                const int old=std::max(0,tick/gap*gap-1);
                FrameInfo prior,packet;
                float then[3]{},now[3]{};
                frame(old,prior,then);frame(tick,packet,now);
                prior.pivot.clock=clocks[old];packet.pivot.clock=clocks[tick];
                std::copy_n(then,3,prior.pivot.feet);std::copy_n(now,3,packet.pivot.feet);
                pair.nativeTurn=DepthTurn::read(prior);
                auto& base=pair.seat.observer;
                base={};base.valid=true;std::copy_n(then,3,base.avatar);
                pair.seat.desk=prior.deskYaw;
                expect(base.depthPosition(source,prior.camera,pair.seat.desk,DepthDrive::Mouse),"Missing turn origin");
                Eye fresh[2]{},out[2]{};
                for(int i=0;i<2;++i) {
                    locate(pair.seats[i],i,float(old));
                    pair.seat.placed[i]=pair.seats[i];
                    expect(base.apply(source,pair.seat.placed[i]),"Missing original turn eye");
                    locate(fresh[i],i,step*60.f/hz);
                }
                WalkObserver at;
                float yaw=0;
                EyeWarp::Surround bound;
                const bool wide=HeadView::place(pair,fresh,out,at,{},&yaw,{},&packet,&bound);
                constexpr float tau=6.28318530718f;
                const float delta=std::remainder(yaw-shown,tau);
                const float request=std::remainder(packet.deskYaw-game,tau);
                const float error=std::abs(std::remainder(yaw-packet.deskYaw,tau))/rad;
                const bool kept=at.follows(packet.camera,DepthDrive::Mouse) && error<.001f;
                for(auto* t:{&band,&all}) {
                    ++t->views;
                    if(!kept)++t->lost;
                    if(bound.limited())++t->limited;
                    if(request*delta<-.000001f)++t->reverse;
                    t->peak=std::max(t->peak,error);
                }
                for(unsigned i=0;i<2;++i)
                    expect(EyeWarp::withinTravel(bound.sample(out[i]),pair.seat.placed[i],wide),"Exceeded surround travel");
                HeadPoseSample head;head.valid=true;head.stamp=100;head.epoch=1;
                const auto rig=PointerRig::locate(head,fresh[0],fresh[1],yaw,at.pos,at.avatar,false,87);
                expect(rig.time && kept,"Lost camera or ray on a continuous turn");
                for(int k=0;k<3;++k) {
                    const float p=.5f*(out[0].position[k]+out[1].position[k])*(k==2?-1.f:1.f);
                    expect(std::abs((rig.origin[k]-source.position[k])-p)<.0002f &&
                           std::abs(rig.arm[k]+now[k]-packet.camera.position[k])<.0002f,
                           "Ray followed old scenery or pivot instead of native eyes");
                    const float a=bound.sample(out[0]).position[k],b=bound.sample(out[1]).position[k];
                    expect(std::abs((a-b)-(out[0].position[k]-out[1].position[k]))<.00001f,
                           "Split the binocular axis");
                }
                shown=yaw;game=packet.deskYaw;
            }
        }
        std::printf("Turn %3d deg/s, %u views, %u lost, %u reversed, %u limited, max %.3f deg.\n",
                    speed,band.views,band.lost,band.reverse,band.limited,band.peak);
        if(!speed)expect(!band.lost && !band.reverse,"Lost stationary or straight-walking center");
    }
    std::printf("Turn total %u views, %u lost, %u reversed, %u limited, max %.3f deg.\n",
                all.views,all.lost,all.reverse,all.limited,all.peak);
    expect(all.views==81216 && !all.lost && !all.reverse && all.limited && all.peak<.001f,
           "A continuous native turn dropped, reversed or missed the surround limit");
}
// TD-08. The old scene and the camera paired with it have different
// ages. Isolate one changed condition at a time, then combine them.
void sweepCuts() {
    // Keep the original endpoint protection, even if two similar
    // endpoints straddle an unobserved or discontinuous middle sample.
    Eye seat[2]{};
    const auto witness=[](NativeSweep& s,FrameInfo f) {
        f.pivot.sweep=s.record(f.generation,double(f.capturedMs),f.pivot.clock,f.camera.position,
                               f.camera.front,f.pivot.feet);
        return f;
    };
    const auto view=[](unsigned offset) {
        FrameInfo f{};
        f.generation=3;f.sequence=offset+1;f.capturedMs=1050+offset;
        f.trueDepth=f.cameraOnly=true;f.pivot.clock=1000+offset;f.map=350;
        f.camera.front[2]=f.camera.up[1]=1;
        f.camera.position[2]=-10;f.camera.position[1]=2;
        return f;
    };
    for(int j=0;j<12;++j) {
        NativeSweep stream;
        auto a=witness(stream,view(0));
        auto b=view(50);
        switch(j) {
        case 0: break;
        case 1: b.pivot.feet[0]=5;b.camera.position[0]=5;break;
        case 2: ++b.generation;break;
        case 3: b.camera.front[2]=0;break;
        case 4: b.camera.position[1]+=2;break;
        case 5: b.camera.position[2]-=2;break;
        case 6: b.camera.position[0]=2;break;
        case 7: b.pivot.clock=0;break;
        case 8: b.camera.front[0]=1;b.camera.front[2]=0;
                b.camera.position[0]=-10;b.camera.position[2]=0;break;
        case 9: stream.clear();witness(stream,a);break;
        case 10: b.capturedMs=a.capturedMs;b.pivot.clock=a.pivot.clock;break;
        case 11: b.generation=0;break;
        }
        witness(stream,b);
        auto c=witness(stream,view(100));
        SweepResult result{};
        auto start=DepthTurn::read(a);
        const bool ok=start.continues(c,seat,seat,&result);
        expect(ok==(j==0) && ok==result.extended && result.gate==SweepGate::Clock,
               "A broken interval joined or a valid interval got cut");
    }
    NativeSweep stream;
    const auto origin=witness(stream,view(0));
    auto start=DepthTurn::read(origin);
    auto a=witness(stream,view(101));
    expect(!start.continues(a,seat,seat),"Missing interval authorized a camera cut");
    stream.clear();
    start=DepthTurn::read(witness(stream,view(0)));
    for(unsigned t=100;t<400;t+=100)witness(stream,view(t));
    const auto end=witness(stream,view(400));
    expect(start.continues(end,seat,seat),"Known continuous path rejected");
    for(unsigned k=0;k<10;++k) {
        auto b=end;
        Eye fresh[2]{};
        switch(k) {
        case 0: ++b.map;break;
        case 1: b.sequence=origin.sequence;break;
        case 2: b.trueDepth=false;break;
        case 3: b.cameraOnly=false;break;
        case 4: b.pivot.feet[0]=4;b.camera.position[0]=4;break;
        case 5: b.capturedMs-=25;break;
        case 6: b.camera.position[0]=1;break;
        case 7: b.pivot.clock=1234;break;
        case 8: fresh[0].position[2]=.3f;break;
        case 9: b.camera.front[0]=.4f;break;
        }
        expect(!start.continues(b,seat,fresh),"Accepted a mismatched camera sample");
    }
    auto expired=witness(stream,view(500));
    expect(!start.continues(expired,seat,seat),"Kept a center past the peripheral lifetime");
}

void unevenTurns() {
    sweepCuts();
    auto storage=std::make_unique<WorldPair>();
    auto& pair=*storage;
    pair.generation=502;
    const auto drive=DepthDrive::Mouse;
    auto& source=pair.seat.source;
    source.aspect=16.f/9;source.fov=1.12f;source.front[2]=source.up[1]=1;
    source.position[0]=-423;source.position[1]=29;source.position[2]=-652;
    constexpr float rad=.01745329252f,tau=6.28318530718f;
    enum Band { Control,Radial,Cadence,Late,Compound,Count };
    constexpr const char* names[]{"fixed","arm","cadence","lag","mixed"};
    for(int band=0;band<Count;++band){
        unsigned views=0,lost=0,reversed=0,snap=0,accepted=0,failed[5]{};
        float peak=0;
        for(int hz:{72,90,120,144})
        for(float speed:{-180.f,90.f,230.f})
        for(float reach:{7.f,14.f,20.f}){
            CameraTrack stream;NativeSweep sweep;
            constexpr unsigned len=110;
            auto table=std::make_unique<FrameInfo[]>(len);
            const bool arm=band==Radial || band==Compound;
            const bool slow=band==Cadence || band==Compound;
            const bool late=band==Late || band==Compound;
            const auto sample=[&](float t){
                return rad*speed*(std::clamp(t-.09f,0.f,.85f)-std::clamp(t-1.03f,0.f,.85f));
            };
            uint64_t clock=1000;
            for(unsigned j=0;j<len;++j){
                // No missing pose. A slower native post and an older
                // worker request must be distinguishable observations.
                if(j)clock+=slow && j%11==7 ? 78u:(20u+j%4*3u);
                const float t=float(clock-1000)*.001f;
                const float yaw=sample(t);
                const float angle=.28f+.20f*std::sin(6.f*t);
                const float si=std::sin(yaw),co=std::cos(yaw);
                const float ca=std::cos(angle),sa=std::sin(angle);
                const float boom=reach+(arm?2.5f*std::sin(t*6.5f):0.f);
                auto& f=table[j];
                f.generation=pair.generation;f.map=350;
                f.sequence=j+100;f.cameraOnly=f.trueDepth=true;
                f.deskYaw=std::remainder(yaw,tau);f.capturedMs=clock;
                auto& eyes=f.camera;eyes=source;
                auto& feet=f.pivot.feet;
                feet[0]=-423+3.7f*t;feet[1]=27;feet[2]=-638+1.2f*t;
                eyes.front[0]=-si*ca;eyes.front[1]=-sa;eyes.front[2]=co*ca;
                eyes.up[0]=-si*sa;eyes.up[1]=ca;eyes.up[2]=co*sa;
                eyes.position[0]=feet[0]-boom*eyes.front[0]+.18f*co;
                eyes.position[1]=feet[1]-boom*eyes.front[1]+2.f;
                eyes.position[2]=feet[2]-boom*eyes.front[2]+.18f*si;
                stream.record(f.generation,double(f.capturedMs),eyes.position,f.deskYaw,0,0,
                              feet,f.capturedMs,eyes.front,false);
                f.pivot.clock=stream.sourceClock();
                f.pivot.sweep=sweep.record(f.generation,double(f.capturedMs),f.pivot.clock,
                                           eyes.position,eyes.front,feet);
            }
            const auto locate=[](Eye& e,unsigned i,float t) {
                const float turn=.25f*std::sin(6*t),ipd=(i?.032f:-.032f);
                e.position[0]=ipd*std::cos(turn)+.04f*std::sin(4.2f*t);
                e.position[1]=.05f*std::sin(t*.8f);
                e.position[2]=-ipd*std::sin(turn);
                e.orientation[1]=std::sin(.5f*turn);e.orientation[3]=std::cos(.5f*turn);
            };
            unsigned here=0,prior=0;
            float shown=0,game=0;
            for(int v=0;v<hz*2;++v){
                const uint64_t now=1000+uint64_t(v)*1000/hz;
                while(here+1<len && table[here+1].capturedMs<=now)++here;
                const uint64_t request=1000+((now-1000)/72)*72-(late ? 210u:63u);
                while(prior<here && table[prior+1].capturedMs<=request)++prior;
                const auto& base=table[prior];const auto& image=table[here];
                auto& observer=pair.seat.observer;
                observer={};observer.valid=true;pair.seat.desk=base.deskYaw;
                expect(observer.depthPosition(source,base.camera,pair.seat.desk,drive),"Bad sweep seat");
                pair.nativeTurn=DepthTurn::read(base);
                Eye fresh[2]{},out[2]{};
                for(unsigned i=0;i<2;++i){
                    locate(pair.seats[i],i,(base.capturedMs-1000)*.001f);
                    pair.seat.placed[i]=pair.seats[i];
                    expect(observer.apply(source,pair.seat.placed[i]),"Bad sweep eye");
                    locate(fresh[i],i,float(v)/hz);
                }
                WalkObserver placed;
                EyeWarp::Surround shift;
                float yaw{};
                const bool wide=HeadView::place(pair,fresh,out,placed,{},&yaw,{},&image,&shift);
                const float error=std::abs(std::remainder(yaw-image.deskYaw,tau));
                const float a=std::remainder(yaw-shown,tau),b=std::remainder(image.deskYaw-game,tau);
                ++views;
                reversed+=a*b<-.000001f;
                snap+=std::abs(a)>std::abs(b)+.01f;
                peak=std::max(peak,error/rad);
                if(!placed.follows(image.camera,drive) || error>.001f*rad){
                    ++lost;
                    const auto before=pair.nativeTurn,after=DepthTurn::read(image);
                    ++failed[!before.arm.valid || !after.arm.valid ? 0 :
                             before.pivot.clock!=image.pivot.clock ? 1 :
                             image.capturedMs-base.capturedMs>250 ? 2 :
                             !before.continues(image,pair.seats,fresh) ? 3:4];
                } else {
                    accepted+=shift.limited();
                    for(unsigned i=0;i<2;++i){
                        auto exact=fresh[i];
                        expect(placed.apply(source,exact),"Empty current seat");
                        for(int k=0;k<3;++k)
                            expect(std::abs(exact.position[k]-out[i].position[k])<.00001f,"Eye changed on sweep");
                    }
                }
                for(unsigned i=0;i<2;++i)
                    expect(EyeWarp::withinTravel(shift.sample(out[i]),pair.seat.placed[i],wide),"Exceeded old eye range");
                shown=yaw;game=image.deskYaw;
            }
        }
        std::printf("Sweeps %s n=%u lost=%u reverse=%u snap=%u limited=%u invalid=%u clock=%u age=%u endpoint=%u other=%u peak=%.3f deg.\n",
            names[band],views,lost,reversed,snap,accepted,failed[0],failed[1],failed[2],failed[3],failed[4],peak);
        expect(!lost && !reversed && !snap && peak<.001f,"Continuous sweep lost a center or reversed");
    }
}
void run(ID3D11Device* device,ID3D11DeviceContext* ctx) {
    fromDesk();travelLimit();fromNativeDepth();nativeTurns();unevenTurns();
    pace();
    step("Pictures from the ordinary renderer");
    const auto id=adapterId(device);
    ReferenceFrame frame;
    frame.init(device,ctx);
    Settings settings;
    settings.staticSource=settings.immersive=true;
    expect(settings.stereoDepth==100,"Headset spacing must be the default");
    settings.hud=settings.cursor=settings.worldCursor=settings.gameHud=false;
    World world{ctx,frame,frame.sample().info.lens};
    fake::observePixels(look);
    fake::refreshEvery(12);
    std::vector<Shot> truth;
    {
        fake::reset(id);
        Session session;
        start(session,id,settings,world,false);
        expect(!session.status().head.active,"The thread started without its setting");
        const auto original=visit(session,false,60);
        expect(std::abs(separation(original.front())-64.f)<4.f,"Wrong headset baseline");
        settings.stereoDepth=118;
        session.configure(settings);
        truth=visit(session,false,60);
        expect(std::abs(separation(truth.front())-75.52f)<4.f,"Wrong direct-view baseline");
        liveSliders(session,settings);
        stop(session);
    }
    step("The same poses with the thread");
    fake::reset(id);
    {std::lock_guard guard(shotLock);firsts.clear();}
    Session session;
    start(session,id,settings,world,true);
    expect(session.status().head.active && !session.status().head.failed,"The thread did not start");
    expect(fake::extensionQueries()==2 && session.status().extensions,
           "Threaded stereo and session status did not share the startup extension list");
    step("A queued completion with no further submission");
    const auto retries=WorldThread::testResubmits.load();
    WorldThread::testSkipPairFlush=true;
    waitFor(session,[]{return !WorldThread::testSkipPairFlush;},"No queued pair to finish");
    // WARP can also submit commands on its own. Completion may precede
    // the retry, but the worker must stay live through the next scene.
    world.scene(session);
    std::printf("Additional flushes while waiting for the queued event: %u.\n",
                WorldThread::testResubmits.load()-retries);
    expect(session.status().head.active && !session.status().head.failed,
           "A queued but unsubmitted event ended the stereo worker");
    fake::setHead(poses[0]);
    Sleep(300);
    // Exactly one lease for both eyes, taken after the runtime has
    // released the app from its wait. A finished pair may arrive inside it.
    static std::atomic<unsigned> atBegin{},picked{};
    picked=0;
    fake::onNextBegin([]{
        atBegin=HeadView::testSelections.load();
        fake::onNextPair([]{picked=1+HeadView::testSelections.load()-atBegin.load();});
    });
    waitFor(session,[]{return picked.load()!=0;},"No complete pair followed the wait");
    expect(picked==2,"A stale or split stereo pair was selected around the frame wait");
    const auto settled=visit(session,false,500);
    expect(std::abs(separation(settled.front())-75.52f)<4.f,"Wrong reprojected baseline");
    liveSliders(session,settings);
    for(size_t i=0;i<settled.size();++i) {
        const double e=difference(settled[i],truth[i]);
        std::printf("Pose %zu at rest differs by %.2f from the direct picture.\n",i,e);
        expect(e<4,"A settled picture is wrong");
    }
    // A slow world. The first picture of each new pose can only come from
    // the pair of the pose before.
    WorldThread::testDelayMs=250;
    fake::setHead(poses[0]);
    Sleep(900);
    const auto moved=visit(session,true,900);
    for(size_t i=1;i<moved.size();++i) {
        const double e=difference(moved[i],truth[i]),old=difference(truth[i-1],truth[i]);
        std::printf("Pose %zu one refresh later differs by %.2f, the old picture by %.2f.\n",i,e,old);
        expect(e<.3*old && e<8,"The picture did not follow the head");
    }
    // Six times as many pictures as worlds.
    WorldThread::testDelayMs=120;
    const auto serial=session.status().head.serial;
    waitFor(session,[&]{return session.status().head.serial>=serial+2;},"No rates were measured");
    const auto rate=session.status().head;
    std::printf("%.1f pictures, %.1f worlds per second, age %.0f ms.\n",rate.shown,rate.world,rate.ageMs);
    expect(rate.world>1 && rate.shown>2.5f*rate.world,"The headset waits for the world");
    WorldThread::testDelayMs=0;
    step("Overtaken pairs");
    overtaken(session,world);
    step("Age of a stalled world");
    age(session,world);
    step("Depth Mode and back");
    park(session,world);
    step("Restarts");
    // A new scene while running, then two complete restarts.
    world.scene(session);
    for(int i=0;i<2;++i) {
        // Two scenes in, a slow world keeps an old pair on display across
        // the restart. It must not count for the next visit.
        WorldThread::testDelayMs=150;
        world.restart(session,true);
        world.publish(world.next++);
        const auto until=GetTickCount64()+1500;
        while(lab::shown!=1) {
            expect(lab::shown<=1,"A scene of the last visit was taken for a new one");
            expect(GetTickCount64()<until+20000,"The next visit never started");
            YieldProcessor();
        }
        WorldThread::testDelayMs=0;
        world.scene(session);
    }
    step("Screen, centre and sleep");
    // Screen and back, a new centre, a sleeping headset.
    settings.immersive=false;session.configure(settings);
    waitFor(session,[]{return !lab::shown && fake::lastFrame().layer==fake::Layer::Mono;},"Screen mode kept the world");
    settings.immersive=true;session.configure(settings);
    // A scene from before the screen is gone would never be shown.
    waitFor(session,[]{return fake::lastFrame().layer==fake::Layer::Projection;},"Screen mode did not end");
    Sleep(30);
    world.scene(session);world.scene(session);
    observe(session); // the same centre as before, so later pictures compare
    session.recenter();
    Sleep(100);
    world.scene(session);
    fake::display(fake::Display::Hidden);
    Sleep(100);
    world.restart(session,true); // answered although nothing is displayed
    fake::display(fake::Display::Focused);
    world.scene(session);world.scene(session);
    step("A covered world");
    // The world hides behind a map. The last picture stays and follows the head.
    lab::mapThrough=consumedBatch.load();
    waitFor(session,[&]{const auto s=session.status();return s.stage && !s.projected && !lab::shown;},"A covered world stayed live");
    const auto covered=observe(session,{.03f,0,.02f});
    expect(covered.lit>.05f && covered.left!=covered.right,"The held scene is gone");
    world.scene(session);
    step("Failure");
    // Failure. The old renderer takes over within the same session.
    expect(HeadView::testOpenViews>=6,"No shared views before fallback");
    WorldThread::testFailAt=1;
    const auto end=GetTickCount64()+20000;
    while(!session.status().head.failed) {
        expect(GetTickCount64()<end && session.active() && !session.status().error,"The failure was not noticed");
        Sleep(2);
    }
    WorldThread::testFailAt=0;
    expect(HeadView::testOpenViews==0,"Fallback held the previous renderer's shared views");
    expect(session.takeRendererChange() && !session.takeRendererChange() && !lab::failed &&
           session.status().head.reason && !session.status().head.active,
           "Renderer retirement was lost, repeated, or reported as a material failure");
    step("The ordinary renderer takes over");
    world.restart(session,true);
    world.scene(session);
    world.scene(session);
    Sleep(500);
    const auto after=visit(session,false,60);
    for(size_t i=0;i<after.size();++i)expect(difference(after[i],truth[i])<1,"The old renderer is not itself after a failure");
    stop(session);
    step("Failed headset completion");
    {
        fake::reset(id);
        Session query;
        start(query,id,settings,world,true);
        expect(HeadView::testOpenViews>=6,"No live pair to retire");
        HeadView::testQueryFailure=true;
        waitFor(query,[&]{return query.status().head.failed;},"A failed display event stalled the renderer");
        HeadView::testQueryFailure=false;
        const auto reason=query.status().head.reason;
        expect(reason && reason->find("completion query")!=std::string::npos &&
               !HeadView::testOpenViews && query.takeRendererChange(),"Wrong query fallback or views still retained");
        world.restart(query,true);
        world.scene(query);
        expect(query.status().projected && !query.status().head.active,"Direct presentation did not recover");
        stop(query);
    }
    step("Stops");
    // Stop in the middle of a slow pair, and before the first one.
    for(int i=0;i<3;++i) {
        fake::reset(id);
        step("Another session");
        Session brief;
        settings.headThread=true;
        if(!i) {
            start(brief,id,settings,world,true);
            WorldThread::testDelayMs=200;
            Sleep(300);
            step("stopping");
        } else {
            brief.start(id,settings);
            brief.selectGeometry(true);
            Sleep(i*40);
        }
        stop(brief);
        WorldThread::testDelayMs=0;
    }
    fake::observePixels(nullptr);
    fake::refreshEvery(0);
    std::puts("PASS: head thread.");
}
} // namespace head
