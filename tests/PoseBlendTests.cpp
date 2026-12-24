// The player runs and turns while the game delivers poses unevenly. The
// headset draws in between. Rebuild world positions from the constants that
// would be sent to the GPU and check that motion is even, that the body stays
// with the seat and that nothing which stands still is moved.
#include "PoseBlend.h"
#include <cstdio>
#include <stdexcept>
#include <string>
#include <chrono>
using namespace vr;
using scenery::Point;
using scenery::Rigid;
namespace {
void expect(bool ok,const char* what) {if(!ok) throw std::runtime_error(what);}
constexpr float inches=39.37f;
const Lens lens{.9f,.506f};
const ClipSource clip=ClipSource::perspective(lens,inches,2.f,40000.f);
good_render::Camera camera(Point p,float yaw,float pitch) {
    good_render::Camera c{};
    const Point front{std::sin(yaw)*std::cos(pitch),std::sin(pitch),std::cos(yaw)*std::cos(pitch)};
    const Point right{std::cos(yaw),0,-std::sin(yaw)};
    const Point up=front.cross(right);
    p.write(c.position);front.write(c.front);up.write(c.up);
    c.fov=2*std::atan(lens.tanY);c.aspect=lens.tanX/lens.tanY;
    return c;
}
// model (scale one, inches) to clip, row vectors
void project(const Rigid& model,const good_render::Camera& c,float* out,bool transpose) {
    const auto view=model.then(Rigid::from(c).inverse());
    const Point rows[]{view.x,view.y,view.z,view.p};
    for(int i=0;i<4;++i) {
        const float k=i==3?inches:1,h=i==3?1.f:0.f;
        const float r[]{rows[i].x*k/lens.tanX,rows[i].y*k/lens.tanY,clip.zScale*rows[i].z*k+clip.zBias*h,rows[i].z*k};
        for(int j=0;j<4;++j) out[transpose?4*j+i:4*i+j]=r[j];
    }
}
struct Body {Rigid model;float swing;unsigned tag;bool transpose;};
constexpr unsigned rows=4+3+4*5; // projection, integers and colour, five bones
std::vector<uint8_t> constants(const Body& b,const good_render::Camera& c) {
    std::vector<float> f(rows*4);
    project(b.model,c,f.data(),b.transpose);
    std::memcpy(f.data()+16,&b.tag,4);
    f[20]=.25f;f[21]=.5f;f[22]=.75f;f[23]=1;
    for(int i=0;i<5;++i) {
        auto* m=f.data()+28+16*i;
        const float a=b.swing*(i+1)*.2f;
        const float r[]{std::cos(a),-std::sin(a),0,8.f*i+1, std::sin(a),std::cos(a),0,10.f*i+4, 0,0,1,2.f, 0,0,0,0};
        std::memcpy(m,r,sizeof r);
    }
    std::vector<uint8_t> bytes(f.size()*4);std::memcpy(bytes.data(),f.data(),bytes.size());
    return bytes;
}
// where the first bone's origin ends up in the world for this pair
Point shown(const uint8_t* data,bool transpose,const CameraDelta& toBase,const good_render::Camera& base) {
    float m[16],bone[12];
    std::memcpy(m,data,64);std::memcpy(bone,data+28*4,48);
    const float p[]{bone[3],bone[7],bone[11],1};
    float c[4]{};
    for(int j=0;j<4;++j) for(int i=0;i<4;++i) c[j]+=p[i]*m[transpose?4*j+i:4*i+j];
    const Point v{c[0]*lens.tanX/inches,c[1]*lens.tanY/inches,c[3]/inches};
    const auto* r=toBase.rotation;const auto* t=toBase.translation;
    const Point o{v.x*r[0]+v.y*r[3]+v.z*r[6]+t[0],v.x*r[1]+v.y*r[4]+v.z*r[7]+t[1],v.x*r[2]+v.y*r[5]+v.z*r[8]+t[2]};
    return Rigid::from(base).world(o);
}
Rigid at(Point p,float yaw=0) {
    return {{std::cos(yaw),0,-std::sin(yaw)},{0,1,0},{std::sin(yaw),0,std::cos(yaw)},p};
}
struct World {
    double t;
    Point feet() const {return {310.f+float(6.5*t),12.f+.2f*float(std::sin(2*t)),-845.f+float(2*t)};}
    float yaw() const {return .9f*float(std::sin(1.3*t));}
    good_render::Camera view() const {
        const float y=yaw();
        return camera(feet()+Point{-4*std::sin(y),2.6f,-4*std::cos(y)},y,-.2f);
    }
    std::vector<Body> bodies() const {
        const float swing=std::sin(float(9*t));
        return {{at(feet(),yaw()),swing,7,false},                              // player
                {at(feet()+Point{0,1.1f,-2.4f},yaw()),swing,8,true},           // back of a mount
                {at({330,12,-835},.3f),0,9,false},                             // someone standing
                {at({330.f+float(3*t),12,-838},1),swing,10,false},             // someone walking
                {at({330,12,-841.f-float(18*std::floor(t))}),0,11,false}};     // teleporter
    }
};
std::shared_ptr<AnimationFrame> packet(const World& w,unsigned scene,unsigned ordinal,unsigned shift) {
    auto f=std::make_shared<AnimationFrame>();
    f->time=uint64_t(1000*w.t);f->clock=1000*w.t;f->scene=scene;f->ordinal=ordinal;
    f->camera=w.view();w.feet().write(f->player.position);f->player.valid=true;
    unsigned slot=1+shift;
    for(const auto& b:w.bodies()) {
        const auto cb=constants(b,f->camera);
        expect(f->place(slot++,cb.data(),UINT(cb.size())),"Fixture row");
    }
    return f;
}
struct Meter {
    Point last{};bool have{};double speed{},worst{},sum{};unsigned n{};
    void add(Point p,double dt,double expected) {
        if(have) {speed=std::sqrt((p-last).norm2())/dt;const auto e=std::abs(speed-expected);worst=std::max(worst,e);sum+=e;++n;}
        last=p;have=true;
    }
};
void run(bool blended,double& bodyWobble,double& mountWobble,double& walker,double& standing) {
    PoseBlend blend;
    std::shared_ptr<AnimationFeed> feed;
    std::shared_ptr<const AnimationFrame> frame;
    std::vector<uint8_t> gpu;
    unsigned scene=0,ordinal=0,shift=0;
    double nextPose=0,nextScene=0;
    const double gaps[]{.0333,.0666,.0333,.0333,.05,.0333,.1};
    unsigned g=0;
    Meter walk;
    Point body0{},mount0{};
    bodyWobble=mountWobble=walker=standing=0;
    for(double t=0;t<6;t+=1/43.) {
        if(t>=nextScene) {
            auto next=std::make_shared<AnimationFeed>();
            next->scene=++scene;next->reference=clip;next->prior=feed;
            const unsigned moved=scene%3;
            for(unsigned i=1;i<=5;++i) {
                if(feed) next->link(i+moved,i+shift);
                next->selected[i+moved]=1;
            }
            next->priority[1+moved]=1;
            shift=moved;ordinal=0;feed=next;nextScene+=.104;
            if(blended) blend.rebase(*feed);
            frame.reset();
        }
        while(nextPose<=t-.03) {frame=packet({nextPose},scene,++ordinal,shift);nextPose+=gaps[g++%7];}
        if(!frame) frame=packet({t-.03},scene,++ordinal,shift);
        const World now{t-.1};
        const auto base=now.view();
        WalkAvatar seat{};now.feet().write(seat.position);seat.valid=true;
        CameraDelta toBase;expect(relativeCamera(frame->camera,base,toBase),"Relative camera");
        gpu.assign(frame->data.begin(),frame->data.end());
        if(blended && blend.step(*feed,frame,base,toBase,1000*t,&seat)) blend.write(gpu.data(),nullptr,scene);
        auto place=[&](unsigned i,bool tr) {
            const auto slot=i+1+shift;
            const auto* c=blended?blend.camera(slot):nullptr;
            return shown(gpu.data()+frame->rows[slot].first,tr,c?*c:toBase,base);
        };
        for(unsigned i=0;i<5;++i) {
            unsigned tag;std::memcpy(&tag,gpu.data()+frame->rows[i+1+shift].first+64,4);
            expect(tag==7+i,"An integer constant was blended");
        }
        const auto body=place(0,false)-now.feet(),mount=place(1,true)-now.feet(),still=place(2,false),mob=place(3,false);
        if(t>1) {
            // Compare with the first bone's own small motion on the body.
            const auto yaw=now.yaw();
            const Point local{1/inches,4/inches,2/inches};
            const auto want=at({},yaw).world(local),back=at(Point{0,1.1f,-2.4f},yaw).world(local);
            bodyWobble=std::max(bodyWobble,double(std::sqrt((body-want).norm2())));
            mountWobble=std::max(mountWobble,double(std::sqrt((mount-back).norm2())));
            const auto post=at({330,12,-835},.3f).world(local);
            standing=std::max(standing,double(std::sqrt((still-post).norm2())));
            walk.add(mob,1/43.,3);
            if(blended) expect(blend.follows(1+shift) && blend.follows(2+shift) && !blend.follows(3+shift) &&
                               !blend.follows(4+shift),"Wrong parts travel with the player");
        }
    }
    walker=walk.sum/walk.n;
}
void pieces() {
    // A streamed coat with the body beneath it.
    auto make=[](float x,unsigned ordinal,double t) {
        auto f=std::make_shared<AnimationFrame>();
        f->camera=camera({0,2,-4},0,0);f->player.valid=true;f->clock=1000*t;f->time=uint64_t(1000*t);
        f->scene=1;f->ordinal=ordinal;
        const auto cb=constants({at({x,0,0}),0,1,false},f->camera);
        std::vector<float> v(2*5);
        for(int i=0;i<2;++i) {v[5*i]=10*i+x*inches;v[5*i+1]=3;v[5*i+2]=4;const unsigned colour=0x80ff00ff+ordinal;std::memcpy(&v[5*i+3],&colour,4);v[5*i+4]=.5f;}
        expect(f->place(1,cb.data(),UINT(cb.size())) && f->place(2,cb.data(),UINT(cb.size()),v.data(),40),"Coat fixture");
        return f;
    };
    AnimationFeed feed;feed.scene=1;feed.reference=clip;
    PlayerGeometry::Piece part;part.slot=2;part.stride=20;part.vertexBytes=40;
    feed.pieces.push_back(part);feed.streamed[2]=1;feed.cohort[1]=feed.cohort[2]=1;
    PoseBlend blend;
    auto a=make(0,1,1),b=make(.2f,2,1.05);
    CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    blend.step(feed,a,a->camera,same,1010,nullptr);
    expect(blend.step(feed,b,b->camera,same,1060,nullptr),"No blend for the coat");
    expect(blend.step(feed,b,b->camera,same,1060+blend.report().span*.5,nullptr),"Blend stopped early");
    auto data=b->data,vb=b->vertices;
    blend.write(data.data(),vb.data(),1);
    float x;unsigned colour;std::memcpy(&x,vb.data()+20,4);std::memcpy(&colour,vb.data()+12,4);
    expect(std::abs(x-(10+.1f*inches))<.02f && colour==0x80ff0101u,"Coat vertices are wrong halfway");
    blend.step(feed,b,b->camera,same,2000,nullptr);
    data=b->data;vb=b->vertices;blend.write(data.data(),vb.data(),1);
    expect(data==b->data && vb==b->vertices,"The end is not the captured pose");
    expect(!blend.step(feed,b,b->camera,same,2010,nullptr),"A finished blend keeps uploading");
    // A coat that can't be paired takes the body with it.
    auto c=std::make_shared<AnimationFrame>(*make(.3f,3,1.1));
    float gone=9000;std::memcpy(c->vertices.data(),&gone,4);
    blend.step(feed,c,c->camera,same,2060,nullptr);
    expect(!blend.report().blended,"Body and coat were split");
    // A jump to another place is never drawn as a slide.
    auto d=make(.4f,4,1.15);d->player.position[0]=80;
    blend.step(feed,d,d->camera,same,2110,nullptr);
    expect(!blend.report().blended,"Teleport was smoothed");
}
// A runner seen by a steady camera, with parts that have slots. All of
// them show the seat whatever each one can do about its own pose.
void group() {
    const auto view=camera({0,2,-4},0,0);
    const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    struct Item {float yaw;bool there;};
    auto make=[&](float x,unsigned ordinal,double ms,std::initializer_list<Item> items,float tick=0) {
        auto f=std::make_shared<AnimationFrame>();
        f->camera=view;f->player.valid=true;f->player.position[0]=x;f->clock=ms;f->time=uint64_t(ms);
        f->scene=1;f->ordinal=ordinal;f->pivot[0]=tick;
        unsigned slot=1;
        for(const auto& i:items) {
            const auto cb=constants({at({x+tick,0,0},i.yaw),0,slot,false},view);
            if(i.there) expect(f->place(slot,cb.data(),UINT(cb.size())),"Group fixture");
            ++slot;
        }
        return f;
    };
    AnimationFeed feed;feed.scene=1;feed.reference=clip;feed.sorted=true;
    feed.member[1]=feed.member[2]=2;feed.selected[1]=feed.selected[2]=feed.selected[3]=1;
    auto body=[&](const PoseBlend& b,const AnimationFrame& f,unsigned slot) {
        auto data=f.data;
        if(b.blending()) b.write(data.data(),nullptr,1);
        const auto* c=b.camera(slot);
        return shown(data.data()+f.rows[slot].first,false,c?*c:same,view).x-1/inches;
    };
    // 14 m/s with 66 ms between poses is almost a metre. The sword turns
    // over between two poses and can't be blended.
    PoseBlend blend;
    unsigned smooth=0,stepped=0;
    double worst=0,stranger=0;
    for(unsigned n=1;n<=12;++n) {
        const double ms=1000+66*n;
        const float x=.014f*float(ms-1000);
        const bool flips=n==5 || n>=9;
        const auto f=make(x,n,ms,{{0,true},{flips && n%2?3.1f:0,true},{0,true}});
        for(double t:{1.,20.,45.}) {
            WalkAvatar seat{};seat.valid=true;seat.position[0]=x+.014f*float(30+t);
            blend.step(feed,f,view,same,ms+30+t,&seat);
            // The first bone is off the axis and turns with the sword.
            for(unsigned slot:{1u,2u}) if(slot==1 || !flips || n%2==0) worst=std::max(worst,double(std::abs(body(blend,*f,slot)-seat.position[0])));
            stranger=std::max(stranger,double(body(blend,*f,3)-x));
            expect(!blend.camera(3),"A stranger was carried");
            // One bad pair takes the group along, a hopeless part does not.
            if((n>1 && n<5) || n==7 || n==8) smooth+=blend.report().blended==3;
            if(n==5 || n==6 || n==9 || n==10) stepped+=blend.report().blended==1;
            if(n==12) expect(blend.report().blended==2,"One restless part took the motion from all others");
        }
    }
    std::printf("Runner at 14 m/s. Body and sword from the seat %.4f m, whole groups %u, stepped together %u.\n",worst,smooth,stepped);
    expect(worst<.002,"A part without a pair has another place than the body");
    expect(stranger<.002,"A stranger ran ahead of his newest pose");
    expect(smooth==15 && stepped==12,"The group doesn't act as one");
    // Too far for a stride. Nobody goes alone.
    const auto f=make(3,13,2000,{{0,true},{0,true},{0,true}});
    WalkAvatar seat{};seat.valid=true;seat.position[0]=15;
    blend.step(feed,f,view,same,2010,&seat);
    expect(blend.refused() && !blend.report().seated && std::abs(body(blend,*f,1)-3)<.002 && std::abs(body(blend,*f,2)-3)<.002,
           "The player was torn apart by a jump of the seat");
    // Draws one tick ahead of the reported player on every other pose.
    blend.reset();
    const float tick=.11f;
    float sway[2]{};unsigned n=0;
    auto ahead=[&](unsigned i,float swing) {
        // The projection is the map's, the bones are in the world.
        auto g=make(.4f*i,i,3000+60*i,{{0,true}},i%2?tick:0.f);
        std::vector<float> c(4*24);
        project(at({}),view,c.data(),false);
        for(int b=0;b<5;++b) {const float m[]{1,0,0,(.4f*i+(i%2?tick:0)+swing)*inches,0,1,0,(1+.1f*b)*inches,0,0,1,0};std::memcpy(&c[4*(4+4*b)],m,48);}
        g->rows={};g->data.clear();g->count=0;
        expect(g->place(1,c.data(),UINT(c.size()*4)),"Tick fixture");
        return g;
    };
    for(unsigned i=1;i<9;++i) {
        blend.step(feed,ahead(i,0),view,same,3040+60*i,nullptr);
        sway[0]+=blend.report().sway[0];sway[1]+=blend.report().sway[1];n+=blend.report().swayed;
    }
    std::printf("A tick between feet and draws. Sway %.3f m as reported, %.4f m on the pivot, %u poses.\n",sway[0]/n,sway[1]/n,n);
    expect(n>=6 && std::abs(sway[0]/n-tick)<.003 && sway[1]/n<.002,"The tick between feet and draws isn't seen");
}
// Ten game frames with known ends. Each is counted once and in one place.
void fates() {
    using J=PoseJournal;
    J journal;
    const auto view=camera({0,2,-4},0,0),turned=camera({0,2,-4},.02f,0);
    WalkAvatar still{},runs{};
    still.valid=runs.valid=true;runs.step[0]=.2f;runs.moving=true;
    unsigned id[11]{};
    const unsigned marks[11]{0,J::Copied|J::Offered|J::Whole,J::Copied|J::Offered|J::Whole,J::Copied|J::Offered|J::Whole,
        J::Copied|J::Waited|J::Offered,J::Copied|J::Refused,J::Copied|J::Offered|J::Partial,J::Copied|J::Late,0,
        J::Copied|J::Offered,J::Copied};
    for(unsigned i=1;i<=10;++i) {
        id[i]=journal.open(i==3?turned:view,i==5||i==6?runs:still,30.*i);
        journal.mark(id[i],marks[i]);
    }
    journal.shown(id[1],50);journal.shown(id[1],90); // a second pair is not a second pose
    journal.shown(id[3],70);
    journal.cut(id[9]);journal.adopted(id[10]);
    expect(!journal.take(200).total(),"A frame was judged before it could be shown");
    const auto r=journal.take(1000);
    const unsigned want[]{2,1,1,1,1,2,1,1};
    unsigned sum=0;
    for(unsigned f=0;f<J::fates;++f) {expect(r.count(f)==want[f],"A pose has the wrong fate");sum+=r.count(f);}
    expect(sum==10 && r.total()==10 && r.all(J::Moving)==2 && r.all(J::Turning)==2 && r.frames[J::Turning][J::Shown]==1 &&
           r.age==120 && !journal.take(1000).total(),"Ten poses do not add up to ten");
    // The draws of frame n still show the camera reported for n-1.
    J disputes;
    scenery::Registration fit;fit.inliers=14;fit.refusal=4;
    scenery::Rigid before;
    for(unsigned i=1;i<=6;++i) {
        const auto c=camera({.3f*i,2,-4},0,0);
        const auto n=disputes.open(c,runs,30.*i);
        if(i==5) {disputes.mark(n,J::Refused);disputes.dispute(n,before,fit);}
        if(i==6) {
            auto middle=scenery::Rigid::from(c);middle.p.x-=.15f;
            disputes.dispute(n,middle,fit);middle.p.y+=.2f;disputes.dispute(n,middle,fit);
        }
        before=scenery::Rigid::from(c);
    }
    const auto d=disputes.take(1000);
    expect(d.count(J::Withheld)==1 && d.dispute.count==3 && d.dispute.report[3]==1 && d.dispute.between==1 && d.dispute.none==1 &&
           d.dispute.reason[4]==3,"The report that fits a withheld pose was not found");
    char line[640];r.describe(line,sizeof line);std::puts(line);
    d.explain(line,sizeof line);std::puts(line);
}
}
int main() try {
    fates();
    double a[4],b[4];
    run(false,a[0],a[1],a[2],a[3]);
    const auto start=std::chrono::steady_clock::now();
    run(true,b[0],b[1],b[2],b[3]);
    std::printf("Largest distance from the seat, metres. Body %.3f to %.3f, mount %.3f to %.3f.\n",a[0],b[0],a[1],b[1]);
    std::printf("Uneven walking speed of another character, m/s. %.2f to %.2f. Standing character %.4f m.\n",a[2],b[2],b[3]);
    std::printf("%.3f ms for the whole run.\n",std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
    expect(b[3]<.004,"Something that stands still was moved");
    expect(b[0]<.12 && b[0]<.4*a[0],"The body does not stay with the seat");
    expect(b[1]<.75*a[1] || b[1]<.25,"The mount does not stay with the seat");
    expect(b[2]<.35*a[2],"Walking is not even");
    pieces();
    group();
    std::puts("PASS: even motion between poses, body and mount on the seat, integers, scene changes, coats and teleports.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
