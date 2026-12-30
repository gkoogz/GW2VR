// Offscreen comparison of the normal private D3D11 renderer with the
// same retained meshes, after their source bounds are known. No game or XR.
#define GW2VR_TEST_VISIBILITY
#include "NativeStereo.h"
#include <chrono>
#include <cstdio>
#include <numeric>
#include <random>
#include <string>

namespace {
using namespace vr;
using Microsoft::WRL::ComPtr;
using Clock=std::chrono::steady_clock;
constexpr float pi=3.141592654f;
constexpr uint32_t red=0xff0000ff,green=0xff00ff00,blue=0xffff0000;
constexpr CameraDelta identity{{1,0,0,0,1,0,0,0,1},{}};
constexpr ClipSource clip{{1.25f,.7f},40,1,-4};
void expect(bool ok,const char* why) {
    if(!ok) throw std::runtime_error(why);
}
std::vector<uint8_t> data(const void* first,size_t size) {
    auto p=static_cast<const uint8_t*>(first);
    return {p,p+size};
}
std::vector<uint8_t> compile(const char* text,const char* target) {
    ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(text,std::strlen(text),nullptr,nullptr,nullptr,"main",target,
                         D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors)))
        throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Shader compilation");
    return data(code->GetBufferPointer(),code->GetBufferSize());
}
struct Position {float x,y,z;};
struct Picture {
    std::vector<uint32_t> color,depth;
    bool operator==(const Picture& b) const {return color==b.color && depth==b.depth;}
    bool includes(uint32_t colorValue) const {
        return std::find(color.begin(),color.end(),colorValue)!=color.end();
    }
};
struct Device {
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> c;
    ComPtr<ID3D11Texture2D> color,readColor,readDepth;
    ComPtr<ID3D11RenderTargetView> target;
    UINT w,h;
    explicit Device(bool gpu=false,UINT width=268,UINT height=240):w(width),h(height) {
        auto driver=gpu?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP;
        auto hr=D3D11CreateDevice(nullptr,driver,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c);
        expect(SUCCEEDED(hr),"Offscreen device");
        D3D11_TEXTURE2D_DESC t{};
        t.Width=w;t.Height=h;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
        t.Format=DXGI_FORMAT_R8G8B8A8_UNORM;t.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&color)) &&
               SUCCEEDED(d->CreateRenderTargetView(color.Get(),nullptr,&target)),"Target");
        t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;t.BindFlags=0;
        expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&readColor)),"Color staging");
        t.Format=DXGI_FORMAT_R32_TYPELESS;
        expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&readDepth)),"Depth staging");
    }
    void read(ID3D11Texture2D* src,std::vector<uint32_t>& dst) {
        D3D11_MAPPED_SUBRESOURCE m{};
        dst.resize(size_t(w)*h);
        expect(SUCCEEDED(c->Map(src,0,D3D11_MAP_READ,0,&m)),"Copy after test draw");
        for(unsigned y=0;y<h;++y) std::memcpy(dst.data()+size_t(y)*w,
            static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,w*4);
        c->Unmap(src,0);
    }
    void render(NativeStereo& scene,const Eye& e,float smallest=0) {
        scene.drawEye(c.Get(),target.Get(),w,h,e,false,true,nullptr,{},nullptr,keptLimit(smallest));
    }
    Picture image(NativeStereo& scene,const Eye& e,float smallest=0) {
        render(scene,e,smallest);
        return readPicture(scene);
    }
    Picture readPicture(NativeStereo& scene) {
        Picture p;
        ComPtr<ID3D11Resource> z;
        scene.depthView()->GetResource(&z);
        c->CopyResource(readDepth.Get(),z.Get());
        c->CopyResource(readColor.Get(),color.Get());
        read(readColor.Get(),p.color);read(readDepth.Get(),p.depth);
        return p;
    }
};

// Deliberately different constants per draw. Vary the actual VS outputs
// independently of the object pivot. A position-only CPU guess loses faces.
struct Fixture {
    std::shared_ptr<Program> plain,instances;
    std::shared_ptr<Material> material;
    Fixture() {
        plain=std::make_shared<Program>();instances=std::make_shared<Program>();
        const std::string vertex=R"(
            cbuffer Camera:register(b0) {float4 base,tint,shape;};
            struct V {float4 pos:SV_Position;float4 color:TEXCOORD0;};
            V main(float3 p:POSITION
            #ifdef INSTANCED
                ,float3 t:TEXCOORD1
            #endif
            ) {
                V v;
                p=base.xyz+p*shape.xyz;
                #ifdef INSTANCED
                    p+=t;
                #endif
                float w=40*p.z;
                v.pos=float4(p.x*32,p.y*(40/.7),w-4*shape.w,w);
                v.color=tint;
                return v;
            }
        )";
        plain->code=compile(vertex.c_str(),"vs_5_0");
        instances->code=compile(("#define INSTANCED\n"+vertex).c_str(),"vs_5_0");
        material=std::make_shared<Material>();
        material->program=std::make_shared<PixelProgram>();
        material->program->code=compile(R"(
            Texture2D<float4> tex:register(t0);
            float4 main(float4 pos:SV_Position,float4 color:TEXCOORD0):SV_Target {
                return color*tex.Load(int3(0,0,0));
            }
        )","ps_5_0");
        material->program->textures=1;
        material->program->fixedCoverage=true;
        auto& white=*(material->textures[0]=std::make_shared<TransientImage>());
        white.w=white.h=1;white.pitch=4;white.format=DXGI_FORMAT_R8G8B8A8_UNORM;
        white.pixels.assign(4,255);
    }
    Snapshot panel(Position t,float sx,float sy,uint32_t color=red,unsigned tiles=4,
                   std::vector<Position> offsets={},float h=1.f) const {
        Snapshot s;
        s.vs=offsets.empty()?plain:instances;
        s.material=material;
        s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,0}};
        if(!offsets.empty()) {
            s.layout.push_back({"TEXCOORD",1,DXGI_FORMAT_R32G32B32_FLOAT,0,1,1});
            s.instances=data(offsets.data(),offsets.size()*sizeof(Position));
            s.instanceCount=unsigned(offsets.size());
            s.instanceStride=sizeof(Position);
        }
        const float cb[]{t.x,t.y,t.z,0,float(color&255)/255,float((color>>8)&255)/255,
                         float((color>>16)&255)/255,1,sx,sy,1,h};
        s.cb=data(cb,sizeof(cb));
        std::vector<Position> vertices;
        for(unsigned y=0;y<=tiles;++y) for(unsigned x=0;x<=tiles;++x)
            vertices.push_back({2.f*x/tiles-1,1-2.f*y/tiles,0});
        s.stride=sizeof(Position);s.vb=data(vertices.data(),vertices.size()*s.stride);
        for(unsigned y=0;y<tiles;++y) for(unsigned x=0;x<tiles;++x) {
            unsigned a=y*(tiles+1)+x,b=a+tiles+1;
            s.indices.insert(s.indices.end(),{a,a+1,b,b,a+1,b+1});
        }
        return s;
    }
};
void init(Device& gpu,NativeStereo& native,const std::vector<Snapshot>& batch,bool pack=true) {
    SurfaceMesh shape;
    for(unsigned i=0;i<batch.size();++i) shape.parts.push_back({i,clip});
    native.init(gpu.d.Get(),batch,shape,{},pack);
    expect(native.count()==batch.size(),"Fixture input rejected");
}
void append(Device& gpu,NativeStereo& native,const std::vector<Snapshot>& batch,
            const CameraDelta& delta=identity,bool pack=true) {
    NativeStereo side;
    init(gpu,side,batch,pack);
    expect(native.append(std::move(side),delta),"Retained view");
}
Eye view(float degrees,unsigned side=0,float pitch=0) {
    const float a=degrees*pi/360,b=pitch*pi/360;
    Eye e;
    e.orientation[0]=std::cos(a)*std::sin(b);e.orientation[1]=std::sin(a)*std::cos(b);
    e.orientation[2]=-std::sin(a)*std::sin(b);e.orientation[3]=std::cos(a)*std::cos(b);
    e.position[0]=side?.032f:-.032f;
    e.left=std::tan(side?-.8824856f:-1.0402918f);
    e.right=std::tan(side?1.0306913f:.8705933f);
    e.up=std::tan(side?.8659626f:.8608321f);
    e.down=std::tan(side?-1.0451843f:-1.0497496f);
    return e;
}
void replay(Device& gpu,const Fixture& f,bool pack,bool hardware) {
    const std::vector<Snapshot> front{f.panel({0,-.5f,2},.31f,.5f,blue)};
    const std::vector<Snapshot> history{
        f.panel({0,0,-3},.8f,1,green,9),
        f.panel({-20,0,4},.8f,.5f,red,17),
        f.panel({0,1,5},2,.55f,green,37),
        f.panel({0,0,0},.85f,1,red,5,{{-8,0,-2},{.62f,.3f,3},{8,3,-2}}),
        f.panel({4.4f,0,2},.75f,.8f,blue,3),
        f.panel({0,0,-1},.5f,.5f,blue,3,{},0.f),
        f.panel({0,16,6},.65f,.75f,green,5,{},.54f),
        f.panel({-9,0,6},.8f,.8f,red,1)};
    CameraDelta delta{{0,0,1,0,1,0,-1,0,0},{.4f,.65f,.3f}};
    NativeStereo base,test;
    for(auto* scene:{&base,&test}) {
        init(gpu,*scene,front,pack);
        append(gpu,*scene,history,identity,pack);
        append(gpu,*scene,history,delta,pack);
    }
    base.ordinaryReplay=true;
    test.testSmallBounds=true;
    unsigned ready=0,skips=0,views=0;
    for(unsigned i=0;i<44;++i) {
        test.beginPair(100+i*10);
        test.measureHistory(gpu.c.Get());
        if(hardware) Sleep(45);
        for(unsigned side=0;side<2;++side) {
            Eye e=view(float(i*127%360),side,float(int(i*43%127)-63));
            e.position[1]=std::sin(i*.41f);
            e.position[2]=std::cos(i*.41f)*2;
            const auto old=gpu.image(base,e),current=gpu.image(test,e);
            expect(old==current,"Cached mesh clipping changed a color or depth sample");
            const auto& a=test.submission();
            expect(a.merged+a.outside==base.submission().merged && a.historyCandidates==history.size()*2,
                   "History draw accounting");
            expect(a.historyMeasured>=ready && a.historyMeasured<=14,"Lost survey progress or measured excluded mesh");
            if(i<3) expect(a.outside==0,"Culled prior to asynchronous result");
            ready=a.historyMeasured;
            skips+=a.outside;++views;
        }
    }
    std::printf("Retained meshes (%s) %u views, %u measured, %u skipped of %zu, %llu pixel pairs identical.\n",
                pack?"ranged":"plain",views,ready,skips,history.size()*2*views,
                static_cast<unsigned long long>(gpu.w)*gpu.h*views);
    expect(ready==14 && skips>views*3,"No significant culling");
    // A dynamic resolution level leaves out kept scenery that is small in
    // the eye (LevelCull.h). With a limit above every size: all that is
    // measured and lies in front of the eye, and nothing else.
    unsigned gone=0,without=0;
    const auto prior=keptLeftOut.load();
    for(unsigned i=0;i<8;++i) for(unsigned pass=0;pass<2;++pass) {
        const Eye e=view(float(i*45),i&1);
        gpu.image(base,e);gpu.image(test,e,pass?0.f:4.f);
        const auto& a=test.submission();
        expect(a.merged+a.outside+a.leftOut==base.submission().merged,"Small kept scenery accounting");
        (pass?without:gone)+=a.leftOut;
    }
    switches::levelSmall.set("level-small",false);
    gpu.image(test,view(0,0),4.f);
    expect(keptLeftOut.load()==prior+gone,"Batched culling count differs from the actual skipped draws");
    expect(gone && !without && !test.submission().leftOut,"A level's size limit for kept scenery does nothing, or cannot be switched off");
    switches::levelSmall.set("level-small",true);
    // Real limits through the real eye: a larger limit never leaves out
    // fewer, and between two of them lies a mesh that the smaller keeps.
    const float steps[]{.004f,.016f,.05f,.1f,.2f,.4f,.8f};
    unsigned swept[std::size(steps)]{},between=0;
    for(unsigned k=0;k<std::size(steps);++k) for(unsigned i=0;i<8;++i) {
        gpu.image(test,view(float(i*45),i&1),steps[k]);
        swept[k]+=test.submission().leftOut;
    }
    for(unsigned k=1;k<std::size(steps);++k) {
        expect(swept[k]>=swept[k-1] && swept[k]<=gone,"A larger limit left out less kept scenery");
        between+=swept[k]>swept[k-1];
    }
    expect(between>=2 && swept[0]<gone,"No kept mesh lies either side of a limit");
    std::printf("Kept scenery left out as small with a limit above every size: %u draws in 8 views; at %.1f to %.0f %% of the view: %u %u %u %u %u %u %u.\n",
                gone,100*steps[0],100*steps[6],swept[0],swept[1],swept[2],swept[3],swept[4],swept[5],swept[6]);
}
// The driver builds a survey program the first time it is drawn, inside the
// Flush of that pair. Scenery whose every mesh has a vertex program of its own
// must not bring them all in one packet. Same pictures, same bounds in the end.
void firstPrograms(Device& gpu,const Fixture& f,bool hardware) {
    constexpr unsigned kinds=6;
    const unsigned rounds=hardware?3:1;
    // A real driver remembers a program across runs. Give it new ones.
    unsigned salt=hardware?unsigned(GetTickCount64()%900000)+1000:7;
    double worst[2]{};
    unsigned most[2]{},total[2]{},measured[2]{};
    for(unsigned round=0;round<rounds;++round) for(unsigned way=0;way<2;++way) {
        scenery::HistoryBounds::firstUseBudget=way?1:48;
        const std::vector<Snapshot> front{f.panel({0,-.5f,2},.31f,.5f,blue)};
        std::vector<Snapshot> history;
        for(unsigned k=0;k<kinds;++k) {
            auto s=f.panel({-.9f+.36f*k,.1f*k,-3},.8f,1,k&1?green:red,9);
            const std::string source="#define VARIANT "+std::to_string(++salt)+R"(
                cbuffer Camera:register(b0) {float4 base,tint,shape;};
                struct V {float4 pos:SV_Position;float4 color:TEXCOORD0;};
                V main(float3 p:POSITION) {
                    V v;
                    p=base.xyz+p*shape.xyz;
                    float w=40*p.z;
                    v.pos=float4(p.x*32,p.y*(40/.7),w-4*shape.w,w);
                    v.color=tint*float4(1-(VARIANT%1024)*1e-5,1-(VARIANT/1024)*1e-5,1,1);
                    return v;
                }
            )";
            auto program=std::make_shared<Program>();
            program->code=compile(source.c_str(),"vs_5_0");
            s.vs=program;
            history.push_back(std::move(s));
        }
        NativeStereo base,test;
        for(auto* scene:{&base,&test}) {
            init(gpu,*scene,front);
            append(gpu,*scene,history);
        }
        base.ordinaryReplay=true;
        test.testSmallBounds=true;
        unsigned ready=0;
        for(unsigned i=0;i<36;++i) {
            test.beginPair(100+i*10);
            const auto start=std::chrono::steady_clock::now();
            test.measureHistory(gpu.c.Get());
            gpu.c->Flush();
            worst[way]=std::max(worst[way],std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
            if(hardware) Sleep(30);
            const Eye e=view(float(140+i*11%80),i&1);
            expect(gpu.image(base,e)==gpu.image(test,e),"Spreading the survey changed a color or depth sample");
            ready=test.submission().historyMeasured;
        }
        most[way]=std::max(most[way],test.surveyMostFirstUses());
        total[way]+=test.surveyFirstUses();
        measured[way]+=ready;
    }
    scenery::HistoryBounds::firstUseBudget=1;
    std::printf("Survey programs new to the driver (%s), %u rounds of %u: most in one packet %u before, %u now; all drawn %u / %u; measured in the last view %u / %u; worst survey hand-over %.2f ms before, %.2f ms now.\n",
                hardware?"real card":"WARP",rounds,kinds,most[0],most[1],total[0],total[1],measured[0],measured[1],worst[0],worst[1]);
    expect(most[0]>=3,"The fixture never brought several new survey programs in one packet");
    expect(most[1]==1,"More than one new survey program in one packet");
    expect(total[0]==total[1] && total[1]>=3*rounds,"A survey program was never drawn");
    expect(measured[0]==measured[1] && measured[1],"Spreading the survey lost bounds");
}
void oneEye(Device& gpu,const Fixture& f) {
    // The same red patch is to the right of the left-eye frustum only.
    NativeStereo test;
    init(gpu,test,{f.panel({0,0,3},.4f,.4f,green)});
    append(gpu,test,{f.panel({1.014f,0,1},.009f,.15f,red)});
    test.testSmallBounds=true;
    Eye l,r;l.position[0]=-.032f;r.position[0]=.032f;
    for(unsigned i=0;i<6;++i) {
        test.measureHistory(gpu.c.Get());
        const auto a=gpu.image(test,l);
        expect(!a.includes(red),"Occluded red patch in left eye");
        if(i==5) expect(test.submission().outside==1,"Left eye should skip red patch");
        const auto b=gpu.image(test,r);
        expect(b.includes(red) && !test.submission().outside,"Hidden patch lost from right eye");
    }
    // Cross the old boundary in a single frame. No previous result or
    // old orientation should be latched as visibility.
    l.position[0]=.15f;
    expect(gpu.image(test,l).includes(red),"One-frame hole after a rapid turn");
}
// Move the primary scene while a stream-output reduction is in flight.
// The immutable source box may carry over. Its old visibility cannot.
void rebase(Device& gpu,const Fixture& f) {
    const std::vector<Snapshot> front{f.panel({0,0,5},.3f,.5f,blue)};
    const std::vector<Snapshot> side{f.panel({9,0,3},.6f,.5f,red)};
    for(bool bringIntoView:{true,false}) {
        NativeStereo a,b;
        init(gpu,a,front);init(gpu,b,front);
        append(gpu,a,side);
        a.testSmallBounds=b.testSmallBounds=true;
        for(unsigned i=0;i<3;++i) a.measureHistory(gpu.c.Get());
        CameraDelta delta=identity;
        if(bringIntoView) delta.translation[0]=-9.f;
        expect(b.inheritAngles(a,delta),"Transfer during reduction");
        for(unsigned i=0;i<4;++i) {
            // The two probes use the same newly composed view.
            const auto e=view(0,i&1);
            b.ordinaryReplay=true;
            const auto control=gpu.image(b,e);
            expect(control.includes(red)==bringIntoView,"Control rebase");
            b.ordinaryReplay=false;
            b.measureHistory(gpu.c.Get());
            expect(gpu.image(b,e)==control,"Stale survey cull on camera change");
        }
        const auto& stats=b.submission();
        expect(stats.historyMeasured==1 && stats.outside==unsigned(!bringIntoView),
               "Reused the old visibility or lost an in-flight measurement");
    }
}
// A sparse mesh would spend too long measuring unused positions. A dense
// mesh can contain small holes in its index range. Extra vertices in that
// prefix are allowed to loosen the bound, never tighten it.
void vertexRanges(Device& gpu,const Fixture& f) {
    auto sparse=f.panel({18,0,3},.2f,.2f,green,4);
    auto dense=f.panel({18,0,3},.2f,.2f,red,4);
    auto closePatch=f.panel({0,0,3},.2f,.2f,green,4);
    for(auto* draw:{&sparse,&dense,&closePatch}) {
        // Shift one referenced vertex to the end, leaving a gap in the
        // start of the range. The instance and base vertex start at zero.
        auto position=draw->vb;
        const UINT first=UINT(position.size()/sizeof(Position));
        if(draw==&sparse) draw->vb.resize(sizeof(Position)*draw->indices.size()*2);
        const UINT end=UINT(draw->vb.size()/sizeof(Position));
        draw->vb.insert(draw->vb.end(),position.begin(),position.begin()+sizeof(Position));
        for(auto& k:draw->indices) if(k==0) k=end;
        expect(end>=first,"Vertex range setup");
    }
    NativeStereo scene;
    init(gpu,scene,{f.panel({0,0,10},.3f,.3f,blue)});
    append(gpu,scene,{sparse,dense,closePatch});
    scene.testSmallBounds=true;
    for(unsigned i=0;i<6;++i) {
        auto e=view(0,i&1);
        scene.ordinaryReplay=true;
        auto control=gpu.image(scene,e);
        scene.ordinaryReplay=false;
        scene.measureHistory(gpu.c.Get());
        expect(control.includes(green) && gpu.image(scene,e)==control,"Sparse range changed color or depth");
    }
    auto& stats=scene.submission();
    expect(stats.historyMeasured==2 && stats.outside==1 && stats.merged==2,"Unexpected sparse vertex measurement");
}
void winding(Device& gpu,const Fixture& f) {
    unsigned checked=0;
    for(auto mode:{D3D11_CULL_FRONT,D3D11_CULL_BACK,D3D11_CULL_NONE}) for(bool ccw:{false,true}) {
        auto patch=f.panel({0,0,2},.6f,.6f,red);
        patch.cull=mode;
        patch.frontCCW=ccw;
        NativeStereo scene;
        init(gpu,scene,{f.panel({0,-1,3},.2f,.5f,blue)});
        append(gpu,scene,{patch});
        scene.testSmallBounds=true;
        for(unsigned i=0;i<6;++i) {
            scene.measureHistory(gpu.c.Get());
            for(unsigned side=0;side<2;++side) for(bool reverse:{false,true}) {
                auto e=view(reverse?180.f:0.f,side);
                if(reverse) e.position[2]=-4;
                const bool front=ccw==reverse;
                const bool visible=mode==D3D11_CULL_NONE || (mode==D3D11_CULL_BACK)==front;
                expect(gpu.image(scene,e).includes(red)==visible,"Winding changed after eye projection");
                ++checked;
            }
        }
    }
    std::printf("Both windings, both eyes and both sides of three raster modes matched in %u views.\n",checked);
}
// Sweep irregular triangles through the eye and near planes. Include
// subpixel slivers, mirrored models, shared materials and mixed raster
// modes in a single packet. Test with CPU bounds completely disabled.
void triangleProof(Device& gpu,const Fixture& f,bool hardware) {
    std::mt19937 random(62119);
    std::uniform_real_distribution<float> value(-1.f,1.f);
    auto jitter=[&] {return value(random);};
    std::vector<Snapshot> batch;
    for(unsigned j=0;j<18;++j) {
        auto draw=f.panel({0,0,0},j%4==0?-1.f:1.f,1,j%2?green:red,1);
        draw.cull=D3D11_CULL_MODE(1+j%3);
        draw.frontCCW=(j&1)!=0;
        std::vector<Position> vertices;
        draw.indices.clear();
        for(unsigned k=0;k<256;++k) {
            const float z=(k%19)?5+4*jitter():.1f+.25f*jitter();
            const float scale=std::max(z,.15f);
            Position centre={1.7f*scale*jitter(),1.5f*scale*jitter(),z};
            const float width=scale*(.003f+.05f*std::abs(jitter()));
            const float height=k%5?width:scale*.00006f;
            for(int i=0;i<3;++i) {
                draw.indices.push_back(unsigned(vertices.size()));
                vertices.push_back({centre.x+width*jitter(),centre.y+height*jitter(),
                                    z+(k%7?height:.4f)*jitter()});
            }
        }
        draw.vb=data(vertices.data(),vertices.size()*sizeof(Position));
        batch.push_back(std::move(draw));
    }
    NativeStereo scene;
    init(gpu,scene,{f.panel({0,-2,4},.75f,.32f,blue)});
    append(gpu,scene,batch);
    ComPtr<ID3D11Query> count;
    D3D11_QUERY_DESC desc{D3D11_QUERY_PIPELINE_STATISTICS};
    expect(SUCCEEDED(gpu.d->CreateQuery(&desc,&count)),"Triangle query");
    uint64_t emitted[2]{};
    unsigned images=0;
    for(unsigned i=0;i<32;++i) for(unsigned side=0;side<2;++side) {
        auto e=view(i%5==0 ? 178.f : jitter()*55.f,side,jitter()*52.f);
        e.position[1]=.2f*jitter();e.position[2]=.55f*jitter();
        if(i==1) {e.left=-.2f;e.right=.3f;e.down=-.4f;e.up=.2f;}
        if(i==2) e=view(0,side);
        if(hardware) Sleep(70);
        Picture reference;
        for(unsigned option=0;option<2;++option) {
            scene.ordinaryReplay=!option;
            gpu.c->Begin(count.Get());
            gpu.render(scene,e);
            gpu.c->End(count.Get());
            // The separate unmeasured image read also completes the query.
            auto current=gpu.image(scene,e);
            D3D11_QUERY_DATA_PIPELINE_STATISTICS stats{};
            expect(gpu.c->GetData(count.Get(),&stats,sizeof(stats),0)==S_OK,"No triangle counts");
            emitted[option]+=stats.GSPrimitives;
            if(!option) reference=std::move(current);
            else expect(current==reference,"Oblique, mirrored, clipped or subpixel triangle changed");
        }
        ++images;
    }
    expect(emitted[0] && emitted[1] && emitted[0]>emitted[1],"No early triangle rejection");
    std::printf("Irregular triangle sweep: %u images equal. Geometry shader emitted %llu versus %llu triangles.\n",
                images,emitted[0],emitted[1]);
}
void planes() {
    std::mt19937 random(489323);
    std::uniform_real_distribution<float> sample(-1.f,1.f);
    unsigned reject=0;
    for(unsigned i=0;i<12000;++i) {
        auto e=view(sample(random)*180,i&1,sample(random)*82);
        e.position[2]=sample(random)*20;
        e.position[1]=sample(random)*8;
        auto d=identity;
        d.translation[0]=sample(random)*36;
        d.translation[1]=sample(random)*4;
        d.translation[2]=sample(random)*15;
        scenery::EyePlanes planes;
        expect(planes.set(clip,e,d),"Asymmetric frustum");
        scenery::ClipBox box;
        for(unsigned j=0;j<4;++j) {
            const float center=j==2?1:sample(random)*2400;
            const float radius=std::abs(sample(random))*(j==2?.02f:220.f);
            box.low[j]=center-radius;box.high[j]=center+radius;
        }
        if(!planes.outside(box)) continue;
        ++reject;
        float matrix[16];
        expect(eyePointMatrix(clip,e,matrix,&d),"Control projection");
        unsigned common=15;
        for(unsigned k=0;k<16;++k) {
            double p[4]{};
            for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
                p[c]+=double((k&(1u<<r))?box.high[r]:box.low[r])*matrix[4*r+c];
            common&=unsigned(p[0]<-p[3])|(unsigned(p[0]>p[3])<<1)|
                    (unsigned(p[1]<-p[3])<<2)|(unsigned(p[1]>p[3])<<3);
        }
        expect(common!=0,"Discarded a box without a common exterior plane");
    }
    expect(reject>4000,"No useful clipping");
    scenery::EyePlanes planes;
    const float n=std::numeric_limits<float>::quiet_NaN();
    expect(planes.set(clip,Eye{},identity) &&
           !planes.outside({{-1,-1,.99f,1},{1,1,1.01f,1}}) &&
           !planes.outside({{n,1,1,-2},{1,1,1,-1}}) &&
           !planes.outside({{.8f,-1,1,1},{5.f,1,1,1}}),"Invalid box or straddled plane");
    std::printf("Support plane test rejected %u of 12000 boxes, every rejection proved by all 16 corners.\n",reject);
}
// A dynamic resolution level leaves out kept scenery by its size as an angle
// from the eye (LevelCull.h). That size must be the true one and must not
// depend on where the head points, or small objects would blink and pop.
void smallAngles() {
    unsigned looks=0,flatChanges=0,inFront=0;
    const float limits[]{.004f,.008f,.016f};
    for(const float limit:limits) for(unsigned side=0;side<2;++side) {
        const Eye fov=view(0,side);
        // Two cubes at 12 m, 3 m to the left and 1 m up, either side of the limit.
        const double centre[3]{-3*40.,1*40.,12*40.},spot[3]{.02,.1,-.3};
        const double range=std::sqrt(centre[0]*centre[0]+centre[1]*centre[1]+centre[2]*centre[2]);
        for(unsigned larger=0;larger<2;++larger) {
            const double wanted=limit*(fov.right-fov.left)*(larger?1.04:.96);
            double half=wanted*range/3.5,truth=0;
            scenery::ClipBox box;
            for(unsigned round=0;round<3;++round) {
                // The true widest angle between two corners, from the eye's place.
                double corner[8][3];
                for(unsigned c=0;c<8;++c) {
                    const double x=centre[0]+(c&1?half:-half)-spot[0]*40,y=centre[1]+(c&2?half:-half)-spot[1]*40,
                                 z=centre[2]+(c&4?half:-half)+spot[2]*40,length=std::sqrt(x*x+y*y+z*z);
                    corner[c][0]=x/length;corner[c][1]=y/length;corner[c][2]=z/length;
                }
                truth=0;
                for(unsigned a=0;a<8;++a) for(unsigned b=a+1;b<8;++b) {
                    const double x=corner[a][0]-corner[b][0],y=corner[a][1]-corner[b][1],z=corner[a][2]-corner[b][2];
                    truth=std::max(truth,2*std::asin(.5*std::sqrt(x*x+y*y+z*z)));
                }
                half*=wanted/truth;
            }
            half*=truth/wanted; // the size the last truth was measured for
            for(unsigned j=0;j<4;++j) {
                const double c=j==2?1:centre[j==3?2:j],r=j==2?0:half,scale=j==0?clip.lens.tanX:j==1?clip.lens.tanY:1;
                box.low[j]=float((c-r)/scale);box.high[j]=float((c+r)/scale);
            }
            int first=-1;
            for(int yaw=-60;yaw<=60;yaw+=4) for(int pitch=-40;pitch<=40;pitch+=8) {
                Eye e=view(float(yaw),side,float(pitch));
                for(unsigned j=0;j<3;++j) e.position[j]=float(spot[j]);
                scenery::EyePlanes planes;
                expect(planes.set(clip,e,identity),"An eye for the size of kept scenery");
                const float chord=widthInEye(planes,box,e.left,e.right,e.down,e.up);
                ++looks;
                if(chord<0) continue; // a corner behind the eye
                ++inFront;
                expect(std::abs(2*std::asin(.5*std::sqrt(double(chord)))-truth)<.004*truth,
                       "The size of kept scenery is not its angle from the eye");
                expect(smallInEye(planes,box,limit,e.left,e.right,e.down,e.up)==!larger,
                       "Small kept scenery comes and goes as the head turns");
                // The size on the flat picture, as it was measured before:
                // in how many looks its answer is not that of the first look.
                float low[2]{9,9},high[2]{-9,-9};
                for(unsigned c=0;c<16;++c) {
                    float x=0,y=0,w=0;
                    for(unsigned k=0;k<4;++k) {
                        const float v=(c>>k&1)?box.high[k]:box.low[k];
                        x+=.5f*(planes.plane[0][k]-planes.plane[1][k])*v;
                        y+=.5f*(planes.plane[2][k]-planes.plane[3][k])*v;
                        w+=.5f*(planes.plane[0][k]+planes.plane[1][k])*v;
                    }
                    low[0]=std::min(low[0],x/w);high[0]=std::max(high[0],x/w);
                    low[1]=std::min(low[1],y/w);high[1]=std::max(high[1],y/w);
                }
                const bool flat=high[0]-low[0]<2*limit && high[1]-low[1]<2*limit;
                if(first<0) first=flat;
                flatChanges+=int(flat)!=first;
            }
        }
    }
    // A box that reaches behind the eye has no size, and is never small.
    scenery::EyePlanes planes;
    expect(planes.set(clip,Eye{},identity) && widthInEye(planes,scenery::ClipBox{{-1,-1,1,-5},{1,1,1,40}},-1,1,-1,1)<0 &&
           !smallInEye(planes,scenery::ClipBox{{-1,-1,1,-5},{1,1,1,40}},1,-1,1,-1,1) &&
           !smallInEye(planes,scenery::ClipBox{{-.001f,-.001f,1,400},{.001f,.001f,1,401}},0,-1,1,-1,1) &&
           smallInEye(planes,scenery::ClipBox{{-.001f,-.001f,1,400},{.001f,.001f,1,401}},.004f,-1,1,-1,1),
           "Size of a box behind the eye, or without a limit");
    expect(inFront*2>looks,"The cubes were hardly ever in front of the eye");
    // What the question costs the thread that records the eyes, per kept draw.
    const scenery::ClipBox large{{-40,-20,1,300},{30,25,1,420}},little{{-.5f,-.5f,1,400},{.5f,.5f,1,401}};
    unsigned answers=0;
    const auto clock=[] {return std::chrono::steady_clock::now();};
    const auto t0=clock();
    for(unsigned i=0;i<200000;++i) answers+=smallInEye(planes,large,.016f+i*1.e-12f,-1.2f,1,-1.1f,1);
    const auto t1=clock();
    for(unsigned i=0;i<200000;++i) answers+=smallInEye(planes,little,.016f+i*1.e-12f,-1.2f,1,-1.1f,1);
    const auto t2=clock();
    expect(answers==200000,"A large box was small, or a small one was not");
    std::printf("Asking whether a kept draw is small: %.0f ns for a large box, %.0f ns for a small one.\n",
                std::chrono::duration<double,std::nano>(t1-t0).count()/200000,
                std::chrono::duration<double,std::nano>(t2-t1).count()/200000);
    std::printf("Size of kept scenery as an angle: %u of %u looks in front, the same answer in all of them; "
                "the size on the flat picture changes its answer in %u of them.\n",inFront,looks,flatChanges);
}
#include "HistoryCost.inl"
// Check the automatic whole-mesh budget without the tiny-fixture override.
void admission(Device& gpu,const Fixture& f) {
    for(auto setting:scenes) {
        const bool bigSide=!std::strcmp(setting.name,"heavy");
        if(!bigSide && std::strcmp(setting.name,"front") && std::strcmp(setting.name,"mixed") &&
           std::strcmp(setting.name,"dense")) continue;
        if(!std::strcmp(setting.name,"dense")) setting.tiles=27;
        NativeStereo scene;
        load(gpu,f,scene,setting);
        for(unsigned i=0;i<(bigSide?12u:5u);++i) {
            scene.beginPair(1120+10*i);
            scene.measureHistory(gpu.c.Get());
            auto eye=view(float(i%5),i&1);
            scene.ordinaryReplay=true;
            auto control=gpu.image(scene,eye);
            scene.ordinaryReplay=false;
            expect(gpu.image(scene,eye)==control,"Whole packet changed an eye");
            const auto& s=scene.submission();
            if(!bigSide || i<3) expect(!s.historyMeasured && !s.outside,"Measured ineligible or fresh view");
            if(bigSide && i==11) expect(s.outside && s.historyMeasured==setting.n,"Did not measure dense side view");
        }
    }
}
}
int main(int argc,char** argv) try {
    if(argc>=2 && argc<=3 && (std::string(argv[1])=="--measure" || std::string(argv[1])=="--measure-device")) {
        cost(std::string(argv[1])=="--measure-device",32,argc==3?argv[2]:nullptr);
        return 0;
    }
    if(argc==2 && (std::string(argv[1])=="--passes" || std::string(argv[1])=="--passes-device")) {
        passCost(std::string(argv[1])=="--passes-device");
        return 0;
    }
    const bool hardware=argc==2 && std::string(argv[1])=="--hardware";
    if(argc>1 && !hardware) return 2;
    Device gpu(hardware);
    Fixture f;
    planes();
    smallAngles();
    triangleProof(gpu,f,hardware);
    replay(gpu,f,true,hardware);
    firstPrograms(gpu,f,hardware);
    if(!hardware) {
        replay(gpu,f,false,false);
        oneEye(gpu,f);
        rebase(gpu,f);
        vertexRanges(gpu,f);
        winding(gpu,f);
        admission(gpu,f);
        passCost(false,true);
    }
    std::puts("PASS: per-eye retained geometry.");
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"FAIL: %s\n",error.what());
    return 1;
}
