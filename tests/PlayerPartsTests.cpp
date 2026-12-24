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
}
int main() try {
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
    crowd();
    std::puts("PASS: one place for body, weapons, clothes and mount. Crates, people and their gear stay.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
