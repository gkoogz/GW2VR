// A head pose can arrive halfway through drawing a pair. E must still hit
// the finite point in the last submitted ring. Measure on an independent
// sloped ground plane with a moving player and two different camera orbits.
namespace pick_test {
using namespace vr;
struct Frame {
    PointerGrid grid{};
    Lens lens{};
    good_render::Camera camera{};
    PointerContact cursorContact{};
    float cursorX{},cursorY{};
    uint64_t generation{29},sequence{8};
    bool mapped{true};
};
constexpr int w=2560,h=1440;
constexpr Lens lens{1.12f,.63f};
constexpr float grade=.075f;
struct Pair {
    Frame f{};
    PointerRig rig{};
    PointerInput input{};
    double yaw{};
    double ground(float u,float v,double& x,double& z) const {
        const auto& c=f.camera;
        const double dx=(2*u-1)*lens.tanX,dy=(1-2*v)*lens.tanY;
        const auto at=[&](int k,double right){return c.front[k]+right*dx+c.up[k]*dy;};
        const double range=(c.position[1]-grade*c.position[2])/(grade*at(2,std::sin(yaw))-at(1,0));
        x=c.position[0]+range*at(0,std::cos(yaw));
        z=c.position[2]+range*at(2,std::sin(yaw));
        return range;
    }
    Pair(int px,int py,float t,float rate,bool orbit,uint64_t now) {
        const float yaw0=rate*t,head=.23f*std::sin(4*t),pit=.13f*std::cos(4*t);
        const float c=std::cos(head/2),s=std::sin(head/2),sp=std::sin(pit/2),cp=std::cos(pit/2);
        const float feet[]{2104.f+2*std::sin(2.1f*t),0,-1402.f+2*std::cos(t)};
        const float groundY=grade*feet[2];
        const float game=yaw0+.18f*std::sin(4*t-.18f);
        yaw=game;
        f.camera=PointerView::direction(game,-.42f+pit*.85f).head;
        f.camera.position[0]=feet[0]+13.49f*std::sin(game);
        f.camera.position[1]=groundY+7.08f;
        f.camera.position[2]=feet[2]-13.49f*std::cos(game);
        f.lens=lens;
        rig={};rig.orbit=orbit;rig.time=now;rig.desk=yaw0;rig.yaw=head;rig.pitch=pit;
        rig.q[0]=c*sp;rig.q[1]=s*cp;rig.q[2]=-s*sp;rig.q[3]=c*cp;
        rig.ui={HudPlacement::fit(16.f/9.f,100,51.5f,40),{}};
        rig.bounds={1.16f,1.16f,1.12f,1.12f};rig.epoch=5;rig.generation=f.generation;
        const float seat[]{9.548f*std::sin(yaw0),8.356f,-9.548f*std::cos(yaw0)};
        for(int k=0;k<3;++k) {
            const float foot=k==1?groundY:feet[k];
            rig.origin[k]=orbit?f.camera.position[k]:foot+seat[k];
            rig.arm[k]=rig.origin[k]-foot;
        }
        const float u=(px+.5f)/w,v=(py+.5f)/h;
        const auto point=rig.ui.panel.point(u,v);
        const float dz=std::sin(yaw0)*point.x+std::cos(yaw0)*point.z;
        const float range=(rig.origin[1]-grade*rig.origin[2])/(grade*dz-point.y);
        const float inv=1.f/(range*std::hypot(point.x,point.y,point.z));
        auto p=rig.projection(f.camera,lens,inv);
        REQUIRE(p);
        const auto hit=p.contact(u,v);
        f.grid=p.grid(hit,u,v,w,h);f.grid.epoch=rig.epoch;f.grid.travel=19;
        f.grid.orbit=orbit;f.grid.inverseMetres=inv;f.cursorContact=hit;
        f.cursorX=hit.x;f.cursorY=hit.y;
        REQUIRE(locatePointer(f,rig,now));
        input=PointerInput::bind({{0,0,u,v},p},f.camera,rig);
        input.travel=19;
    }
};
static void run() {
    using namespace vr;
    unsigned n=0,oldMiss=0,miss=0,clipped=0;
    double worst=0,sum=0,prior=0;
    PointerPresentation pair{};
    for(bool orbit:{false,true})for(int lag:{0,8,20,36,65,90})
    for(float rate:{-2.1f,0.f,.9f,2.1f})for(int step=0;step<176;++step) {
        const int x=1024+151*(step%4),y=860+64*(step%3);
        const float t=.031f*step;
        Pair then(x,y,t,rate,orbit,5000),current(x,y,t+lag*.001f,rate,orbit,5000+lag);
        const auto& f=then.f;
        auto& input=current.input;
        const auto& rig=current.rig;
        pair.begin();
        pair.observe(0,&f,5000);pair.observe(1,&f,5000);
        const auto shown=pair.take(true);
        REQUIRE(shown.time && !pair.take(true).time);
        double a,b;
        const double terrain=then.ground(f.cursorX,f.cursorY,a,b);
        if(std::abs(terrain-f.cursorContact.z)>.06) {++clipped;continue;}
        auto error=[&](PointerMap::Pixel p){
            double r,s;
            current.ground((p.x+.5f)/w,(p.y+.5f)/h,r,s);
            return std::hypot(r-a,s-b);
        };
        PointerMap::Pixel px{};
        const auto src=resolveWorld(input,rig,shown,5000+lag,19,x,y,w,h,px);
        REQUIRE(src==AimSource::Presented);
        const auto before=error(input.updated(rig,5000+lag).pixel(x,y,w,h));
        const auto after=error(px);
        prior+=before;sum+=after;worst=std::max(worst,after);
        oldMiss+=before>.1;miss+=after>.1;
        ++n;
        if(!lag)REQUIRE(px.x==int(f.cursorX*w) && px.y==int(f.cursorY*h));
    }
    std::printf("Submitted ring. %u samples, clipped %u. Mean %.4f -> %.4f m, peak %.4f m. Over 10 cm %u -> %u.\n",
                n,clipped,prior/n,sum/n,worst,oldMiss,miss);
    REQUIRE(n>=8400 && !miss && worst<.06 && sum/n<.014 && oldMiss>1000);

    Pair base(1241,924,.3f,.5f,false,5000);
    auto f=base.f;
    auto input=base.input;
    const auto shown=PresentedPick::ring(f,5000);
    REQUIRE(shown.time);
    for(int cause=0;cause<14;++cause) {
        auto test=input;
        int x=1241,y=924,width=w,height=h;
        auto saved=shown;
        switch(cause) {
        case 0: ++x;break;
        case 1: ++y;break;
        case 2: ++saved.travel;break;
        case 3: --test.travel;break;
        case 4: --saved.generation;break;
        case 5: --saved.epoch;break;
        case 6: saved.orbit=true;break;
        case 7: ++width;break;
        case 8: ++height;break;
        case 9: saved.time-=101;break;
        case 10: ++saved.time;break;
        case 11: test.original.field.sourceX+=.02f;break;
        case 12: saved.local[0]+=100.f;break;
        case 13: saved.local[2]=-1;break;
        }
        PointerMap::Pixel p{};
        REQUIRE(resolveWorld(test,base.rig,saved,5000,19,x,y,width,height,p)==AimSource::Ray);
    }
    PointerMap::Pixel p{};
    REQUIRE(resolveWorld(input,base.rig,shown,5000,20,1241,924,w,h,p)==AimSource::Ray);
    REQUIRE(resolveWorld(input,base.rig,shown,5200,19,1241,924,w,h,p)==AimSource::None);
    for(int reason=0;reason<9;++reason) {
        pair.begin();
        auto other=f;
        if(reason==0)other.grid.route=PointerRoute::Panel;
        if(reason==1)other.cursorContact.z=-1;
        if(reason==2)other.mapped=false;
        if(reason==3)other.cursorX+=.002f;
        if(reason==4)++other.sequence;
        if(reason==5)++other.grid.travel;
        if(reason!=6)pair.observe(0,&f,5000);
        if(reason!=7)pair.observe(1,&other,5000);
        REQUIRE(!pair.take(reason!=8).time);
    }
}
} // namespace pick_test
