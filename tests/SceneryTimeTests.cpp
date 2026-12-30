#include "SceneryTime.h"
#include "SceneryPacing.h"
#include "SceneryCadence.h"
#include <DirectXMath.h>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using namespace vr;
using namespace vr::scenery;
using A=LightPlan::Action;
void expect(bool valid,const char* what) {
    if(!valid) throw std::runtime_error(what);
}
LightKey scene() {
    FrameInfo f{};
    f.width=2560;f.height=1440;f.zFar=700;f.lens={1.3f,.77f};
    f.sequence=42;f.generation=70;f.capturedMs=980;f.map=50;
    f.camera.front[2]=1;f.camera.up[1]=1;
    Eye eye;
    eye.left=-1.65f;eye.right=1.2f;eye.up=1.25f;eye.down=-1.7f;
    return LightKey::at(f,eye,1000,1);
}
void cadence() {
    using Pace=SceneryCadence;
    using Rate=Pace::Rate;
    static_assert(Pace::rate(0)==Rate::Unrestricted && Pace::rate(1)==Rate::Balanced &&
                  Pace::rate(2)==Rate::Quiet && Pace::rate(UINT_MAX)==Rate::Unrestricted);
    Pace::View view{};
    view.epoch=7;view.map=81;view.fov=1.2f;view.aspect=1.78f;view.forward[2]=1;view.ready=true;
    auto sample=[](Pace& p,Pace::View v,uint64_t at,Rate r=Rate::Balanced) {
        v.now=v.world=v.pose=at;
        p.observe(r,v);
    };
    auto warm=[&](Rate mode=Rate::Balanced) {
        Pace p;
        for(unsigned t=1000;t<=1260;t+=20) {
            sample(p,view,t,mode);p.started(t);
            if(t<1250)expect(!p.defer(t+10),"pacing before stable");
        }
        return p;
    };
    auto p=warm();
    expect(p.defer(1280) && p.defer(1300) && !p.defer(1304),"balanced admission");
    auto counts=p.take();
    expect(counts.settled==1 && counts.deferred==1 && counts.longestMs==40 &&
           !p.take().observed && p.defer(1299),"telemetry independent of admission");
    p=warm(Rate::Quiet);
    sample(p,view,1300,Rate::Quiet);
    expect(p.defer(1310) && !p.defer(1312) && !p.defer(1340),"quiet admission bounded");
    p=warm(Rate::Unrestricted);
    expect(!p.defer(1261) && !p.take().observed,"disabled cadence keeps the existing capture path");
    p=warm();
    expect(!p.defer(1270,true) && !p.defer(1280),"urgent work resumes immediately");
    for(unsigned test=0;test<6;++test) {
        p=warm();
        expect(p.late(1272,view.events,1270,view.epoch,0,0,0),"current late view");
        expect(!p.late(1280,view.events+(test==0),test==1?1120:1280,view.epoch+(test==2),
                       test==3?.02f:0.f,test==4?.02f:0.f,test==5?.5f:0.f) &&
               !p.settled(),"late input, pose, angle or speed ignored");
    }
    p=warm();
    sample(p,view,1280,Rate::Quiet);
    expect(!p.defer(1280),"changing rates restarts warmup");
    auto wake=[&](auto change) {
        auto interrupted=warm(); auto v=view;
        v.now=v.pose=v.world=1280;
        change(v); interrupted.observe(Rate::Balanced,v);
        expect(!interrupted.defer(1280) && interrupted.take().interrupts==1,"resume at first change");
    };
    wake([](auto& v){v.player[0]=.01f;});
    wake([](auto& v){v.camera[0]=.21f;});
    wake([](auto& v){v.forward[1]=.02f;});
    wake([](auto& v){v.pitch=-.02f;});
    wake([](auto& v){v.yaw=.02f;});
    wake([](auto& v){v.epoch++;});
    wake([](auto& v){v.events++;});
    wake([](auto& v){v.map++;});
    wake([](auto& v){v.aspect=1;});
    wake([](auto& v){v.fov=.65f;});
    wake([](auto& v){v.busy=true;});
    wake([](auto& v){v.speed=Pace::maxSpeed;});
    wake([](auto& v){v.ready=false;});
    wake([](auto& v){v.world-=76;});
    wake([](auto& v){++v.pose;});
    wake([](auto& v){v.speed=std::numeric_limits<float>::quiet_NaN();});
    wake([](auto& v){v.camera[2]=std::numeric_limits<float>::infinity();});
    p=warm();view.yaw=.009f;sample(p,view,1280);
    expect(p.defer(1280),"quiet variation");
    view.yaw+=.009f;sample(p,view,1300);
    expect(!p.defer(1300),"slow accumulated turn");
    p=warm();p.started(1300);
    expect(!p.defer(1299) && !p.defer(1306),"backward timer and stale activity");
    view.speed=.125f;
    p=warm();
    for(unsigned i=1;i<=12;++i) {
        const auto at=1260+20*i;
        view.yaw+=.0025f;view.forward[0]+=.0025f;view.camera[0]+=.02f;
        sample(p,view,at);
        if(i%3==0) p.started(at);
        else expect(p.defer(at),"gentle look escaped even after refreshing the view");
    }
    p=warm(Rate::Quiet);
    for(unsigned i=1;i<=Pace::maxPosts;++i) {
        sample(p,view,1260+i*4,Rate::Quiet);
        expect(p.defer(1260+i*4)==(i<Pace::maxPosts),"short effect history exceeded");
    }
}
// Passing through zero angular speed between two looks can last for
// hundreds of milliseconds. Neither opportunity may throttle that turn.
void reversal() {
    using Pace=SceneryCadence;
    for(auto rate:{Pace::Rate::Quiet,Pace::Rate::Balanced}) {
        Pace p;
        Pace::View v{};
        v.epoch=7;v.map=81;v.fov=1.2f;v.aspect=1.78f;v.forward[2]=1;v.ready=true;
        for(unsigned tick=0;tick<=52;++tick) {
            v.now=v.world=v.pose=1000+20*tick;
            v.speed=(tick==0 || tick==20)?.55f:.01f;
            p.observe(rate,v,500);
            const bool settled=tick>=46;
            expect(p.settled()==settled,"wrong duration for a pause after turning");
            bool deferred=p.defer(v.now);
            expect(p.late(v.now,v.events,v.pose,v.epoch,0,0,v.speed)==deferred,
                   "marker disagrees on pause after a turn");
            if(tick<=46)expect(deferred==settled,"brief reversal delayed a scene or rest failed to settle");
            if(!deferred)p.started(v.now);
        }
        expect(p.take().deferred>0 && !p.late(2050,0,2050,v.epoch,0,0,.55f) &&
               !p.settled(),"new turn must override a long rest");
    }
}
// Exercise the actual two capture opportunities under a fine clock and a
// 15.625 ms clock. The latter can report two posts at the very same tick.
// There is no wall-clock sleep or input injection in this test.
void cadenceRuns() {
    using Pace=SceneryCadence;
    for(const auto rate:{Pace::Rate::Unrestricted,Pace::Rate::Balanced,Pace::Rate::Quiet})
    for(unsigned hz:{10u,15u,20u,30u,45u,60u,72u,80u,90u,120u,144u})
    for(unsigned tick:{1000u,15625u}) {
        Pace p;
        Pace::View v{};
        v.map=80;v.epoch=10;v.fov=1.2f;v.aspect=1.77f;v.forward[2]=1;v.ready=true;
        uint64_t previous=0,wake=0;
        unsigned skipped=0,consecutive=0,after=0,emergency=0;
        for(unsigned i=0;i<8*hz;++i) {
            const uint64_t elapsed=(1000000ull*i/hz/tick)*tick/1000;
            v.now=v.world=v.pose=8000+elapsed;
            v.busy=(i>=hz && i<2*hz);
            v.speed=(i>=3*hz && i<4*hz)?.5f:0.f;
            if(i==5*hz) ++v.map;
            if(i==6*hz) v.world-=76;
            const bool urgent=v.busy || v.speed>Pace::maxSpeed || i==5*hz || i==6*hz;
            if(urgent) wake=v.now;
            p.observe(rate,v);
            bool skip=p.defer(v.now);
            expect(p.defer(v.now)==skip,"duplicate check changed the capture decision");
            if(skip) {
                ++skipped;
                if(i>6*hz) ++after;
                expect(rate!=Pace::Rate::Unrestricted && hz>15,"delayed a slow or disabled producer");
                expect(!urgent && v.now-wake>=250,"capture delayed during input or recovery");
                expect(previous && v.now-previous<(rate==Pace::Rate::Quiet?72u:54u),
                       "new scene withheld past the time limit");
                expect(++consecutive<Pace::maxPosts,"exhausted short effect history");
                // Input after PostRender must still take ownership when
                // the late depth marker arrives, without a new camera.
                if(!emergency && i>2*hz && i<3*hz) {
                    ++v.events;++emergency;wake=v.now;
                    skip=p.late(v.now,v.events,v.pose,v.epoch,v.yaw,v.pitch,v.speed);
                    expect(!skip,"missed an input between capture opportunities");
                }
            }
            if(!skip) {p.started(v.now);previous=v.now;consecutive=0;}
        }
        auto report=p.take();
        expect(report.deferred==skipped,"counted both capture decisions as separate deferrals");
        if(rate!=Pace::Rate::Unrestricted && hz>=45)
            expect(skipped && after && emergency,"failed to resume useful work after movement");
    }
}
void schedule() {
    constexpr auto sceneOnly=LightingRate::Scene;
    constexpr auto adaptive=LightingRate::Adaptive;
    static_assert(LightSchedule::fits(3036,3036) && !LightSchedule::fits(4096,4096));
    static_assert(!LightSchedule::fits(0,0) && !LightSchedule::fits(UINT_MAX,UINT_MAX));
    static_assert(LightSchedule::bytes(3036,3036)==221215104u);
    static_assert(lightingRate(0)==LightingRate::EveryFrame && lightingRate(1)==sceneOnly &&
                  lightingRate(2)==adaptive && lightingRate(UINT_MAX)==LightingRate::EveryFrame);
    static_assert(SurfaceLife{true}.stable());
    static_assert(!SurfaceLife{}.stable() && !SurfaceLife{true,true}.stable() &&
                  !SurfaceLife{true,false,true}.stable() && !SurfaceLife{true,false,false,true}.stable() &&
                  !SurfaceLife{true,false,false,false,true}.stable() &&
                  !SurfaceLife{true,false,false,false,false,true}.stable());
    const auto a=scene();
    FrameInfo packet{};
    expect(!LightKey::at(packet,a.eye,1,0).generation,"missing bridge generation invented");
    expect(LightKey::at(packet,a.eye,1,0,13).generation==13,"bridge generation lost");
    packet.generation=15;
    expect(LightKey::at(packet,a.eye,1,0,13).generation==15,"explicit scene generation replaced");
    auto b=a;
    auto test=[&](LightingRate rate=LightingRate::Adaptive){return LightSchedule::plan(rate,a,b);};
    expect(LightSchedule::plan(adaptive,{},a).action==A::Record,"cold start");
    expect(test(LightingRate::EveryFrame).action==A::Direct,"off");
    b.clock+=22;
    expect(test().read() && test().identical && test().nearest==0,"same scene");
    b.eye.position[0]=.2f;
    expect(test().read() && test().nearest>=4 && test().nearest<5,"near parallax protection");
    b.eye.position[0]=0;
    b.eye.orientation[3]=-1;
    expect(test().identical,"equivalent quaternion sign");
    b.clock=a.clock+42;expect(test().nearest>=3,"near expiry");
    b.clock=a.clock+84;expect(test().nearest>=9,"middle expiry");
    b.clock=a.clock+125;expect(test(sceneOnly).action==A::Record,"age on held game scene");
    b.clock=a.clock+22;b.sequence++;b.capture+=20;
    expect(test().action==A::Record,"changed source, same camera and material");
    expect(test(sceneOnly).action==A::Record,"per scene mode");
    b=a;b.clock=a.clock+124;expect(test().read() && test().nearest>=9,"retained distance");
    b.clock++;expect(test().action==A::Record,"absolute expiry");
    auto reject=[&](auto change,const char* why) {
        b=a;change(b);expect(!test().read(),why);
    };
    reject([](auto& k){k.sequence--;}, "old scene");
    reject([](auto& k){k.capture--;}, "old capture");
    reject([](auto& k){k.clock--;}, "clock rollback");
    reject([](auto& k){k.capture++;}, "repeated sequence");
    reject([](auto& k){k.map++;}, "map");
    reject([](auto& k){k.generation++;}, "generation");
    reject([](auto& k){k.width++;}, "game resize");
    reject([](auto& k){k.lens.tanX+=.001f;}, "zoom");
    reject([](auto& k){k.eye.down-=.01f;}, "eye FOV");
    reject([](auto& k){k.path++;}, "water or lighting change");
    reject([](auto& k){k.eye.position[0]=1;}, "character teleport");
    reject([](auto& k){k.eye.position[1]=std::numeric_limits<float>::infinity();}, "nonfinite pose");
    reject([](auto& k){k.camera.front[0]=1;}, "bad camera");
    reject([](auto& k){k.eye.orientation[3]=0;}, "lost orientation");
    reject([](auto& k){k.eye.orientation[1]=std::sin(.11f);k.eye.orientation[3]=std::cos(.11f);}, "fast turn");
}
void pacing() {
    using Phase=SceneryPacing::Phase;
    SceneryPacing pace;
    SceneryPacing::Frame f{500,1,400,1,50,1821,1821};
    LightTiming pending{};
    uint64_t stale{};
    auto frame=[&](bool fresh,float cost) {
        f.clock+=12;
        if(fresh) {++f.sequence;f.capture=f.clock-60;}
        auto choice=pace.begin(f,pending);
        expect(!fresh || !choice.trial,"world setup included in lighting comparison");
        pending={choice.trial,cost};
        return choice;
    };
    auto scene=[&](float cost,unsigned n=3) {
        auto first=frame(true,cost);
        for(unsigned i=1;i<n;++i) {
            auto next=frame(false,cost);
            expect(next.reuse==first.reuse,"changed policy mid-scene");
        }
        return first.reuse;
    };
    expect(!scene(3),"measure direct first");
    stale=pending.trial;
    for(int i=0;i<4;++i) expect(!scene(3),"short direct sample");
    expect(scene(2),"eligible repeats never enabled reuse");
    expect(scene(40),"one hitch");
    for(int i=0;i<20;++i) expect(scene(2),"faster path disabled by outlier");
    // Results are delivered later. A sample from a previous direct
    // measurement cannot vote against (or in favour of) a new policy.
    for(int i=0;i<24;++i) {
        pending={stale,40};
        expect(frame(i%3==0,1.5f).reuse,"stale report counted");
    }
    for(int i=0;i<5;++i) expect(scene(4),"one slow block disabled reuse");
    for(int i=0;i<12;++i) scene(4);
    expect(pace.phase()==Phase::Wait,"sustained regression kept");
    for(int i=0;i<18;++i) expect(!scene(3),"cooldown ignored");
    for(unsigned i=0;i<48 && pace.phase()!=Phase::Reuse;++i) scene(3);
    expect(pace.phase()==Phase::Reuse,"no retry");
    auto restart=[&](auto change) {
        change();
        expect(!frame(false,1).reuse && pace.phase()==Phase::Measure,"invalidated clock not reset");
        for(int i=0;i<6;++i) scene(3);
        expect(pace.phase()==Phase::Reuse,"could not warm after reset");
    };
    restart([&]{++f.width;});restart([&]{++f.map;});restart([&]{++f.generation;});
    restart([&]{f.clock+=800;});restart([&]{f.sequence=1;});restart([&]{pace.reset();});
    for(int i=0;i<36;++i) scene(3,1);
    expect(pace.phase()==Phase::Wait,"no repeats, yet paying for every new picture");
    pace.reset();
    for(int i=0;i<54;++i)
        expect(!scene(i%2?0:std::numeric_limits<float>::quiet_NaN()),"invalid timing enabled reuse");
    expect(pace.phase()==Phase::Wait,"failed timer never backed off");
    pace.reset();
    for(int i=0;i<6;++i) scene(3);
    expect(pace.phase()==Phase::Reuse,"reuse before timer loss");
    for(int i=0;i<55;++i) scene(0);
    expect(pace.phase()==Phase::Wait,"stopped timer left reuse on without measurements");
    for(int i=0;i<54 && pace.phase()!=Phase::Reuse;++i) scene(3);
    expect(pace.phase()==Phase::Reuse,"timing did not recover");
    for(int i=0;i<100;++i) expect(scene(2),"fresh sample blocks timed out");
    pace.reset();
    for(int i=0;i<6;++i) scene(3);
    // An expensive record cannot be justified by a one percent win on
    // the second pair of each scene.
    for(int i=0;i<29;++i) scene(2.97f,2);
    expect(pace.phase()==Phase::Wait,"ignored cost of recording");
}
// Independent end-to-end check of the transform sent to readScenery.
// Construct the two world poses in row-vector form, rather than deriving
// a camera delta or using the scheduler's eye basis. Exercise different
// headings, roll, canted eyes, unequal tangents, near points and open sky.
void stereoProjection() {
    using namespace DirectX;
    const auto flip=XMMatrixScaling(1,1,-1);
    float worst=0;
    unsigned count=0;
    for(float yaw:{-3.12f,-1.5f,.76f,3.13f})
    for(float pitch:{-1.05f,.0f,1.15f})
    for(float side:{-1.f,1.f}) for(float direction:{-1.f,1.f}) {
        auto place=[&](LightKey& k,float step) {
            auto copy=[](float* p,FXMVECTOR v) {
                p[0]=XMVectorGetX(v);p[1]=XMVectorGetY(v);p[2]=XMVectorGetZ(v);
            };
            auto& e=k.eye;
            e.left=-1.35f+.19f*side;e.right=1.35f+.19f*side;
            const auto rotation=XMQuaternionRotationRollPitchYaw(.32f+.017f*step,
                -.15f+.045f*side-.031f*step,.21f+.023f*step);
            copy(e.orientation,rotation);e.orientation[3]=XMVectorGetW(rotation);
            const auto eye=XMVectorAdd(XMVector3Rotate(XMVectorSet(.032f*side,0,0,0),rotation),
                                        XMVectorSet(.019f*step,.11f-.015f*step,.09f,0));
            copy(e.position,eye);
            const auto camera=XMMatrixRotationRollPitchYaw(pitch+.025f*step,yaw+.046f*step,.04f);
            copy(k.camera.front,camera.r[2]);copy(k.camera.up,camera.r[1]);
            const auto center=XMVectorSet(1+.02f*step,2,-3+.014f*step,0);
            copy(k.camera.position,center);
            return flip*XMMatrixRotationQuaternion(rotation)*XMMatrixTranslationFromVector(eye)*
                flip*camera*XMMatrixTranslationFromVector(center);
        };
        auto old=scene(),current=old;
        const auto a=place(old,0),b=place(current,direction);
        current.clock+=16;
        const auto plan=LightSchedule::plan(LightingRate::Adaptive,old,current);
        expect(plan.read() && !plan.identical,"canted stereo movement was not measured");
        const auto change=b*XMMatrixInverse(nullptr,a);
        for(float inv:{0.f,1.f/300.f,1.f/12.f,1.f/2.f})
        for(int i=-2;i<=2;++i) for(int j=-2;j<=2;++j) {
            const float x=.6f*i,y=.56f*j;
            // A direction at infinity has zero inverse depth.
            const auto v=XMVector4Transform(XMVectorSet(x,y,1,inv),change);
            const auto project=[&](int axis) {
                const auto& r=plan.axes[axis];
                return x*r[0]+y*r[1]+r[2]+inv*r[3];
            };
            const float za=XMVectorGetZ(v),zb=project(2);
            expect(za>.1f && std::abs(za-zb)<.00001f,"reprojected range changed");
            const float dx=(XMVectorGetX(v)/za-project(0)/zb)/(old.eye.right-old.eye.left);
            const float dy=(XMVectorGetY(v)/za-project(1)/zb)/(old.eye.up-old.eye.down);
            worst=std::max(worst,3036*std::hypot(dx,dy));++count;
        }
    }
    std::printf("Scenery reprojection: %u probes, worst %.5f pixel at 3036 square.\n",count,worst);
    expect(worst<.02f,"eye projection disagreed with independent world transforms");
}
void alignment() {
    // Turn and move the underlying camera, with an equal and opposite
    // headset movement. The same place in the world must stay put.
    auto a=scene(),b=a;
    b.clock+=58;
    const float angle=.72f,c=std::cos(angle),s=std::sin(angle);
    b.camera.front[0]=s;b.camera.front[2]=c;
    b.camera.position[0]=5;
    b.eye.position[0]=-5*c;b.eye.position[2]=5*s;
    b.eye.orientation[1]=std::sin(.5f*angle);b.eye.orientation[3]=std::cos(.5f*angle);
    auto p=LightSchedule::plan(LightingRate::Adaptive,a,b);
    expect(p.read(),"a game orbit is not a head turn");
    for(unsigned i=0;i<3;++i) for(unsigned j=0;j<4;++j)
        expect(std::abs(p.axes[i][j]-(i==j?1.f:0.f))<2.e-6f,"camera correction");
    b=a;b.eye.position[0]=.25f;b.eye.position[1]=-.5f;b.eye.position[2]=.1f;
    p=LightSchedule::plan(LightingRate::Scene,a,b);
    expect(p.read() && p.axes[0][3]==.25f && p.axes[1][3]==-.5f && p.axes[2][3]==-.1f,"translation sign");
    // An independent analytic yaw, including the two changes of handedness.
    b=a;b.eye.orientation[1]=std::sin(.075f);b.eye.orientation[3]=std::cos(.075f);
    p=LightSchedule::plan(LightingRate::Scene,a,b);
    expect(p.read() && std::abs(p.axes[0][2]+std::sin(.15f))<1.e-6f &&
           std::abs(p.axes[2][0]-std::sin(.15f))<1.e-6f,"yaw direction");
}
}
int main() try {
    schedule();alignment();stereoProjection();pacing();cadence();reversal();cadenceRuns();
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());return 1;
}
