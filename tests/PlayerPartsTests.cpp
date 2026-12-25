// A player with weapons, clothing and a mount runs, turns, stops and
// teleports past other people and their gear. Use the constant layouts
// recorded in the game: one world-to-clip matrix at row 6, the object at
// row 10 or bones further down. Replay what the game thread, the worker
// and the headset thread do, read the constants back from the buffer the
// draw would use, and rebuild where every part ends up in the world.
#include "AnimationPair.h"
#include "PlayerParts.h"
#include "TestDevice.h"
#include <chrono>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>
using namespace vr;
using scenery::Point;
using scenery::Rigid;
using Microsoft::WRL::ComPtr;
namespace {
void expect(bool ok,const std::string& what) {if(!ok) throw std::runtime_error(what);}
constexpr float inches=39.37f;
const Lens lens{.9f,.506f};
const ClipSource clip=ClipSource::perspective(lens,inches,2.f,40000.f);
good_render::Camera camera(Point p,float yaw,float pitch) {
    good_render::Camera c{};
    const Point front{std::sin(yaw)*std::cos(pitch),std::sin(pitch),std::cos(yaw)*std::cos(pitch)};
    const Point right{std::cos(yaw),0,-std::sin(yaw)},up=front.cross(right);
    p.write(c.position);front.write(c.front);up.write(c.up);
    c.fov=2*std::atan(lens.tanY);c.aspect=lens.tanX/lens.tanY;
    return c;
}
Rigid at(Point p,float yaw=0) {return {{std::cos(yaw),0,-std::sin(yaw)},{0,1,0},{std::sin(yaw),0,std::cos(yaw)},p};}
void project(const good_render::Camera& c,float* out) { // world inches to clip, transposed
    const auto v=Rigid{{1,0,0},{0,1,0},{0,0,1},{}}.then(Rigid::from(c).inverse());
    const Point r[]{v.x,v.y,v.z,v.p};
    for(int i=0;i<4;++i) {
        const float k=i==3?inches:1,h=i==3?1.f:0.f;
        const float q[]{r[i].x*k/lens.tanX,r[i].y*k/lens.tanY,clip.zScale*r[i].z*k+clip.zBias*h,r[i].z*k};
        for(int j=0;j<4;++j) out[4*j+i]=q[j];
    }
}
void affine(float* m,const Rigid& r,bool columns) {
    const Point a[]{r.x,r.y,r.z,r.p*inches};
    for(int j=0;j<4;++j) {
        const float v[]{a[j].x,a[j].y,a[j].z,j==3?1.f:0.f};
        for(int k=0;k<4;++k) if(columns) m[4*j+k]=v[k]; else if(k<3) m[4*k+j]=v[k];
    }
}
enum class Kind {Rigid,Columns,Skin,Sparse,Cloth};
struct Thing {
    std::string name;
    Kind kind;
    bool mine;
    bool bound;      // has a slot in the pose packets
    Point place;     // from the feet of its owner, turning with him
    bool overlay{},surface{};
    int owner{};     // 0 the player, otherwise a bystander
    float swing{};   // an arm throws it to and fro
    double from{},to{1e9};
    unsigned mesh{}; // equal numbers are equal meshes
    unsigned group{};
};
struct Track {
    double start{.8};
    float speed{},turn{},jump{};
    double jumpAt{1e9};
    Point companion{};
    Point feet(double t) const {
        const float d=float(std::max(0.,t-start))*speed+(t>=jumpAt?jump:0.f);
        return {310+d,12+.1f*std::sin(d*.5f),-845+.3f*d};
    }
    float yaw(double t) const {return turn*float(std::sin(1.3*std::max(0.,t-start)));}
    good_render::Camera view(double t) const {
        const float y=yaw(t);
        return camera(feet(t)+Point{-4*std::sin(y),2.6f,-4*std::cos(y)},y,-.2f);
    }
    // Owner 1 and 2 stand, 3 runs alongside in his own way.
    Rigid owner(int i,double t) const {
        if(!i) return at(feet(t),yaw(t));
        if(i==1) return at(Point{310.9f,12,-845.5f},.4f);
        if(i==2) return at(Point{321,12,-841},-.7f);
        const auto f=feet(t);
        const float w=float(t);
        return at(f+Point{1.7f+.5f*std::sin(1.9f*w),0,.9f*std::cos(1.1f*w)},yaw(t)*.4f);
    }
    Rigid place(const Thing& a,double t) const {
        const auto o=owner(a.owner,t);
        auto p=a.place;
        p.z+=a.swing*float(std::sin(9*t));
        if(a.mine) p.y+=.004f*float(std::sin(2.1*t)); // breathing
        return at(o.world(p),a.owner==0?yaw(t):.3f);
    }
};
unsigned anchorRow(Kind k) {return k==Kind::Skin?19:k==Kind::Sparse?51:10;}
std::vector<uint8_t> constants(const Thing& a,const Track& w,double t) {
    std::vector<float> f(4*(a.kind==Kind::Skin||a.kind==Kind::Sparse?104:26),0.f);
    const auto c=w.view(t);
    project(c,&f[24]);
    const auto body=w.place(a,t);
    if(a.kind==Kind::Skin) for(int b=0;b<6;++b) {
        // Every bone breathes, also when the character stands.
        auto r=body;r.p=r.p+Point{.002f*b*float(std::sin(3*t)),.12f*b,0};
        affine(&f[4*(19+4*b)],r,false);
    } else if(a.kind==Kind::Sparse) affine(&f[4*51],body,false);
    else if(a.kind==Kind::Cloth) {}
    else {affine(&f[40],body,a.kind==Kind::Columns);affine(&f[56],body.then(Rigid::from(c).inverse()),a.kind==Kind::Columns);}
    std::vector<uint8_t> out(f.size()*4);
    std::memcpy(out.data(),f.data(),out.size());
    return out;
}
std::vector<uint8_t> cloth(const Thing& a,const Track& w,double t) {
    // Already posed in the world, three vertices around its middle.
    const auto p=w.place(a,t);
    std::vector<float> v;
    for(Point q:{Point{-.2f,0,0},Point{.2f,0,0},Point{0,.3f,0},Point{0,-.3f,0}}) {const auto x=p.world(q)*inches;v.insert(v.end(),{x.x,x.y,x.z,0,0});}
    std::vector<uint8_t> out(v.size()*4);std::memcpy(out.data(),v.data(),out.size());
    return out;
}
Point unproject(const float* m,Point p,const CameraDelta& d,const good_render::Camera& base) {
    const float q[]{p.x,p.y,p.z,1};
    float c[4]{};
    for(int j=0;j<4;++j) for(int i=0;i<4;++i) c[j]+=q[i]*m[4*j+i];
    const Point v{c[0]*lens.tanX/inches,c[1]*lens.tanY/inches,c[3]/inches};
    const auto* r=d.rotation;const auto* t=d.translation;
    return Rigid::from(base).world({v.x*r[0]+v.y*r[3]+v.z*r[6]+t[0],v.x*r[1]+v.y*r[4]+v.z*r[7]+t[1],v.x*r[2]+v.y*r[5]+v.z*r[8]+t[2]});
}
Point shown(const Thing& a,const uint8_t* cb,const uint8_t* vb,const CameraDelta& d,const good_render::Camera& base) {
    float m[16];
    std::memcpy(m,cb+96,sizeof m);
    if(a.kind==Kind::Cloth) {
        Point sum{};
        for(int i=0;i<4;++i) {float v[3];std::memcpy(v,vb+20*i,12);sum=sum+unproject(m,Point::read(v),d,base)*.25f;}
        return sum;
    }
    float r[16];
    std::memcpy(r,cb+16*anchorRow(a.kind),a.kind==Kind::Columns?64:48);
    return unproject(m,a.kind==Kind::Columns?Point{r[12],r[13],r[14]}:Point{r[3],r[7],r[11]},d,base);
}
struct Result {
    double worst{},mean{},moved{};  // members from the seat, bystanders from their own place
    double shake{};
    unsigned pairs{},carried{},seated{},wrong{};
    double blended{};
    double cost{};
    std::map<std::string,double> gap;
    std::map<std::string,std::pair<unsigned,unsigned>> listed;
};
struct Options {double scene{.1},latency{.05},packets{1};bool exact{true},smooth{true},packetsOn{true},riders{true},limbs{true},apart{};double seconds{5},ignore{0};FILE* trace{};};

Result run(ID3D11Device* device,ID3D11DeviceContext1* ctx,const std::vector<Thing>& things,const Track& w,const Options& o,PlayerParts* keep=nullptr,double offset=0) {
    Result out;
    PlayerParts own;auto& parts=keep?*keep:own;
    AnimationPair pair;
    std::shared_ptr<AnimationFeed> feed;
    std::vector<Snapshot> draws,surfaces;
    std::vector<const Thing*> drawn,drawnSurfaces;
    std::vector<std::shared_ptr<Program>> programs(2);
    for(unsigned i=0;i<2;++i) {programs[i]=std::make_shared<Program>();programs[i]->code.assign(64,uint8_t(i+1));}
    const auto material=std::make_shared<Material>();
    unsigned scene=0,ordinal=0;
    double sceneTime=-1,nextScene=0,nextPose=0;
    const double gaps[]{.0333,.0333,.0667,.0333,.05};
    unsigned g=0;
    ComPtr<ID3D11Buffer> staging;
    const auto ms=[&](double t){return uint64_t(std::llround(1000*(t+offset+10)));};
    std::map<std::string,Point> lastGap;
    for(double t=0;t<o.seconds;t+=1/72.) {
        // A complete scene arrives some time after it was drawn.
        while(nextScene<=t-o.latency) {
            sceneTime=nextScene;nextScene+=o.scene;
            draws.clear();surfaces.clear();drawn.clear();drawnSurfaces.clear();
            auto next=std::make_shared<AnimationFeed>();
            next->scene=++scene;next->reference=clip;next->prior=feed;next->origin=ms(sceneTime);
            SurfaceMesh mesh;
            unsigned slot=scene%3;
            // The game does not keep an order.
            for(size_t n=0;n<things.size();++n) {
                const auto& a=things[(n*5+scene)%things.size()];
                if(things.size()%5==0) throw std::runtime_error("Fixture order");
                if(sceneTime<a.from || sceneTime>=a.to) continue;
                Snapshot s;
                s.vs=programs[a.kind==Kind::Skin||a.kind==Kind::Sparse];
                s.stride=20;s.material=material;
                s.layout.push_back({"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,0});
                if(a.kind==Kind::Skin||a.kind==Kind::Sparse) s.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,12,0,0});
                const unsigned id=a.mesh?a.mesh:100+unsigned(&a-things.data());
                for(unsigned i=0;i<12;++i) s.indices.push_back(i<3?i:(id>>(i%8))&3);
                s.vb.assign(20*(4+id),0);
                s.cb=constants(a,w,sceneTime);
                if(a.kind==Kind::Cloth) {s.vb=cloth(a,w,sceneTime);s.transientGeometry=true;}
                if(a.overlay) s.overlay=OverlayBlend::Alpha;
                if(a.surface) {s.surfaceOnly=true;surfaces.push_back(std::move(s));drawnSurfaces.push_back(&a);continue;}
                if(a.bound) {s.animationSlot=++slot;if(a.group) next->cohort[slot]=uint16_t(a.group);next->selected[slot]=1;
                    if(a.kind==Kind::Cloth) {s.animatedVertices=80;next->streamed[slot]=1;PlayerGeometry::Piece p;p.slot=slot;p.stride=20;p.vertexBytes=80;next->pieces.push_back(p);}}
                mesh.parts.push_back({UINT(draws.size()),clip});
                draws.push_back(std::move(s));drawn.push_back(&a);
            }
            if(feed) for(size_t i=0;i<draws.size();++i) if(draws[i].animationSlot) {
                for(unsigned j=1;j<=AnimationFrame::maxSlots;++j) if(feed->sourceImage[j]==unsigned(drawn[i]-things.data())+1)
                    next->link(draws[i].animationSlot,j);
            }
            for(size_t i=0;i<draws.size();++i) if(draws[i].animationSlot) next->sourceImage[draws[i].animationSlot]=uint16_t(drawn[i]-things.data()+1);
            WalkAvatar avatar{};w.feet(sceneTime).write(avatar.position);avatar.valid=true;
            const auto began=std::chrono::steady_clock::now();
            parts.update(w.view(sceneTime),avatar,draws,surfaces,mesh,next.get(),o.exact);
            out.cost=std::max(out.cost,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count());
            next->ready.store(true);
            const auto old=pair;
            pair.scene(next);pair.inherit(old);
            feed=next;ordinal=0;
            for(size_t set=0;set<2;++set) for(size_t i=0;i<(set?surfaces:draws).size();++i) {
                const auto& a=*(set?drawnSurfaces:drawn)[i];
                auto& l=out.listed[a.name];
                l.first+=(set?surfaces:draws)[i].rider!=0;++l.second;
            }
        }
        if(sceneTime<0) continue;
        // Poses of the bound parts arrive in between.
        while(o.packetsOn && nextPose<=t-.03) {
            const double p=nextPose;nextPose+=gaps[g++%5];
            if(p<=sceneTime) continue;
            auto f=std::make_shared<AnimationFrame>();
            f->time=ms(p);f->clock=1000*(p+offset+10);f->scene=scene;f->ordinal=++ordinal;f->registered=true;f->offeredAt=ms(t);
            f->camera=w.view(p);w.feet(p).write(f->player.position);f->player.valid=true;
            // Every second packet can hold the player alone.
            const bool his=o.apart && ordinal%2==0;
            f->compact=his;
            for(size_t i=0;i<draws.size();++i) if(draws[i].animationSlot && (!his || drawn[i]->mine)) {
                const auto cb=constants(*drawn[i],w,p);
                const auto vb=drawn[i]->kind==Kind::Cloth?cloth(*drawn[i],w,p):std::vector<uint8_t>{};
                expect(f->place(draws[i].animationSlot,cb.data(),UINT(cb.size()),vb.empty()?nullptr:vb.data(),UINT(vb.size())),"Pose fixture");
            }
            if(f->count) std::atomic_store(his?&feed->completePlayer:&feed->latest,std::shared_ptr<const AnimationFrame>(f));
        }
        const auto base=w.view(sceneTime);
        WalkAvatar origin{},seat{};
        w.feet(sceneTime).write(origin.position);origin.valid=true;
        double seatTime=std::max(sceneTime,t-.012);
        // As WalkFollow does it. After a jump the seat waits for the scene.
        if(!scenery::nearPoint(w.feet(seatTime),w.feet(sceneTime),std::min(8.f,.5f+40*float(seatTime-sceneTime)))) seatTime=sceneTime;
        w.feet(seatTime).write(seat.position);seat.valid=true;
        pair.select(ctx,base,origin,ms(sceneTime),ms(t));
        pair.glide(ctx,base,o.smooth?1000*(t+offset+10):0,&seat,o.limbs);
        if(t<=w.start*.5) continue;
        ++out.pairs;out.seated+=pair.motion().seated || pair.motion().riding;out.blended+=pair.motion().blended>0;
        const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
        std::vector<uint8_t> live,stream;
        const auto read=[&](ID3D11Buffer* source,std::vector<uint8_t>& bytes) {
            if(!source || !bytes.empty()) return;
            D3D11_BUFFER_DESC d{},s{};source->GetDesc(&d);
            if(staging) staging->GetDesc(&s);
            if(s.ByteWidth!=d.ByteWidth) {
                d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                expect(SUCCEEDED(device->CreateBuffer(&d,nullptr,staging.ReleaseAndGetAddressOf())),"Read-back buffer");
            }
            ctx->CopyResource(staging.Get(),source);
            D3D11_MAPPED_SUBRESOURCE m{};
            expect(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)),"Read back");
            const auto* p=static_cast<const uint8_t*>(m.pData);bytes.assign(p,p+d.ByteWidth);
            ctx->Unmap(staging.Get(),0);
        };
        const Point feet=w.feet(seatTime);
        for(size_t set=0;set<2;++set) for(size_t i=0;i<(set?surfaces:draws).size();++i) {
            const auto& s=(set?surfaces:draws)[i];
            const auto& a=*(set?drawnSurfaces:drawn)[i];
            auto found=set?PoseContinuity::Binding{}:pair.lookup(s.animationSlot,UINT(s.cb.size()));
            const CameraDelta* camera=&same;
            const uint8_t *cb=s.cb.data(),*vb=s.vb.data();
            if(found) {
                pair.bind(ctx,*found.slice);
                ComPtr<ID3D11Buffer> buffer;UINT first=0,count=0;
                ctx->VSGetConstantBuffers1(0,1,&buffer,&first,&count);
                read(buffer.Get(),live);cb=live.data()+16*first;
                if(a.kind==Kind::Cloth) {read(pair.stream(*found.slice),stream);expect(!stream.empty(),"Cloth without vertices");vb=stream.data()+found.slice->vertexOffset;}
                camera=found.camera;
            } else if(o.riders && s.rider && pair.ride()) camera=pair.ride();
            const auto p=shown(a,cb,vb,*camera,base);
            if(a.mine) {
                // What it would look like if everything came from one
                // moment. The turn and the swing of an arm between two
                // samples are motion, not separation, so look at the axis.
                const auto rel=p-feet;
                double gap;
                if(w.turn==0 && !a.swing) gap=std::sqrt((rel-a.place).norm2());
                else gap=std::abs(std::hypot(rel.x,rel.z)-std::hypot(a.place.x,a.place.z));
                if(t<o.ignore) continue;
                if(FILE* trace=o.trace) if(gap>.05) std::fprintf(trace,"  t %.3f scene %.3f %s rider %u bound %d held %d gap %.3f\n",t,sceneTime,a.name.c_str(),s.rider,bool(found),found.retained,gap);
                out.worst=std::max(out.worst,gap);out.mean+=gap;++out.carried;
                auto& worst=out.gap[a.name];worst=std::max(worst,gap);
                const auto before=lastGap.find(a.name);
                if(before!=lastGap.end() && !a.swing && w.turn==0) out.shake=std::max(out.shake,double(std::sqrt((rel-before->second).norm2())));
                lastGap[a.name]=rel;
                if(s.rider) expect(pair.miss(s.animationSlot,found)<(pair.motion().refused?1e9f:.002f),"The split in the log is not zero for "+a.name);
            } else {
                out.wrong+=s.rider!=0;
                if(!found) {
                    const double d=std::sqrt((p-w.place(a,sceneTime).p).norm2());
                    out.moved=std::max(out.moved,d);
                    if(d>.004) {auto& worst=out.gap["moved "+a.name];worst=std::max(worst,d);}
                } else {
                    // Between two of its own poses, never beside its path.
                    double best=1e9;
                    for(double q=t-.6;q<=t;q+=.002) best=std::min(best,double(std::sqrt((p-w.place(a,q).p).norm2())));
                    if(best>.03) {auto& worst=out.gap["moved "+a.name];worst=std::max(worst,best);}
                    out.moved=std::max(out.moved,std::max(0.,best-.03));
                }
            }
        }
    }
    out.blended/=std::max(1u,out.pairs);
    out.mean/=std::max(1u,out.carried);
    return out;
}
std::vector<Thing> company() {
    std::vector<Thing> v{
        {"body",Kind::Skin,true,true,{0,.9f,0}},
        {"right axe",Kind::Rigid,true,true,{.45f,1,.2f},false,false,0,0,0,1e9,7},
        {"left axe",Kind::Rigid,true,false,{-.45f,1,.2f},false,false,0,0,0,1e9,7},   // equal mesh, no slot
        {"stowed staff",Kind::Columns,true,false,{.1f,1.3f,-.25f}},
        {"one-bone sleeve",Kind::Sparse,true,true,{-.1f,1.1f,-.05f}},
        {"loose sleeve",Kind::Sparse,true,false,{.1f,1.1f,-.05f}},
        {"cape",Kind::Cloth,true,false,{0,1.1f,-.3f}},
        {"axe glow",Kind::Rigid,true,false,{.45f,1.05f,.2f},true},
        {"trail",Kind::Rigid,true,false,{-.45f,1.05f,.2f},true,true},
        {"other body",Kind::Skin,false,true,{0,.9f,0},false,false,1},
        {"other axe",Kind::Rigid,false,false,{-.45f,1,.2f},false,false,1,0,0,1e9,7}, // same mesh again
        {"far body",Kind::Skin,false,false,{0,.9f,0},false,false,2},
        {"far staff",Kind::Columns,false,false,{0,1.3f,.2f},false,false,2},
        {"companion",Kind::Skin,false,true,{0,.9f,0},false,false,3},
        {"companion axe",Kind::Rigid,false,false,{.45f,1,.2f},false,false,3,0,0,1e9,7},
        {"crate",Kind::Rigid,false,false,{1.2f,.4f,-1.4f},false,false,1},
        {"crate lid",Kind::Columns,false,false,{9.4f,.8f,4},false,false,1}};
    return v;
}
void show(const char* title,const Result& r) {
    std::printf("%-34s worst %.4f m, mean %.4f m, bystanders moved %.4f m, taken by mistake %u, worker %.2f ms\n",
        title,r.worst,r.mean,r.moved,r.wrong,r.cost);
    for(const auto& g:r.gap) if(g.second>.01) std::printf("    %-20s %.3f m\n",g.first.c_str(),g.second);
}
// A full map with a crowd. The list is made on the worker while the
// headset waits for the scene, so it has to stay cheap.
void crowd() {
    std::vector<Snapshot> draws,none;
    SurfaceMesh mesh;
    auto program=std::make_shared<Program>();program->code.assign(4096,3);
    Track w;w.speed=6.5f;
    auto fill=[&](double t) {
        for(unsigned i=0;i<6000;++i) {
            const bool person=i%12==0;
            Thing a{"",person?Kind::Skin:i%2?Kind::Rigid:Kind::Columns,false,false,{}};
            const float r=person?1.f+.01f*(i/12):6.f+.05f*i,b=.7f*i;
            a.place={r*std::sin(b),1,r*std::cos(b)};a.owner=2;
            if(draws.size()<=i) {
                Snapshot s;s.vs=program;s.stride=20;
                s.layout.push_back({"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,0});
                if(person) s.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,12,0,0});
                for(unsigned k=0;k<300;++k) s.indices.push_back((k*i)%97);
                s.vb.assign(20*97,uint8_t(i));
                mesh.parts.push_back({UINT(draws.size()),clip});
                draws.push_back(std::move(s));
            }
            draws[i].cb=constants(a,w,t);
        }
    };
    PlayerParts parts;
    double worst=0,sum=0;
    unsigned members=0,close=0;
    for(int n=0;n<8;++n) {
        const double t=.8+.1*n;
        fill(t);
        WalkAvatar feet{};w.feet(t).write(feet.position);feet.valid=true;
        const auto began=std::chrono::steady_clock::now();
        const auto stats=parts.update(w.view(t),feet,draws,none,mesh,nullptr,true);
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count();
        worst=std::max(worst,ms);sum+=ms;
        // On the very first scene a prop at his feet can pass for his own.
        if(n) members+=stats.members;
        close=std::max(close,stats.close);
    }
    std::printf("6000 draws, up to %u near the player: mean %.2f ms, worst %.2f ms, taken %u\n",close,sum/8,worst,members);
    expect(!members,"Somebody in the crowd was taken for the player");
}
// His poses in the order the capture sends them: the scene's own frame ahead
// to the scene before, the frames of a scene still being read ahead and later
// whole, and the scene itself. Packets then stay on display while a scene comes
// up. Everything of him shares one swing, so any distance is a split.
struct Handover {double gap[4]{},bent{},seat{},stowed{};unsigned pairs{},ahead{},own{},crossed{},between{},blended{};scenery::ShownEvidence shown;};
// slow: the game takes that many times longer for a frame, as when the eyes
// leave it little of the card.
Handover handover(ID3D11Device* device,ID3D11DeviceContext1* ctx,double latency,float turn,bool limbs,int sword=0,double slow=1) {
    // 1: he draws it and puts it away. 2: one of two equal ones, which only
    // the whole scene can tell apart, so its rows never go ahead.
    const bool unsheathes=sword==1,equal=sword==2;
    std::vector<Thing> things{
        {"sword",Kind::Rigid,true,true,{.45f,1,0}},
        {"sleeve",Kind::Sparse,true,true,{-.1f,1.1f,0}},
        {"cape",Kind::Cloth,true,true,{0,1.1f,0}},
        {"skirt",Kind::Cloth,true,true,{0,.6f,0}},
        {"body",Kind::Skin,true,true,{0,.9f,0}},
        {"staff",Kind::Columns,true,false,{.1f,1.3f,0}},
        {"other body",Kind::Skin,false,true,{0,.9f,0},false,false,1},
        {"companion",Kind::Skin,false,true,{0,.9f,0},false,false,3},
        {"crate",Kind::Rigid,false,false,{1.2f,.4f,-1.4f},false,false,1}};
    for(auto& a:things) if(a.mine && a.bound) {a.swing=.35f;if(a.kind==Kind::Cloth || a.kind==Kind::Skin) a.group=1;}
    Track w;w.speed=6.5f;w.turn=turn;
    // The skirt's position lies behind two other numbers of its vertex.
    const auto offset=[](const Thing& a){return a.name=="skirt"?8u:0u;};
    const auto vertices=[&](const Thing& a,double t) {
        const auto v=cloth(a,w,t);
        std::vector<uint8_t> out(v.size());
        for(int i=0;i<4;++i) std::memcpy(&out[20*i+offset(a)],&v[20*i],12);
        return out;
    };
    struct Scene {
        std::shared_ptr<AnimationFeed> feed;std::vector<Snapshot> draws;std::vector<const Thing*> drawn;
        double at{},due{};std::vector<std::shared_ptr<AnimationFrame>> later;
    };
    struct Packet {double due;std::shared_ptr<AnimationFrame> frame;size_t to;};
    std::vector<Scene> scenes;scenes.reserve(100);
    std::vector<Packet> mail;
    std::shared_ptr<Program> programs[2];
    for(unsigned i=0;i<2;++i) {programs[i]=std::make_shared<Program>();programs[i]->code.assign(64,uint8_t(i+1));}
    const auto material=std::make_shared<Material>();
    const auto ms=[](double t){return uint64_t(std::llround(1000*(t+10)));};
    using Capture=AnimationFrame::Capture;
    const auto pose=[&](const Scene& s,double p,bool his,Capture kind,unsigned scene,unsigned ordinal,double arrives) {
        auto f=std::make_shared<AnimationFrame>();
        f->time=ms(p);f->clock=1000*(p+10);f->registered=true;f->offeredAt=ms(arrives);
        f->camera=w.view(p);w.feet(p).write(f->player.position);f->player.valid=true;
        f->capture=kind;f->scene=scene;f->ordinal=ordinal;f->compact=kind==Capture::Boundary;
        for(size_t i=0;i<s.draws.size();++i) if(s.draws[i].animationSlot && (!his || s.drawn[i]->mine)) {
            const auto& a=*s.drawn[i];
            const auto cb=constants(a,w,p);
            const auto vb=a.kind==Kind::Cloth?vertices(a,p):std::vector<uint8_t>{};
            expect(f->place(s.draws[i].animationSlot,cb.data(),UINT(cb.size()),vb.empty()?nullptr:vb.data(),UINT(vb.size())),"Handover fixture");
        }
        return f;
    };
    PlayerParts parts;AnimationPair pair;
    Handover out;
    ComPtr<ID3D11Buffer> staging;
    size_t up=0;            // scenes read so far
    unsigned frame=0,ordinal=1;
    double next=0;
    const double gaps[]{.0333,.0333,.0407,.0333,.0333,.0333,.0363};
    const double end=slow>1 ? 1.5+36*slow*.0345 : 6; // as many game frames to judge as there are poses to see
    for(double t=0;t<end;t+=1/72.) {
        while(next<=t) {
            const double p=next,arrives=p+.035;next+=slow*gaps[frame%7];
            if(frame++%3==0) {
                const unsigned id=unsigned(scenes.size())+1;
                auto* prev=scenes.empty()?nullptr:&scenes.back();
                Scene s;s.at=p;s.due=p+latency;s.feed=std::make_shared<AnimationFeed>();
                auto& feed=*s.feed;
                feed.scene=id;feed.reference=clip;if(prev) feed.prior=prev->feed;
                unsigned slot=id%3;
                for(size_t n=0;n<things.size();++n) {
                    const auto& a=things[(n*5+id)%things.size()];
                    // He draws his sword and puts it away again.
                    if(unsheathes && a.name=="sword" && id%6<3) continue;
                    const unsigned mesh=100+unsigned(&a-things.data());
                    const bool skin=a.kind==Kind::Skin||a.kind==Kind::Sparse;
                    Snapshot q;q.vs=programs[skin];q.stride=20;q.material=material;
                    q.layout.push_back({"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,offset(a),0});
                    if(skin) q.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,12,0,0});
                    for(unsigned i=0;i<12;++i) q.indices.push_back(i<3?i:(mesh>>(i%8))&3);
                    q.vb.assign(20*(4+mesh),0);q.cb=constants(a,w,p);
                    if(a.kind==Kind::Cloth) {q.vb=vertices(a,p);q.transientGeometry=true;}
                    if(a.bound) {
                        q.animationSlot=++slot;feed.cohort[slot]=uint16_t(a.group);feed.selected[slot]=1;feed.sourceImage[slot]=uint16_t(mesh);
                        if(a.kind==Kind::Cloth) {
                            q.animatedVertices=80;feed.streamed[slot]=1;
                            PlayerGeometry::Piece z;z.slot=slot;z.stride=20;z.offset=offset(a);z.vertexBytes=80;feed.pieces.push_back(z);
                        }
                        if(prev) for(unsigned j=1;j<=AnimationFrame::maxSlots;++j) if(prev->feed->sourceImage[j]==mesh) feed.link(slot,j);
                    }
                    s.draws.push_back(std::move(q));s.drawn.push_back(&a);
                }
                if(prev) {
                    auto f=pose(*prev,p,true,Capture::Boundary,id-1,++ordinal,arrives);f->instant=id;
                    mail.push_back({arrives,f,scenes.size()-1});
                }
                ordinal=1;scenes.push_back(std::move(s));
                continue;
            }
            auto& s=scenes.back();
            const size_t here=scenes.size()-1;
            const unsigned id=unsigned(here)+1,n=++ordinal;
            auto f=pose(s,p,false,Capture::Update,id,n,std::max(arrives,s.due));
            f->fromPrevious=s.feed->fromPrevious;f->game=frame;
            if(arrives>=s.due) {mail.push_back({arrives,f,here});continue;}
            s.later.push_back(f);
            if(!here) continue;
            auto e=pose(s,p,true,Capture::Early,id,n,arrives);
            e->fromPrevious=s.feed->fromPrevious;e->liveOrigin=ms(scenes[here-1].at);e->game=frame;
            // As AnimationFeed::cross does: what the scene before does not
            // know can't go ahead, a sword just drawn for one.
            if(unsheathes) {
                for(unsigned k=1;k<e->rows.size();++k) if(e->rows[k].bytes && !s.feed->toPrevious[k]) {e->rows[k]={};--e->count;}
                e->repack();
            }
            if(equal) {
                for(size_t i=0;i<s.draws.size();++i) if(const unsigned k=s.draws[i].animationSlot;k && s.drawn[i]->name=="sword" && e->rows[k].bytes) {e->rows[k]={};--e->count;}
                e->repack();
            }
            for(auto& x:e->fromPrevious) if(x && !e->rows[x].bytes) x=0;
            mail.push_back({arrives,e,here-1});
        }
        // Packets and scenes come up in the order they are ready.
        const unsigned before=pair.active() ? pair.sceneId() : 0;
        const uint64_t showed=pair.captured();
        bool changed=false;
        for(;;) {
            size_t m=mail.size();double first=1e9;
            for(size_t i=0;i<mail.size();++i) if(mail[i].due<first) {first=mail[i].due;m=i;}
            const double due=up<scenes.size()?scenes[up].due:1e9;
            if(std::min(first,due)>t) break;
            if(first<due) {
                const auto letter=mail[m];mail.erase(mail.begin()+m);
                auto& feed=*scenes[letter.to].feed;
                feed.accept(letter.frame);
                // An early one also waits for the scene it was drawn in.
                if(letter.frame->capture==Capture::Early) scenes[letter.to+1].feed->wait(letter.frame);
                continue;
            }
            auto& s=scenes[up++];
            s.feed->origin=ms(s.at);
            SurfaceMesh mesh;for(size_t i=0;i<s.draws.size();++i) mesh.parts.push_back({UINT(i),clip});
            WalkAvatar feet{};w.feet(s.at).write(feet.position);feet.valid=true;
            std::vector<Snapshot> none;
            parts.update(w.view(s.at),feet,s.draws,none,mesh,s.feed.get(),true);
            auto base=pose(s,s.at,false,Capture::Base,unsigned(up),1,s.due);
            base->instant=unsigned(up);base->fromPrevious=s.feed->fromPrevious;
            s.feed->base=base;
            s.feed->ready.store(true);
            if(const auto early=std::atomic_exchange(&s.feed->standby,std::shared_ptr<const AnimationFrame>{})) s.feed->accept(early);
            for(const auto& f:s.later) s.feed->accept(f);
            const auto old=pair;
            pair.scene(s.feed);pair.inherit(old);changed=true;
        }
        if(!up) continue;
        const auto& s=scenes[up-1];
        const auto base=w.view(s.at);
        WalkAvatar origin{},seat{};
        w.feet(s.at).write(origin.position);origin.valid=true;
        const double seatTime=std::max(s.at,t-.012);
        w.feet(seatTime).write(seat.position);seat.valid=true;
        pair.select(ctx,base,origin,ms(s.at),ms(t));
        pair.glide(ctx,base,1000*(t+10),&seat,limbs);
        if(t<1.5) continue;
        ++out.pairs;out.ahead+=pair.travel().earlyPose;out.own+=pair.travel().boundaryPose;out.between+=pair.motion().blended>0;
        out.blended+=pair.motion().blended;
        out.shown.add(pair.shown());
        out.crossed+=changed && before==unsigned(up) && pair.captured()==showed && pair.motion().blended>0;
        std::vector<uint8_t> live,stream;
        const auto read=[&](ID3D11Buffer* from,std::vector<uint8_t>& bytes) {
            if(!from || !bytes.empty()) return;
            D3D11_BUFFER_DESC d{};from->GetDesc(&d);
            d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            expect(SUCCEEDED(device->CreateBuffer(&d,nullptr,staging.ReleaseAndGetAddressOf())),"Read-back buffer");
            ctx->CopyResource(staging.Get(),from);
            D3D11_MAPPED_SUBRESOURCE m{};
            expect(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)),"Read back");
            const auto* p=static_cast<const uint8_t*>(m.pData);bytes.assign(p,p+d.ByteWidth);
            ctx->Unmap(staging.Get(),0);
        };
        const CameraDelta same{{1,0,0,0,1,0,0,0,1},{}};
        std::map<std::string,Point> at;
        for(size_t i=0;i<s.draws.size();++i) {
            const auto& d=s.draws[i];const auto& a=*s.drawn[i];
            const auto found=pair.lookup(d.animationSlot,UINT(d.cb.size()));
            const CameraDelta* camera=&same;
            const uint8_t *cb=d.cb.data(),*vb=d.vb.data();
            if(found) {
                pair.bind(ctx,*found.slice);
                ComPtr<ID3D11Buffer> buffer;UINT start=0,count=0;
                ctx->VSGetConstantBuffers1(0,1,&buffer,&start,&count);
                read(buffer.Get(),live);cb=live.data()+16*start;
                if(a.kind==Kind::Cloth) {read(pair.stream(*found.slice),stream);expect(!stream.empty(),"Cloth without vertices");vb=stream.data()+found.slice->vertexOffset;}
                camera=found.camera;
            } else if(d.rider && pair.ride()) camera=pair.ride();
            if(a.kind!=Kind::Cloth) {at[a.name]=shown(a,cb,vb,*camera,base);continue;}
            std::vector<uint8_t> plain(80);
            for(int k=0;k<4;++k) std::memcpy(&plain[20*k],vb+20*k+offset(a),12);
            const auto middle=at[a.name]=shown(a,cb,plain.data(),*camera,base);
            // No corner may move by itself either.
            const Point corner[]{{-.2f,0,0},{.2f,0,0},{0,.3f,0},{0,-.3f,0}};
            float m[16];std::memcpy(m,cb+96,sizeof m);
            for(int k=0;k<4;++k) {
                float v[3];std::memcpy(v,&plain[20*k],12);
                out.bent=std::max(out.bent,double(std::abs(std::sqrt((unproject(m,Point::read(v),*camera,base)-middle).norm2())-std::sqrt(corner[k].norm2()))));
            }
        }
        for(int k=0;k<4;++k) {
            if(!at.count(things[k].name)) continue;
            const auto d=at[things[k].name]-at["body"],want=things[k].place-things[4].place;
            const double gap=turn==0 ? std::sqrt((d-want).norm2()) : std::abs(std::sqrt(d.norm2())-std::sqrt(want.norm2()));
            // The last scene with the sword shows poses of the next, which
            // has none. There it keeps its older pose, see the log of the run.
            if(unsheathes && k==0 && up%6==5) {out.stowed=std::max(out.stowed,gap);continue;}
            out.gap[k]=std::max(out.gap[k],gap);
        }
        // The swing is along z, so look at the others.
        if(turn==0) {const auto d=at["body"]-w.feet(seatTime);out.seat=std::max(out.seat,double(std::hypot(d.x,d.y-.9f)));}
    }
    return out;
}
// "Faster world updates": one scene is on display and two more are on their
// way. His newest pose is drawn in the last of them and goes ahead to the
// display. Then both come up one after the other, before any later pose.
// The picture may never show an earlier moment of him than the one before.
struct Unread {double back{};bool ahead{},bound{};};
Unread twoUnread(ID3D11DeviceContext1* ctx,double second,double third,bool kept) {
    std::vector<Thing> things{
        {"body",Kind::Skin,true,true,{0,.9f,0}},
        {"cape",Kind::Cloth,true,true,{0,1.1f,0}},
        {"sword",Kind::Rigid,true,true,{.45f,1,0}}};
    things[0].group=things[1].group=1;
    Track w;w.speed=1;w.start=0;
    const auto ms=[](double t){return uint64_t(std::llround(1000*(t+10)));};
    struct Scene {std::shared_ptr<AnimationFeed> feed;double at{},due{};};
    const double drawn[]{1.00,1.07,1.16},due[]{1.00,second,third};
    Scene scenes[3];
    // The same parts have other numbers in every scene.
    const auto slot=[](unsigned id,size_t n){return unsigned(n)+1+3*id;};
    for(unsigned id=0;id<3;++id) {
        auto& s=scenes[id];s.at=drawn[id];s.due=due[id];s.feed=std::make_shared<AnimationFeed>();
        auto& feed=*s.feed;feed.scene=id+1;feed.reference=clip;feed.sorted=true;
        if(id) feed.prior=scenes[id-1].feed;
        for(size_t n=0;n<things.size();++n) {
            const unsigned k=slot(id,n);
            feed.selected[k]=1;feed.member[k]=2;feed.cohort[k]=uint16_t(things[n].group);
            if(things[n].kind==Kind::Cloth) {
                feed.streamed[k]=1;
                PlayerGeometry::Piece piece;piece.slot=k;piece.stride=20;piece.vertexBytes=80;feed.pieces.push_back(piece);
            }
            if(id) feed.link(k,slot(id-1,n));
        }
    }
    scenes[1].feed->lastOrdinal=1;
    using Capture=AnimationFrame::Capture;
    const auto pose=[&](unsigned id,double p,Capture kind,unsigned ordinal,double arrives) {
        auto f=std::make_shared<AnimationFrame>();
        f->time=ms(p);f->clock=1000*(p+10);f->registered=true;f->offeredAt=ms(arrives);
        f->camera=w.view(p);w.feet(p).write(f->player.position);f->player.valid=true;
        f->capture=kind;f->scene=id+1;f->ordinal=ordinal;f->fromPrevious=scenes[id].feed->fromPrevious;
        for(size_t n=0;n<things.size();++n) {
            const auto cb=constants(things[n],w,p);
            const auto vb=things[n].kind==Kind::Cloth?cloth(things[n],w,p):std::vector<uint8_t>{};
            expect(f->place(slot(id,n),cb.data(),UINT(cb.size()),vb.empty()?nullptr:vb.data(),UINT(vb.size())),"Overlap fixture");
        }
        return f;
    };
    AnimationPair pair;
    Unread out;
    unsigned up=0;
    bool sent=false;
    uint64_t last=0;
    for(double t=1;t<1.6;t+=1/72.) {
        if(!sent && t>=1.22) {
            sent=true;
            const auto f=pose(2,1.20,Capture::Early,2,1.22);
            if(kept) scenes[2].feed->across(f,*scenes[1].feed);
            else scenes[1].feed->relay(*f); // as it was: for the scene between only
        }
        while(up<3 && scenes[up].due<=t) {
            auto& s=scenes[up];
            s.feed->origin=ms(s.at);
            auto base=pose(up,s.at,Capture::Base,1,s.due);
            base->instant=up+1;
            s.feed->base=base;
            s.feed->ready.store(true);
            s.feed->arrived();
            const auto old=pair;
            pair.scene(s.feed);pair.inherit(old);
            ++up;
        }
        const auto& s=scenes[up-1];
        const auto base=w.view(s.at);
        WalkAvatar origin{},seat{};
        w.feet(s.at).write(origin.position);origin.valid=true;
        w.feet(std::max(s.at,t-.012)).write(seat.position);seat.valid=true;
        pair.select(ctx,base,origin,ms(s.at),ms(t));
        pair.glide(ctx,base,1000*(t+10),&seat,true);
        const uint64_t now=pair.active()?pair.captured():ms(s.at);
        if(now<last) out.back=std::max(out.back,double(last-now));
        last=now;
        if(up==1 && now==ms(1.20)) out.ahead=true;
        if(up==3) out.bound=bool(pair.lookup(slot(2,0),UINT(constants(things[0],w,1.2).size())));
    }
    expect(up==3,"Overlap fixture: a scene did not come up");
    return out;
}
}
int main(int argc,char** argv) try {
    // "old": every way between two poses is played in at most 100 ms, as before the longer glide.
    const bool longGlide=!(argc>1 && !std::strcmp(argv[1],"old"));
    LiveSwitch::set("long-glide",longGlide);
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> plain;ComPtr<ID3D11DeviceContext1> ctx;
    expect(vr::test::create(true,nullptr,0,&device,&plain) && SUCCEEDED(plain.As(&ctx)),"WARP");
    const auto all=company();
    const auto device1=device.Get();auto* context=ctx.Get();
    // Every part shares one place to the millimetre. The fixture breathes
    // by 4 mm between two samples, which is motion and not a gap.
    const auto check=[&](const char* title,const std::vector<Thing>& things,const Track& w,const Options& o,double limit=.006,
                         PlayerParts* keep=nullptr,double offset=0) {
        const auto r=run(device1,context,things,w,o,keep,offset);
        show(title,r);
        expect(r.carried>100 && r.worst<limit,std::string(title)+": the player came apart");
        expect(!r.wrong && r.moved<.03,std::string(title)+": a bystander was moved");
        return r;
    };
    for(float speed:{0.f,6.5f,14.f}) for(double scene:{.1,.3}) for(float turn:{0.f,.9f}) {
        Track w;w.speed=speed;w.turn=turn;
        Options o;o.scene=scene;
        char title[80];std::snprintf(title,sizeof title,"%.1f m/s%s, scene every %.0f ms",speed,turn?", turning":"",1000*scene);
        const auto r=check(title,all,w,o);
        if(speed) expect(r.blended>.5,"The body no longer moves between two poses");
    }
    Track run6;run6.speed=6.5f;
    for(float speed:{6.5f,14.f}) for(float turn:{0.f,.9f}) for(bool limbs:{true,false}) for(bool apart:{true,false}) if(apart || !limbs) {
        // His poses between those of the others, and without smoothing.
        Track w;w.speed=speed;w.turn=turn;
        Options o;o.apart=apart;o.limbs=limbs;
        char title[80];std::snprintf(title,sizeof title,"%.1f m/s%s%s%s",speed,turn?", turning":"",apart?", his own packets":"",limbs?"":", raw limbs");
        const auto r=check(title,all,w,o);
        expect(r.seated>r.pairs/2 && (limbs ? r.blended>.5 : !r.blended),"Smoothing his limbs decided about his place");
    }
    {
        // The same pictures without the list. The test has to see the gap.
        Options o;o.riders=false;
        const auto r=run(device1,context,all,run6,o);
        show("control, unbound parts left behind",r);
        expect(r.worst>.5,"The fixture can't see a separated weapon");
        o.riders=true;o.smooth=false;
        const auto off=run(device1,context,all,run6,o);
        show("setting off",off);
        expect(!off.seated && off.worst>.3,"Parts were moved with the setting off");
    }
    {
        Options o;o.exact=false;
        check("camera not confirmed",all,run6,o);
        o=Options{};o.packetsOn=false;
        check("no poses between scenes",all,run6,o);
    }
    {
        auto v=all;
        for(auto& t:v) if(t.name=="right axe" || t.name=="axe glow") t.swing=.4f; else if(t.name=="left axe" || t.name=="trail") t.swing=-.4f;
        Track w=run6;w.turn=.4f;
        // Look at both hands and the body. The reach of an arm changes
        // with the swing, so the limit here is what it moves by itself.
        check("attacking with two axes",v,w,{},.33);
    }
    {
        auto v=all;
        for(auto& t:v) if(t.name.find("axe")!=std::string::npos && t.mine) t.to=2.5;
        v.push_back({"greatsword",Kind::Rigid,true,false,{.4f,1,.3f},false,false,0,0,2.5});
        v.push_back({"greatsword glow",Kind::Columns,true,false,{.4f,1,.3f},true,false,0,0,2.5});
        check("weapon swap while running",v,run6,{});
        Track w;
        check("weapon swap while standing",v,w,{});
    }
    {
        auto v=all;
        v.push_back({"mount",Kind::Skin,true,true,{0,.6f,-1.1f},false,false,0,0,1.8});
        v.push_back({"saddle",Kind::Rigid,true,false,{0,1,-.6f},false,false,0,0,1.8});
        Track w;w.speed=14;w.start=2.4;
        Options o;o.scene=.2;o.ignore=2.8; // one stretch to see that it is his
        const auto r=check("mount",v,w,o);
        expect(r.listed.at("mount").first*5>r.listed.at("mount").second*3,"The mount was recognised too late");
    }
    {
        // A body and the coat streamed for it, on slow scenes.
        std::vector<Thing> v;
        for(auto t:all) {if(t.name=="body") t.group=1;v.push_back(t);}
        v.push_back({"coat",Kind::Cloth,true,true,{0,1,-.05f},false,false,0,0,0,1e9,0,1});
        Options o;o.scene=.3;Track w;w.speed=14;
        check("streamed coat, slow scenes",v,w,o);
    }
    for(float jump:{5.f,60.f}) {
        Track w=run6;w.jump=jump;w.jumpAt=2.5;
        check(jump<10?"blink over five metres":"teleport over sixty metres",all,w,{});
    }
    {
        // Another map. The list survives the loading screen but nothing
        // that stood there may.
        PlayerParts parts;
        check("before a map change",all,run6,{},.006,&parts);
        SurfaceMesh none;std::vector<Snapshot> empty,late;
        parts.update(good_render::Camera{},WalkAvatar{},empty,late,none,nullptr,true);
        auto v=all;
        for(auto& t:v) if(t.name=="crate") t.place={-.9f,.4f,.35f};
        Track w;w.speed=6.5f;
        check("after a map change",v,w,{},.006,&parts,20);
    }
    {
        // Things right next to him when he starts to run.
        auto v=all;
        v.push_back({"anvil",Kind::Rigid,false,false,{-.6f,.4f,.8f},false,false,1});
        Track w=run6;
        check("starting beside an anvil",v,w,{});
    }
    for(double latency:{.05,.08,.1}) for(float turn:{0.f,.9f}) for(bool limbs:{true,false}) {
        const auto r=handover(device1,context,latency,turn,limbs);
        char title[80];std::snprintf(title,sizeof title,"scenes read in %.0f ms%s%s",1000*latency,turn?", turning":"",limbs?"":", raw limbs");
        std::printf("%-42s from the body: sword %.4f, sleeve %.4f, cape %.4f, skirt %.4f m, cloth bent %.4f m, body from the seat %.4f m."
                    " Of %u pairs %u took an early pose, %u a scene's own, %u kept one across a scene, %u between poses\n",
                    title,r.gap[0],r.gap[1],r.gap[2],r.gap[3],r.bent,r.seat,r.pairs,r.ahead,r.own,r.crossed,r.between);
        expect(std::max({r.gap[0],r.gap[1],r.gap[2],r.gap[3],r.bent,r.seat})<.006,std::string(title)+": he came apart");
        expect(r.own>20 && (latency<.07 || r.ahead>20) && (limbs ? r.between>r.pairs/2 && (latency!=.08 || r.crossed>5) : !r.between),
               std::string(title)+": the packets did not take their ways");
    }
    for(double latency:{.05,.08,.1}) for(bool limbs:{true,false}) {
        const auto r=handover(device1,context,latency,0,limbs,true);
        std::printf("scenes read in %.0f ms, he draws his sword%s: sword %.4f, sleeve %.4f, cape %.4f, skirt %.4f m from the body, sword being put away %.4f m\n",
                    1000*latency,limbs?"":", raw limbs",r.gap[0],r.gap[1],r.gap[2],r.gap[3],r.stowed);
        expect(std::max({r.gap[0],r.gap[1],r.gap[2],r.gap[3]})<.006,"A sword just drawn was beside the hand");
    }
    // Its rows never go ahead, so it stands at an older pose until the whole
    // packet comes: that distance is not cured here. The rest of him must not
    // lose the way between two poses each time it catches up (7 parts a pair).
    for(const auto& [latency,limit]:{std::pair{.08,.045},std::pair{.1,.075},std::pair{.14,.215}}) {
        const auto r=handover(device1,context,latency,0,true,2);
        std::printf("scenes read in %.0f ms, one of two equal swords: sword %.4f, sleeve %.4f, cape %.4f, skirt %.4f m from the body, parts between poses %u of %u\n",
                    1000*latency,r.gap[0],r.gap[1],r.gap[2],r.gap[3],r.blended,7*r.pairs);
        expect(std::max({r.gap[1],r.gap[2],r.gap[3]})<.006 && r.gap[0]<limit,"One of two equal swords took him apart");
        expect(r.blended*100>=88u*7*r.pairs,"An equal sword catching up took the way between two poses from all of him");
    }
    // A game the eyes leave little of the card: 10, 6, 4 and 3 frames a second.
    // He glides from pose to pose for as long as the game takes for the next,
    // up to 260 ms. Before, every way was played in at most 100 ms and he
    // stood for the rest.
    for(double slow:{1.,3.,5.,7.5,9.}) {
        Handover r[2];
        for(int wide=0;wide<2;++wide) {
            LiveSwitch::set("long-glide",wide!=0);
            r[wide]=handover(device1,context,slow>1?.25:.08,0,true,0,slow);
        }
        const auto age=[](const scenery::ShownEvidence& m){return m.age/std::max(1u,m.pairs);};
        const auto &was=r[0].shown,&m=r[1].shown;
        std::printf("game at %4.1f frames a second: pictures without motion %u of %u (before %u), shown at an age of %.0f ms (before %.0f), newest pose %.0f ms,"
                    " speed deviation %.2f (before %.2f), parts between poses %u of %u (before %u)."
                    " From the body: sword %.4f, sleeve %.4f, cape %.4f, skirt %.4f m, cloth bent %.4f m\n",
                    1/(.0345*slow),m.repeated,m.steps,was.repeated,age(m),age(was),m.newest/std::max(1u,m.pairs),m.deviation(),was.deviation(),
                    r[1].blended,7*r[1].pairs,r[0].blended,r[1].gap[0],r[1].gap[1],r[1].gap[2],r[1].gap[3],r[1].bent);
        for(const auto& x:r) expect(std::max({x.gap[0],x.gap[1],x.gap[2],x.gap[3],x.bent})<.006,"A slow game took him apart");
        // At the game's usual rate nothing changes.
        if(slow==1) expect(m.repeated==was.repeated && std::abs(age(m)-age(was))<1 && r[0].blended==r[1].blended,"The longer glide changed him at the usual rate");
        if(slow==5) {
            expect(was.repeated*10>was.steps*3,"The fixture can't see him stand between two poses");
            expect(m.repeated*10<m.steps,"He stood between two poses of a slow game");
            expect(m.deviation()<.5f*was.deviation(),"He did not move more evenly");
        }
        // Poses more than 260 ms apart are not joined, with or without.
        expect(m.repeated<=was.repeated,"The longer glide made him stand more often");
        if(slow!=5) continue;
        // While he turns every part goes straight from one pose to the next,
        // a little inside the arc. The longer glide must not add to that.
        double off[2]{};
        for(int wide=0;wide<2;++wide) for(float turn:{.9f,2.f}) {
            LiveSwitch::set("long-glide",wide!=0);
            const auto x=handover(device1,context,.25,turn,true,0,slow);
            off[wide]=std::max({off[wide],x.gap[0],x.gap[1],x.gap[2],x.gap[3]});
        }
        std::printf("    the same while he turns at 0.9 and 2 rad/s: a part at most %.4f m from its distance to the body (before %.4f)\n",off[1],off[0]);
        expect(off[1]<off[0]+.002,"The longer glide took him apart in a turn");
    }
    LiveSwitch::set("long-glide",longGlide);
    for(const auto& [second,third]:{std::pair{1.26,1.28},std::pair{1.36,1.40}}) {
        const auto before=twoUnread(context,second,third,false),now=twoUnread(context,second,third,true);
        std::printf("two unread scenes come up %.0f and %.0f ms after his pose: he went back %.0f ms, %.0f ms if the pose is kept for the middle scene only\n",
                    1000*(second-1.2),1000*(third-1.2),now.back,before.back);
        expect(before.ahead && now.ahead,"The pose of an unread scene did not reach the display");
        expect(before.back>=30,"The fixture can't see a step back");
        expect(now.back==0 && now.bound,"He stepped back when the second unread scene came up");
    }
    crowd();
    std::puts("PASS: one place for body, weapons, clothes and mount. Crates, people and their gear stay.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
