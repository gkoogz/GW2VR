// The player runs and turns while the game delivers poses unevenly. The
// headset draws in between. Rebuild world positions from the constants that
// would be sent to the GPU and check that motion is even, that the body stays
// with the seat and that nothing which stands still is moved.
#include "AnimationPair.h"
#include "SkinSurvey.h"
#include "TestDevice.h"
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
// Compare one direct upload to the original copy-and-patch path, including
// the entire constant buffer binding and all non-position vertex attributes.
void checkPlaced(const PoseBlend& blend,const AnimationFrame& f,unsigned scene,unsigned expected) {
    auto ref=f.data,vref=f.vertices;
    blend.write(ref.data(),vref.data(),scene);
    unsigned written=0;
    for(unsigned i=1;i<f.rows.size();++i) {
        const auto& row=f.rows[i];
        if(!row.bytes)continue;
        const size_t n=AnimationFrame::rounded(row.bytes);
        std::vector<uint8_t> data(n+32,0x5b),vb(row.vertexBytes+32,0xaf);
        const auto wrong=row;
        expect(!blend.writePlaced(i,f,scene,wrong,data.data()+16,vb.data()+16) &&
               !blend.writePlaced(i,f,scene+1,row,data.data()+16,vb.data()+16),
               "Used a retained or unrelated pose row");
        if(row.vertexBytes)expect(!blend.writePlaced(i,f,scene,row,data.data()+16,nullptr),
                                  "Began an incomplete clothing upload");
        const auto intact=[](const auto& bytes,size_t a,size_t b,uint8_t sentinel) {
            return std::all_of(bytes.begin()+a,bytes.begin()+b,[=](uint8_t v){return v==sentinel;});
        };
        expect(intact(data,0,data.size(),0x5b) && intact(vb,0,vb.size(),0xaf),"A rejected write damaged a buffer");
        if(blend.writePlaced(i,f,scene,row,data.data()+16,row.vertexBytes?vb.data()+16:nullptr)) {
            ++written;
            expect(!std::memcmp(data.data()+16,ref.data()+row.first,n),"Direct pose constants differ");
            if(row.vertexBytes)expect(!std::memcmp(vb.data()+16,vref.data()+row.vertexOffset,row.vertexBytes),
                                      "Direct pose vertices differ");
        } else expect(intact(data,0,data.size(),0x5b) && intact(vb,0,vb.size(),0xaf),"Partial write on rejection");
        expect(intact(data,0,16,0x5b) && intact(data,n+16,n+32,0x5b) &&
               intact(vb,0,16,0xaf) && intact(vb,row.vertexBytes+16,row.vertexBytes+32,0xaf),
               "A pose update reached the neighboring row");
    }
    expect(written==expected,"Unexpected number of direct pose writes");
}
// Isolate transfer work in ordinary CPU memory. The two variants use the
// same placed rows and the same interpolation routine. No driver waits.
void uploadCost(unsigned parts,unsigned bytes) {
    AnimationFeed feed;
    feed.scene=1;feed.reference=clip;
    const auto view=camera({.7f,1.3f,-4},.25f,-.25f);
    CameraDelta d{};
    expect(relativeCamera(view,view,d),"Upload camera");
    auto make=[&](unsigned id) {
        auto f=std::make_shared<AnimationFrame>();
        f->ordinal=id;f->scene=1;f->camera=view;f->time=1000+id*33;f->clock=double(f->time);
        f->player.valid=true;
        for(unsigned i=1;i<=parts;++i) {
            feed.selected[i]=1;
            auto cb=constants({at({5+.08f*id,0,7}),.1f*id,i,true},view);
            cb.resize(bytes);
            for(unsigned k=1536;k+16<=bytes;k+=640) {
                const float x=1.5f+float(id);
                std::memcpy(cb.data()+k,&x,sizeof x);
            }
            expect(f->place(i,cb.data(),bytes),"Upload fixture");
        }
        return f;
    };
    PoseBlend blend;
    auto a=make(1),b=make(2);
    blend.step(feed,a,view,d,1040,nullptr);
    blend.step(feed,b,view,d,1073,nullptr);
    blend.step(feed,b,view,d,1073+.5*blend.report().span,nullptr);
    checkPlaced(blend,*b,1,parts);
    auto output=b->data;
    auto reference=output;
    blend.write(reference.data(),nullptr,1);
    std::array<std::vector<double>,2> samples;
    for(unsigned n=0;n<26;++n) {
        const auto direct=((n+1)/2)%2;
        const auto start=std::chrono::steady_clock::now();
        for(unsigned repeat=0;repeat<12;++repeat) {
            for(unsigned i=1;i<b->rows.size();++i) {
                const auto& row=b->rows[i];
                if(!row.bytes)continue;
                auto* p=output.data()+row.first;
                if(!direct || !blend.writePlaced(i,*b,1,row,p,nullptr))
                    std::memcpy(p,b->data.data()+row.first,AnimationFrame::rounded(row.bytes));
            }
            if(!direct)blend.write(output.data(),nullptr,1,b->rows);
        }
        const auto duration=std::chrono::steady_clock::now()-start;
        expect(output==reference,"Different upload result during timing");
        if(n>1)samples[direct].push_back(std::chrono::duration<double,std::micro>(duration).count()/12);
    }
    for(auto& s:samples)std::sort(s.begin(),s.end());
    std::printf("%u x %u, median us per group: copy and patch %.3f, direct %.3f\n",
                parts,bytes,samples[0][6],samples[1][6]);
}
// The other lane contains both real motion and rigid scenery when GW2
// does not turn enough to classify every ordinary draw. A measured clip
// plane can differ from the game's by one bit. Fitting it on identity
// would mutate an untouched row and invalidate its authored normal.
void mixedStill() {
    AnimationFeed feed;
    feed.scene=1; feed.reference=clip;
    feed.reference.zScale=std::nextafter(clip.zScale,2.f);
    feed.selected[1]=feed.selected[2]=1;
    const auto view=camera({.7f,1.3f,-4},.25f,-.25f);
    const auto make=[&](unsigned stamp) {
        auto f=std::make_shared<AnimationFrame>();
        f->ordinal=stamp; f->scene=1; f->camera=view;
        f->time=1000+stamp*33; f->clock=double(f->time);
        f->player.valid=true;
        float m[16];
        project(at({9,0,6},.36f),view,m,false);
        expect(f->place(1,reinterpret_cast<const uint8_t*>(m),sizeof m),"Fixed fixture");
        const auto walking=constants({at({5+.08f*stamp,0,7}),.1f*stamp,7,true},view);
        expect(f->place(2,walking.data(),UINT(walking.size())),"Moving fixture");
        return f;
    };
    CameraDelta d{};
    expect(relativeCamera(view,view,d) && PoseBlend::sameCamera(d),"Stationary camera delta");
    PoseBlend blend;
    for(unsigned j=1;j<=4;++j) {
        auto f=make(j);
        blend.step(feed,f,view,d,f->clock+13,nullptr);
        if(j==1) continue;
        expect(blend.between() && blend.report().blended==2,"Expected two interpolated rows");
        checkPlaced(blend,*f,1,2);
        auto gpu=f->data;
        blend.write(gpu.data(),nullptr,1);
        for(unsigned i=1;i<=2;++i) {
            const auto& r=f->rows[i];
            const auto* src=f->data.data()+r.first;
            expect(blend.changes(i,src,r.bytes)==(i==2),"A moving neighbor contaminated the stationary comparison");
            expect((std::memcmp(src,gpu.data()+r.first,r.bytes)!=0)==(i==2),"Unexpected bytes in stationary/moving pair");
        }
    }
    d.translation[0]=.001f;
    expect(!PoseBlend::sameCamera(d),"Translation mistaken for identity");
    d.translation[0]=0;
    d.rotation[1]=.0002f;
    expect(!PoseBlend::sameCamera(d),"Rotation mistaken for identity");
    d.rotation[1]=std::numeric_limits<float>::quiet_NaN();
    expect(!PoseBlend::sameCamera(d),"Invalid camera mistaken for identity");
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
        if(blended && blend.step(*feed,frame,base,toBase,1000*t,&seat)) {
            blend.write(gpu.data(),nullptr,scene);
            for(unsigned i=1;i<=5;++i) {
                const auto& row=frame->rows[i+shift];
                const auto* source=frame->data.data()+row.first;
                if(!blend.changes(i+shift,source,row.bytes))
                    expect(!std::memcmp(source,gpu.data()+row.first,row.bytes),
                           "An intermediate pose was reported as unchanged");
            }
            expect(blend.changes(0,nullptr,0) && blend.changes(~0u,frame->data.data(),32),
                   "Missing input claimed to be a stationary row");
        }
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
// A streamed garment contains world-to-clip, one object transform and
// that transform in camera space. The three transposed rows can satisfy
// the palette search. At map scale a two degree pan easily exceeds the
// entire jump threshold, even though not one garment vertex jumped.
void streamedCamera() {
    const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    const Point feet{323,12,-846};
    const auto put=[](float* out,const Rigid& a) {
        Point v[]{a.x,a.y,a.z,a.p*inches};
        for(int i=0;i<4;++i) {
            out[i]=v[i].x;out[i+4]=v[i].y;out[i+8]=v[i].z;
        }
    };
    for(unsigned start:{6u,3u})for(unsigned bad:{0u,1u,2u,3u,4u,5u,6u,7u}) {
        AnimationFeed feed;feed.scene=1;feed.reference=clip;feed.sorted=true;
        PlayerGeometry::Piece cloth;cloth.slot=2;cloth.stride=20;cloth.vertexBytes=40;
        feed.pieces.push_back(cloth);feed.streamed[2]=1;
        for(unsigned i:{1u,2u})feed.member[i]=feed.cohort[i]=feed.selected[i]=1;
        auto pose=[&](unsigned id,float yaw) {
            auto f=std::make_shared<AnimationFrame>();
            f->camera=camera(feet+Point{-4*std::sin(yaw),2.6f,-4*std::cos(yaw)},yaw,-.17f+.28f*yaw);
            f->player.valid=true;feet.write(f->player.position);
            f->time=1000+40*id;f->clock=double(f->time);f->scene=1;f->ordinal=id+1;
            const auto body=constants({at(feet),float(id)*.08f,1,false},f->camera);
            std::array<float,100> cb{};
            const auto frame=at({});
            auto model=start==6 ? frame : at({.3f,-.7f,.1f},.2f);
            auto view=model.then(Rigid::from(f->camera).inverse());
            project(frame,f->camera,cb.data()+4*start,true);
            if(id && bad==2)view.p.x+=4;
            if(id && bad==3)view=at(view.p,.8f);
            if(id && bad==4)model.p.y+=10;
            if(!id && bad==6)model.p.x+=.3f;
            if(!id && bad==7)view.p.y+=.3f;
            put(cb.data()+4*(start+4),model);
            put(cb.data()+4*(start+8),view);
            if(bad==5)put(cb.data()+4*(start+12),at({0,float(id)*20,0}));
            cb[4*(start+11)+1]=800+float(id);
            std::array<float,10> v{};
            v[0]=float(id)*4;v[5]=20+float(id)*4;
            if(id && bad==1)v[5]+=9000;
            expect(f->place(1,body.data(),UINT(body.size())) &&
                   f->place(2,cb.data(),UINT(sizeof cb),v.data(),UINT(sizeof v)),"Streamed view fixture");
            return f;
        };
        const auto a=pose(0,bad>=6?.315f:.28f),b=pose(1,.315f);
        b->instant=77;
        const auto& slice=b->rows[2];
        const auto* raw=b->data.data()+slice.first;
        const auto marks=PoseLandmarks::read(raw,slice.bytes);
        expect(marks.first==start && marks.count==(bad==5?4:3),"Fixture did not resemble three joints");
        PoseBlend blend(AnimationFeed::Lane::Player);
        blend.step(feed,a,a->camera,same,1010,nullptr);
        blend.step(feed,b,b->camera,same,1050,nullptr);
        if(bad && bad<6) {
            expect(!blend.report().blended,"Garment motion or an ambiguous palette was accepted as a pan");
            continue;
        }
        expect(blend.report().blended==2,"Turning the camera stopped the streamed garment and its skin");
        blend.step(feed,b,b->camera,same,1050+.5*blend.report().span,nullptr);
        if(bad>=6) {
            // A small change under the limit blended normally. The two
            // most recent endpoints agree across the pan, but the part
            // still on display is not the recorded initial transform.
            const auto c=pose(2,.28f);
            blend.step(feed,c,c->camera,same,1080,nullptr);
            expect(!blend.report().blended,"An unverified displayed start was carried into a new camera");
            continue;
        }
        auto data=b->data,vb=b->vertices;
        blend.write(data.data(),vb.data(),1);
        checkPlaced(blend,*b,1,2);
        float x;std::memcpy(&x,vb.data(),4);
        expect(std::abs(x-2.f)<.001f,"The garment failed to move with the body");
        float current[13],mixed[13];
        std::memcpy(current,raw+16*(start+8),sizeof current);
        std::memcpy(mixed,data.data()+slice.first+16*(start+8),sizeof mixed);
        for(unsigned j=0;j<12;++j)expect(std::abs(mixed[j]-current[j])<(j%4==3?.05f:.0001f),
            "Interpolating a camera-space copy left a second camera");
        float payload;
        std::memcpy(&payload,data.data()+slice.first+16*(start+11)+4,4);
        expect(payload==800.5f,"A non-camera uniform was overwritten");
        const auto again=pose(1,.316f);
        again->instant=b->instant;
        const auto time=blend.content();
        blend.step(feed,again,again->camera,same,1050+.5*blend.report().span,nullptr);
        data=again->data;vb=again->vertices;
        blend.write(data.data(),vb.data(),1);
        checkPlaced(blend,*again,1,2);
        std::memcpy(current,again->data.data()+slice.first+16*(start+8),sizeof current);
        std::memcpy(mixed,data.data()+slice.first+16*(start+8),sizeof mixed);
        std::memcpy(&x,vb.data(),4);
        expect(std::abs(time-blend.content())<.01 && std::abs(x-2.f)<.001f,"Renumbering restarted the garment");
        for(unsigned j=0;j<12;++j)expect(std::abs(mixed[j]-current[j])<(j%4==3?.05f:.0001f),
            "Renumbering changed only the projection");
        const auto c=pose(2,.28f);
        blend.step(feed,c,c->camera,same,1080,nullptr);
        expect(blend.report().blended==2,"Turning back mid-blend broke the camera relation");
    }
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
    for(const auto& row:b->rows)if(row.bytes)
        std::fill_n(b->data.data()+row.first+row.bytes,AnimationFrame::rounded(row.bytes)-row.bytes,uint8_t(0xde));
    CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    blend.step(feed,a,a->camera,same,1010,nullptr);
    expect(blend.step(feed,b,b->camera,same,1060,nullptr),"No blend for the coat");
    expect(blend.step(feed,b,b->camera,same,1060+blend.report().span*.5,nullptr),"Blend stopped early");
    checkPlaced(blend,*b,1,2);
    auto data=b->data,vb=b->vertices;
    blend.write(data.data(),vb.data(),1);
    float x;unsigned colour;std::memcpy(&x,vb.data()+20,4);std::memcpy(&colour,vb.data()+12,4);
    expect(std::abs(x-(10+.1f*inches))<.02f && colour==0x80ff0101u,"Coat vertices are wrong halfway");
    blend.step(feed,b,b->camera,same,2000,nullptr);
    checkPlaced(blend,*b,1,0);
    data=b->data;vb=b->vertices;blend.write(data.data(),vb.data(),1);
    expect(data==b->data && vb==b->vertices,"The end is not the captured pose");
    expect(!blend.step(feed,b,b->camera,same,2010,nullptr),"A finished blend keeps uploading");
    // A coat that can't be paired takes the body with it.
    auto c=std::make_shared<AnimationFrame>(*make(.3f,3,1.1));
    float gone=9000;std::memcpy(c->vertices.data(),&gone,4);
    blend.step(feed,c,c->camera,same,2060,nullptr);
    expect(!blend.report().blended,"Body and coat were split");
    expect(blend.report().why[PoseBlend::Flown]==1 && blend.report().snapped==1,"The coat that flew off is not named");
    // A nearby skin and its coat share the fast packet, but neither
    // travels with the player. A missing cloth sample must keep that
    // skin in step without making the player's hand and weapon snap.
    const auto add=[&](AnimationFrame& f,float x) {
        const auto cb=constants({at({x,0,0}),0,3,false},f.camera);
        expect(f.place(3,cb.data(),UINT(cb.size())) && f.place(4,cb.data(),UINT(cb.size())),"Second body fixture");
    };
    add(*b,.2f);add(*c,.3f);
    for(bool attached:{false,true}) {
        feed.sorted=true;
        for(unsigned i=1;i<=4;++i) {feed.member[i]=i>=3 || attached ? 2 : 0;feed.selected[i]=1;}
        PoseBlend separate(AnimationFeed::Lane::Player);
        separate.step(feed,b,b->camera,same,1060,nullptr);
        separate.step(feed,c,c->camera,same,1110,nullptr);
        expect(separate.report().blended==(attached?0u:2u),"An unrelated coat stopped the player or a player cohort split");
        data=c->data;vb=c->vertices;
        if(separate.blending()) separate.write(data.data(),vb.data(),1);
        expect(vb==c->vertices && !std::memcmp(data.data()+c->rows[1].first,c->data.data()+c->rows[1].first,c->rows[1].bytes),
               "A rejected coat separated from the skin under it");
        expect((0!=std::memcmp(data.data()+c->rows[3].first,c->data.data()+c->rows[3].first,c->rows[3].bytes))==!attached,
               "Wrong owner's constants updated after a cohort snap");
    }
    feed.sorted=false;feed.member.fill(0);feed.selected.fill(0);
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
    // A bad weapon forces the body to the newest pose. A second one
    // misses that packet. When it comes back the next blend must start at
    // the time that was actually shown, including its feet and both hands.
    for(bool neighbor:{false,true}) {
        AnimationFeed group;group.scene=1;group.reference=clip;group.sorted=true;
        for(unsigned i=1;i<=3;++i) {group.member[i]=2;group.selected[i]=1;}
        PoseBlend player(AnimationFeed::Lane::Player);
        const auto first=make(0,1,1000,{{0,true},{0,true},{0,true}});
        const auto next=make(.4f,2,1040,{{0,true},{0,true},{0,true}});
        const auto snap=make(.6f,3,1060,{{0,true},{3.1f,true},{0,false}});
        const auto resume=make(.8f,4,1080,{{0,true},{3.1f,true},{0,true}});
        if(neighbor) {
            group.cohort[4]=group.cohort[5]=4;
            group.selected[4]=group.selected[5]=1;
            for(auto f:{first,next,snap,resume}) for(unsigned i:{4u,5u}) {
                const auto cb=constants({at({2.f+.002f*float(f->clock-1000),0,0}),0,i,false},view);
                expect(f->place(i,cb.data(),UINT(cb.size())),"Independent neighbor fixture");
            }
        }
        player.step(group,first,view,same,1010,nullptr);
        player.step(group,next,view,same,1050,nullptr);
        player.step(group,snap,view,same,1070,nullptr);
        expect(player.report().stopped && player.content()==1060,"A confirmed hard stop was not exercised");
        if(neighbor) expect(player.between() && body(player,*snap,4)<2.119f,
                            "Snapping a player snapped an unrelated character");
        player.step(group,resume,view,same,1090,nullptr);
        expect(player.report().blended==(neighbor?5u:3u),"A held weapon could not rejoin the body");
        expect(std::abs(player.content()-1060)<.001,"The player clock rewound after a snap");
        for(double dt:{0.,8.,20.,90.}) {
            player.step(group,resume,view,same,1090+dt,nullptr);
            const float x=.01f*float(player.content()-1000);
            expect(std::abs(player.target().x-x)<.002 && std::abs(body(player,*resume,1)-x)<.002 &&
                   std::abs(body(player,*resume,3)-x)<.002,"The hands and body resumed from different poses");
        }
    }
    // 14 m/s with 66 ms between poses is almost a metre. The sword turns
    // over between two poses and can't be blended.
    PoseBlend blend;
    unsigned smooth=0,stepped=0,why[PoseBlend::whys]{},alone=0,stopped=0;
    double worst=0,stranger=0;
    for(unsigned n=1;n<=12;++n) {
        const double ms=1000+66*n;
        const float x=.014f*float(ms-1000);
        const bool flips=n==5 || n>=9;
        const auto f=make(x,n,ms,{{0,true},{flips && n%2?3.1f:0,true},{0,true}});
        for(double t:{1.,20.,45.}) {
            WalkAvatar seat{};seat.valid=true;seat.position[0]=x+.014f*float(30+t);
            blend.step(feed,f,view,same,ms+30+t,&seat);
            for(unsigned k=0;k<PoseBlend::whys;++k) why[k]+=blend.report().why[k];
            alone+=blend.report().alone;stopped+=blend.report().stopped;
            // The first bone is off the axis and turns with the sword.
            for(unsigned slot:{1u,2u}) if(slot==1 || !flips || n%2==0) worst=std::max(worst,double(std::abs(body(blend,*f,slot)-seat.position[0])));
            stranger=std::max(stranger,double(body(blend,*f,3)-x));
            expect(!blend.camera(3),"A stranger was carried");
            // One bad pair takes the group along, a hopeless part does not.
            if((n>1 && n<5) || n==7 || n==8) smooth+=blend.report().blended==3;
            if(n==5 || n==6 || n==9 || n==10) stepped+=blend.report().blended==1;
            if(n==12) expect(blend.report().blended==2,"One restless part took the motion from all others");
            // Stepped to the new pose, he is at its moment and not on the way.
            if(n==5 || n==6) expect(std::abs(blend.content()-ms)<.001,"The clock says he glides though he stands at the new pose");
        }
    }
    std::printf("Runner at 14 m/s. Body and sword from the seat %.4f m, whole groups %u, stepped together %u.\n",worst,smooth,stepped);
    std::printf("Why his parts did not glide: new %u, size %u, no place %u, far %u, turned %u, joints %u, cloth size %u, cloth far %u. Left alone %u, poses where one stopped all %u.\n",
                why[0],why[1],why[2],why[3],why[4],why[5],why[6],why[7],alone,stopped);
    expect(why[PoseBlend::Turned]==6 && alone==2 && stopped==4 && !why[PoseBlend::Fresh] && !why[PoseBlend::Far] && !why[PoseBlend::Joints],
           "The sword that turns over is not named as the part that does not glide");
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
// A runner. His limbs turn eight to fifteen degrees between two poses, each about
// an axis of its own, and so does the weapon on his back. The next pose arrives
// while he is still on the way to the last, so what is on display is a mixture of
// two, for many poses in a row. He must glide into every one of them, nothing may
// jump on display, and another body in his place must still not be glided into.
void runner() {
    const auto view=camera({0,2,-4},0,0);
    const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    auto turned=[](unsigned seed,float a) {
        // Rows of a rotation about an axis that no coordinate axis lies on.
        const float x=.36f+.1f*(seed%3),y=.48f-.07f*(seed%4),z=std::sqrt(1-x*x-y*y),c=std::cos(a),s=std::sin(a),k=1-c;
        return std::array<Point,3>{Point{c+x*x*k,x*y*k-z*s,x*z*k+y*s},Point{y*x*k+z*s,c+y*y*k,y*z*k-x*s},Point{z*x*k-y*s,z*y*k+x*s,c+z*z*k}};
    };
    constexpr float degree=.0174532925f;
    auto make=[&](unsigned ordinal,double ms,float angle,float apart) {
        auto f=std::make_shared<AnimationFrame>();
        f->camera=view;f->player.valid=true;f->player.position[0]=.0098f*float(ms-1000);f->clock=ms;f->time=uint64_t(ms);
        f->scene=1;f->ordinal=ordinal;
        const Point feet=Point::read(f->player.position);
        auto body=constants({at(feet),0,1,false},view);
        for(unsigned j=0;j<5;++j) {
            const auto r=turned(j,angle*(j%2?-1.f:1.f)*(1+.1f*j));
            const float place[]{8.f*j+1+6*std::sin(angle)+apart,10.f*j+4+6*std::cos(angle),2.f};
            float m[12];
            for(int i=0;i<3;++i) {r[i].write(m+4*i);m[4*i+3]=place[i];}
            std::memcpy(body.data()+(28+16*j)*4,m,sizeof m);
        }
        expect(f->place(1,body.data(),UINT(body.size())),"Runner fixture");
        const auto r=turned(1,angle);
        std::vector<float> spear(20);
        project({r[0],r[1],r[2],feet+Point{0,1.2f,.2f}},view,spear.data(),false);
        spear[16]=.5f;
        std::vector<uint8_t> bytes(spear.size()*4);std::memcpy(bytes.data(),spear.data(),bytes.size());
        expect(f->place(2,bytes.data(),UINT(bytes.size())),"Spear fixture");
        return f;
    };
    AnimationFeed feed;feed.scene=1;feed.reference=clip;feed.sorted=true;
    feed.member[1]=feed.member[2]=2;feed.selected[1]=feed.selected[2]=1;
    for(const float step:{8.f,15.f}) {
        PoseBlend blend;
        std::shared_ptr<const AnimationFrame> f;
        double nextPose=1000,lastContent=0;
        unsigned n=0,poses=0,glided=0,stopped=0,pairs=0,stood=0,why[PoseBlend::whys]{};
        float last=0,jump=0,most=0;
        for(double t=1030;t<2400;t+=24.4) {
            const auto before=f;
            while(nextPose<=t-30) {++n;f=make(n,nextPose,step*degree*n,0);nextPose+=n%3?24:38;}
            WalkAvatar seat=f->player;
            blend.step(feed,f,view,same,t,&seat);
            stopped+=blend.report().stopped;
            for(unsigned k=0;k<PoseBlend::whys;++k) why[k]+=blend.report().why[k];
            if(f!=before && before) {++poses;glided+=blend.report().blended==2;}
            auto data=f->data;
            if(blend.blending()) blend.write(data.data(),nullptr,1);
            // How the third joint stands to the body, in inches.
            float x;std::memcpy(&x,data.data()+f->rows[1].first+(28+16*2+3)*4,4);
            if(t>1200) {jump=std::max(jump,std::abs(x-last));++pairs;stood+=!(blend.content()>lastContent);}
            last=x;lastContent=blend.content();
        }
        // The way of that joint in one pair at even speed.
        most=6*step*degree*24.4f/28.7f;
        std::printf("Runner, joints turn %.0f degrees between poses: glided into %u of %u, one part stopped all %u times (joints %u, no place %u). He stood still in %u of %u pairs. Largest step of a joint %.2f inches, even motion has %.2f.\n",
                    step,glided,poses,stopped,why[PoseBlend::Joints],why[PoseBlend::Place],stood,pairs,jump,most);
        expect(poses>30 && glided==poses && !stopped,"A runner stops gliding because his joints turn");
        expect(!stood,"He stood still or went back between two pairs");
        expect(jump<1.7f*most,"A joint jumps on display");
        // Two metres further along is no pose of the same body a moment later.
        const auto other=make(n+1,nextPose,step*degree*(n+1),2*68.f);
        WalkAvatar seat=other->player;
        blend.step(feed,other,view,same,nextPose+30,&seat);
        expect(blend.report().why[PoseBlend::Joints]==1 && blend.report().stopped==1 && blend.report().halt[PoseBlend::Joints]==1 && !blend.report().blended,
               "Another body in his place was glided into");
    }
}
// How the real game reports a runner, measured in Lion's Arch on 25 December:
// HIS POSITION COMES ONLY ABOUT 25 TIMES A SECOND, in steps of 0 or 40 cm at 10
// metres a second, while his body in the draws moves on in every picture. The
// pictures are uneven, 22 to 45 ms. His joints swing by half a metre and more
// with the stride. Only the camera of the draws goes evenly along with him.
// Never test his place with one even report per picture: a repair that passed
// that way (from the skeleton, build 016) did nothing in the game.
// Nor is passing here enough. A second one (from the camera of the draws, build
// 019) took the hop in this runner from 38 to 2 cm and in the poses of the
// game's own log from 64 to 2 % over 10 cm. In the pictures the jumps went from
// 11 to 10 and from 12 to 4, and it was taken out by the rule set beforehand.
// The same count without any repair was 28, 29, 11 and 12 on four flights:
// two takes for each state can't tell a gain of a half. Take more.
struct Runner {
    enum Course {Straight,Circle,Stops,Strafes,HeadTurns,Zooms,Wall,courses};
    static constexpr const char* name[courses]{"straight","circle","stops","strafes","head turns","zooms","wall"};
    Course course;float speed;
    static constexpr double event=2000;
    Point feet(double ms) const {
        const float s=speed*float(ms)*.001f,e=speed*float(event)*.001f;
        if(course==Circle) return {8*std::sin(s/8),0,8-8*std::cos(s/8)};
        if(course==Strafes) return {std::min(s,e),0,-std::max(0.f,s-e)};
        return {course==Stops ? std::min(s,e) : s,0,0};
    }
    Point told(double ms) const {return feet(40*std::floor(ms/40));}
    float facing(double ms) const {return course==Circle ? -speed*float(ms)*.001f/8 : 0.f;}
    // Behind him, a little above and beside him. Whatever turns it, turns it about him.
    good_render::Camera view(double ms) const {
        float yaw=1.4f+facing(ms),arm=12;
        if(course==HeadTurns) yaw+=.7f*float(std::sin(.003*ms));
        if(course==Zooms) arm-=5*std::clamp(float(ms-event)/600,0.f,1.f);
        if(course==Wall && ms>event && ms<event+500) arm-=6;
        auto c=camera({},yaw,-.2f);
        const auto r=Rigid::from(c);
        (feet(ms)+Point{0,1.6f,0}+r.x*.4f-r.z*arm).write(c.position);
        return c;
    }
    // His root is steady. Everything that hangs on it swings with the stride.
    std::vector<uint8_t> pose(double ms,const good_render::Camera& c) const {
        auto body=constants({at(feet(ms)+Point{0,1,0},facing(ms)),float(std::sin(.009*ms)),1,false},c);
        for(int j=0;j<5;++j) {
            const float x=j ? .6f*inches*float(std::sin(.0098*ms+.5*j)) : 0.f;
            std::memcpy(body.data()+(28+16*j+3)*4,&x,4);
        }
        return body;
    }
    Point root(double ms) const {return at(feet(ms)+Point{0,1,0},facing(ms)).world({0,4/inches,2/inches});}
};
// How far he hops on the seat today. There is no repair: this keeps the runner
// honest for whoever tries again, and says so if the hop is gone.
void grounded() {
    const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    AnimationFeed feed;feed.scene=1;feed.reference=clip;feed.sorted=true;
    feed.member[1]=2;feed.selected[1]=1;
    for(const bool smooth:{false,true}) for(const float speed:{7.f,10.f}) for(unsigned c=0;c<Runner::courses;++c) {
        // Several courses of uneven pictures: with one alone a rule passed that
        // threw him about by 46 cm in others.
        float before=0,during=0,after=0,place=0,rest=0;
        for(unsigned start=7;start<13;++start) {
        const Runner he{Runner::Course(c),speed};
        PoseBlend blend;
        std::shared_ptr<const AnimationFrame> f;
        unsigned n=0,seed=start*7919u;
        double next=100+start;
        std::vector<double> when;std::vector<float> off;
        for(double t=140;t<4200;t+=24.4) {
            while(next<=t-30) {
                seed=seed*1103515245u+12345u;
                auto now=std::make_shared<AnimationFrame>();
                now->camera=he.view(next);now->player.valid=true;now->clock=next;now->time=uint64_t(next);now->scene=1;now->ordinal=++n;
                he.told(next).write(now->player.position);
                const auto body=he.pose(next,now->camera);
                expect(now->place(1,body.data(),UINT(body.size())),"Grounded fixture");
                f=now;next+=22+double((seed>>16)%24);
            }
            if(!f) continue;
            WalkAvatar seat;seat.valid=true;he.feet(t).write(seat.position);
            blend.step(feed,f,f->camera,same,t,&seat,nullptr,smooth);
            auto data=f->data;
            if(blend.blending()) blend.write(data.data(),nullptr,1);
            const auto* moved=blend.camera(1);
            const auto apart=shown(data.data()+f->rows[1].first,false,moved?*moved:same,f->camera)-he.root(t);
            if(he.course==Runner::Stops && t>he.event) {
                if(t>he.event+700) rest=std::max(rest,std::hypot(apart.x,apart.z));
                continue;
            }
            const auto way=he.feet(t+1)-he.feet(t-1);
            when.push_back(t);off.push_back(apart.dot(way)*(1/std::sqrt(way.norm2())));
        }
        // A hop is a change from one picture to the next. How far he drifts from
        // his mean place meanwhile is another, slower thing.
        const bool event=c>=Runner::Strafes && c!=Runner::HeadTurns;
        double mean=0;unsigned k=0;
        const auto calm=[&](size_t i){return when[i]>800 && (!event || when[i]<he.event || when[i]>he.event+1500);};
        for(size_t i=0;i<off.size();++i) if(calm(i)) {mean+=off[i];++k;}
        for(size_t i=1;i<off.size();++i) if(when[i-1]>800) {
            const float hop=std::abs(off[i]-off[i-1]);
            auto& most=!event || when[i]<he.event ? before : when[i-1]>he.event+1500 ? after : during;
            most=std::max(most,hop);
            if(calm(i)) place=std::max(place,std::abs(off[i]-float(mean/std::max(1u,k))));
        }
        expect(off.size()>40,"The grounded fixture is empty");
        }
        const bool event=c>=Runner::Strafes && c!=Runner::HeadTurns;
        std::printf("Feet as reported, smooth %d, %2.0f m/s, %-10s largest hop %.3f m, from his place %.3f",int(smooth),speed,Runner::name[c],before,place);
        if(event) std::printf(", hop around it %.3f, after it %.3f",during,after);
        if(c==Runner::Stops) std::printf(", standing %.3f",rest);
        std::puts("");
        expect(before>.1f,"The runner does not show the hop of the real game");
        expect(rest<.015f,"He does not stand where the report says");
    }
}
// The shape of a movement error matters. Require agreement on the actual
// uploaded location, separately from the camera reports or fit counters.
void strideLimits() {
    // A wheel step and a near wall can move the camera along the direction
    // of travel. Neither is evidence of movement in the pose itself.
    auto sample=[](Stride& state,unsigned game,float dt,float step,float motion,
                   float cam,unsigned parts=4,bool enabled=true) {
        Stride::Vote vote;
        for(unsigned i=0;i<parts;++i) vote.part[vote.count++]={motion,0,0};
        Stride::Sample s{};s.game=game;s.camera={cam,0,0};
        state.next(s,vote,{step,0,0},dt,true,enabled);
        return s;
    };
    Stride state;
    for(unsigned k=0;k<30;++k) {
        const float bump=k==12?2.f:.1f;
        expect(sample(state,k+1,22,.16f,0,bump).offset.norm2()==0,"Zoom moved the body");
    }
    for(unsigned n:{0,1}) {
        const auto s=sample(state,51+n,20,.16f,.2f,.2f,n);
        expect(s.offset.norm2()==0 && !s.confidence,"Single accessory moved the body");
    }
    // An observed long frame. The feet advance by two reports at
    // once after the body has moved ahead in smaller increments.
    Stride lateFeet;
    sample(lateFeet,1,15,.39f,.17f,.17f);
    auto ahead=sample(lateFeet,2,15,0,.16f,.16f);
    auto repaid=sample(lateFeet,3,28,.794f,-.435f,-.466f);
    expect(repaid.confidence==2 && std::abs(repaid.offset.x-ahead.offset.x+.427f)<.065f,
        "Delayed report left a large body jump");
    Stride noLead;
    auto negative=sample(noLead,1,28,.794f,-.435f,-.466f);
    expect(negative.offset.norm2()==0,"Large residual initiated a correction");
    sample(noLead,2,15,.39f,.18f,.18f);
    auto accessory=sample(noLead,3,28,.794f,-.435f,-.466f,1);
    expect(accessory.offset.x>0 && !accessory.confidence,"Large residual trusted one accessory");
    Stride lost;
    auto start=sample(lost,1,25,.4f,-.36f,-.384f);
    auto missing=sample(lost,2,28,.39f,0,0,0);
    expect(!missing.confidence && std::abs(missing.offset.x-start.offset.x)<.08f,
        "One missing palette bounced the body");
    auto e=sample(state,60,20,.16f,.18f,.18f);
    expect(e.offset.x>.17f && e.offset.y==0 && e.offset.z==0,"Coherent step was not corrected");
    expect(state.recorded(60,{}).x>.17f && state.recorded(59,{}).x==0 &&
           state.recorded(60,{3,0,0}).x==3,"Retained row used the wrong game stamp");
    for(unsigned k=0;k<25;++k) {
        auto quiet=sample(state,61+k,20,0,.18f,.18f);
        expect(quiet.offset.norm2()<=.35f*.35f+.00001f,"Drift");
    }
    expect(state.recorded(85,{}).norm2()<1.e-6f && state.recorded(60,{}).norm2()==0,"Stopped runner kept an offset");
    auto late=sample(state,86,20,.18f,.2f,.2f);
    expect(late.offset.x>.17f,"New motion was suppressed");
    expect(!sample(state,87,20,9,.3f,.3f).confidence && state.recorded(86,{}).norm2()==0,"Teleport left an offset");
    expect(!sample(state,88,20,0,.25f,.25f).confidence,"Head turn while standing moved the feet");
    sample(state,89,20,.2f,.2f,.2f);
    expect(!sample(state,90,210,.2f,.2f,.2f).confidence && state.recorded(89,{}).norm2()==0,"Gap kept old motion");
    sample(state,91,20,.2f,.2f,.2f,3,false);
    expect(state.recorded(91,{}).norm2()==0,"Control run published an adjustment");
}

void strideClock() {
    const bool original=seatStride.on();
    const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    using Course=Runner::Course;
    for(unsigned mode=0;mode<Runner::courses;++mode) for(bool smooth:{false,true}) {
        const Runner he{Course(mode),10};
        struct Measurement {unsigned large{};float peak{},rest{},split{};double meanAge{};unsigned fresh{};};
        auto replay=[&](bool enabled) {
            LiveSwitch::set("seat-stride",enabled);
            Measurement saw{};
            AnimationFeed feed;feed.scene=1;feed.sorted=true;feed.reference=clip;
            for(unsigned id=1;id<=4;++id)feed.member[id]=2;
            PoseBlend blend(AnimationFeed::Lane::Player);
            float last{};
            for(unsigned i=0;i<220;++i) {
                auto frame=std::make_shared<AnimationFrame>();
                const double now=100.+20.*i;
                frame->camera=he.view(now);
                frame->player.valid=true;
                he.told(now).write(frame->player.position);
                frame->game=10+i;frame->scene=feed.scene;frame->ordinal=i+1;
                frame->time=uint64_t(now);frame->clock=now;
                const auto actual=he.feet(now);
                for(unsigned slot=1;slot<=4;++slot) {
                    // A moving accessory disagrees with the other parts.
                    const float swing=slot==4?.34f*std::sin(i*.53f):0;
                    const auto bytes=constants({at(actual+Point{swing,.18f*slot,0}),float(std::sin(.01*now)),slot,slot==2},frame->camera);
                    expect(frame->place(slot,bytes.data(),UINT(bytes.size())),"Clock fixture");
                }
                WalkAvatar seat;seat.valid=true;actual.write(seat.position);
                blend.step(feed,frame,frame->camera,same,now+21,&seat,nullptr,smooth);
                auto data=frame->data;
                if(blend.blending())blend.write(data.data(),nullptr,feed.scene);
                Point aligned{};
                for(unsigned slot=1;slot<=3;++slot) {
                    const auto move=blend.camera(slot);
                    const auto p=shown(data.data()+frame->rows[slot].first,slot==2,move?*move:same,frame->camera)-actual-
                        Point{1/inches,.18f*slot+4/inches,2/inches};
                    if(slot==1)aligned=p;
                    else saw.split=std::max(saw.split,std::sqrt((aligned-p).norm2()));
                }
                if(!smooth)expect(blend.content()==now,"Stride delayed a fresh pose");
                saw.meanAge+=now-blend.content();
                ++saw.fresh;
                const auto travel=he.feet(now+1)-he.feet(now-1);
                const float length=std::sqrt(travel.norm2());
                const float off=length>0 ? aligned.dot(travel)*(1.f/length) : 0;
                if(i>8) {
                    saw.large+=std::abs(off-last)>.1f;
                    saw.peak=std::max(saw.peak,std::abs(off-last));
                }
                if(mode==Runner::Stops && now>Runner::event+650)saw.rest=std::max(saw.rest,std::sqrt(aligned.norm2()));
                last=off;
            }
            return saw;
        };
        const auto old=replay(false),trial=replay(true);
        std::printf("Seat phase %s smooth %d: %u to %u large, peak %.3f to %.3f, split %.4f, rest %.4f, age delta %.2f ms.\n",
            Runner::name[mode],int(smooth),old.large,trial.large,old.peak,trial.peak,trial.split,trial.rest,
            (trial.meanAge-old.meanAge)/trial.fresh);
        expect(old.large>25,"Unrepresentative control shift");
        expect(trial.large*4<old.large && trial.peak<=old.peak+.02f,"Seat phase still jumps");
        expect(trial.split<.002f && trial.rest<.002f,"Separated parts or persistent offset");
        expect(trial.meanAge<=old.meanAge+.001,"Seat phase costs an extra pose");
    }
    LiveSwitch::set("seat-stride",original);
}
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
    // An open map or a loading screen brings no frames for a while.
    J pause;
    expect(!pause.take(0).total(),"Frames before the first one");
    double clock=0;
    for(unsigned i=0;i<1500;++i) {
        pause.open(view,still,clock+=30);
        if(i%150==149) expect(pause.take(clock,0).total()==150 && !pause.take(clock+5000).total(),"Frames were lost or counted again after a pause");
    }
    // The draws of frame n still show the camera reported for n-1.
    J disputes;
    scenery::Registration fit;fit.inliers=14;fit.refusal=4;
    scenery::Rigid before;
    for(unsigned i=1;i<=7;++i) {
        const auto c=camera({.3f*i,2,-4},0,0);
        const auto n=disputes.open(c,runs,30.*i);
        // Refused in two packets, still one frame.
        if(i==5) for(int k=0;k<2;++k) {disputes.mark(n,J::Refused);disputes.dispute(n,before,fit);}
        if(i>=6) {
            auto middle=scenery::Rigid::from(c);middle.p.x-=.15f;
            if(i==7) middle.p.y+=.2f;
            disputes.dispute(n,middle,fit);
        }
        before=scenery::Rigid::from(c);
    }
    const auto d=disputes.take(1000);
    expect(d.count(J::Withheld)==1 && d.dispute.count==3 && d.dispute.report[3]==1 && d.dispute.between==1 && d.dispute.none==1 &&
           d.dispute.reason[4]==3,"The report that fits a withheld pose was not found");
    char line[640];r.describe(line,sizeof line);std::puts(line);
    d.explain(line,sizeof line);std::puts(line);
}
// Every second packet holds only the player. He must take each of them, and
// a passer-by must walk exactly as he does without them. Without smoothing
// the player still belongs on the seat.
struct Lanes {std::vector<Point> stranger,body,seat;unsigned newest{},pairs{},steps{};};
Lanes lanes(ID3D11Device* device,ID3D11DeviceContext1* ctx,bool between,bool smooth) {
    using Microsoft::WRL::ComPtr;
    const auto view=camera({0,2,-6},0,0);
    AnimationPair pair;
    auto feed=std::make_shared<AnimationFeed>();
    feed->scene=1;feed->reference=clip;feed->sorted=true;feed->origin=1000;
    for(unsigned i=1;i<=3;++i) feed->selected[i]=1;
    feed->member[1]=feed->member[2]=2;feed->cohort[1]=feed->cohort[2]=1;
    PlayerGeometry::Piece coat;coat.slot=2;coat.stride=20;coat.vertexBytes=40;
    feed->pieces.push_back(coat);feed->streamed[2]=1;
    feed->ready.store(true);
    pair.scene(feed);
    const auto x=[](double ms) {return float(.006*(ms-1000));};
    const auto make=[&](unsigned n,bool his) {
        const double ms=1000+33*n;
        auto f=std::make_shared<AnimationFrame>();
        f->camera=view;f->player.valid=true;f->player.position[0]=x(ms);f->clock=ms;f->time=uint64_t(ms);f->offeredAt=f->time+35;
        f->scene=1;f->ordinal=n+1;f->registered=true;f->compact=his;
        f->capture=his?AnimationFrame::Capture::Boundary:AnimationFrame::Capture::Update;
        const float swing=float(std::sin(.009*ms));
        const auto cb=constants({at({x(ms),0,0}),swing,1,false},view);
        std::vector<float> v(10,0.f);
        for(int i=0;i<2;++i) {v[5*i]=10*i+x(ms)*inches;v[5*i+1]=3;}
        expect(f->place(1,cb.data(),UINT(cb.size())) && f->place(2,cb.data(),UINT(cb.size()),v.data(),40),"Lane fixture");
        if(!his) {const auto other=constants({at({2-.5f*x(ms),0,1}),swing,3,false},view);expect(f->place(3,other.data(),UINT(other.size())),"Lane fixture");}
        return f;
    };
    Lanes out;
    ComPtr<ID3D11Buffer> staging;
    WalkAvatar feet{};feet.valid=true;
    unsigned next=1,latest=0,whole=0;
    std::shared_ptr<const AnimationFrame> was;
    for(uint64_t t=1040;t<1700;t+=14) {
        for(;1000+33*next+35<=t;++next) {
            const bool his=next%2==0;
            if(his && !between) continue;
            const auto f=make(next,his);
            feed->accept(f);
            latest=next+1;if(!his) whole=latest;
            const auto all=std::atomic_load(&feed->latest),mine=std::atomic_load(&feed->completePlayer);
            expect(all && all->ordinal==whole && mine && mine->ordinal==latest,"His packet replaced the one for everybody");
        }
        WalkAvatar seat{};seat.valid=true;seat.position[0]=x(double(t)-12);
        feet.position[0]=0;
        pair.select(ctx,view,feet,1000,t);
        pair.glide(ctx,view,double(t),&seat,smooth);
        if(!latest) continue;
        ++out.pairs;out.newest+=pair.ordinal()==latest;
        out.steps+=pair.shown().steps;
        std::vector<uint8_t> bytes;
        const auto where=[&](unsigned slot)->Point {
            const auto found=pair.lookup(slot,rows*16);
            expect(bool(found),"A part has no pose");
            pair.bind(ctx,*found.slice);
            ComPtr<ID3D11Buffer> buffer;UINT first=0,count=0;
            ctx->VSGetConstantBuffers1(0,1,&buffer,&first,&count);
            if(bytes.empty()) {
                D3D11_BUFFER_DESC d{};buffer->GetDesc(&d);
                d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                expect(SUCCEEDED(device->CreateBuffer(&d,nullptr,&staging)),"Read-back buffer");
                ctx->CopyResource(staging.Get(),buffer.Get());
                D3D11_MAPPED_SUBRESOURCE m{};
                expect(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)),"Read back");
                bytes.assign(static_cast<const uint8_t*>(m.pData),static_cast<const uint8_t*>(m.pData)+d.ByteWidth);
                ctx->Unmap(staging.Get(),0);
            }
            return shown(bytes.data()+16*first,false,*found.camera,view);
        };
        out.stranger.push_back(where(3));out.body.push_back(where(1));out.seat.push_back(Point::read(seat.position));
    }
    return out;
}
void separate() {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> ctx;ComPtr<ID3D11DeviceContext1> ctx1;
    expect(vr::test::create(true,nullptr,0,&device,&ctx) && SUCCEEDED(ctx.As(&ctx1)),"Software device");
    for(bool smooth:{true,false}) {
        const auto with=lanes(device.Get(),ctx1.Get(),true,smooth),without=lanes(device.Get(),ctx1.Get(),false,smooth);
        double moved=0,off=0,lag=0;
        for(size_t i=0;i<with.stranger.size();++i) {
            moved=std::max(moved,double(std::sqrt((with.stranger[i]-without.stranger[i]).norm2())));
            off=std::max(off,double(std::abs(with.body[i].x-with.seat[i].x-1/inches)));
            if(i) lag=std::max(lag,double(with.stranger[i].x-with.stranger[i-1].x));
        }
        std::printf("Smoothing %s. A stranger moved %.4f m by packets of the player, body %.4f m from the seat, newest pose on %u of %u pairs.\n",
                    smooth?"on":"off",moved,off,with.newest,with.pairs);
        expect(with.stranger.size()==without.stranger.size() && moved<1.e-5 && lag<1.e-4,"The player's packets disturbed somebody else");
        expect(with.newest==with.pairs,"He did not take his newest pose");
        expect(off<.002,"The body is not on the seat");
    }
}
// The scene's own frame arrives ahead with his parts and again with the whole
// scene, in other slots and perhaps a tick apart on the coarse clock. The
// way between two poses must go on as if nothing had happened.
void instants() {
    const auto view=camera({0,2,-4},0,0);
    const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    auto make=[&](unsigned scene,unsigned ordinal,unsigned slot,double ms,unsigned instant) {
        auto f=std::make_shared<AnimationFrame>();
        f->camera=view;f->player.valid=true;f->player.position[0]=.006f*float(ms-1000);
        f->clock=ms;f->time=uint64_t(ms);f->scene=scene;f->ordinal=ordinal;f->instant=instant;
        const auto cb=constants({at({.006f*float(ms-1000),0,0}),std::sin(float(.009*ms)),slot,false},view);
        expect(f->place(slot,cb.data(),UINT(cb.size())),"Instant fixture");
        return f;
    };
    // Marked by the scene (1) or, for a pose rewritten for another scene,
    // by its game frame (2).
    double worst[3]{};
    for(int marked:{2,1,0}) {
        AnimationFeed first,second;
        for(auto* feed:{&first,&second}) {
            const unsigned slot=feed==&first?1:4;
            feed->scene=feed==&first?1:2;feed->reference=clip;feed->sorted=true;feed->selected[slot]=1;feed->member[slot]=2;
        }
        second.link(4,1);
        std::vector<std::shared_ptr<const AnimationFrame>> plain,anew;
        for(unsigned n=0;n<8;++n) {
            const auto old=make(1,n+1,1,1000+40*n,n==5 && marked!=2?2:0);
            plain.push_back(old);
            const auto f=make(2,n>4?n-4:1,4,1000+40*n,n==5 && marked==1?2:0);
            if(n==5) f->time+=16;
            if(n==5 && marked==2) old->game=f->game=77;
            anew.push_back(f);
        }
        PoseBlend moving,still;
        bool crossed=false;
        for(double t=1000;t<1300;t+=9) {
            // The sixth pose is the scene's own. It is whole 13 ms later.
            const unsigned n=unsigned((t-1000)/40);
            if(!crossed && (n>5 || (n==5 && t>=1213))) {crossed=true;moving.rebase(second);}
            const auto place=[&](PoseBlend& b,const AnimationFeed& feed,const std::shared_ptr<const AnimationFrame>& f,unsigned slot) {
                b.step(feed,f,view,same,t,nullptr);
                auto data=f->data;
                if(b.blending()) b.write(data.data(),nullptr,feed.scene);
                return shown(data.data()+f->rows[slot].first,false,same,view);
            };
            const auto a=place(still,first,plain[n],1);
            const auto b=crossed ? place(moving,second,anew[n],4) : place(moving,first,plain[n],1);
            worst[marked]=std::max(worst[marked],double(std::sqrt((a-b).norm2())));
        }
    }
    std::printf("The scene's frame arrives twice. The body moved %.5f m, %.3f m if the packets are not known to be one.\n",worst[1],worst[0]);
    std::printf("The same game frame under the numbers of another scene. The body moved %.5f m.\n",worst[2]);
    expect(worst[1]<.0005,"A second packet of the same frame moved the body");
    expect(worst[2]<.0005,"A pose rewritten for another scene moved the body");
    expect(worst[0]>.05,"The fixture proves nothing");
}
// The pose on display came from a scene still being read. That scene comes up
// halfway to it, with other slots and its pieces in another order. Cloth must
// stay halfway with the body, or the body goes on to the pose with it.
void crossing() {
    const auto view=camera({0,2,-4},0,0);
    const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    struct Slots {unsigned body,coat,skirt;};
    const Slots was{1,2,3},now{5,9,4};
    const auto make=[&](unsigned scene,const Slots& s,double ms) {
        auto f=std::make_shared<AnimationFrame>();
        const float x=.006f*float(ms-1000);
        f->camera=view;f->player.valid=true;f->player.position[0]=x;f->clock=ms;f->time=uint64_t(ms);
        f->scene=scene;f->ordinal=2;
        const auto cb=constants({at({x,0,0}),0,1,false},view);
        // The skirt's position lies behind two other numbers.
        std::vector<float> coat(10,.5f),skirt(10,.5f);
        for(int i=0;i<2;++i) for(int k=0;k<3;++k) coat[5*i+k]=skirt[5*i+2+k]=10.f*i+k+x*inches;
        expect(f->place(s.body,cb.data(),UINT(cb.size())) && f->place(s.coat,cb.data(),UINT(cb.size()),coat.data(),40) &&
               f->place(s.skirt,cb.data(),UINT(cb.size()),skirt.data(),40),"Crossing fixture");
        return f;
    };
    for(bool linked:{true,false}) {
        AnimationFeed feeds[2];
        for(int n=0;n<2;++n) {
            auto& feed=feeds[n];const auto& s=n?now:was;
            feed.scene=n+1;feed.reference=clip;feed.sorted=true;
            for(unsigned slot:{s.body,s.coat,s.skirt}) {feed.member[slot]=2;feed.selected[slot]=1;feed.cohort[slot]=1;}
            for(unsigned slot:{n?s.skirt:s.coat,n?s.coat:s.skirt}) {
                PlayerGeometry::Piece p;p.slot=slot;p.stride=20;p.offset=slot==s.skirt?8:0;p.vertexBytes=40;
                feed.pieces.push_back(p);feed.streamed[slot]=1;
            }
        }
        auto a=make(1,was,1000),b=make(2,now,1040);
        for(auto [from,to]:{std::pair{was.body,now.body},std::pair{was.coat,now.coat},std::pair{was.skirt,now.skirt}}) {
            b->fromPrevious[from]=uint16_t(to);
            if(linked || to!=now.coat) feeds[1].link(to,from);
        }
        PoseBlend blend(AnimationFeed::Lane::Player);
        blend.step(feeds[0],a,view,same,1030,nullptr);
        expect(blend.step(feeds[0],b,view,same,1070,nullptr) && blend.report().blended==3,"No way between the two poses");
        const double half=1070+.5*blend.report().span;
        blend.rebase(feeds[1]);
        blend.step(feeds[1],b,view,same,half,nullptr);
        auto data=b->data,vb=b->vertices;
        if(blend.blending()) blend.write(data.data(),vb.data(),2);
        const float body=(shown(data.data()+b->rows[now.body].first,false,same,view).x-1/inches)*inches;
        float coat,skirt,other;
        std::memcpy(&coat,vb.data()+b->rows[now.coat].vertexOffset,4);
        std::memcpy(&skirt,vb.data()+b->rows[now.skirt].vertexOffset+8,4);
        std::memcpy(&other,vb.data()+b->rows[now.skirt].vertexOffset,4);
        const float want=(linked?.12f:.24f)*inches;
        std::printf("A scene comes up halfway to its own pose%s. Body %.3f, coat %.3f, skirt %.3f m of 0.240.\n",
                    linked?"":", coat without a link",body/inches,coat/inches,skirt/inches);
        expect(std::abs(body-want)<.05f && std::abs(coat-body)<.05f && std::abs(skirt-body)<.05f && other==.5f,
               "Cloth left the body when a scene came up");
#ifdef GW2VR_TEST_LOCAL_BASE
        // The next pose is ready on the very pair that changes slot
        // numbering. There is no intervening step on the new base.
        if(!linked) {
            auto later=make(2,now,1080);
            later->ordinal=3;later->capture=AnimationFrame::Capture::Update;
            for(unsigned slot:{6u,7u}) {
                for(auto& feed:feeds) {
                    feed.cohort[slot]=6;
                    feed.selected[slot]=1;
                }
                feeds[1].link(slot,slot);
                b->fromPrevious[slot]=uint16_t(slot);
                for(auto f:{a,b,later}) {
                    const float atX=2.f+.002f*float(f->clock-1000);
                    const auto cb=constants({at({atX,0,0}),0,slot,false},view);
                    expect(f->place(slot,cb.data(),UINT(cb.size())),"Bystander at scene boundary");
                }
            }
            auto early=std::make_shared<AnimationFrame>(*b);
            feeds[1].base=early;
            feeds[1].localBase=b;
            feeds[1].ready=true;
            PoseBlend direct(AnimationFeed::Lane::Player);
            direct.step(feeds[0],a,view,same,1030,nullptr);
            expect(direct.step(feeds[0],early,view,same,1070,nullptr) && direct.report().blended==5,
                   "Early player and neighbor did not glide");
            direct.rebase(feeds[1]);
            direct.step(feeds[1],later,view,same,half,nullptr);
            expect(direct.report().blended==5,"New update could not use the resolved pose");
            expect(std::abs(direct.content()-1040.)<.001 && std::abs(direct.target().x-.24f)<.002,
                   "The immediate update started at stale feet after a rebase stop");
            auto out=later->data,mesh=later->vertices;
            direct.write(out.data(),mesh.data(),2);
            const auto neighbor=shown(out.data()+later->rows[6].first,false,same,view).x-1/inches;
            expect(std::abs(neighbor-2.04f)<.003f,"Neighbor jumped at the player's rebase stop");
        }
#endif
    }
}
}
#ifdef GW2VR_TEST_LOCAL_BASE
static void localCohort() {
    const auto view=camera({0,2,-4},0,0);
    for(unsigned failure=0;failure<=13;++failure) {
        auto feed=std::make_shared<AnimationFeed>();
        auto sent=std::make_shared<AnimationFrame>();
        feed->scene=sent->scene=sent->instant=5;
        feed->reference=clip;feed->sorted=true;
        feed->origin=sent->time=1000;sent->clock=1000.5;sent->ordinal=1;
        sent->game=408;sent->camera=view;sent->player.valid=sent->registered=true;
        const auto body=constants({at({0,0,0}),0,1,false},view);
        expect(sent->place(4,body.data(),UINT(body.size())),"Local packet control");
        std::vector<Snapshot> draws(2);
        for(unsigned slot=1;slot<=2;++slot) {
            feed->member[slot]=2;feed->cohort[slot]=1;feed->selected[slot]=1;
            feed->link(slot,slot+2);sent->fromPrevious[slot+2]=uint16_t(slot);
            auto& d=draws[slot-1];
            d.material=std::make_shared<Material>();d.animationSlot=slot;d.cb=body;
        }
        draws[0].layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
        auto& coat=draws[1];
        coat.cb.resize(400);coat.layout.push_back({"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0});
        coat.stride=12;coat.transientGeometry=true;coat.indices={0,1,2};
        const float xyz[]{0,0,1,10,0,1,0,20,1};
        coat.animatedVertices=sizeof xyz;coat.vb.resize(sizeof xyz);
        std::memcpy(coat.vb.data(),xyz,sizeof xyz);
        feed->streamed[2]=1;
        PlayerGeometry::Piece p;
        const uint16_t ix[]{0,1,2};
        const PlayerGeometry::Input data{2,reinterpret_cast<const uint8_t*>(ix),coat.vb.data(),sizeof ix,2,sizeof xyz};
        expect(p.layout(coat,data) && p.locate(coat.cb.data(),400,data.vertices,sizeof xyz,clip,view,sent->player,p.center),
               "Source cohort is valid");
        feed->pieces.push_back(p);
        switch(failure) {
        case 1: feed->member[1]=feed->member[2]=0; break;
        case 2: coat.indices[1]=2;break;
        case 3: coat.vb.pop_back();break;
        case 4: sent->conflict=true;break;
        case 5: sent->registered=false;break;
        case 6: ++sent->time;break;
        case 7: sent->count=AnimationFrame::maxRows;break;
        case 8: feed->selected[1]=0;break;
        case 9: draws.push_back(draws[1]);break;
        case 10: feed->member[2]=0;break;
        case 11: sent->data.resize(AnimationFrame::maxBytes);break;
        case 12: coat.cb.pop_back();break;
        case 13: sent->count=AnimationFrame::maxRows-1;break;
        }
        feed->base=sent;
        const auto prior=sent->data;
        feed->completeLocal(draws);
        expect(feed->local(sent)==sent,"Early reader saw changes before readiness");
        feed->ready=true;
        const auto local=feed->local(sent);
        expect((local!=sent)==!failure,"Wrong local reconstruction decision");
        expect(!sent->rows[1].bytes && !sent->rows[2].bytes && sent->data==prior && sent->vertices.empty(),
               "Mutated producer's packet");
        if(failure)continue;
        expect(local->time==sent->time && local->clock==sent->clock && local->game==sent->game &&
               local->fromPrevious==sent->fromPrevious && local->count==3 && local->rows[2].bytes==400 &&
               local->rows[2].vertexBytes==sizeof xyz && local->vertices==coat.vb &&
               !std::memcmp(local->data.data()+local->rows[1].first,body.data(),body.size()),
               "Changed sample, link, skin or cloth bytes");
        const auto later=std::make_shared<AnimationFrame>(*sent);
        expect(feed->local(later)==later,"A different packet was silently replaced");
        if(!failure) {
            // A new scene has a complete skin and coat. The old display
            // selected only two of three slots, so its packet lost both.
            const auto old=std::make_shared<AnimationFeed>();
            old->scene=4;old->ready=true;
            old->selected[3]=old->selected[4]=1;
            old->streamed[4]=1;old->cohort[3]=old->cohort[4]=old->cohort[5]=7;
            old->pieces.push_back(p);old->pieces.back().slot=4;
            feed->priority[1]=feed->priority[2]=feed->priority[3]=1;
            feed->cohort[3]=1;feed->link(3,5);feed->ready=false;
            auto raw=draws;
            raw.push_back(raw[0]);raw.back().animationSlot=3;
            const auto packed=std::make_shared<AnimationFrame>(*sent);
            packed->fromPrevious=feed->fromPrevious;
            expect(packed->place(1,body.data(),UINT(body.size())) &&
                   packed->place(2,coat.cb.data(),UINT(coat.cb.size()),coat.vb.data(),sizeof xyz),
                   "Control rows for prior table");
            feed->cohere(*packed);
            packed->repack();old->cohere(*packed,true);
            expect(packed->count==1 && !packed->rows[2].bytes && !packed->fromPrevious[4],
                   "Prior selection did not reproduce garment rejection");
            for(unsigned bad=0;bad<=19;++bad) {
                auto trial=std::make_shared<AnimationFrame>(*packed);
                auto batch=raw;
                auto input=data;
                PlayerGeometry::Inputs inputs;
                switch(bad) {
                case 1: old->ready=false;break;
                case 2: ++trial->time;break;
                case 3: trial->registered=false;break;
                case 4: trial->conflict=true;break;
                case 5: trial->capture=AnimationFrame::Capture::Early;break;
                case 6: trial->count=AnimationFrame::maxRows-2;break;
                case 7: batch.pop_back();break;
                case 8: feed->fromPrevious[5]=1;break;
                case 9: old->selected[5]=1;break;
                case 10: input.available-=4;break;
                case 11: old->pieces.back().indices[0]=1;break;
                case 12: batch.push_back(raw[1]);break;
                case 13: batch[2].cb.pop_back();break;
                case 14: feed->ready=true;break;
                case 15: old->scene=3;break;
                case 16: trial->vertices.resize(PlayerGeometry::maxBytes);break;
                case 17: trial->data.resize(AnimationFrame::maxBytes);break;
                case 18: old->selected[4]=0;break;
                case 19: batch[2].cb=constants({at({20,0,0}),0,2,false},view);break;
                }
                inputs.add(input);
                const auto count=trial->count;
                const auto vb=trial->vertices,cb=trial->data;
                const auto links=trial->fromPrevious;
                const auto good=feed->completeSource(*trial,*old,batch,inputs);
                old->ready=true;old->scene=4;old->selected[5]=0;old->selected[4]=1;
                old->pieces.back().indices[0]=0;feed->ready=false;feed->fromPrevious[5]=3;
                expect(good==!bad,"Incorrect source selection");
                if(bad) {
                    expect(trial->count==count && trial->vertices==vb && trial->data==cb &&
                           trial->fromPrevious==links && !trial->rows[1].bytes && !trial->rows[2].bytes &&
                           !trial->rows[3].bytes,"Failed repair changed an immutable packet");
                    continue;
                }
                expect(trial->count==4 && trial->fromPrevious[3]==1 && trial->fromPrevious[4]==2 &&
                       !trial->fromPrevious[5] && trial->rows[3].bytes==body.size() &&
                       old->joined(*trial) && trial->vertices==coat.vb &&
                       !std::memcmp(trial->data.data()+trial->rows[3].first,body.data(),body.size()) &&
                       std::equal(cb.begin(),cb.end(),trial->data.begin()),"Garment was torn or exposed an unselected link");
                feed->selected[3]=feed->ready=true;
                expect(feed->joined(*trial),"Recovered pose is incomplete in its own scene");
                feed->selected[3]=0;feed->ready=false;
            }
        }
    }
}
#endif
static void indexedJoints() {
    using namespace vr::audit;
    const std::string header="vs_5_0\ndcl_constantbuffer CB0[1040], dynamicIndexed\ndcl_input v2.xyzw\n";
    const std::string select="ishl r1.xyzw, v2.xyzw, l(0x00000002, 0x00000002, 0x00000002, 0x00000002)\n";
    std::string reads;
    for(char lane:std::string("xyzw"))for(int n:{21,22,23})
        reads+=std::string("mul r0.xyzw, cb0[r1.")+lane+" + "+std::to_string(n)+"].xyzw, v2.xxxx\n";
    const std::string good=header+select+reads+"ret\n";
    JointAddress::Issue issue{};
    auto ok=JointAddress::recognize(good,2,issue);
    expect(ok && ok.first==21 && ok.rows==1040 && issue==JointAddress::Issue::None,"Missing indexed-joint proof");
    expect(!JointAddress::recognize(good,3,issue) && !JointAddress::recognize(good,32,issue),"Unrelated signature");
    for(const auto extra:{"mov r1.x, v0.y\n","mov r2.y, cb0[21].z\n","mad r4.xy, cb1[0].xyxx, v0.xyxx, v1.xyxx\n",
                         "mov r0.xyzw, cb0[r3.x + 21].xyzw\n","if_nz r0.x\n","ret\n"})
        expect(!JointAddress::recognize(header+select+extra+reads+"ret\n",2,issue),"Unproven bone address accepted");
    expect(!JointAddress::recognize(header+select+reads,2,issue),"Control flow missing a return");
    auto access=SkinAccess::parse(
        "// implicit cb0[96]\nvs_5_0\ndcl_constantbuffer CB0[1041], dynamicIndexed\r\n"
        "ishl r0.xyzw, v1.xyzw, l(0x00000002, 0x00000002, 0x00000002, 0x00000002)\n"
        "dp4 r1.y, cb0[r0.y + 20].xyzw, v0.xyzw\n"
        "mad r1.y, cb0[r0.z + 19].xyzw, v0.xyzw, cb0[9].xyzw\n"
        "mov o0.xyzw, cb0[r0.x + 21].xyzw\n");
    expect(access.declared==1041 && access.fixedLast==10 && access.dynamic==3 &&
           access.first==19 && access.last==21 && access.ops==513 &&
           access.shape==11 && !access.indirect,"Palette addressing shape");
    access=SkinAccess::parse("mov r0, cb0[r1.x - 5]\nmov r1, cb0[x3.x + 1]\nmov r2, cb0[v2.w]");
    expect(access.indirect==2 && access.input==3 && access.dynamic==1 && !access.first,
           "Collect uncertain addressing separately");
    Snapshot d;
    d.stride=8;
    d.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,4,0,0});
    d.vb={0,0,0,0,1,0,0,0, 0,0,0,0,31,10,10,10, 0,0,0,0,3,9,0,0};
    d.indices={0,2,2};
    auto a=SkinSurvey::collect(d);
    expect(a.mode==5 && a.limit==10 && a.mask==523 && a.prefix==3,
           "Unused vertices contaminated active joint estimate");
    d.indices[1]=3;
    a=SkinSurvey::collect(d);
    expect(a.mode==4 && !a.limit && !a.mask,"Invalid index suggested usable joints");
    d.indices[1]=2;
    d.layout[0].offset=UINT_MAX;
    expect(SkinSurvey::collect(d).mode==4,"Implicit offset counted as an explicit element");
    d.layout[0].offset=5;
    expect(SkinSurvey::collect(d).mode==4,"Read past vertex row");
    d.layout[0].offset=4;
    d.layout.push_back({"BLENDINDICES",1,DXGI_FORMAT_R8G8B8A8_UINT,0,0,0});
    expect(SkinSurvey::collect(d).mode==4,"Duplicate stream suggested usable joints");
    d.reuseMesh=true;
    expect(SkinSurvey::collect(d).mode==1,"Misreported a resident mesh");
    d.reuseMesh=false;
    d.layout.resize(1);
    d.vb.assign(24,0);
    d.cb.resize(1040*16);
    const auto prove=[&]() {
        auto s=SkinSurvey::collect(d,false);
        s.access.address=ok;s.access.issue=JointAddress::Issue::None;
        return s.firstOnly(d);
    };
    expect(bool(prove()),"One referenced bone did not pass with a complete palette");
    d.vb[8+4]=27;
    expect(bool(prove()),"Unreferenced vertex vetoed the active bone");
    for(unsigned j=0;j<4;++j) {
        d.vb[16+4+j]=45;
        expect(!prove(),"A second bone passed the single-bone proof");
        d.vb[16+4+j]=0;
    }
    d.layout[0].format=DXGI_FORMAT_R8G8B8A8_UNORM;
    expect(!prove(),"Normalized joint index treated as uint");
    d.layout[0].format=DXGI_FORMAT_R8G8B8A8_UINT;
    d.layout[0].semantic="BLENDINDEXOTHER";
    expect(!prove(),"Unrecognized input passed the proof");
    d.layout[0].semantic="BLENDINDICES";
    d.cb.resize(1039*16);
    expect(!prove(),"Short palette accepted");
    d.cb.resize(1040*16);
    JointCertificate token;
    const unsigned bytes=unsigned(d.cb.size());
    expect(!token.known() && !token.row(bytes),"Missing verification accepted");
    token.publish(prove());
    expect(token.known() && token.row(bytes)==21 && !token.row(bytes-16),"Unbounded proof");
    const float one[12]={1,0,0,6,0,1,0,-4,0,0,1,80};
    std::memcpy(d.cb.data()+21*16,one,sizeof one);
    auto next=d.cb,shown=d.cb;
    std::memset(next.data()+25*16,0xff,48);
    std::memset(shown.data()+25*16,0x7f,48);
    const auto agrees=[&]() {return token.agrees(bytes,6,d.cb.data(),next.data(),shown.data());};
    expect(agrees(),"Unused palette tail stopped the actor");
    expect(!token.agrees(bytes,18,d.cb.data(),next.data(),shown.data()),"Clip overlap waived");
    expect(!token.agrees(bytes,~0u,d.cb.data(),next.data(),shown.data()),"Unknown clip row waived");
    const auto change=[](auto& buf,size_t n,float v){std::memcpy(buf.data()+21*16+n*4,&v,4);};
    change(next,3,7);
    expect(!agrees(),"Moving bone treated as still");
    change(next,3,6);change(shown,0,-1);
    expect(!agrees(),"Displayed rotation ignored");
    change(shown,0,1);change(d.cb,0,0);
    expect(!agrees(),"Singular prior sample accepted");
    change(d.cb,0,1);
    expect(agrees(),"Restored transform did not pass");
    token.publish({17,1036});
    expect(!token.row(bytes),"Conflicting evidence was accepted");
    token.publish(prove());
    expect(!token.row(bytes),"Rejected token was later revived");
    d.vb[16+4+3]=7;
    auto s=SkinSurvey::collect(d,false);
    s.access.address=ok;s.access.issue=JointAddress::Issue::None;
    expect(s.mask==129 && bool(s.addressed(d)) && !s.firstOnly(d),"Sparse range not detected");
    JointCertificate several;
    several.publish(s.addressed(d),s.mask);
    expect(several.bones()==129,"Sparse index set ignored");
    const auto matches=[&]() {return several.agrees(bytes,6,d.cb.data(),next.data(),shown.data(),true);};
    expect(!matches(),"Missing last joint accepted");
    constexpr unsigned last=(21+7*4)*16;
    for(auto* buffer:{&d.cb,&next,&shown})std::memcpy(buffer->data()+last,one,sizeof one);
    expect(matches(),"Unread gap blocked sparse palette");
    {
        using J=JointCertificate;
        const auto check=[&]() {return several.compare(bytes,6,d.cb.data(),next.data(),shown.data());};
        expect(!check() && several.compare(bytes,18,d.cb.data(),next.data(),shown.data())==J::Bounds,
               "Addressed view overlaps projection");
        expect(several.compare(bytes-16,6,d.cb.data(),next.data(),shown.data())==J::Bounds &&
               several.compare(bytes,6,d.cb.data(),nullptr,shown.data())==J::Bounds,
               "Accepted short or invalid palette");
        const auto set=[&](auto& data,unsigned i,float x) {std::memcpy(data.data()+last+4*i,&x,4);};
        // Midpoint of identity and a 0.2 rad turn about (1,1,0).
        constexpr float q=.5f*.707106781f*.198669331f,v=.25f*(1-.980066578f);
        const float turn[12]={1-v,v,q,6,v,1-v,-q,-4,-q,q,1-2*v,80};
        std::memcpy(shown.data()+last,turn,48);
        expect(!matches() && !check(),"Valid interpolated rotation required rigid axes");
        set(shown,3,10);
        expect(check()==(J::FromDisplay|J::Travel),"Large motion of last referenced joint");
        set(shown,3,6);
        set(d.cb,0,-1);
        expect(check()==(J::FromSample|J::Flip),"Mirrored prior sample passed");
        set(d.cb,0,1);
        set(next,0,2);
        expect(check()&J::Basis,"Large relative scale change passed");
        set(next,0,0);
        expect(check()&J::Scale,"Singular bone passed");
        set(next,0,1);set(next,4,1);
        expect(check()&J::Skew,"Large shear passed");
        set(next,4,0);set(next,0,std::numeric_limits<float>::quiet_NaN());
        expect(check()&J::Nonfinite,"Nonfinite bone passed");
        set(next,0,1);
        std::memcpy(shown.data()+last,one,sizeof one);
        expect(!check() && matches(),"Restored matrix missed");
    }
    expect(!several.agrees(bytes,6,d.cb.data(),next.data(),shown.data()),"Multiple joints treated as a single");
    const float over=10;
    std::memcpy(shown.data()+last+12,&over,4);
    expect(!matches(),"Large displayed joint travel accepted");
    std::memcpy(shown.data()+last,one,sizeof one);
    std::memcpy(next.data()+last+12,&over,4);
    expect(!matches(),"Large current joint travel accepted");
    JointCertificate shortRange;
    shortRange.publish({21,51},129);
    expect(!shortRange.bones(),"Sparse range exceeded declared rows");
    d.vb[16+4+3]=32;
    s=SkinSurvey::collect(d,false);
    s.access.address=ok;s.access.issue=JointAddress::Issue::None;
    expect(!s.addressed(d),"Ignored joint outside mask");
    JointCertificate upper;
    upper.publish({21,148},0x80000000u);
    expect(upper.bones()==0x80000000u && upper.row(148*16)==21,"Highest address missing");
    upper.publish({21,147},0x80000000u);
    expect(!upper.bones(),"Last address exceeded range");
    JointCertificate used;
    used.publish(ok,7);
    PoseLandmarks priorSample{},b{},c{};
    priorSample.first=b.first=c.first=21;priorSample.count=b.count=c.count=6;
    b.point[0].x=10;b.point[1].z=-20;
    b.point[3].y=1700;c.point[5].x=400;
    const auto tail=[&]() {return used.samePrefix(bytes,6,priorSample,b,c);};
    expect(tail() && c.distance2(b)>68.f*68.f,"Ignored bone rejected prior sample");
    expect(!several.samePrefix(bytes,6,priorSample,b,c),"Missed last referenced joint");
    expect(!used.samePrefix(bytes,18,priorSample,b,c),"Overlapping projection in landmark match");
    expect(!used.samePrefix(bytes-16,6,priorSample,b,c),"Short constant data in landmark match");
    priorSample.point[2].x=68;expect(!tail(),"Large prior position for one active joint");
    priorSample.point[2].x=0;c.point[2].z=-90;expect(!tail(),"Large display travel for one active joint");
    c.point[2].z=0;++b.first;expect(!tail(),"Offset mismatch in landmarks");
    --b.first;--priorSample.count;expect(!tail(),"Different number of landmarks");
    ++priorSample.count;expect(tail(),"Recovered landmarks");
    expect(!JointAddress{~0u,1040} && !JointAddress{4,4097},"Out of range address");
}
#ifdef GW2VR_MOTION_AUDIT
void pairedProof() {
    using namespace vr::audit;
    actorProbe=checkJoints=checkPalette=checkTail=true;
    AnimationFeed feed;
    feed.scene=1;feed.reference=clip;feed.sorted=true;
    feed.member[1]=2;feed.selected[1]=1;feed.toPrevious[1]=1;
    feed.jointKeys=std::make_unique<AnimationFeed::Certificates>();
    auto& key=(*feed.jointKeys)[1];
    key=std::make_shared<JointCertificate>();
    key->publish({7,rows},3);
    const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    const auto a=packet({1.},1,1,0);
    PoseBlend::ActorSlots submitted;
    submitted.set(1);
    for(unsigned changed:{4u,1u}) {
        auto b=packet({1.},1,2,0);
        b->clock=b->time=1040;
        const float displaced=1200;
        std::memcpy(b->data.data()+b->rows[1].first+16*(7+changed*4)+12,&displaced,4);
        const auto frozen=b->data;
        auto reference=std::make_unique<PoseBlend>(AnimationFeed::Lane::Player);
        auto trial=std::make_unique<PoseBlend>(AnimationFeed::Lane::Player);
        reference->allowProof(false);
        for(auto* p:{reference.get(),trial.get()}) {
            p->step(feed,a,a->camera,same,1030,nullptr);
            p->step(feed,b,b->camera,same,1070,nullptr);
        }
        expect(trial->sameInput(*reference) && frozen==b->data,"Pose history modified its shared source");
        ActorDelta actual{},other{};
        reference->arrival(actual,1070,feed,submitted,submitted,{},12.5);
        trial->arrival(other,1070,feed,submitted,submitted,{},12.5);
        expect(!actual.sliding && actual.stopped && !actual.jointTested,"Reference used a draw proof");
        expect(other.jointTested && other.sliding==(changed==4) && other.jointAccepted==other.sliding,
               "Only a draw's unreachable joint may be ignored");
        expect(other.rendered==actual.rendered && !other.playerSplit,"Paired histories disagreed on membership");
        trial->reset();
        expect(!trial->sameInput(*reference),"Discarded input accepted");
        if(demandPose) {
            const auto saved=key;
            key=std::make_shared<JointCertificate>();
            trial->step(feed,a,a->camera,same,1030,nullptr);
            expect(!key->needed(),"Read requested before any failed transition");
            trial->step(feed,b,b->camera,same,1070,nullptr);
            ActorDelta waiting{};
            trial->arrival(waiting,1070,feed,submitted,submitted,{},12.5);
            expect(key->needed() && !waiting.sliding && waiting.stopped && !waiting.jointTested,
                   "Pending request changed the decision");
            key=saved;
        }
    }
    actorProbe=checkJoints=checkPalette=checkTail=false;
}
// A short mesh uses only joints 0 and 1. Start with two identical
// histories and change ONLY the unaddressed trailing bone positions.
// Compare every potentially visible byte over the whole sequence.
void ignoredJoints() {
    using namespace vr::audit;
    actorProbe=checkJoints=checkPalette=checkTail=checkAffine=true;
    constexpr unsigned start=19,declared=1041;
    AnimationFeed feed;
    feed.scene=1;feed.reference=clip;feed.sorted=true;
    feed.member[1]=2;feed.selected[1]=1;feed.toPrevious[1]=1;
    feed.jointKeys=std::make_unique<AnimationFeed::Certificates>();
    auto& key=(*feed.jointKeys)[1];
    key=std::make_shared<JointCertificate>();
    key->publish({start,declared},3);
    const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
    using Motion=std::unique_ptr<PoseBlend>;
    Motion stable=std::make_unique<PoseBlend>(AnimationFeed::Lane::Player);
    Motion probe=std::make_unique<PoseBlend>(AnimationFeed::Lane::Player);
    Motion legacy=std::make_unique<PoseBlend>(AnimationFeed::Lane::Player);
    stable->allowProof(false);legacy->allowProof(false);
    PoseBlend::ActorSlots submitted;
    submitted.set(1);
    const World w{1.};
    const auto body=w.bodies().front();
    const auto cb=constants(body,w.view());
    unsigned changes=0,checks=0;
    for(unsigned i=0;i<96;++i) {
        auto makePose=[&](bool scramble) {
            auto f=std::make_shared<AnimationFrame>();
            f->time=1000+24*i;f->clock=double(f->time);f->scene=1;f->ordinal=i+1;
            f->camera=w.view();w.feet().write(f->player.position);f->player.valid=true;
            std::vector<float> data(declared*4);
            std::memcpy(data.data(),cb.data(),7*16);
            for(unsigned k=0;k<10;++k) {
                auto* bone=data.data()+4*(start+4*k);
                bone[0]=bone[5]=bone[10]=1;
                if(k<2) {
                    // Mild shear in real skinning data prevents the rigid
                    // landmark scan from identifying this as a bone.
                    bone[1]=.01f;
                    bone[3]=float(k)+std::sin(.2f*float(i));
                    bone[7]=1+std::cos(.4f*float(i+k));
                } else {
                    bone[3]=4.f*k+(scramble&&i%2?1200.f:0.f);
                    bone[7]=float(k+3);bone[11]=2.f;
                }
            }
            expect(f->place(1,data.data(),declared*16),"Ignored joint fixture");
            return f;
        };
        const auto a=makePose(false),b=makePose(true);
        const auto offset=b->rows[1].first;
        const auto found=PoseLandmarks::read(b->data.data()+offset,declared*16);
        expect(found.first==start+8 && found.count==8,"Inferred palette failed to move past the true joints");
        for(unsigned t:{0u,12u}) {
            const double clock=a->clock+30+t;
            stable->step(feed,a,a->camera,same,clock,nullptr);
            probe->step(feed,b,b->camera,same,clock,nullptr);
            legacy->step(feed,b,b->camera,same,clock,nullptr);
            auto normal=a->data,modified=b->data;
            stable->write(normal.data(),nullptr,feed.scene);
            probe->write(modified.data(),nullptr,feed.scene);
            expect(!std::memcmp(normal.data()+offset,modified.data()+offset,(start+8)*16),
                   "Unused data changed projected pose or visible bones");
            if(!i || t)continue;
            ActorDelta left{},right{},old{};
            stable->arrival(left,clock,feed,submitted,submitted,{},12.5);
            probe->arrival(right,clock,feed,submitted,submitted,{},12.5);
            legacy->arrival(old,clock,feed,submitted,submitted,{},12.5);
            expect(left.sliding && right.sliding && left.pose==right.pose && !right.playerSplit,
                   "Unused data changed the player clock");
            checks+=right.affine;
            changes+=!old.sliding;
        }
    }
    expect(changes>=90 && checks>=90,"Did not exercise both decisions on changed unused joints");
    std::printf("Unreachable tail changes: %u legacy freezes, %u restored. All 192 displayed prefixes identical.\n",changes,checks);
    actorProbe=checkJoints=checkPalette=checkTail=checkAffine=false;
}
#endif
int main(int argc,char** argv) try {
#ifdef GW2VR_MOTION_AUDIT
    if(argc==2 && !std::strcmp(argv[1],"--proof")) {
        indexedJoints();pairedProof();ignoredJoints();
        audit::demandPose=true;
        pairedProof();ignoredJoints();
        audit::demandPose=false;
        return 0;
    }
#endif
    if(argc==2 && !std::strcmp(argv[1],"--upload-cost")) {
        for(unsigned n:{24u,128u})for(unsigned bytes:{432u,16656u})uploadCost(n,bytes);
        return 0;
    }
    indexedJoints();
#ifdef GW2VR_TEST_LOCAL_BASE
    localCohort();
#endif
    mixedStill();
    fates();
    crossing();
    separate();
    instants();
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
    streamedCamera();
    group();
    runner();
    grounded();
    strideLimits();
    strideClock();
    std::puts("PASS: even motion between poses, body and mount on the seat, integers, scene changes, coats and teleports.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
