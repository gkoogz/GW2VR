// One six-index mesh. Slot 1 carries three independent positions, sizes and
// texture coordinates. The calibration and material devices are separate.
#include "NativeStereo.h"
#include "FrameLens.h"
#include "CalibrationCache.h"
#include "LitStereo.h"
#include "WorldSurface.h"
#include "PlainView.h"
#include <DirectXMath.h>
#include "MaterialCapture.h"
#include "WarpReplay.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <filesystem>
#include <fstream>

namespace {
using namespace vr;
using Microsoft::WRL::ComPtr;
constexpr UINT width=500,height=300;
constexpr uint32_t red=0xff0000ff,green=0xff00ff00,blue=0xffff0000;
constexpr float units=40.f;
void expect(bool ok,const char* why) {
    if(!ok) throw std::runtime_error(why);
}
std::vector<uint8_t> copyBytes(const void* data,size_t size) {
    const auto* first=static_cast<const uint8_t*>(data);
    return {first,first+size};
}
std::vector<uint8_t> compile(const char* source,const char* profile) {
    ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(source,std::strlen(source),nullptr,nullptr,nullptr,"main",profile,
                         D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors)))
        throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):
                                 "Instance fixture compilation");
    return copyBytes(code->GetBufferPointer(),code->GetBufferSize());
}
Snapshot fixture(bool nearLast) {
    Snapshot s;
    s.vs=std::make_shared<Program>();
    s.vs->code=compile(R"(
        cbuffer Camera:register(b0) { row_major float4x4 projection; };
        struct V { float4 position:SV_Position; float2 uv:TEXCOORD0; };
        V main(float2 corner:POSITION,float3 offset:TEXCOORD1,float2 extent:TEXCOORD2,float2 uv:TEXCOORD3) {
            V v;
            v.position=mul(float4(offset+float3(corner*extent,0),1),projection);
            v.uv=uv;
            return v;
        })","vs_5_0");
    s.layout={{"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,0},
              {"TEXCOORD",1,DXGI_FORMAT_R32G32B32_FLOAT,4,1,1},
              {"TEXCOORD",2,DXGI_FORMAT_R32G32_FLOAT,16,1,1},
              {"TEXCOORD",3,DXGI_FORMAT_R32G32_FLOAT,24,1,1}};
    const float corners[4][2]{{-1,1},{1,1},{-1,-1},{1,-1}};
    s.vb=copyBytes(corners,sizeof(corners));
    s.stride=sizeof(corners[0]);
    s.indices={0,1,2,2,1,3};
    struct Instance { float padding,x,y,z,halfWidth,halfHeight,u,v; };
    static_assert(sizeof(Instance)==32);
    // A near green square occludes the entire horizontal overlap between
    // the red and blue far panels on the middle scanline in both eyes.
    Instance data[]{
        {31,0,0,2,.32f,.32f,.5f,.5f},
        {37,-1.28f,0,4,1.6f,.96f,1.f/6,.5f},
        {41, 1.28f,0,4,1.6f,.96f,5.f/6,.5f}
    };
    if(nearLast) std::swap(data[0],data[2]);
    s.instanceStride=sizeof(Instance);
    s.instanceCount=3;
    s.instances=copyBytes(data,sizeof(data));

    s.camera=std::make_shared<Calibration>();
    auto& c=*s.camera;
    c.width=width;c.height=height;c.zFar=100;c.lens={1,.6f};
    c.depth.assign(width*height,1.f);
    for(UINT y=90;y<210;++y) for(UINT x=70;x<430;++x)
        c.depth[y*width+x]=(x>=210 && x<290 && y>=110 && y<190)?.02f:.04f;
    const float projection[16]{
        units,0,0,0, 0,units/c.lens.tanY,0,0, 0,0,units,units, 0,0,-units*.1f,0
    };
    s.cb=copyBytes(projection,sizeof(projection));

    auto& m=*(s.material=std::make_shared<Material>());
    m.program=std::make_shared<PixelProgram>();
    m.program->code=compile(R"(
        Texture2D<float4> bands:register(t0);
        SamplerState pointSampler:register(s0);
        float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return bands.Sample(pointSampler,uv);
        })","ps_5_0");
    m.program->textures=m.program->samplers=1;
    auto& image=*(m.textures[0]=std::make_shared<TransientImage>());
    const uint32_t colors[]{red,green,blue};
    image.w=3;image.h=1;image.pitch=sizeof(colors);
    image.format=DXGI_FORMAT_R8G8B8A8_UNORM;
    image.pixels=copyBytes(colors,sizeof(colors));
    auto& sampler=m.samplers[0];
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
    sampler.MaxAnisotropy=1;
    sampler.MaxLOD=D3D11_FLOAT32_MAX;
    return s;
}
struct Renderer {
    D3D_DRIVER_TYPE driver;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> color,staging;
    ComPtr<ID3D11RenderTargetView> target;
    NativeStereo native;
    explicit Renderer(D3D_DRIVER_TYPE type=D3D_DRIVER_TYPE_WARP):driver(type) {
        const auto hr=D3D11CreateDevice(nullptr,type,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx);
        if(type==D3D_DRIVER_TYPE_HARDWARE && hr==DXGI_ERROR_UNSUPPORTED) return;
        expect(SUCCEEDED(hr),"Private instance device");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&color)) &&
               SUCCEEDED(device->CreateRenderTargetView(color.Get(),nullptr,&target)),"Eye color");
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=0;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&staging)),"Eye readback");
    }
    std::array<uint32_t,width> scan(NativeStereo& scene,int side,bool rear=false,bool late=false,
                                    float tanX=1.f,bool history=true) {
        Eye eye;
        eye.up=.6f;eye.down=-.6f;eye.position[0]=side*.032f;
        if(rear) {eye.orientation[1]=1;eye.orientation[3]=0;}
        eye.left=-tanX;eye.right=tanX;
        scene.draw(ctx.Get(),target.Get(),width,height,eye,false,true,false,history);
        if(late) scene.draw(ctx.Get(),target.Get(),width,height,eye,false,true,true,false,nullptr,true);
        ctx->CopyResource(staging.Get(),color.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        expect(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Eye scanline");
        std::array<uint32_t,width> row{};
        std::memcpy(row.data(),static_cast<const BYTE*>(mapped.pData)+(height/2)*mapped.RowPitch,
                    width*sizeof(uint32_t));
        ctx->Unmap(staging.Get(),0);
        return row;
    }
    void verify(int side,bool culled=false,uint32_t center=green) {
        const auto row=scan(native,side);
        // 250 px focal length and 32 mm offset shift the near square by
        // four pixels per eye and both far panels by two pixels per eye.
        for(int x=0;x<int(width);++x) {
            const int nearX=x+4*side,farX=x+2*side;
            const uint32_t expected=culled ? 0xff000000u : nearX>=210 && nearX<290 ? center :
                farX<70 || farX>=430 ? 0xff000000u : farX<250 ? red : blue;
            expect(row[x]==expected,"Wrong per-instance position, UV, occlusion or eye separation");
        }
    }
};
#include "VertexMapTests.inl"
#include "CanopyTests.inl"
// Three copies of one rigid part move in and out of GW2's source
// camera. The third copy stays inside a wider headset frustum.
struct Repeated {
    Snapshot draw=fixture(false);
    good_render::Camera camera{};
    WalkAvatar player{{0,0,3},true};
    SurfaceMesh mesh;
    scenery::InstanceHistory history;
    struct Row {
        float x[4],y[4],z[4];
        explicit Row(float dx):x{1,0,0,dx},y{0,1,0,0},z{0,0,1,20} {}
    };
    Repeated() {
        draw.vs->code=compile(R"(
            cbuffer Frame:register(b0) {row_major float4x4 clip;};
            struct V {float4 position:SV_Position; float2 uv:TEXCOORD0;};
            V main(float2 p:POSITION,float4 x:TEXCOORD1,float4 y:TEXCOORD2,float4 z:TEXCOORD3){
                V v;
                float4 q=float4(p,0,1);
                v.position=mul(float4(dot(x,q),dot(y,q),dot(z,q),1),clip);
                v.uv=.5;
                return v;
            })","vs_5_0");
        draw.layout={{"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,1,1},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32B32A32_FLOAT,16,1,1},
            {"TEXCOORD",3,DXGI_FORMAT_R32G32B32A32_FLOAT,32,1,1}};
        draw.indices={0,1,2,2,1,3,0,1,2,2,1,3};
        mesh.parts.push_back({0,{{1,.6f},units,1,-.1f*units}});
        draw.instanceStride=sizeof(Row);
        camera.up[1]=1;
        camera.fov=2*std::atan(.6f);camera.aspect=1/.6f;
    }
    scenery::InstancePlan capture(unsigned i,float yaw,std::initializer_list<float> offsets,
                                  const std::vector<scenery::Point>& actors={}) {
        camera.front[0]=std::sin(yaw);camera.front[2]=std::cos(yaw);
        const float c=camera.front[2]*units,s=camera.front[0]*units;
        const float clip[]{c,0,s,s,0,units/.6f,0,0,-s,0,c,c,0,0,-units*.1f,0};
        draw.cb=copyBytes(clip,sizeof(clip));
        draw.instances.clear();
        draw.instanceCount=unsigned(offsets.size());
        for(float left:offsets) {
            const Row pose(left);
            const auto data=reinterpret_cast<const uint8_t*>(&pose);
            draw.instances.insert(draw.instances.end(),data,data+sizeof(pose));
        }
        return history.update(camera,player,{draw},mesh,i,100*i,actors);
    }
    void confirm() {
        capture(1,0,{-8,12,0});capture(2,.08f,{0,-8,12});
        capture(3,0,{12,0,-8});capture(4,.06f,{12,-8,0});
    }
};
void retiredBatch(Renderer& r) {
    Repeated group;
    group.confirm();
    auto live=group.draw;
    const auto& mesh=group.mesh;
    auto camera=group.camera;
    auto start=camera;
    start.position[2]=-1;
    auto away=camera;
    away.position[2]=5;
    for(int kind=0;kind<3;++kind) {
        NativeStereo first,latest,turn;
        first.init(r.device.Get(),{live},mesh);
        first.handOffCache(latest);
        latest.init(r.device.Get(),{live},mesh);
        expect(latest.rollAngles(first,start,1000,camera,1100),"Missing stable batch");
        auto partial=live;
        if(kind<2) {
            partial.instanceCount=unsigned(kind+1);
            partial.instances.resize(partial.instanceStride*partial.instanceCount);
        } else {
            const Repeated::Row moved(12.5f);
            std::memcpy(partial.instances.data(),&moved,sizeof(moved));
        }
        latest.handOffCache(turn);
        turn.init(r.device.Get(),{partial},mesh);
        expect(turn.count()==1,"Partial return fixture failed");
        turn.rollAngles(latest,camera,1100,away,1200);
        r.scan(turn,1);
        expect(!turn.rollingDraws() && !turn.submission().merged && turn.rollingSuppressed(),
               "Retained a stale full batch over a partial or moving return");
        NativeStereo gone;
        auto unrelated=live;
        unrelated.indices.insert(unrelated.indices.end(),{0,1,2});
        turn.handOffCache(gone);
        gone.init(r.device.Get(),{unrelated},mesh);
        gone.rollAngles(turn,away,1200,away,1300);
        expect(gone.count()==1 && !gone.rollingDraws(),"Revived a replaced group after a cull");
    }
    std::puts("PASS: partial and changed matrix streams supersede old groups through later turns.");
}
void individualPlacement(Renderer& r) {
    using namespace scenery;
    Repeated group;
    group.confirm();
    Fringe retained;
    retained.instances=group.capture(5,-.4f,{0,-8});
    const auto* recovered=retained.instances.find(0);
    expect(retained.instances.placements==1 && recovered &&
           recovered->bytes.size()==sizeof(Repeated::Row),"Lost a culled copy in a reordered group");
    const Repeated::Row missing(12);
    expect(!std::memcmp(recovered->bytes.data(),&missing,sizeof(missing)),"Wrong recovered instance");
    expect(group.draw.instanceCount==2 && group.draw.instances.size()==2*sizeof(missing),
           "Recovery edited the source draw");
    r.native.init(r.device.Get(),{group.draw},group.mesh,{},true,nullptr,{},nullptr,nullptr,std::move(retained));
    expect(!r.native.failed() && r.native.instances()==2,"Original instance count changed");
    auto count=[&](int side,bool history) {
        auto row=r.scan(r.native,side,false,false,1.8f,history);
        return std::count(row.begin()+410,row.end(),green);
    };
    r.native.beginPair(512);
    for(int side:{-1,1}) {
        expect(count(side,true)>5,"Missing static placement in an eye");
        expect(!count(side,false),"Recovery altered the source depth pass");
    }
    r.native.beginPair(2100);
    expect(!count(1,true),"Stalled pair kept an expired placement");
    r.native.beginPair(600);
    expect(!count(-1,true),"Clock reset revived an expired placement");
    expect(!group.capture(6,-.4f,{0,12,-8}).placements,"Doubled a returning copy");
    expect(!group.capture(7,0,{0,-8}).placements,"Revived a part missing inside the source view");
    expect(!group.capture(8,-.4f,{0,-8}).placements,"Revived an invalidated copy");
    for(int kind=0;kind<9;++kind) {
        group.history.reset();
        group.draw.transientGeometry=kind==1;
        group.draw.overlay=kind==2 ? OverlayBlend::Alpha:OverlayBlend::None;
        group.draw.material->refractive=kind==3;
        group.draw.material->screenInputs=kind==4 ? Material::background:0;
        group.confirm();
        std::vector<Point> actors;
        if(kind==5) actors.push_back({12,0,20});
        auto plan=kind==0 ? group.capture(5,-.4f,{0,-8,13}) :
                  kind==8 ? group.capture(5,-.4f,{0,0,-8}):
                  kind==7 ? group.capture(5,-.4f,{}) :
                  group.capture(kind==6?7:5,-.4f,{0,-8},actors);
        expect(!plan.placements,"Accepted movement, missing evidence or unsupported input");
    }
    {
        Repeated indexed;
        indexed.draw.vs->code=compile(R"(
            float4 main(float2 p:POSITION,float4 x:TEXCOORD1,float4 y:TEXCOORD2,
                        float4 z:TEXCOORD3,uint n:SV_InstanceID):SV_Position {
                return x+y+z+float4(p,n,1);
            })","vs_5_0");
        indexed.confirm();
        expect(!indexed.capture(5,-.4f,{0,-8}).placements,"Extended a shader indexed by instance ID");
    }
    for(int kind=0;kind<4;++kind) {
        Repeated invalid;
        if(kind==0) invalid.draw.layout[2].step=2;
        if(kind==1) invalid.draw.layout[3].offset=16;
        if(kind==2) invalid.draw.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
        if(kind==3) {invalid.player.position[0]=10;invalid.player.position[2]=20;}
        invalid.confirm();
        expect(!invalid.capture(5,-.4f,{0,-8}).placements,"Extended a non-rigid stream or avatar neighbor");
    }
    {
        Repeated crowded;
        crowded.confirm();
        crowded.capture(5,-.4f,{0,-8});
        auto variant=crowded.draw;
        // A new detail variant of the missing item appears at the
        // same pivot under another draw. Both rows must never survive.
        const Repeated::Row changed(12.2f);
        variant.instanceCount=1;
        variant.instances=copyBytes(&changed,sizeof(changed));
        variant.indices.insert(variant.indices.end(),{0,1,2});
        crowded.mesh.parts.push_back({1,crowded.mesh.parts[0].source});
        auto next=crowded.history.update(crowded.camera,crowded.player,{crowded.draw,variant},
                                         crowded.mesh,6,600);
        expect(!next.placements,"Retained an old copy over a nearby replacement mesh");
        expect(!crowded.capture(7,-.4f,{0,-8}).placements,"Revived a displaced detail level");
    }
    group.history.reset();group.confirm();
    for(unsigned i=5;i<=21;++i)
        expect(group.capture(i,-.4f,{0,-8}).placements==unsigned(i<=20),
               "Retention lifetime advanced without a fresh observation");
    std::puts("PASS: per-placement camera culling, reordering, expiry, return, actor and movement vetoes.");
}
void shaderTurn(Renderer& r) {
    // Capacity pressure must evict the least recently used program first.
    // A noncopyable record also checks that the eviction scan only borrows.
    struct Record {
        unsigned frame{};
        Record()=default;
        Record(const Record&)=delete;
    };
    for(auto limit:{program_cache::vertexLimit,program_cache::pixelLimit}) {
        std::unordered_multimap<size_t,Record> table;
        for(size_t i=0;i<limit;++i) {
            expect(program_cache::makeRoom(table,2,limit),"Early program eviction");
            table.emplace()->second.frame=2;
        }
        expect(!program_cache::makeRoom(table,2,limit) && table.size()==limit,
               "Dropped a program active in the current batch");
        // Cross unsigned wrap. Age 4 is older than age 2.
        auto cold=table.begin();
        cold->second.frame=~0u-1u;
        (++cold)->second.frame=0;
        expect(program_cache::makeRoom(table,2,limit) && table.size()==limit-1,
               "Full cache left no slot");
        for(const auto& entry:table) expect(entry.second.frame<=2,"Wrong eviction order");
    }

    auto group=fixture(false);
    SurfaceMesh mesh;
    replaySnapshots({group},&mesh);
    expect(mesh.parts.size()==1,"Missing turn fixture");
    NativeStereo a,b;
    a.init(r.device.Get(),{group},mesh);
    const auto left=r.scan(a,-1),right=r.scan(a,1);
    expect(left!=right,"Invalid stereo turn reference");
    NativeStereo* live=&a;
    NativeStereo* spare=&b;
    auto gap=[&](unsigned count) {
        for(unsigned i=0;i<count;++i) {
            live->handOffCache(*spare);
            spare->init(r.device.Get(),{},{});
            std::swap(live,spare);
        }
        live->handOffCache(*spare);
        spare->init(r.device.Get(),{group},mesh);
        std::swap(live,spare);
    };
    gap(program_cache::maxAge-1);
    expect(live->programHits()==2 && live->layoutHits()==1 && !live->hits() && !live->bufferHits(),
           "Shader turn lost a reusable program or retained stale payloads");
    expect(left==r.scan(*live,-1) && right==r.scan(*live,1),"Returning view changed pixels");
    gap(program_cache::maxAge);
    expect(live->count()==1 && !live->programHits() && !live->layoutHits(),"Old programs never expired");
    std::puts("PASS: shader return after a turn, stereo equivalence, cache pressure and expiry.");
}
void walking(Renderer& r) {
    auto group=fixture(false);
    SurfaceMesh mesh;
    replaySnapshots({group},&mesh);
    expect(mesh.parts.size()==1,"Missing group calibration");
    auto camera=[](float metres) {
        good_render::Camera c{};
        c.front[2]=c.up[1]=1;
        c.position[2]=metres;
        return c;
    };
    NativeStereo seed,second,away,reference,angle;
    seed.init(r.device.Get(),{group},mesh);
    seed.handOffCache(second);
    second.init(r.device.Get(),{group},mesh);
    expect(second.rollAngles(seed,camera(0),1000,camera(1),1100),"Repeated instance stream not retained");
    expect(!second.rollingDraws() && second.rollingBytes() && second.rollingSuppressed()==1,
           "Repeated group was double-submitted");
    r.scan(second,-1);
    expect(second.submission().draws==1 && !second.submission().merged,"Live instance duplicate");

    // The group has now dropped out of the forward frustum. For the
    // current camera a different placement remains in front of the eyes.
    auto fresh=group;
    const float x=1.75f;
    std::memcpy(fresh.instances.data()+sizeof(float),&x,sizeof(x));
    second.handOffCache(away);
    away.init(r.device.Get(),{fresh},mesh);
    expect(away.rollAngles(second,camera(1),1100,camera(6),1200),"Lost off-camera group");
    expect(away.rollingDraws()==1 && away.rollingViews()==1 && away.rollingInstanceCalls()==1,
           "Off-camera group never activated");
    reference.init(r.device.Get(),{fresh},mesh);
    angle.init(r.device.Get(),{group},mesh);
    CameraDelta pose{};
    expect(relativeCamera(camera(0),camera(6),pose) && reference.append(std::move(angle),pose),
           "Reference instance import");
    std::array<uint32_t,width> left{};
    for(int side:{-1,1}) {
        const auto row=r.scan(away,side,true);
        expect(row==r.scan(reference,side,true) && away.submission().merged==1,
               "Retained group differs from direct rear replay");
        expect(std::count(row.begin(),row.end(),red)>0 && std::count(row.begin(),row.end(),blue)>0,
               "Rear panel placement or UV lost");
        if(side<0) left=row;
        else expect(left!=row,"Rear group lost stereo disparity");
    }
    // The old placement buffer has aged out of the one-frame cache.
    // A new observation must still suppress the prior copy.
    NativeStereo back;
    away.handOffCache(back);
    back.init(r.device.Get(),{group},mesh);
    expect(back.rollAngles(away,camera(6),1200,camera(5),1300) && !back.rollingDraws() &&
           back.rollingSuppressed()==1 && !back.rollingInstanceCalls(),"Returning group drawn twice");
    auto reject=[&](Snapshot before,Snapshot after) {
        NativeStereo first,next;
        first.init(r.device.Get(),{before},mesh);
        first.handOffCache(next);
        next.init(r.device.Get(),{after},mesh);
        expect(first.count()==1 && next.count()==1,"Invalid instance rejection fixture");
        expect(!next.rollAngles(first,camera(0),1000,camera(1),1100) &&
               !next.rollingBytes() && first.count()==1,"Unsafe instance history accepted");
    };
    reject(group,fresh); // changed slot-1 data, same count and shaders
    auto deformed=group;
    deformed.vb[0]^=1;
    reject(group,deformed);
    auto effect=group;
    effect.overlay=OverlayBlend::Add;
    reject(effect,effect);
    auto skinned=group;
    skinned.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
    reject(skinned,skinned);
    NativeStereo sweep,side,live;
    sweep.init(r.device.Get(),{group},mesh);
    side.init(r.device.Get(),{group},mesh);
    live.init(r.device.Get(),{group},mesh);
    const CameraDelta rear{{-1,0,0,0,1,0,0,0,-1},{}};
    expect(sweep.append(std::move(side),rear,true,1000) &&
           !live.seedWalking(sweep,camera(0),camera(0),1100) &&
           sweep.count()==2 && !live.rollingSeeds() && !live.rollingBytes(),
           "Manual sweep promoted unconfirmed instances");
    std::puts("PASS: repeated rigid instances, no live duplicate, rear stereo, moving stream and skin rejection.");
}
void sharedSurfacePages(Renderer& r,const SurfaceMesh& mesh) {
    auto solid=fixture(false);
    auto off=solid;
    std::fill(off.vb.begin(),off.vb.end(),uint8_t{});
    std::fill(off.instances.begin(),off.instances.end(),uint8_t{});
    std::fill(off.indices.begin(),off.indices.end(),0u);
    auto empty=off;
    off.overlay=OverlayBlend::Alpha;off.surfaceOnly=true;
    auto pane=solid;
    pane.overlay=OverlayBlend::Alpha;pane.surfaceOnly=true;
    // Poison all three ranges, then submit the real panel at nonzero
    // offsets. Individual draws must be equivalent to shared streams.
    std::vector<Snapshot> surfaces{off,pane};
    SurfacePages pages;
    NativeStereo packed,classic;
    packed.init(r.device.Get(),{empty},mesh,{},true,&surfaces,mesh.parts[0].source,nullptr,&pages);
    classic.init(r.device.Get(),{empty},mesh,{},false,&surfaces,mesh.parts[0].source);
    expect(pages.matches(r.device.Get(),surfaces) && pages.rows[1].instances>pages.rows[0].instances &&
           pages.rows[1].indices==off.indices.size() && pages.rows[1].vertices>0 &&
           (!pages.constants || pages.constantCount==1),"Mispacked instance offsets or duplicate constants");
    packed.enableSurfaces(true);classic.enableSurfaces(true);
    for(int side:{-1,1}) {
        const auto row=r.scan(packed,side,false,true);
        expect(row==r.scan(classic,side,false,true) && row[100]==red && row[400]==blue && row[250]!=0xff000000u,
               "Late packed streams changed instance position or eye visibility");
    }
    // This borrowed table must only match the exact packet.
    auto copy=surfaces;
    expect(!pages.matches(r.device.Get(),copy),"Stale page accepted for a later packet");
    ConstantPage colliding(512);
    ConstantRanges first,second,again;
    std::vector<uint8_t> input(64,0);
    expect(colliding.add(input,first,0),"Could not pack constant");
    // Toggling bit 63 in both lanes survives each odd multiplier and
    // cancels in the final sum. Same key, different constant bytes.
    input[7]=input[15]=0x80;
    expect(colliding.add(input,second,0) && first.first[0]!=second.first[0],"Constant key collision shared bytes");
    input[7]=input[15]=0;
    expect(colliding.add(input,again,0) && again.first[0]==first.first[0] && colliding.bytes()==512,
           "De-duplication failed at the page limit");
    input[1]=2;
    expect(!colliding.add(input,again,1) && !again.count[1],"Oversized buffer exposed an invalid range");
}
// Fold the eye matrix only into isolated position rows. Alternate those
// draws with a regular VS + GS, keeping the same PS, input and constants
// where possible. A stale range or a GS left on will break these panels.
// Only the two distant cards have normal evidence. A different, nearer
// draw wins where they overlap. Reversing submission order cannot paint
// their normal onto the occluder. The next eye reuses the same target.
void normalCards(Renderer& r,Snapshot cards) {
    auto nearCard=cards;
    nearCard.instances.resize(cards.instanceStride);
    nearCard.instanceCount=1;
    cards.instances.erase(cards.instances.begin(),cards.instances.begin()+cards.instanceStride);
    cards.instanceCount=2;
    cards.material=std::make_shared<Material>(*cards.material);
    auto& m=*cards.material;
    m.program=std::make_shared<PixelProgram>(*m.program);
    m.program->code=compile(R"(
        Texture2D<float4> bands:register(t0), light:register(t14);
        SamplerState s:register(s0);
        float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return bands.Sample(s,uv)*light.Load(int3(0,0,0));
        })","ps_5_0");
    m.program->textures|=1u<<14;
    m.textures[14]=std::make_shared<TransientImage>(*m.textures[0]);
    std::fill(m.textures[14]->pixels.begin(),m.textures[14]->pixels.end(),255);
    auto& n=*(cards.authored=std::make_shared<NormalDraw>());
    n.layout=std::make_shared<const std::vector<Attribute>>(cards.layout);
    n.vertex=cards.vs;n.vs=cards.cb;
    n.pixel=std::make_shared<PixelProgram>();
    n.pixel->textures=n.pixel->samplers=n.pixel->constants=1;
    n.pixel->code=compile(R"(
        Texture2D<float4> bands:register(t0);
        SamplerState s:register(s0);
        cbuffer Directions:register(b0) { float4 left, right; };
        float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return bands.Sample(s,uv).r>0?left:right;
        })","ps_5_0");
    const float axes[]{1,.5f,.5f,0, .5f,.5f,0,0};
    n.ps=copyBytes(axes,sizeof(axes));
    SurfaceMesh mesh;
    for(UINT i=0;i<2;++i) {
        mesh.parts.emplace_back();
        mesh.parts.back().draw=i;
        mesh.parts.back().source={{1,.6f},units,1,-units*.1f};
    }
    for(unsigned trial=0;trial<12;++trial) {
        const bool reverse=(trial&1)!=0;
        if(trial==4) {
            // Same stream, different declaration. This coordinate is
            // consumed as TANGENT in the prepass only. The colour
            // declaration cannot satisfy the first program's signature.
            auto layout=std::make_shared<std::vector<Attribute>>(cards.layout);
            layout->back().semantic="TANGENT";layout->back().index=0;
            n.layout=layout;
            n.vertex=std::make_shared<Program>();
            n.vertex->code=compile(R"(
                cbuffer Camera:register(b0) { float4 rows[4]; };
                struct V { float4 position:SV_Position; float2 uv:TEXCOORD0; };
                V main(float2 p:POSITION,float3 a:TEXCOORD1,float2 b:TEXCOORD2,float2 uv:TANGENT) {
                    V v;
                    float4 q=float4(a+float3(p*b,0),1);
                    v.position=float4(dot(q,rows[0]),dot(q,rows[1]),dot(q,rows[2]),dot(q,rows[3]));
                    v.uv=uv;
                    return v;
                })","vs_5_0");
        }
        if(trial==2) {
            // Only the normal program reads t1/s1. Use a different
            // channel, so silently inheriting t0 cannot pass this test.
            n.pixel=std::make_shared<PixelProgram>();
            n.pixel->textures=n.pixel->samplers=2;n.pixel->constants=1;
            n.pixel->code=compile(R"(
                Texture2D<float4> bands:register(t1);
                SamplerState s:register(s1);
                cbuffer Directions:register(b0) { float4 left, right; };
                float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                    return bands.Sample(s,uv).b>0?left:right;
                })","ps_5_0");
            auto& extra=*(n.extra=std::make_shared<NormalDraw::Inputs>());
            extra.maps[1]=std::make_shared<TransientImage>(*m.textures[0]);
            const uint32_t swapped[]{blue,green,red};
            extra.maps[1]->pixels=copyBytes(swapped,sizeof swapped);
            extra.samplers=2;
            extra.states[1]=m.samplers[0];
        }
        if(trial==10) {
            // Repeat both draw orders on the highest supported binding.
            n.pixel=std::make_shared<PixelProgram>();
            n.pixel->textures=n.pixel->samplers=1u<<7;n.pixel->constants=1;
            n.pixel->code=compile(R"(
                Texture2D<float4> bands:register(t7);
                SamplerState s:register(s7);
                cbuffer Directions:register(b0) { float4 left, right; };
                float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                    return bands.Sample(s,uv).b>0?left:right;
                })","ps_5_0");
            auto& extra=*n.extra;
            extra.maps[7]=std::move(extra.maps[1]);
            extra.states[7]=extra.states[1];
            extra.samplers=1u<<7;
        }
        auto batch=std::vector<Snapshot>{nearCard,cards};
        auto scene=mesh;
        const bool separate=trial>=6;
        if(separate) {
            // Both draws share programs, layout, and index data. The
            // right draw has different placements, normal map and pixel
            // constants. Neither order may inherit the other draw's inputs.
            batch[1].instances.resize(cards.instanceStride);
            auto& right=batch.emplace_back(cards);
            right.instances.erase(right.instances.begin(),right.instances.begin()+right.instanceStride);
            batch[1].instanceCount=right.instanceCount=1;
            auto& rdir=*(right.authored=std::make_shared<NormalDraw>(n));
            auto& input=*(rdir.extra=std::make_shared<NormalDraw::Inputs>(*n.extra));
            const UINT index=trial>=10?7:1;
            input.maps[index]=std::make_shared<TransientImage>(*n.extra->maps[index]);
            const uint32_t allBlue[]{blue,blue,blue};
            input.maps[index]->pixels=copyBytes(allBlue,sizeof allBlue);
            const float greenAxis[]{.5f,1,.5f,0, 1,.5f,.5f,0};
            rdir.ps=copyBytes(greenAxis,sizeof greenAxis);
            if(trial>=8) {
                // The right-hand card is the very same geometry, but
                // its placement is in the vertex stream. No slot 1,
                // no DrawIndexedInstanced. Its normal and colour
                // declarations still differ, and the other card still
                // uses the instanced path. Check both draw orders.
                std::vector<uint8_t> fixed;
                for(UINT i=0;i<4;++i) {
                    const auto* p=right.vb.data()+i*right.stride;
                    fixed.insert(fixed.end(),p,p+right.stride);
                    fixed.insert(fixed.end(),right.instances.begin(),right.instances.end());
                }
                auto flatten=[&](auto& layout) {
                    for(auto& a:layout) if(a.slot==1) {
                        a.offset+=right.stride;a.step=0;a.slot=0;
                    }
                };
                flatten(right.layout);
                auto fixedLayout=std::make_shared<std::vector<Attribute>>(*rdir.layout);
                flatten(*fixedLayout);
                rdir.layout=fixedLayout;rdir.ordinary=true;
                right.stride+=right.instanceStride;right.vb=std::move(fixed);
                right.instanceStride=0;right.instances.clear();
            }
            scene.parts.push_back(mesh.parts[1]);
            scene.parts.back().draw=2;
        }
        if(reverse) std::reverse(batch.begin(),batch.end());
        r.native.init(r.device.Get(),batch,scene,{},true);
        expect(r.native.count()==batch.size() && !r.native.failed(),"Card with normals lost the colour draw");
        for(int side:{1,-1,1}) {
            Eye eye;
            eye.up=.6f;eye.down=-.6f;eye.position[0]=side*.032f;
            eye.left=-1;eye.right=1;
            ID3D11ShaderResourceView* sampled=nullptr;
            r.native.drawEye(r.ctx.Get(),r.target.Get(),width,height,eye,false,false,nullptr,{},&sampled);
            expect(sampled,"Missing normal program for visible instances");
            ComPtr<ID3D11Resource> image;
            sampled->GetResource(&image);
            r.ctx->CopyResource(r.staging.Get(),image.Get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            expect(SUCCEEDED(r.ctx->Map(r.staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Normal card scanline");
            auto row=reinterpret_cast<const uint32_t*>(static_cast<const BYTE*>(mapped.pData)+mapped.RowPitch*(height/2));
            unsigned errors=0;
            for(int x=0;x<int(width);++x) {
                const int nearX=x+4*side,farX=x+2*side;
                const bool covered=nearX>=210 && nearX<290;
                const uint32_t want=covered || farX<70 || farX>=430 ? 0 : farX<250 ? 0x008080ff :
                                    separate?0x0080ff80:0x00008080;
                errors+=row[x]!=want;
            }
            r.ctx->Unmap(r.staging.Get(),0);
            expect(!errors,"Normals wrote through a nearer object or remained in the other eye");
            r.verify(side);
        }
    }
    // Never admit a draw from a different camera, even with identical mesh.
    n.vs[3]^=1;
    r.native.init(r.device.Get(),{cards,nearCard},mesh,{},true);
    ID3D11ShaderResourceView* rejected=nullptr;
    Eye eye;
    eye.up=.6f;eye.down=-.6f;eye.left=-1;eye.right=1;
    r.native.drawEye(r.ctx.Get(),r.target.Get(),width,height,eye,false,false,nullptr,{},&rejected);
    expect(!rejected,"Mismatched camera rows were used for eye normals");
    r.verify(1);
}
void directProjection(Renderer& r) {
    Snapshot regular=fixture(false),dot=regular;
    dot.vs=std::make_shared<Program>();
    dot.vs->code=compile(R"(
        cbuffer Camera:register(b0) { float4 rows[4]; };
        struct V { float4 position:SV_Position; float2 uv:TEXCOORD0; };
        V main(float2 corner:POSITION,float3 offset:TEXCOORD1,float2 extent:TEXCOORD2,float2 uv:TEXCOORD3) {
            V v;
            float4 p=float4(offset+float3(corner*extent,0),1);
            v.position=float4(dot(p,rows[0]),dot(p,rows[1]),dot(p,rows[2]),dot(p,rows[3]));
            v.uv=uv;
            return v;
        })","vs_5_0");
    const float transposed[]{
        units,0,0,0, 0,units/.6f,0,0, 0,0,units,-units*.1f, 0,0,units,0
    };
    dot.cb=copyBytes(transposed,sizeof(transposed));
    expect(bool(ProjectionRows::inspect(dot.vs->code.data(),dot.vs->code.size())),"No isolated rows");
    expect(!ProjectionRows::inspect(regular.vs->code.data(),regular.vs->code.size()),"Misidentified VS");
    normalCards(r,dot);
    for(bool first:{true,false}) {
        std::vector<Snapshot> batch;
        SurfaceMesh mesh;
        for(unsigned i=0;i<3;++i) {
            auto s=((i==1)!=first)?dot:regular;
            s.instances=copyBytes(s.instances.data()+i*s.instanceStride,s.instanceStride);
            s.instanceCount=1;
            batch.push_back(std::move(s));
            mesh.parts.emplace_back();
            mesh.parts.back().draw=i;
            mesh.parts.back().source={{1,.6f},units,1,-units*.1f};
        }
        for(bool packed:{true,false,true}) {
            r.native.init(r.device.Get(),batch,mesh,{},packed);
            expect(r.native.count()==3 && !r.native.failed(),"Partial packed projection");
            for(int side:{-1,1,-1}) {
                r.verify(side);
                expect(r.native.submission().direct==(packed?(first?2u:1u):0u),"Wrong direct set");
            }
        }
    }
}

// A headset picture as headset software hands it out: no fixed type,
// viewed as sRGB. Display-encoded materials go straight into it.
struct Picture {
    ComPtr<ID3D11Texture2D> image,staging;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> source;
    Picture()=default;
    Picture(ID3D11Device* device,bool open,UINT w,UINT h,DXGI_FORMAT neutral=DXGI_FORMAT_UNKNOWN) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=open?DXGI_FORMAT_R8G8B8A8_TYPELESS:DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
        if(neutral!=DXGI_FORMAT_UNKNOWN) {
            const bool old=switches::plainReference.on();
            expect(LiveSwitch::set("plain-reference",open),"Missing reference switch");
            const bool ok=makeLightMaterial(device,w,h,neutral,image,source,target);
            LiveSwitch::set("plain-reference",old);
            expect(ok,"Lighting reference creation failed");
            D3D11_SHADER_RESOURCE_VIEW_DESC srv{};source->GetDesc(&srv);
            target->GetDesc(&view);image->GetDesc(&d);
            expect(srv.Format==neutral && view.Format==neutral && srv.Texture2D.MipLevels==1 &&
                   d.Format==(open?withoutType(neutral):neutral),"Lighting reference conversion changed");
        } else expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&image)) &&
                      SUCCEEDED(device->CreateRenderTargetView(image.Get(),&view,&target)),"Headset picture");
        d.Format=view.Format;
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=0;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&staging)),"Headset picture readback");
    }
    std::vector<uint32_t> read(ID3D11DeviceContext* ctx,UINT w,UINT h) {
        ctx->CopyResource(staging.Get(),image.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        expect(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Headset picture bytes");
        std::vector<uint32_t> out(size_t(w)*h);
        for(UINT y=0;y<h;++y) std::memcpy(out.data()+size_t(y)*w,static_cast<const BYTE*>(mapped.pData)+y*mapped.RowPitch,w*4);
        ctx->Unmap(staging.Get(),0);
        return out;
    }
    static std::vector<uint32_t> readZ(Renderer& r,ID3D11ShaderResourceView* z) {
        expect(z!=nullptr,"Reference depth not produced");
        ComPtr<ID3D11Resource> src;z->GetResource(&src);
        Picture p;
        expect(SUCCEEDED(src.As(&p.image)),"Reference depth resource");
        D3D11_TEXTURE2D_DESC d{};p.image->GetDesc(&d);
        expect(d.Format==DXGI_FORMAT_R32_TYPELESS || d.Format==DXGI_FORMAT_R32_FLOAT,
               "Unexpected reference depth representation");
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=d.MiscFlags=0;
        expect(SUCCEEDED(r.device->CreateTexture2D(&d,nullptr,&p.staging)),"Reference depth staging");
        return p.read(r.ctx.Get(),d.Width,d.Height);
    }
};
Eye plainEye() {
    Eye eye;
    eye.up=.6f;eye.down=-.6f;eye.position[0]=.032f;eye.left=-1;eye.right=1;
    return eye;
}
// The scratch target and its copy of the whole eye are only for a picture
// of a fixed type. Both ways must leave the same bytes in the picture.
// A picture the card refused is asked for again after a while, and a
// picture that exists is never made twice.
void refusedPicture(Renderer& r) {
    vr::WorldSurface none,made;
    const vr::EyeSizePair impossible{{{vr::maxEyeSide+1,64},{vr::maxEyeSide+1,64}}},fine{{{64,48},{64,48}}};
    const auto type=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    for(unsigned i=0;i<2*vr::WorldSurface::retryAfter+1;++i)
        expect(!none.prepare(r.device.Get(),type,impossible) && !none.get(0).view,"An impossible picture was made");
    expect(none.attempts()==3,"A refused picture was not asked for again, or on every call");
    for(unsigned i=0;i<3*vr::WorldSurface::retryAfter;++i)
        expect(made.prepare(r.device.Get(),type,fine) && made.get(0).view,"A made picture was refused");
    expect(made.attempts()==1,"A picture that exists was made again");
    // What was refused once is there as soon as it can be made.
    for(unsigned i=0;i<vr::WorldSurface::retryAfter-1;++i) none.prepare(r.device.Get(),type,impossible);
    expect(none.prepare(r.device.Get(),type,fine) && none.get(0).size.width==64,"No picture after a refusal");
}
void plainTarget(Renderer& r,uint32_t centre) {
    Picture fixed(r.device.Get(),false,width,height),open(r.device.Get(),true,width,height);
    const auto eye=plainEye();
    r.native.draw(r.ctx.Get(),fixed.target.Get(),width,height,eye,false,true,false,true);
    expect(r.native.submission().eyeCopies==1,"A picture of a fixed type was not filled by one copy");
    const auto a=fixed.read(r.ctx.Get(),width,height);
    r.native.draw(r.ctx.Get(),open.target.Get(),width,height,eye,false,true,false,true);
    expect(r.native.submission().eyeCopies==0 && r.native.submission().eyeCopiesSaved==1,
           "A picture without a fixed type was still copied");
    const auto b=open.read(r.ctx.Get(),width,height);
    size_t lit=0;
    for(auto v:b) lit+=v==centre;
    expect(a==b,"Drawing into the headset picture itself changed it");
    expect(lit>1000,"The display-encoded square is missing from the headset picture");
    // A rig turns the second view off while the game runs: the old route, the same bytes.
    expect(vr::LiveSwitch::set("plain-view",false),"The plain view has no switch");
    r.native.draw(r.ctx.Get(),open.target.Get(),width,height,eye,false,true,false,true);
    expect(r.native.submission().eyeCopies==1 && r.native.submission().eyeCopiesSaved==0,
           "The switched-off plain view was still used");
    expect(open.read(r.ctx.Get(),width,height)==b,"The old route left other bytes in the picture");
    vr::LiveSwitch::set("plain-view",true);
    r.native.draw(r.ctx.Get(),open.target.Get(),width,height,eye,false,true,false,true);
    expect(r.native.submission().eyeCopies==0 && r.native.submission().eyeCopiesSaved==1 &&
           open.read(r.ctx.Get(),width,height)==b,"The plain view did not come back");
}
void plainReference(Renderer& r,UINT w,UINT h) {
    const auto eye=plainEye();
    for(auto format:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB}) {
        Picture fixed(r.device.Get(),false,w,h,format),open(r.device.Get(),true,w,h,format);
        std::vector<uint32_t> color,z;
        for(int i=0;i<3;++i) {
            Picture& p=i?open:fixed;
            LiveSwitch::set("plain-view",i!=2);
            auto* depth=r.native.drawReference(r.ctx.Get(),p.target.Get(),w,h,eye,nullptr);
            LiveSwitch::set("plain-view",true);
            const auto& stats=r.native.submission();
            expect(stats.eyeCopies==unsigned(i!=1) && stats.eyeCopiesSaved==unsigned(i==1),"Unexpected reference copy count");
            if(!i) {
                color=p.read(r.ctx.Get(),w,h);z=Picture::readZ(r,depth);
                expect(std::any_of(color.begin(),color.end(),[&](auto v){return v!=color.front();}) &&
                       std::any_of(z.begin(),z.end(),[&](auto v){return v!=z.front();}),"Empty reference test");
            } else {
                expect(color==p.read(r.ctx.Get(),w,h),"Changed neutral material pixels");
                expect(z==Picture::readZ(r,depth),"Changed reference depth");
            }
        }
    }
}
// Real GPU, real size: what one pass of one eye costs either way. The
// fixture has a single draw, so the difference is the copy and nothing else.
void plainCost(Renderer& r,UINT side=3036,bool reference=false) {
    auto draw=fixture(false);
    SurfaceMesh mesh;
    replaySnapshots({draw},&mesh);
    draw.displayEncoded=true;
    r.native.init(r.device.Get(),{draw},mesh);
    expect(r.native.count()==1 && !r.native.failed(),"Encoded material rejected");
    if(reference)plainReference(r,side,side);
    const auto format=reference?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_UNKNOWN;
    Picture fixed(r.device.Get(),false,side,side,format),open(r.device.Get(),true,side,side,format);
    ComPtr<ID3D11Query> clock,from,to;
    D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT};
    expect(SUCCEEDED(r.device->CreateQuery(&q,&clock)),"GPU clock");
    q.Query=D3D11_QUERY_TIMESTAMP;
    expect(SUCCEEDED(r.device->CreateQuery(&q,&from)) && SUCCEEDED(r.device->CreateQuery(&q,&to)),"GPU stamps");
    const auto eye=plainEye();
    constexpr unsigned passes=20,rounds=6;
    auto timed=[&](Picture& p) {
        r.ctx->Begin(clock.Get());
        r.ctx->End(from.Get());
        for(unsigned i=0;i<passes;++i) {
            if(reference)r.native.drawReference(r.ctx.Get(),p.target.Get(),side,side,eye,nullptr);
            else r.native.draw(r.ctx.Get(),p.target.Get(),side,side,eye,false,true,false,true);
        }
        r.ctx->End(to.Get());
        r.ctx->End(clock.Get());
        r.ctx->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT f{};
        UINT64 a{},b{};
        // The clock can be known before the two stamps are.
        bool ready=false;
        for(unsigned i=0;i<4000 && !ready;++i) {
            ready=r.ctx->GetData(clock.Get(),&f,sizeof f,0)==S_OK && r.ctx->GetData(from.Get(),&a,sizeof a,0)==S_OK &&
                  r.ctx->GetData(to.Get(),&b,sizeof b,0)==S_OK;
            if(!ready) Sleep(1);
        }
        expect(ready && f.Frequency,"GPU time of the pass");
        return f.Disjoint ? -1. : 1000.*double(b-a)/double(f.Frequency)/passes;
    };
    timed(fixed);timed(open); // first use
    std::vector<double> a,b;
    for(unsigned i=0;i<rounds;++i) {
        double x,y;
        if(i%2){y=timed(open);x=timed(fixed);}else{x=timed(fixed);y=timed(open);}
        if(x>0 && y>0) {a.push_back(x);b.push_back(y);}
    }
    expect(a.size()>=3,"The GPU clock was interrupted too often");
    std::sort(a.begin(),a.end());std::sort(b.begin(),b.end());
    // Bytes in the two pictures after the last pass.
    const bool same=fixed.read(r.ctx.Get(),side,side)==open.read(r.ctx.Get(),side,side);
    std::printf("%s at %u px, GPU ms, median / cheapest of %u rounds. Scratch and copy %.3f / %.3f, "
                "drawn into the picture %.3f / %.3f. Same bytes %s.\n",reference?"Light reference":"One solid pass of one eye",side,unsigned(a.size()),a[a.size()/2],a[0],
                b[b.size()/2],b[0],same?"yes":"NO");
    expect(same,"The two ways left different pictures");
}
void replay(Renderer& r,bool nearLast) {
    auto draw=fixture(nearLast);
    SurfaceMesh mesh;
    const auto report=replaySnapshots({draw},&mesh);
    std::puts(report.c_str());
    expect(mesh.parts.size()==1 && mesh.parts.front().draw==0 && mesh.vertices.size()==18,
           "Stream output did not contain six complete instanced triangles");
    expect(std::abs(mesh.parts.front().source.unitsPerMeter-units)<.01f,"Wrong instance calibration");
    unsigned close=0,left=0,right=0;
    for(const auto& p:mesh.vertices) {
        if(std::abs(p.z-2)<.001f) ++close;
        if(std::abs(p.z-4)<.001f && p.x< -2.f) ++left;
        if(std::abs(p.z-4)<.001f && p.x>  2.f) ++right;
    }
    expect(close==6 && left==3 && right==3,"Repeated or missing instances in stream output");
    r.native.init(r.device.Get(),{draw},mesh);
    expect(r.native.count()==1 && !r.native.failed(),"Instanced material rejected");
    r.verify(-1);
    r.verify(1);
    if(!nearLast) sharedSurfacePages(r,mesh);
    auto& t=draw.material->textures[0];
    t=std::make_shared<TransientImage>(*t);
    r.native.init(r.device.Get(),{draw},mesh);
    expect(r.native.hits()==1 && r.native.instances()==3,"Identical private texture was not reused");
    r.verify(1);
    expect(r.native.bufferHits()==4 && r.native.programHits()==2 && r.native.layoutHits()==1,
           "Identical buffers or program bindings were rebuilt");
    draw.cull=D3D11_CULL_BACK;
    r.native.init(r.device.Get(),{draw},mesh);
    r.verify(-1);
    draw.frontCCW=true;
    r.native.init(r.device.Get(),{draw},mesh);
    r.verify(-1,true);
    draw.cull=D3D11_CULL_FRONT;
    r.native.init(r.device.Get(),{draw},mesh);
    r.verify(1);
    draw.instances[1]^=1; // between fingerprint taps
    r.native.init(r.device.Get(),{draw},mesh);
    expect(r.native.bufferCreates()==1 && r.native.bufferHits()==3,"Mutable instance bytes used stale content");
    t->pixels[0]^=1; // same owner, new content
    r.native.init(r.device.Get(),{draw},mesh);
    expect(!r.native.hits() && r.native.count()==1,"Accepted stale content from an earlier batch");
    draw.displayEncoded=true;
    const uint32_t mid=0xff808080;
    std::memcpy(t->pixels.data(),&red,4);
    std::memcpy(t->pixels.data()+4,&mid,4);
    r.native.init(r.device.Get(),{draw},mesh);
    r.verify(-1,false,mid);
    r.verify(1,false,mid);
    plainTarget(r,mid);
    plainReference(r,width,height);
    refusedPicture(r);
    std::puts("PASS: a picture the card refused is asked for again after a while.");
    draw.instances.pop_back();
    r.native.init(r.device.Get(),{draw},mesh);
    expect(!r.native.count(),"Accepted truncated instance buffer");
    replaySnapshots({draw},&mesh);
    expect(mesh.parts.empty() && mesh.vertices.empty(),"Calibrated truncated instance buffer");
}
} // namespace
int main(int argc,char** argv) try {
    if((argc==2 || argc==3) && (!std::strcmp(argv[1],"--canopy-hardware") || !std::strcmp(argv[1],"--canopy"))) {
        Renderer r(!std::strcmp(argv[1],"--canopy")?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE);
        if(!r.device) return 77;
        canopy(r,argc==3?std::filesystem::path(argv[2]):std::filesystem::path{});
        expect(r.device->GetDeviceRemovedReason()==S_OK,"Lost canopy device");
        return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"--position-hardware")) {
        Renderer gpu(D3D_DRIVER_TYPE_HARDWARE);
        if(!gpu.device) return 77;
        positionTextures(gpu);
        directProjection(gpu);
        expect(gpu.device->GetDeviceRemovedReason()==S_OK,"Lost position map device");
        return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"--reference-hardware")) {
        Renderer gpu(D3D_DRIVER_TYPE_HARDWARE);
        if(!gpu.device)return 77;
        for(UINT n:{1821u,3036u})plainCost(gpu,n,true);
        expect(gpu.device->GetDeviceRemovedReason()==S_OK,"Lost reference device");
        return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"--plain-hardware")) {
        Renderer gpu(D3D_DRIVER_TYPE_HARDWARE);
        if(!gpu.device) return 77;
        plainCost(gpu);
        expect(gpu.device->GetDeviceRemovedReason()==S_OK,"Lost plain picture device");
        return 0;
    }
    expect(argc==1,"Unrecognised instance test option");
    Renderer r;
    replay(r,false);
    replay(r,true);
    directProjection(r);
    shaderTurn(r);
    walking(r);
    individualPlacement(r);
    positionTextures(r);
    retiredBatch(r);
    expect(r.device->GetDeviceRemovedReason()==S_OK,"Lost instance device");
    std::puts("PASS: instanced stream calibration, three UV selections, two draw orders, 8/4 px disparity and truncation.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Instance test failed. %s\n",e.what());
    return 1;
}
