// Included by StrafeTests.cpp after the in-memory adapter and Rig. A trial
// runs twice with identical mouse and A/D packets. Only the headset moves
// on the second run. Verify the actual body path, not only the last angle.
namespace replay {
struct Slot {int dt,ticks,age;};
static constexpr Slot fieldCadence[]={
#include "FrameCadence.inc"
};
static_assert(std::size(fieldCadence)==723);

enum class Timing { Fixed, Recorded, Damped, Proportional };
struct Profile {
    const char* name;
    int game,display;
    float response,gain;
    // 1.7 degrees per ~33 ms in the moving field take. Also retain
    // 4.8/40 as a separate high-rate and coarse-step stress case.
    bool field;
    int age;
    Timing timing;
    int baseMs;
    float axis95; // regression budgets in degrees, not a visibility guarantee
    float maxUnder95; // fraction of central cones under 95% at 20 m
};
constexpr Profile profiles[]={
    {"regular",      60,80,.335f,.2394f,false,47,Timing::Fixed,0,11,.001f},
    {"recorded",     60,80,.335f,.2394f,false,47,Timing::Recorded,0,13,.002f},
    {"uneven",       60,80,.335f,.2394f,false,47,Timing::Damped,12,15,.004f},
    {"slow",         30,80,.335f,.2394f,false,65,Timing::Fixed,0,26,.020f},
    {"90Hz",         90,90,.335f,.2394f,false,37,Timing::Fixed,0,9,.001f},
    {"field30",      30,30,20.f/30,.2394f,true,65,Timing::Fixed,0,27,.030f},
    {"desk30",       30,80,20.f/30,.2394f,true,65,Timing::Fixed,0,18,.004f},
    {"fast120",     120,80,20.f/120,.2394f,true,37,Timing::Fixed,0,7,.001f},
    {"uneven-linear",60,80,20.f/60,.2394f,true,47,Timing::Proportional,12,14,.003f},
    {"desk60",       60,80,20.f/60,.2394f,true,47,Timing::Fixed,0,10,.001f},
    {"72Hz",         72,80,20.f/72,.2394f,false,47,Timing::Fixed,0,12,.001f},
    {"80Hz",         80,72,20.f/80,.2394f,true,47,Timing::Fixed,0,10,.001f},
    {"uneven-fast",  90,80,20.f/90,.2394f,true,37,Timing::Damped,9,13,.003f},
    {"100-high",    100,80,20.f/100,.320f,true,37,Timing::Fixed,0,8,.001f},
    {"165Hz",       165,90,20.f/165,.2394f,true,37,Timing::Fixed,0,8,.001f},
    {"144Hz",      144,120,20.f/144,.2394f,true,37,Timing::Fixed,0,8,.001f},
    {"72-low",       72,80,20.f/72,.105f,true,47,Timing::Fixed,0,12,.002f},
    {"165-low",     165,80,20.f/165,.162f,true,37,Timing::Fixed,0,8,.001f},
    {"uneven-short", 60,80,20.f/60,.2394f,true,47,Timing::Proportional,9,13,.003f},
    {"240Hz",       240,80,20.f/240,.2394f,true,37,Timing::Fixed,0,7,.001f}
};

struct DisplayRun {
    std::vector<float> error,yawError,source,age,gap,settle,loss;
    std::vector<float> speedChange,visibleError;
    unsigned still{};
    int lost{},presses{},turns{},retries{},different{},drift{};
    float outside() const {
        return float(std::count_if(loss.begin(),loss.end(),[](float v){return v<.95f;}))/float(loss.size());
    }
    void verify(const Profile& profile,int expected) const {
        check(!error.empty() && !loss.empty(),"no display samples");
        const auto axis=quantile(error,.95f);
        const auto over=std::count_if(error.begin(),error.end(),[](float v){return v>=20.f;});
        std::printf("%s n=%zu holds %d keydown %d lost %d retry %d drift %d altered %d | "
                    "age %.1f/%.1f axis %.2f/%.2f/%.2f yaw %.2f source %.2f/%.2f "
                    "centre<.95 %.2f%% %.2f%% miss>20 %.2f%% input %.2f tail %.2f\n",
            profile.name,error.size(),presses,turns,lost,retries,drift,different,
            quantile(age,.50f),quantile(age,.95f),quantile(error,.50f),axis,quantile(error,1),
            quantile(yawError,.95f),quantile(source,.95f),quantile(source,1),
            100.f*outside(),100.f*quantile(loss,.01f),100.*double(over)/double(error.size()),
            quantile(gap,.95f),quantile(settle,.95f));
        const float change=quantile(speedChange,.95f),visible=quantile(visibleError,.95f);
        const float pauses=float(still)/float(speedChange.size());
        std::printf("  Panning. Requested vs presented p95 %.2f deg, speed change p95 %.2f deg/s, paused %.2f%%\n",
                    visible,change,100*pauses);
        expect(change<28 && pauses<.09f && visible<10.f,"Jerky pan or visible mouse lag");
        if(profile.timing==Timing::Recorded)
            expect(change<18 && visible<4.5f && pauses<.018f,"Panning on recorded frame times regressed");
        expect(presses==expected && !lost && turns>=expected && !retries,"camera grip interrupted");
        expect(!different && !drift,"head motion changed body path or left body behind");
        expect(axis<profile.axis95 && outside()<profile.maxUnder95,"display coverage regression");
        expect(quantile(gap,.95f)<11 && quantile(settle,.95f)<9,"requested turn fell behind");
    }
};
static FILE* details{},*packets{};
static Pose alternate(int mode,float ms,int seed) {
    const float t=std::max(.0f,std::min(9.2f,(ms-490.f)*.001f));
    const float phase=seed*.71f;
    const float w=t*6.2831853f;
    if(mode==0) return gaze(ms);
    if(mode==1) {
        // Variable length head turns with a brief stop between looks.
        static constexpr float targets[]{0,64,-12,-72,22,92,0,-38,58,-4,0};
        const int k=int(t);
        const float f=std::clamp((t-k-.016f*(seed%5))/(.475f+.035f*((seed+k)%6)),0.f,1.f);
        return {(seed%2?-1:1)*(targets[k]+(targets[k+1]-targets[k])*(.5f-.5f*std::cos(3.14159265f*f))),
                 9*std::sin(w*.83f)+4*std::sin(w*1.71f)};
    }
    if(mode==2) return {38*std::sin(w*.69f)+11*std::sin(w*1.49f+phase)*std::clamp(t*4,0.f,1.f)+
                        3*std::sin(w*2.11f)+.055f*std::sin(w*12.7f),17*std::sin(w*.87f)-4*std::sin(w*1.3f)};
    return {32*std::sin(w*.80f)+3*std::sin(w*2.6f)+.1f*std::sin(w*14.5f),13*std::sin(w*.61f)};
}
static void displayTrial(unsigned kind,int seed,int motion,int delay,DisplayRun& d,int preparation=0,
                         bool match=false,float sensitivity=0) {
    const auto& profile=profiles[kind];
    const int hz=profile.game, xr=profile.display;
    const bool measured=profile.field;
    std::vector<float> path;
    for(int look=0;look<2;++look) {
        Rig r({"display",hz,xr,0,delay,profile.response,measured?51.f:120.f,
               sensitivity>0?sensitivity:profile.gain,float(profile.age),measured?33:40,seed*3,true});
        r.ui|=64;
        // Alternate world metadata independently of mouse, head and key timing.
        if((seed+motion+delay)&1) {r.map=350;r.ui|=16;}
        r.packetSize=2;
        uint32_t random=1151*seed;
        auto draw=[&](int mod){random=1664525u*random+1013904223u;return int((random>>8)%unsigned(mod));};
        auto pose=[&](float at)->Pose{return look?alternate(motion,at,seed):still(at);};
        int mouse=0,frame=0,current=0,screen=0,previous=0;
        float target=r.body,prevDesk{},speed{};
        std::deque<ViewSample> delivered;
        std::vector<float> turns;
        while(r.previousTime<10300) {
            if(profile.baseMs) r.interval=profile.baseMs+draw(profile.baseMs==9?12:11)+(frame%78==42?42:0);
            const int time=r.next();
            // Sample each display refresh before the next game tick.
            while(screen*1000<time*xr) {
                const float at=float(screen++)*1000.f/xr;
                if(at<500 || at>9950 || !look)continue;
                const auto seen=r.tracker.at(1,at);
                check(seen.valid && !delivered.empty(),"missing pose or scene");
                const auto p=pose(at);
                const float desk=seen.desk/rad;
                const float step=delta(desk,prevDesk);
                prevDesk=desk;
                const float rate=step*xr;
                if(at>800 && at<9500 && g.right) {
                    d.speedChange.push_back(std::abs(rate-speed));
                    d.visibleError.push_back(std::abs(delta(target,desk)));
                    d.still+=std::abs(step)<.01f;
                }
                speed=rate;
                const auto& source=delivered.front();
                const auto yaw=delta(source.yaw,desk+p[0]);
                const auto axis=std::acos(std::clamp(std::cos(p[1]*rad)*std::cos(source.pitch*rad)*std::cos(yaw*rad)+std::sin(p[1]*rad)*std::sin(source.pitch*rad),-1.f,1.f))/rad;
                const auto mismatch=delta(r.source,desk+p[0]);
                const auto centre=overlap(source,desk,p[0],p[1]).mid;
                d.age.push_back(at-source.ms);
                d.error.push_back(axis);d.yawError.push_back(std::abs(yaw));
                d.source.push_back(std::abs(mismatch));d.loss.push_back(centre);
                if(details && (seed==1 || (delay==1 && profile.timing==Timing::Recorded)))
                    std::fprintf(details,"%u,%d,%d,%d,%.3f,%d,%d,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%.4f,%.4f,%.4f,%.4f,%d\n",
                        kind,seed,motion,delay,at,int(g.right),int(g.d)-int(g.a),mouse,g.key,target,
                        r.body,desk,p[0],p[1],r.source,r.pitch,source.yaw,source.pitch,source.ms,yaw,
                        axis,centre,at-source.ms,r.previousTime);
            }
            const bool active=time>=380 && time<9900;
            const bool held=active && (seed%2 || time<4580 || time>4780);
            const int side=active ? (time%775<375?-1:1) : 0;
            int age=profile.age;
            if(profile.timing==Timing::Recorded) {
                check(size_t(frame)<std::size(fieldCadence),"missing recorded timing sample");
                const auto stamp=fieldCadence[frame];
                current+=stamp.dt;
                r.eventMs=current+12;
                r.fresh=stamp.ticks!=0;
                if(stamp.ticks>1) ++r.tick;
                age=stamp.age;
            }
            if(profile.baseMs) {
                r.c.response=profile.timing==Timing::Proportional ? std::min(1.f,.020f*r.interval):1-std::exp(-.024f*r.interval);
                age=32+draw(33)+(frame%78==43?48:0);
            }
            // Delivery is ordered and never goes back to an older scene.
            while(delivered.size()>1 && delivered[1].ms+preparation<=time-age) delivered.pop_front();
            r.c.age=delivered.empty()?float(age):float(std::max(0,time-delivered.front().ms-preparation));
            if(match && !delivered.empty() && delivered.front().ms+preparation<=time-age) {
                const auto& v=delivered.front();
                r.delivered={r.clock(v.ms+preparation),v.yaw*rad,v.pitch*rad};
            }
            const float u=std::clamp(time-500,0,9020)*.0062831853f;
            const int point=int(std::lround((measured?56:82)*std::sin(.79f*u)+
                (measured?9:15)*std::sin(1.32f*u+.31f*seed)*std::clamp(u,0.f,1.f)));
            mouse=held?point-previous:0;previous=point;

            target-=mouse*.22f;
            r.step(pose,held,mouse,side);
            if(packets && look && motion==1) {
                std::fprintf(packets,"%u,%d,%d,%d,%d,%d,%d,%.5f,%.5f,%.5f\n",kind,seed,delay,xr,time,
                    int(g.right),mouse,target,r.body,r.desk.yaw/rad+r.control.turnOffset()/rad);
            }
            turns.push_back(r.body);
            delivered.push_back({time,r.source,r.pitch,r.x,r.z});
            if(look && active) {
                d.gap.push_back(std::abs(delta(target,r.body)));
                if(time>9750)d.settle.push_back(std::abs(delta(target,r.body)));
                d.drift+=r.fresh && std::abs(delta(r.body,r.desk.yaw/rad))>.1f;
            }
            ++frame;
        }
        r.finish();
        if(look) {
            d.lost+=g.attempted-g.received;
            d.presses+=g.attempted;
            d.retries+=g.tries>1;
            d.turns+=g.downs;
            d.different+=path!=turns;
        } else path=std::move(turns);
    }
}
void micro(int hz,bool field) {
    int count=0,missed=0,extra=0,wrong=0,accuracy=0;
    std::vector<float> maxTurn,steady,error,correction,reversal,lag;
    for(int delay:{0,1,2}) for(int phase=0;phase<40;phase+=2) for(int duration:{0,160,700}) for(int degrees:{2,4,8,14,24,48}) {
        if(degrees>4 && !duration)continue;
        if(duration==160 && degrees>14)continue;
        const auto start=int(500+phase%5);
        const int sign=phase%4==0?1:-1;
        int previous=0;
        Rig r({"turn",hz,80,0,delay,field?std::min(1.f,20.f/hz):.335f,field?51.f:120.f,.2394f,47,field?33:40,phase,true});
        const float initial=r.body;
        int first=0,back=0;
        float peak=0,observed=0,diff=0;
        while(r.next()<2200) {
            const int t=r.next();
            const float part=std::clamp(float(t-start)/std::max(1,duration),0.f,1.f);
            const float second=std::clamp(float(t-start-duration-170)/std::max(1,duration),0.f,1.f);
            const int x=sign*int(std::lround((part-second)*degrees/.22f));
            if(x!=previous && !first) first=t;
            if(sign*(x-previous)<0 && !back)back=t;
            r.step(gaze,t>300 && t<2130,x-previous,t%650<325?-1:1);
            previous=x;
            const float travel=sign*(initial-r.body);
            if(!back) {
                if(g.key*sign>0)++wrong;
                if(!observed && travel>0){observed=travel;lag.push_back(float(t-first));}
                diff=std::max(diff,std::abs(travel-sign*x*.22f));
            }
            peak=std::max(peak,travel);
        }
        r.finish();
        const float end=sign*(initial-r.body);
        if(degrees<=4) {
            ++count;missed+=!observed;extra+=peak>(field?3.5f:5);
            maxTurn.push_back(peak);correction.push_back(std::abs(end));accuracy+=std::abs(end)<.01;
        } else {
            steady.push_back(std::abs(degrees-peak));error.push_back(std::abs(end));reversal.push_back(diff);
        }
    }
    expect(count==360 && !wrong && !missed,"small steering request failed");
    expect(accuracy>=(field?250:hz>=80?350:200),"counter-stroke failed to settle");
    expect(quantile(correction,1)<(field?3.5f:4.9f),"small pan left a large offset");
    expect(quantile(steady,.95f)<(field?10.f:7.f),"large pan under-rotated");
    std::printf("%s hz%3d %4d trim missed %d wrong %d double %d return %d peak %.1f end %.2f/%.2f lag %.0f/%.0f | large err p95/peak %.2f/%.2f end %.2f/%.2f worst95 %.2f\n",field?"field":"coarse",hz,count,missed,wrong,extra,accuracy,
        quantile(maxTurn,1),quantile(correction,.95f),quantile(correction,1),quantile(lag,.5f),quantile(lag,.95f),
        quantile(steady,.95f),quantile(steady,1),quantile(error,.95f),quantile(error,1),quantile(reversal,.95f));
}
void taps() {
    for(int hz:{30,60,90,120}) for(int interval:{45,93,110}) for(int variant:{0,1,2}) {
        Rig r({"tap",hz,80,0,1,.335f,120,.2394f,47,40,0,false});
        auto pose=variant==1?gaze:still;
        while(r.next()<700) r.step(pose,false,0,-1);
        const auto first=r.next();
        const auto before=ax::grip.taps.load();
        while(r.next()<first+interval) {
            r.step(pose,true,0,-1);
            if(g.look) dispatch({window,WM_MOUSEMOVE,MK_RBUTTON,MAKELPARAM(1280,720),DWORD(g.time),{1280,720}});
        }
        if(variant==2) {
            // Interleave the physical release and the next press.
            g.time=first+1000+interval;
            right(false);right(true);
            for(int i=0;i<14;++i) r.step(still,true,9,1);
            expect(g.received==2 && g.downs,"regrip failed");
        } else {
            g.time=first+1000+interval;
            right(false);
            check(!g.look && !g.hidden && !g.downs && ax::grip.taps==before+1,"lost right click");
        }
        r.finish();
    }
}
void flick(int hz) {
    int count=0,miss=0,late=0,more=0;
    std::vector<float> returns,backtrack,spent;
    for(int phase=0;phase<40;phase+=4) for(int delay:{0,1,2}) for(int speed:{180,480}) for(int amount:{2,4,8,14}) {
        const int sign=(phase%8)?1:-1;
        Rig r({"flick",hz,80,0,delay,.335f,120,.2394f,47,40,phase,true});
        float previous=0,origin=r.body,furthest=0;int stamp=0,response=0;
        bool turn=false;
        int tail=0;
        while(r.next()<1370) {
            const int t=r.next();
            const float desired=std::clamp((t-520)*.001f,0.f,.3f)*speed-
                std::clamp((t-830)*.001f,0.f,.060f)*amount/.06f;
            const int x=int(std::lround(desired/.22f))-int(std::lround(previous/.22f));
            r.step(gaze,t>320 && t<1270,sign*x,t<680?-1:1);
            if(x<0 && !stamp) stamp=t;
            if(stamp && g.key*sign>0 && !turn){turn=true;response=t-stamp;}
            if(stamp && g.key*sign<0) ++tail;
            previous=desired;
            furthest=std::max(furthest,sign*(origin-r.body));
        }
        const float remaining=furthest-sign*(origin-r.body);
        miss+=!turn;late+=tail>0;more+=remaining<1;
        if(turn)spent.push_back(float(response));
        backtrack.push_back(remaining);
        returns.push_back(std::abs(remaining-amount));++count;
        r.finish();
    }
    expect(!miss && !late && !more && quantile(spent,1)<36.f,"opposite stroke lost after rapid mouse travel");
    std::printf("flick hz %d of %d no command %d old %d never %d latency %.2f/%.2f error %.2f/%.2f distance %.2f/%.2f\n",hz,count,miss,late,more,quantile(spent,.5f),quantile(spent,1),quantile(returns,.5f),quantile(returns,.95f),quantile(backtrack,.5f),quantile(backtrack,.95f));
}
// The scene clock begins at the capture hook. GW2 may already have
// selected its camera on the preceding update. Render every display
// interval, including those that reuse the same scene. Compare matching
// the observed camera with an otherwise identical controller.
void presentedSuite() {
    unsigned better{},cases{};
    size_t total{},before{},after{};
    for(unsigned kind:{0u,1u,2u,3u,5u,6u,8u,11u,12u,16u,18u}) {
        const auto& profile=profiles[kind];
        const int preparation=int(std::round(1000.f/profile.game));
        DisplayRun runs[2];
        for(unsigned match=0;match<2;++match) {
            auto& d=runs[match];
            for(int seed:{1,2,4,7,9,11}) for(int motion:{0,1,2,3}) for(int delay:{0,1,2})
                displayTrial(kind,seed,motion,delay,d,preparation,match!=0);
            expect(d.presses==96 && !d.lost && d.turns>=d.presses && !d.retries && !d.different && !d.drift,
                   "Matched clock changed a grip or a strafe path");
        }
        const auto &a=runs[0].error,&b=runs[1].error;
        const auto misses=[](const auto& v){return size_t(std::count_if(v.begin(),v.end(),[](float e){return e>10;}));};
        const auto x=quantile(a,.95f),y=quantile(b,.95f);
        std::printf("%s +%dms, n=%zu, extra grips %d/%d, altered %d/%d, axis p95 %.2f -> %.2f, "
                    "peak %.2f -> %.2f, >10 deg %zu -> %zu\n",profile.name,preparation,a.size(),
                    runs[0].retries,runs[1].retries,runs[0].different,runs[1].different,x,y,
                    quantile(a,1),quantile(b,1),misses(a),misses(b));
        expect(a.size()==b.size() && y<x+.25f,"Matched clock increased p95 error");
        total+=a.size();before+=misses(a);after+=misses(b);
        better+=y<x;
        ++cases;
    }
    std::printf("Delivered camera: %u/%u lower p95, %zu views, above 10 degrees %zu -> %zu\n",
                better,cases,total,before,after);
    expect(better+2>=cases && after<before,"No measurable delivered-camera improvement");
}
// A later game update can deliver several steps at once. Exercise
// different sensitivities during the initial drag and after calibration.
// The extra cases vary the start phase of short counter-steers.
void sensitivitySuite(bool extensive) {
    unsigned pairs{},failed{};
    auto trial=[&](float gain,unsigned kind,int seed,int motion,int delay) {
        DisplayRun d;
        displayTrial(kind,seed,motion,delay,d,0,false,gain);
        ++pairs;
        if(!d.lost && !d.retries && !d.different && !d.drift && d.turns>=d.presses) return;
        if(++failed<=10)
            std::fprintf(stderr,"%s, gain %.4f, seed %d, pose %d, delay %d, lost %d, retries %d, path %d, drift %d\n",
                profiles[kind].name,gain,seed,motion,delay,d.lost,d.retries,d.different,d.drift);
    };
    // A slow response with low sensitivity previously lost the grip at a reversal.
    if(!extensive) trial(.105f,8u,37,1,2);
    for(unsigned k:{2u,8u,12u,18u}) for(int motion:{0,1,2,3}) for(int delay:{0,1,2}) {
        if(extensive) {
            for(float gain:{.105f,.145f,.162f,.185f,.2394f,.25f,.28f,.29f,.31f,.32f})
                for(int seed=1;seed<=72;++seed) trial(gain,k,seed,motion,delay);
        } else {
            for(int seed:{13,25,28,32}) trial(.32f,k,seed,motion,delay);
            for(int seed:{48,53,56,59,60,70}) trial(.31f,k,seed,motion,delay);
        }
    }
    std::printf("Uneven camera feedback, %u paired replays, %u interrupted or changed paths\n",pairs,failed);
    expect(!failed && pairs,"Uneven camera feedback interrupted a drag");
}

void displaySuite(bool traceFrames) {
    sensitivitySuite(false);
    if(traceFrames) {
        check(!fopen_s(&details,"display-pan.csv","w"),"could not open display-pan.csv");
        check(!fopen_s(&packets,"game-pan.csv","w"),"could not open game-pan.csv");
        std::fprintf(packets,"kind,seed,delay,xr,time,held,dx,target,body,requestedView\n");
        std::fprintf(details,"kind,seed,motion,delay,at,right,side,mouse,turn,target,body,desk,yaw,pitch,"
                             "source,sourcePitch,scene,scenePitch,stamp,error,axis,centre,age,previous\n");
    }
    constexpr int seeds=12;
    for(unsigned kind=0;kind<std::size(profiles);++kind) {
        DisplayRun report;
        for(int seed=1;seed<=seeds;++seed)
            for(int motion:{0,1,2,3})
                for(int delay:{0,1,2}) displayTrial(kind,seed,motion,delay,report);
        report.verify(profiles[kind],12*(seeds+seeds/2));
    }
    if(details) {std::fclose(details);details=nullptr;}
    if(packets) {std::fclose(packets);packets=nullptr;}
    for(int hz:{30,45,60,80,120}) {
        micro(hz,false);
        micro(hz,true);
        flick(hz);
    }
    taps();
}
} // namespace replay
