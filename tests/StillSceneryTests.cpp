// The store of still scenery outside the game's picture, on a software
// device. Every picture is compared with one that draws the real scene.
#include "NativeStereo.h"
#include <cstdio>
#include <functional>
#include <string>

namespace {
using namespace vr;
using scenery::Point;
using Microsoft::WRL::ComPtr;
constexpr UINT extent=192;
constexpr uint32_t red=0xff0000ff,green=0xff00ff00,blue=0xffff0000;
constexpr float pi=3.141592654f;
constexpr uint64_t tick=90;
void expect(bool ok,const char* why) {
    if(!ok) throw std::runtime_error(why);
}
std::vector<uint8_t> compile(const char* text,const char* target) {
    ComPtr<ID3DBlob> code;
    expect(SUCCEEDED(D3DCompile(text,std::strlen(text),nullptr,nullptr,nullptr,"main",target,0,0,&code,nullptr)),"Shader");
    const auto* p=static_cast<const uint8_t*>(code->GetBufferPointer());
    return {p,p+code->GetBufferSize()};
}
struct Picture {std::vector<uint32_t> color,depth;};
struct Device {
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> c;
    ComPtr<ID3D11Texture2D> color;
    ComPtr<ID3D11RenderTargetView> target;
    Device() {
        expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c)),
               "Software device");
        D3D11_TEXTURE2D_DESC t{};
        t.Width=t.Height=extent;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
        t.Format=DXGI_FORMAT_R8G8B8A8_UNORM;t.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&color)) &&
               SUCCEEDED(d->CreateRenderTargetView(color.Get(),nullptr,&target)),"Target");
    }
    void finish() {
        const D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> done;
        expect(SUCCEEDED(d->CreateQuery(&q,&done)),"Event");
        c->End(done.Get());
        BOOL ready{};
        for(const auto end=GetTickCount64()+3000;c->GetData(done.Get(),&ready,sizeof ready,0)==S_FALSE;Sleep(0))
            expect(GetTickCount64()<end,"Software device stuck");
    }
    std::vector<uint32_t> read(ID3D11Resource* from,DXGI_FORMAT format) {
        D3D11_TEXTURE2D_DESC t{};
        t.Width=t.Height=extent;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
        t.Format=format;t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> copy;
        expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&copy)),"Staging");
        c->CopyResource(copy.Get(),from);
        D3D11_MAPPED_SUBRESOURCE m{};
        expect(SUCCEEDED(c->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)),"Map");
        std::vector<uint32_t> out(size_t(extent)*extent);
        for(UINT y=0;y<extent;++y) std::memcpy(out.data()+size_t(y)*extent,
            static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,extent*4);
        c->Unmap(copy.Get(),0);
        return out;
    }
    Picture image(NativeStereo& scene,const Eye& eye,bool history=true) {
        scene.drawEye(c.Get(),target.Get(),extent,extent,eye,false,history,nullptr);
        ComPtr<ID3D11Resource> z;
        scene.depthView()->GetResource(&z);
        return {read(color.Get(),DXGI_FORMAT_R8G8B8A8_UNORM),read(z.Get(),DXGI_FORMAT_R32_TYPELESS)};
    }
};
size_t pixels(const Picture& p,uint32_t color) {return size_t(std::count(p.color.begin(),p.color.end(),color));}
Eye wide(unsigned side) {
    Eye e;
    e.position[0]=side?.032f:-.032f;
    e.left=e.down=-1.75f;e.right=e.up=1.75f;
    return e;
}
// Unit panels that face the middle of a ring around the player. Baked ones
// carry world coordinates, the others have their own placement.
struct Panel {
    float yaw{},distance{10};
    uint32_t color{red};
    unsigned rows{4};
    bool baked{true},drawn{true},exists{true};
    float half{.5f};
};
struct World {
    const ClipSource clip=ClipSource::perspective({1,1},1,.1f,100);
    std::shared_ptr<Program> vs=std::make_shared<Program>();
    std::shared_ptr<Material> material=std::make_shared<Material>();
    Point feet{30,0,70};
    std::vector<Panel> panels;
    unsigned padding{};
    World() {
        vs->code=compile(R"(
            cbuffer Camera:register(b0) {float4 first[4],world[4],view[4];row_major float4x4 wvp;float4 tint;};
            struct V {float4 pos:SV_Position;float4 color:TEXCOORD0;};
            V main(float3 p:POSITION) {V o;float4 q=float4(p,1);q=float4(dot(q,world[0]),dot(q,world[1]),dot(q,world[2]),1);o.pos=mul(q,wvp);o.color=tint;return o;})","vs_5_0");
        material->program=std::make_shared<PixelProgram>();
        material->program->code=compile(R"(
            Texture2D<float4> tex:register(t0);
            float4 main(float4 pos:SV_Position,float4 color:TEXCOORD0):SV_Target {return color*tex.Load(int3(0,0,0));})","ps_5_0");
        material->program->textures=1;material->program->fixedCoverage=true;
        auto& white=*(material->textures[0]=std::make_shared<TransientImage>());
        white.w=white.h=1;white.pitch=4;white.format=DXGI_FORMAT_R8G8B8A8_UNORM;white.pixels.assign(4,255);
    }
    good_render::Camera camera(float degrees,float x=0,float z=0) const {
        good_render::Camera c{};
        const float a=degrees*pi/180;
        c.front[0]=std::sin(a);c.front[2]=std::cos(a);c.up[1]=1;
        c.position[0]=feet.x+x;c.position[1]=2;c.position[2]=feet.z+z;
        c.aspect=1;c.fov=pi/2;
        return c;
    }
    WalkAvatar avatar() const {return {{feet.x,feet.y,feet.z},true};}
    Snapshot draw(const Panel& p,const good_render::Camera& c) const {
        Snapshot s;
        s.vs=vs;s.material=material;s.stride=12;
        s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0}};
        const float a=p.yaw*pi/180;
        const Point at{feet.x+p.distance*std::sin(a),2,feet.z+p.distance*std::cos(a)};
        std::vector<float> v;
        for(unsigned j=0;j<=p.rows;++j) for(float side:{-p.half,p.half}) {
            Point q{side*std::cos(a),2.f*p.half*j/p.rows-p.half,-side*std::sin(a)};
            if(p.baked) q=q+at;
            v.insert(v.end(),{q.x,q.y,q.z});
        }
        v.resize(v.size()+padding);
        s.vb.resize(v.size()*4);std::memcpy(s.vb.data(),v.data(),s.vb.size());
        for(unsigned j=0;j<p.rows;++j) for(unsigned k:{0u,2u,1u,1u,2u,3u}) s.indices.push_back(j*2+k);
        const auto view=scenery::Rigid::from(c);
        const Point t=p.baked?Point{}:at,o=t-view.p,w=Point{}-view.p;
        const Point axis[]{view.x,view.y,view.z};
        float cb[68]{};
        const float x[]{view.x.x,view.x.y,view.x.z,view.x.dot(w)},y[]{view.y.x,view.y.y,view.y.z,view.y.dot(w)},
                    z[]{view.z.x,view.z.y,view.z.z,view.z.dot(w)};
        for(unsigned i=0;i<4;++i) {
            cb[48+i*4]=x[i];cb[49+i*4]=y[i];cb[50+i*4]=z[i]*clip.zScale+(i==3?clip.zBias:0);cb[51+i*4]=z[i];
            cb[i*5]=1;
        }
        for(unsigned i=0;i<4;++i) cb[16+i*5]=1;
        cb[19]=t.x;cb[23]=t.y;cb[27]=t.z;
        for(unsigned i=0;i<3;++i) {
            cb[32+i*4]=axis[i].x;cb[33+i*4]=axis[i].y;cb[34+i*4]=axis[i].z;cb[35+i*4]=axis[i].dot(o);
        }
        cb[47]=1;
        for(unsigned i=0;i<4;++i) cb[64+i]=float((p.color>>(8*i))&255)/255;
        s.cb.resize(sizeof(cb)+48);std::memcpy(s.cb.data(),cb,sizeof cb);
        return s;
    }
    static bool sees(const Panel& p,float degrees) {
        float d=std::fmod(p.yaw-degrees+540.f,360.f)-180.f;
        return std::abs(d)<45+std::atan(p.half/p.distance)*180/pi;
    }
};
// Drives the production classifier and renderer like the XR thread does.
struct Run {
    Device& gpu;
    World& world;
    const bool keep;
    scenery::MotionHistory motion;
    std::unique_ptr<NativeStereo> live;
    good_render::Camera previous{};
    uint64_t time=1000,shown{};
    unsigned sequence{};
    scenery::StillLimits limit;
    Run(Device& device,World& w,bool on):gpu(device),world(w),keep(on) {}
    void scene(const good_render::Camera& c,float degrees,bool cleared=false) {
        time+=tick;
        std::vector<Snapshot> draws;
        SurfaceMesh mesh;
        for(const auto& p:world.panels) if(p.exists && p.drawn && World::sees(p,degrees)) {
            mesh.parts.push_back({unsigned(draws.size()),world.clip});
            draws.push_back(world.draw(p,c));
        }
        scenery::Fringe fringe;
        fringe.motion=motion.update(c,world.avatar(),draws,mesh,++sequence,time);
        auto next=std::make_unique<NativeStereo>();
        next->keepStill=keep;next->stillLimits=limit;
        if(live) live->handOffCache(*next);
        next->init(gpu.d.Get(),draws,mesh,{},true,nullptr,{},nullptr,nullptr,std::move(fringe));
        expect(next->count()==draws.size(),"Fixture draw rejected");
        if(live && !cleared) next->rollAngles(*live,previous,shown,c,time,world.avatar(),world.avatar());
        live=std::move(next);previous=c;shown=time;
        pair();
    }
    void pair(uint64_t later=4) {
        live->beginPair(shown+later);
        live->measureHistory(gpu.c.Get());
        gpu.finish(); // a headset frame takes longer than this
    }
    void turn(float from,float to,float step=3) {
        const unsigned n=unsigned(std::ceil(std::abs(to-from)/step));
        for(unsigned i=1;i<=n;++i) {const float a=from+(to-from)*i/n;scene(world.camera(a,.02f*(i&1)),a);}
    }
    void hold(float a,uint64_t ms) {
        for(const auto end=time+ms;time<end;) scene(world.camera(a,.02f*(sequence&1)),a);
    }
    Picture actual(unsigned side) {return gpu.image(*live,wide(side));}
    // The same moment with every existing panel drawn by the game.
    Picture truth(unsigned side,const std::function<bool(const Panel&)>& include) {
        std::vector<Snapshot> draws;
        SurfaceMesh mesh;
        for(const auto& p:world.panels) if(p.exists && include(p)) {
            mesh.parts.push_back({unsigned(draws.size()),world.clip});
            draws.push_back(world.draw(p,previous));
        }
        NativeStereo all;
        all.init(gpu.d.Get(),draws,mesh);
        return gpu.image(all,wide(side));
    }
};
// Rounding differs through a second camera transform. Allow a pixel along
// a silhouette and two millimetres at ten metres, nothing else.
void same(const Picture& a,const Picture& b,const char* why) {
    unsigned color=0,depth=0;
    float worst=0;
    for(size_t i=0;i<a.color.size();++i) {
        color+=a.color[i]!=b.color[i];
        float x,y;
        std::memcpy(&x,&a.depth[i],4);std::memcpy(&y,&b.depth[i],4);
        if(a.color[i]==b.color[i] && std::max(x,y)>0) {
            const float off=std::abs(x-y)/std::max(x,y);
            worst=std::max(worst,off);
            depth+=off>.0002f;
        }
    }
    if(color>8 || depth) {std::printf("Color %u, depth %u, worst %g\n",color,depth,worst);expect(false,why);}
}
// Look left until the wide view is saved, then right. The red panel is seen
// only on the way, too close to that view for another wide one.
void approach(Run& run,uint64_t ms=2700) {
    run.hold(-15,600);
    run.turn(-15,12);
    run.hold(12,540);
    run.turn(12,-15);
    run.hold(-15,ms);
}
std::vector<Panel> ring() {
    return {{-40,10,green,5},{-10,10,blue,6},{15,12,green,7},{42,10,red,8}};
}
void coverage(Device& gpu,bool baked) {
    for(bool keep:{false,true}) {
        World w;
        w.panels=ring();
        for(auto& p:w.panels) p.baked=baked;
        Run run(gpu,w,keep);
        approach(run);
        for(unsigned side=0;side<2;++side) {
            const auto a=run.actual(side);
            expect((pixels(a,red)>20)==keep,keep?"Kept panel missing after a turn":"Narrow history unexpectedly lasted");
            if(keep) same(a,run.truth(side,[](const Panel&){return true;}),"Kept panel differs from the real one");
        }
        const auto& still=run.live->stillScenery();
        expect(keep?still.calls()==1 && still.shelves().size()==1:still.empty(),"Wrong amount kept");
        if(!keep) continue;
        // Turned further, neither eye can see it. Nothing is submitted.
        run.turn(-15,-40);
        for(unsigned side=0;side<2;++side) {
            expect(!pixels(run.actual(side),red),"Panel outside the eye drawn");
            expect(run.live->submission().outside>=1,"No test against the eye frustum");
        }
        run.turn(-40,-15);
        expect(pixels(run.actual(0),red)>20,"Panel lost after leaving the eye");
        // A stall must not stretch the limit of twelve seconds.
        run.pair(12000);
        expect(!pixels(run.actual(0),red),"Repeating a pair extended the time limit");
        run.pair();
        expect(pixels(run.actual(0),red)>20,"Fresh time did not show it again");
        run.hold(-15,12000);
        expect(!pixels(run.actual(0),red) && run.live->stillScenery().empty(),"Outlived the twelve seconds");
    }
}
void changes(Device& gpu) {
    enum What {Moved,Detail,Destroyed,DestroyedPlaced,Returned,NewMap,Teleport,Off};
    for(int what=Moved;what<=Off;++what) {
        World w;
        w.panels=ring();
        const bool placed=what==Detail || what==DestroyedPlaced;
        for(auto& p:w.panels) p.baked=!placed;
        Run run(gpu,w,true);
        approach(run,900);
        expect(pixels(run.actual(0),red)>20 && run.live->stillScenery().calls()==1,"Setup");
        auto& post=w.panels.back();
        const auto none=[&](const char* why) {
            for(unsigned side=0;side<2;++side) {
                const auto a=run.actual(side);
                same(a,run.truth(side,[&](const Panel& p){return World::sees(p,-15) || &p!=&post;}),why);
            }
        };
        if(what==Moved) {
            // The same shape stands somewhere else, now inside the picture.
            post.yaw=0;post.baked=false;
            run.scene(w.camera(-15),-15);
            expect(pixels(run.actual(0),red)>20,"Moved panel missing at its new place");
            expect(run.live->stillScenery().empty(),"Old copy of a moved panel kept");
            none("Moved panel drawn twice");
        } else if(what==Detail) {
            // Another level of detail at the same placement, wide enough to
            // reach into the picture.
            post.half=4.5f;post.rows=11;post.color=green;
            run.scene(w.camera(-15),-15);
            run.scene(w.camera(-15,.02f),-15);
            expect(run.live->stillScenery().empty(),"Old level of detail kept");
            for(unsigned side=0;side<2;++side) expect(!pixels(run.actual(side),red),"Two levels of detail at once");
        } else if(what==Destroyed || what==DestroyedPlaced) {
            // The red panel is gone. Nobody can tell until the game looks
            // where it stood.
            post.exists=false;
            run.turn(-15,12);
            run.pair();
            for(unsigned side=0;side<2;++side) expect(!pixels(run.actual(side),red),"Destroyed panel in plain view");
            run.turn(12,-15);
            for(unsigned side=0;side<2;++side) expect(!pixels(run.actual(side),red),"Destroyed panel came back");
            expect(run.live->stillScenery().empty(),"Destroyed panel kept");
        } else if(what==Returned) {
            run.turn(-15,12);
            expect(run.live->stillScenery().calls()==1,"Panels on the other side not kept");
            for(unsigned side=0;side<2;++side)
                same(run.actual(side),run.truth(side,[](const Panel&){return true;}),"Returned panel");
            expect(pixels(run.actual(0),red)>20,"Returned panel missing");
        } else if(what==NewMap) {
            run.motion.reset();
            run.scene(w.camera(-15),-15);
            expect(run.live->stillScenery().empty() && !run.live->rollingDraws(),"Scenery of the last map kept");
            none("Old map visible");
        } else if(what==Teleport) {
            w.feet=w.feet+Point{60,0,0};
            run.scene(w.camera(-15),-15);
            expect(run.live->stillScenery().empty(),"Scenery kept across a teleport");
        } else {
            NativeStereo off;
            std::vector<Snapshot> draws{w.draw(w.panels[1],run.previous)};
            SurfaceMesh mesh;mesh.parts={{0,w.clip}};
            off.init(gpu.d.Get(),draws,mesh);
            off.rollAngles(*run.live,run.previous,run.shown,run.previous,run.shown+tick,w.avatar(),w.avatar());
            expect(off.stillScenery().empty(),"Setting off kept the store");
        }
    }
}
// A wall comes between the game's camera and a yellow panel, and the game stops
// drawing the panel, though its place lies in the middle of the picture. An eye
// three metres to the side looks past the wall. Later the wall goes and the panel
// with it: then the game sees that its place is empty.
void behindWall(Device& gpu) {
    for(bool on:{false,true}) {
        LiveSwitch::set("hidden-scenery",on);
        World w;
        w.panels=ring();
        constexpr uint32_t yellow=0xff00ffff;
        w.panels.push_back({10,10,yellow,9});
        w.panels.push_back({10,4,blue,3,true,true,false,1.5f});
        auto& post=w.panels[4];
        auto& wall=w.panels[5];
        Run run(gpu,w,true);
        Eye aside=wide(0);aside.position[0]=3;
        // As the headset thread does it: the scene from the game's place first.
        auto view=[&](const Eye& eye) {
            Eye source;source.left=source.down=-1;source.right=source.up=1;
            run.live->drawReference(gpu.c.Get(),gpu.target.Get(),extent,extent,source,nullptr);
            run.live->keepPrimaryDepth(Lens{1,1});
            return gpu.image(*run.live,eye);
        };
        run.hold(0,600);run.turn(0,9);run.turn(9,0);
        const auto before=pixels(view(aside),yellow);
        post.drawn=false;wall.exists=true;
        run.hold(0,900);
        const auto hidden=pixels(view(aside),yellow);
        const auto count=run.live->stillScenery().calls();
        // Straight ahead the wall must still cover it.
        const auto ahead=pixels(view(wide(0)),yellow);
        post.exists=false;wall.exists=false;
        run.hold(0,400);
        const auto gone=pixels(view(aside),yellow);
        std::printf("Behind a wall, hidden-scenery %d: %zu pixels, %zu when the game left it out, %zu ahead, %zu when it was taken away. Kept %zu.\n",
                    int(on),before,hidden,ahead,gone,count);
        expect(before>20,"The eye does not see the panel to begin with");
        expect(on?hidden+3>=before && hidden<=before+3:!hidden,on?"A panel behind a wall went missing":"The test does not show the fault");
        expect(!ahead,"A hidden panel shines through the wall");
        expect(!gone,"A panel that was taken away is still there");
    }
}
// Many panels leave the picture. The store must stay below each limit, drop
// the oldest first and release what it no longer needs.
void limits(Device& gpu) {
    World w;
    for(unsigned i=0;i<60;++i) w.panels.push_back({-60+2.f*i,14+.02f*i,i%2?green:blue,4+i,true,true,true,.1f});
    w.padding=60000; // 240 KB for each mesh of which 1 KB is used
    Run run(gpu,w,true);
    run.hold(-15,600);
    run.turn(-15,12);run.hold(12,540);
    const auto before=run.live->primaryBytes();
    run.turn(12,-15);run.hold(-15,900);
    const auto& still=run.live->stillScenery();
    size_t calls=0;
    uint64_t indices=0;
    for(const auto& s:still.shelves()) for(const auto& d:s.draws) {++calls;indices+=d.count;}
    expect(calls>8 && calls==still.calls() && indices==still.indices(),"Store miscounts its surfaces");
    std::printf("Kept %zu surfaces, %zu KiB of a %zu KiB scene.\n",calls,still.bytes()>>10,before>>10);
    expect(still.bytes()<calls*20000,"Whole vertex pages kept for a few vertices");
    for(unsigned side=0;side<2;++side)
        same(run.actual(side),run.truth(side,[](const Panel& p){return p.yaw>-61 && p.yaw<59;}),"Compacted panels differ");
    for(unsigned test=0;test<4;++test) {
        scenery::StillLimits tight;
        if(test==0) tight.calls=5;
        if(test==1) tight.indices=1200;
        if(test==2) tight.bytes=500000; // two new surfaces before their vertices are copied out
        if(test==3) tight.shelves=2;
        Run bounded(gpu,w,true);
        bounded.limit=tight;
        unsigned evicted=0;
        const auto check=[&] {
            const auto& s=bounded.live->stillScenery();
            expect(s.calls()<=tight.calls && s.indices()<=tight.indices && s.bytes()<=tight.bytes &&
                   s.shelves().size()<=tight.shelves,"Store exceeds a limit");
            evicted+=s.report.evicted;
        };
        bounded.hold(-15,600);bounded.turn(-15,12);bounded.hold(12,540);
        for(float a=9;a>=-15;a-=3) {bounded.scene(w.camera(a),a);check();}
        std::printf("Limit %u: dropped %u, kept %zu, %zu KiB.\n",test,evicted,bounded.live->stillScenery().calls(),
                    bounded.live->stillScenery().bytes()>>10);
        expect(evicted>0 && !bounded.live->stillScenery().empty(),"Limit had no effect or emptied the store");
        // What left last is the most likely to be in an eye.
        float nearest=90;
        for(const auto& f:bounded.live->stillScenery().shelves()) nearest=std::min(nearest,float(bounded.shown-f.time));
        expect(nearest<=float(2*tick),"Dropped the newest panels first");
    }
    // Everything returns. Nothing may stay referenced.
    run.turn(-15,12);
    w.panels.erase(std::remove_if(w.panels.begin(),w.panels.end(),[](const Panel& p){return p.yaw<0;}),w.panels.end());
    run.motion.reset();
    run.scene(w.camera(12),12);
    expect(run.live->stillScenery().empty() && !run.live->stillScenery().bytes() && !run.live->stillScenery().resourcesHeld(),
           "Empty store still holds memory");
}
}
int main() try {
    Device gpu;
    coverage(gpu,true);
    coverage(gpu,false);
    LiveSwitch::set("hidden-scenery",false);
    changes(gpu);
    behindWall(gpu);
    limits(gpu);
    std::puts("PASS: still scenery stays while it is out of the picture, and only then.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
