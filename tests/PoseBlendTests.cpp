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
}
int main() try {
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
    std::puts("PASS: even motion between poses, body and mount on the seat, integers, scene changes, coats and teleports.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
