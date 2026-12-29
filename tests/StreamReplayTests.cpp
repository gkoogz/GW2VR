// Hardware fixture only. The source device issues copies. All rendering
// and readback for comparison take place on the independent eye device.
#include "GeometryPages.h"
#include "NativeStereo.h"
#include <d3dcompiler.h>
#include <array>
#include <cstdio>
#include <future>
#include <string_view>

namespace {
using namespace vr;
constexpr UINT side=256;
constexpr UINT colors[]{0xff0000ff,0xff00ff00,0xffff0000};
void expect(bool pass,const char* why) {
    if(!pass) throw std::runtime_error(why);
}
struct Device {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    bool create(IDXGIAdapter* adapter=nullptr) {
        return SUCCEEDED(D3D11CreateDevice(adapter,adapter?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_HARDWARE,
            nullptr,adapter?0u:UINT(D3D11_CREATE_DEVICE_SINGLETHREADED),nullptr,0,D3D11_SDK_VERSION,
            &dev,nullptr,&ctx));
    }
    void fence() {
        D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> event;
        check(dev->CreateQuery(&desc,&event),"create host event");
        ctx->End(event.Get());
        ctx->Flush();
        const auto end=GetTickCount64()+3000;
        HRESULT result;
        while((result=ctx->GetData(event.Get(),nullptr,0,0))==S_FALSE) {
            expect(GetTickCount64()<end,"host event timed out");
            Sleep(1);
        }
        check(result,"source capture failed");
    }
};
std::vector<uint8_t> compile(const char* source,const char* target) {
    ComPtr<ID3DBlob> code;
    check(D3DCompile(source,std::strlen(source),nullptr,nullptr,nullptr,"main",target,0,0,&code,nullptr),
          "compile replay fixture");
    const auto p=static_cast<const uint8_t*>(code->GetBufferPointer());
    return {p,p+code->GetBufferSize()};
}
struct Scene {
    std::vector<Snapshot> draws;
    SurfaceMesh mesh;
    Scene() {
        const auto clip=ClipSource::perspective({1,1},1,.1f,100);
        auto vs=std::make_shared<Program>();
        vs->code=compile(R"(
            cbuffer Camera : register(b0) {float4 lens;};
            struct V {float4 pos:SV_Position; float2 uv:TEXCOORD0;};
            V main(float3 p:POSITION) {
                V o; o.pos=float4(p.xy,p.z*lens.x+lens.y,p.z); o.uv=lens.zw; return o;
            })","vs_5_0");
        auto m=std::make_shared<Material>();
        auto& ps=*(m->program=std::make_shared<PixelProgram>());
        ps.textures=ps.samplers=1;
        ps.code=compile(R"(
            Texture2D<float4> palette:register(t0);
            SamplerState pointFilter:register(s0);
            float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                return palette.Sample(pointFilter,uv);
            })","ps_5_0");
        auto& image=*(m->textures[0]=std::make_shared<TransientImage>());
        image.w=3;image.h=1;image.pitch=12;image.format=DXGI_FORMAT_R8G8B8A8_UNORM;
        image.pixels.resize(sizeof(colors));
        std::memcpy(image.pixels.data(),colors,sizeof(colors));
        auto& sampler=m->samplers[0];
        sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
        sampler.MaxLOD=D3D11_FLOAT32_MAX;
        sampler.MaxAnisotropy=1;
        // Green occludes the overlapping far red and blue panels. Blue
        // stays on the ordinary CPU path to exercise both kinds in one batch.
        for(UINT i=0;i<3;++i) {
            auto& d=draws.emplace_back();
            d.vs=vs;
            d.material=m;
            d.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0}};
            const auto x=(float(i)-1)*.48f,z=i==1?1.8f:4.f;
            const float quad[]{(x-.32f)*z,-.42f*z,z,(x-.32f)*z,.42f*z,z,
                               (x+.32f)*z,-.42f*z,z,(x+.32f)*z,.42f*z,z};
            d.stride=12;
            d.indices={0,1,2,2,1,3};
            d.vb.resize(sizeof(quad));
            std::memcpy(d.vb.data(),quad,sizeof(quad));
            const float cb[]{clip.zScale,clip.zBias,(i+.5f)/3,.5f};
            d.cb.resize(sizeof(cb));
            std::memcpy(d.cb.data(),cb,sizeof(cb));
            mesh.parts.push_back({i,clip});
        }
    }
    void upload(Device& source,StreamPublisher& publisher) {
        // Neither draw begins at byte zero. The first crosses a tile
        // boundary; the second reuses the same input with changed vertices.
        constexpr UINT padding=65520;
        std::vector<uint8_t> data(padding+48);
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=UINT(data.size());d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        ComPtr<ID3D11Buffer> vb;
        check(source.dev->CreateBuffer(&d,nullptr,&vb),"test mutable vertex buffer");
        // Match GeometryPages, including after destroying and reopening the
        // stream on these devices. A 1 MiB test pool produced shifted tile
        // data after reinitialization on the development adapter.
        expect(publisher.begin(source.ctx.Get(),GeometryPages::streamCapacity),"publisher unavailable");
        for(UINT i=0;i<2;++i) {
            auto& draw=draws[i];
            std::memcpy(data.data()+padding,draw.vb.data(),draw.vb.size());
            source.ctx->UpdateSubresource(vb.Get(),0,nullptr,data.data(),0,0);
            UINT offset{};
            expect(publisher.append(source.ctx.Get(),vb.Get(),0,d.ByteWidth,offset),"vertex slice");
            draw.vbOffset=offset+padding;
            draw.vbBytes=UINT(draw.vb.size());
            draw.vb.clear();
        }
        auto ticket=publisher.seal(source.ctx.Get());
        expect(ticket && ticket->bytes==draws[1].vbOffset+draws[1].vbBytes,"wrong transfer extent");
        draws[0].streamedVB=draws[1].streamedVB=ticket;
        source.fence();
    }
};
struct Image {
    std::vector<UINT> color,depth;
};
struct Target {
    Device& eye;
    ComPtr<ID3D11Texture2D> output;
    ComPtr<ID3D11RenderTargetView> view;
    const UINT extent;
    explicit Target(Device& device,UINT size=side):eye(device),extent(size) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=extent;
        d.MipLevels=d.SampleDesc.Count=d.ArraySize=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        check(eye.dev->CreateTexture2D(&d,nullptr,&output),"eye color");
        check(eye.dev->CreateRenderTargetView(output.Get(),nullptr,&view),"eye target");
    }
    std::vector<UINT> read(ID3D11Resource* resource,DXGI_FORMAT format) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=extent;
        d.MipLevels=d.SampleDesc.Count=d.ArraySize=1;
        d.Format=format;
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        check(eye.dev->CreateTexture2D(&d,nullptr,&staging),"compare staging");
        eye.ctx->CopyResource(staging.Get(),resource);
        std::vector<UINT> pixels(size_t(extent)*extent);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(eye.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m),"compare map");
        for(UINT y=0;y<extent;++y)
            std::memcpy(pixels.data()+extent*y,static_cast<const BYTE*>(m.pData)+size_t(m.RowPitch)*y,extent*4);
        eye.ctx->Unmap(staging.Get(),0);
        return pixels;
    }
    Image render(NativeStereo& renderer,float offset,bool untextured=false,bool reuse=true,
                 bool overlays=false,bool merged=true,bool rear=false,float tangent=0,NeutralLight* replacement=nullptr) {
        Eye pose;
        pose.position[0]=offset;
        if(rear) {pose.orientation[1]=1;pose.orientation[3]=0;}
        if(tangent>0) {pose.left=-tangent;pose.right=tangent;}
        renderer.draw(eye.ctx.Get(),view.Get(),extent,extent,pose,untextured,reuse,overlays,merged,replacement);
        ComPtr<ID3D11Resource> depth;
        renderer.depthView()->GetResource(&depth);
        return {read(output.Get(),DXGI_FORMAT_R8G8B8A8_UNORM),read(depth.Get(),DXGI_FORMAT_R32_FLOAT)};
    }
};
#include "PlacementPageTests.inl"
#include "PackingTests.inl"
#include "SceneryBudgetTests.inl"
#include "HistoryDrawCost.inl"
#include "ResidentIndexTests.inl"

// A narrow source misses the red post after only 63 cm of camera travel.
// An independent wider view can still see it. A blue live actor crosses
// each eye, then the source looks back at the post after it was removed.
void compareCatalog(Device& eyes,Target& target,const Scene& scene,bool stall) {
    auto vs=std::make_shared<Program>();
    vs->code=compile(R"(
        cbuffer Camera : register(b0) { row_major float4x4 wvp; float4 shade; };
        struct V {float4 pos:SV_Position; float2 uv:TEXCOORD0;};
        V main(float3 p:POSITION) {
            V o; o.pos=mul(float4(p,1),wvp); o.uv=shade.xy; return o;
        })","vs_5_0");
    const auto clip=ClipSource::perspective({1,1},1,.1f,100);
    auto material=std::make_shared<Material>(*scene.draws[0].material);
    material->program=std::make_shared<PixelProgram>(*material->program);
    material->program->fixedCoverage=true;
    auto post=[&](unsigned color,float x,float z,bool actor=false,unsigned rows=6) {
        auto s=scene.draws.at(color);
        s.vs=vs;s.material=material;
        s.indices.clear();s.vb.clear();
        if(actor) s.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R32G32B32_FLOAT,0});
        for(unsigned j=0;j<=rows;++j) {
            const float halfWidth=.36f-.055f*color;
            const auto y=float(j)*2/rows-1;
            const float row[]={-halfWidth,y,0,halfWidth,y,0};
            auto ptr=reinterpret_cast<const uint8_t*>(row);
            s.vb.insert(s.vb.end(),ptr,ptr+sizeof row);
            if(j) for(unsigned k:{0u,2u,1u,1u,2u,3u}) s.indices.push_back((j-1)*2+k);
        }
        const float cb[]={1,0,0,0, 0,1,0,0, 0,0,clip.zScale,1, x,0,z*clip.zScale+clip.zBias,z,
                          (color+.5f)/3,.5f,0,0};
        s.cb.resize(sizeof cb);
        std::memcpy(s.cb.data(),cb,sizeof cb);
        return s;
    };
    scenery::CameraFit fit;
    scenery::Catalog catalog;
    std::unique_ptr<NativeStereo> live;
    good_render::Camera previous{};
    WalkAvatar avatar{{30,0,73},true};
    const float sweep[]={.24f,.12f,0,-.63f,-.68f,-.70f,0,-.66f};
    unsigned verified=0;
    for(unsigned i=0;i<std::size(sweep);++i) {
        good_render::Camera camera{};
        camera.front[2]=camera.up[1]=1;
        camera.aspect=1;camera.fov=1.5707963268f;
        camera.position[0]=30+sweep[i];camera.position[1]=2;camera.position[2]=70;
        const auto time=1000+90*i;
        const bool expectHeld=i>=3 && i<6;
        auto prop=post(0,9.75f-sweep[i],10);
        std::vector<Snapshot> draws{post(1,-4-sweep[i],8),post(2,float(i)*.39f-1.25f,4,true)};
        SurfaceMesh mesh;
        mesh.parts={{0,clip},{1,clip}};
        if(i<3) {
            draws.push_back(prop);
            mesh.parts.push_back({2,clip});
            // An idle bystander and a separate rigid accessory have the
            // same stable motion history as the prop. Both leave the
            // desktop view at the same time as the prop. Neither may stay.
            draws.push_back(post(2,6.9f-sweep[i],7,true,7));
            mesh.parts.push_back({3,clip});
            draws.push_back(post(2,4.65f-sweep[i],5,false,8));
            mesh.parts.push_back({4,clip});
        }
        scenery::Evidence evidence;
        evidence.fit=fit.update(camera,avatar,draws,mesh,i+1,time);
        auto fringe=catalog.update(camera,avatar,draws,fit.landmarks(),i+1,time,evidence,fit.actors());
        expect(fringe.missing.size()==unsigned(expectHeld),"Unexpected active object permits");
        if(i==2) {
            expect(fit.actors().size()==2,"Both moving and idle actors must be located");
            expect(fringe.tag(3)<=scenery::liveOnly,"Idle actor admitted with stationary scenery");
            expect(fringe.tag(4)==scenery::liveOnly,"Idle actor gear admitted with stationary scenery");
            expect(fringe.tag(2)>scenery::liveOnly,"Separate scenery didn't get past actor protection");
        }
        auto current=std::make_unique<NativeStereo>();
        current->init(eyes.dev.Get(),draws,mesh,{},true,nullptr,{},nullptr,nullptr,std::move(fringe));
        expect(current->count()==draws.size(),"Live actor or scenery failed to prepare");
        if(live) current->rollAngles(*live,previous,time-90,camera,time,avatar,avatar);
        current->beginPair(time+12);
        expect(current->heldObjects()==unsigned(expectHeld) && current->earlyObjects()==unsigned(expectHeld),
               "Wrong number of objects held across small movement");
        if(expectHeld) {draws.push_back(prop);mesh.parts.push_back({2,clip});}
        NativeStereo reference;
        reference.init(eyes.dev.Get(),draws,mesh);
        for(float x:{-.032f,.032f}) {
            const auto truth=target.render(reference,x,false,true,false,false,false,1.25f);
            const auto actual=target.render(*current,x,false,true,false,true,false,1.25f);
            expect(actual.color==truth.color && actual.depth==truth.depth,
                   "Wider scene colors or depth diverged, stale actor, or prop not retired");
            expect(std::count(actual.color.begin(),actual.color.end(),colors[2])>100,
                   "Current character not visible in the catalog test");
            unsigned atEdge=0;
            for(unsigned y=0;y<side;++y) for(unsigned col=side*4/5;col<side;++col)
                atEdge+=actual.color[y*side+col]==colors[2];
            expect(i<3?atEdge>100:atEdge==0,"Idle actor missing from live view or left a ghost at the edge");
            if(expectHeld) {
                const auto narrow=target.render(*current,x,false,true,false,false,false,1.25f);
                expect(std::count(narrow.color.begin(),narrow.color.end(),colors[0])==0 &&
                       std::count(actual.color.begin(),actual.color.end(),colors[0])>100,
                       "Wider cone did not restore the absent edge post");
                ++verified;
            }
        }
        if(stall && i==5) {
            current->beginPair(time+scenery::Fringe::maxAge+1);
            for(float x:{-.032f,.032f}) {
                auto stale=target.render(*current,x,false,true,false,true,false,1.25f);
                expect(std::count(stale.color.begin(),stale.color.end(),colors[0])==0,
                       "Repeating the same pair extended a missing object's lifetime");
            }
        }
        previous=camera;live=std::move(current);
    }
    expect(verified==6,"Not all missing edge views tested");
    std::puts("PASS: early edge retention matched uncropped color and depth in both eyes with a live actor, a despawned actor and gear, and a destroyed prop.");
}
// GW2 bakes most scenery into world coordinates. Every such draw shares
// one placement at the map origin, so only its exact matrix and shape can
// identify it. The source drops the red post, restores it, then drops it
// again, all within one small turn and after the only wide view was saved.
void compareStill(Device& eyes,Target& target,const Scene& scene) {
    auto vs=std::make_shared<Program>();
    vs->code=compile(R"(
        cbuffer Camera : register(b0) {
            row_major float4x4 wvp; float4 world[4],view[4]; float4 shade,spare[3];
        };
        struct V {float4 pos:SV_Position; float2 uv:TEXCOORD0;};
        V main(float3 p:POSITION) {
            V o; o.pos=mul(float4(p,1),wvp); o.uv=shade.xy; return o;
        })","vs_5_0");
    const auto clip=ClipSource::perspective({1,1},1,.1f,100);
    auto material=std::make_shared<Material>(*scene.draws[0].material);
    material->program=std::make_shared<PixelProgram>(*material->program);
    material->program->fixedCoverage=true;
    const auto baked=[&](unsigned color,float x,float z,const good_render::Camera& camera,unsigned rows) {
        auto s=scene.draws.at(color);
        s.vs=vs;s.material=material;
        s.indices.clear();s.vb.clear();
        for(unsigned j=0;j<=rows;++j) {
            const float y=2+float(j)*2/rows-1,row[]={x-.3f,y,z,x+.3f,y,z};
            const auto* bytes=reinterpret_cast<const uint8_t*>(row);
            s.vb.insert(s.vb.end(),bytes,bytes+sizeof row);
            if(j) for(unsigned k:{0u,2u,1u,1u,2u,3u}) s.indices.push_back((j-1)*2+k);
        }
        const float* c=camera.position;
        const float cb[]={1,0,0,0, 0,1,0,0, 0,0,clip.zScale,1, -c[0],-c[1],-c[2]*clip.zScale+clip.zBias,-c[2],
                          1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1,
                          1,0,0,-c[0], 0,1,0,-c[1], 0,0,1,-c[2], 0,0,0,1,
                          (color+.5f)/3,.5f,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0};
        s.cb.resize(sizeof cb);
        std::memcpy(s.cb.data(),cb,sizeof cb);
        return s;
    };
    scenery::CameraFit fit;
    scenery::Catalog catalog;
    scenery::MotionHistory motion;
    std::unique_ptr<NativeStereo> live;
    good_render::Camera previous{};
    const WalkAvatar avatar{{30,0,73},true};
    struct Step {float x;bool post,held;};
    const Step steps[]={{.60f,false,false},{.48f,true,false},{.36f,true,false},{.24f,true,false},{.12f,true,false},
                        {-.60f,false,true},{-.66f,false,true},{.10f,true,false},{-.62f,false,true},{-.70f,false,true}};
    unsigned verified=0;
    for(unsigned i=0;i<std::size(steps);++i) {
        good_render::Camera camera{};
        camera.front[2]=camera.up[1]=1;
        camera.aspect=1;camera.fov=1.5707963268f;
        camera.position[0]=30+steps[i].x;camera.position[1]=2;camera.position[2]=70;
        const uint64_t time=1000+90*i;
        std::vector<Snapshot> draws{baked(1,26,78,camera,7),baked(2,30,76,camera,8)};
        SurfaceMesh mesh;
        mesh.parts={{0,clip},{1,clip}};
        const auto post=baked(0,39.75f,80,camera,6);
        if(steps[i].post) {draws.push_back(post);mesh.parts.push_back({2,clip});}
        scenery::Evidence evidence;
        evidence.fit=fit.update(camera,avatar,draws,mesh,i+1,time);
        auto fringe=catalog.update(camera,avatar,draws,fit.landmarks(),i+1,time,evidence,fit.actors());
        expect(!evidence.candidates,"Shared world placement mistaken for an object position");
        fringe.motion=motion.update(camera,avatar,draws,mesh,i+1,time);
        auto current=std::make_unique<NativeStereo>();
        current->init(eyes.dev.Get(),draws,mesh,{},true,nullptr,{},nullptr,nullptr,std::move(fringe));
        if(live) current->rollAngles(*live,previous,time-90,camera,time,avatar,avatar);
        current->beginPair(time+12);
        if(steps[i].held) {draws.push_back(post);mesh.parts.push_back({2,clip});}
        NativeStereo reference;
        reference.init(eyes.dev.Get(),draws,mesh);
        for(float x:{-.032f,.032f}) {
            const auto truth=target.render(reference,x,false,true,false,false,false,1.25f);
            const auto actual=target.render(*current,x,false,true,false,true,false,1.25f);
            if(steps[i].held) expect(std::count(actual.color.begin(),actual.color.end(),colors[0])>100,
                                     "World space scenery disappeared during a small turn");
            // World coordinates pass through a second camera transform.
            // Allow rounding in depth and a texel along the silhouette.
            unsigned colour=0,depth=0;
            for(size_t k=0;k<truth.color.size();++k) {
                colour+=actual.color[k]!=truth.color[k];
                float a,b;
                std::memcpy(&a,&actual.depth[k],4);std::memcpy(&b,&truth.depth[k],4);
                depth+=actual.color[k]==truth.color[k] && std::abs(a-b)>.00002f*std::max(a,b);
            }
            if(colour || depth) std::printf("Step %u eye %.3f | colour %u depth %u\n",i,x,colour,depth);
            expect(colour<=8 && !depth,"Retained world space scenery differs from the original");
            verified+=steps[i].held;
        }
        if(i+1==std::size(steps)) {
            // Last seen at step 7. Repeating a pair cannot extend it.
            current->beginPair(1000+90*7+scenery::Fringe::maxAge+1);
            const auto stale=target.render(*current,0,false,true,false,true,false,1.25f);
            expect(!std::count(stale.color.begin(),stale.color.end(),colors[0]),"Narrow view outlived its limit");
        }
        previous=camera;live=std::move(current);
    }
    expect(verified==8,"Not all world space gaps tested");
    std::puts("PASS: world space scenery stayed in both eyes through two source culls between wide views, then expired.");
}
// Optional hardware measurement. Only this fixture waits for counters.
// The headset's timing queries never block submission.
int sceneryCost(Device& device) {
    auto* ctx=device.ctx.Get();
    auto* gpu=device.dev.Get();
    constexpr UINT extent=1973,n=256;
    constexpr UINT64 pairTriangles=2*2*n*n;
    Target target(device,extent);
    Scene scene;
    const auto clip=scene.mesh.parts[0].source;
    SurfaceMesh single;
    single.parts={{0,clip}};
    auto plane=[&](unsigned color,float z) {
        auto d=scene.draws[color];
        d.indices.clear();
        d.indices.reserve(n*n*6);
        std::vector<float> vertices;
        vertices.reserve((n+1)*(n+1)*3);
        for(unsigned j=0;j<=n;++j) for(unsigned i=0;i<=n;++i) {
            vertices.push_back(6.f*i/n-3);
            vertices.push_back(6.f*j/n-3);
            vertices.push_back(z);
            if(i<n && j<n) {
                const auto k=i+j*(n+1);
                for(unsigned index:{k,k+n+1,k+1,k+1,k+n+1,k+n+2}) d.indices.push_back(index);
            }
        }
        d.vb.resize(vertices.size()*sizeof(float));
        std::memcpy(d.vb.data(),vertices.data(),d.vb.size());
        return d;
    };
    NativeStereo group[3];
    for(unsigned pass=0;pass<3;++pass) {
        NativeStereo from;
        from.init(gpu,{plane(0,pass==2?6.f:5.244f)},single);
        auto& to=group[pass];
        to.init(gpu,{plane(1,4)},single);
        good_render::Camera a{},b{};
        a.position[2]=-1.25f;
        a.front[2]=b.front[2]=a.up[1]=b.up[1]=1;
        expect(to.rollAngles(from,a,1000,b,1070),"Overlapping surface unavailable");
        to.draw(ctx,target.view.Get(),extent,extent,Eye{},false,true,false,false);
        if(pass) to.keepPrimaryDepth(clip.lens);
    }
    auto query=[&](D3D11_QUERY type) {
        ComPtr<ID3D11Query> q;
        const D3D11_QUERY_DESC d{type,0};
        check(gpu->CreateQuery(&d,&q),"Scenery measurement query");
        return q;
    };
    auto clock=query(D3D11_QUERY_TIMESTAMP_DISJOINT);
    auto first=query(D3D11_QUERY_TIMESTAMP),last=query(D3D11_QUERY_TIMESTAMP);
    auto pipeline=query(D3D11_QUERY_PIPELINE_STATISTICS);
    constexpr const char* labels[]={"current","both unchecked","overlap checked","distinct checked"};
    std::array<std::vector<double>,4> samples;
    std::array<D3D11_QUERY_DATA_PIPELINE_STATISTICS,4> counters{};
    for(unsigned i=0;i<64;++i) {
        const auto t=i%4;
        auto& to=group[t?t-1:0];
        ctx->Begin(clock.Get());
        ctx->Begin(pipeline.Get());
        ctx->End(first.Get());
        for(float ipd:{-.032f,.032f}) {
            Eye pose;
            pose.position[0]=ipd;
            to.draw(ctx,target.view.Get(),extent,extent,pose,false,true,false,t!=0);
        }
        ctx->End(last.Get());
        ctx->End(pipeline.Get());
        ctx->End(clock.Get());
        device.fence();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
        UINT64 start=0,end=0;
        auto& stats=counters[t];
        if(ctx->GetData(clock.Get(),&freq,sizeof(freq),0)!=S_OK || freq.Disjoint || !freq.Frequency ||
           ctx->GetData(first.Get(),&start,sizeof(start),0)!=S_OK ||
           ctx->GetData(last.Get(),&end,sizeof(end),0)!=S_OK || end<start ||
           ctx->GetData(pipeline.Get(),&stats,sizeof(stats),0)!=S_OK) continue;
        if(i>=12) samples[t].push_back(1000.*double(end-start)/freq.Frequency);
    }
    for(size_t t=0;t<samples.size();++t) {
        auto& times=samples[t];
        if(times.empty()) {std::puts("SKIP: no valid GPU samples");return 77;}
        std::sort(times.begin(),times.end());
        const auto& p=counters[t];
        std::printf("%s | %llu submitted, %llu emitted, %llu PS invocations, %zu samples, GPU median %.5f ms\n",
                    labels[t],p.GSInvocations,p.GSPrimitives,p.PSInvocations,times.size(),times[times.size()/2]);
        expect(p.GSInvocations==(t?2:1)*pairTriangles,"Unexpected stereo mesh size");
        if(t==2) expect(p.GSPrimitives>=pairTriangles && p.GSPrimitives<pairTriangles*11/10,
                        "Expected most of the redundant mesh to be rejected");
        else expect(p.GSPrimitives==p.GSInvocations,"Unexpected rejection of a separate surface");
    }
    return 0;
}
void compareFreshSurface(Device& eyes,Target& target,const Scene& scene) {
    // Two versions of the same ground patch with a 6 mm discrepancy.
    // A displaced fragment outside the desktop frustum must remain visible.
    const auto clip=scene.mesh.parts[0].source;
    SurfaceMesh mesh;
    mesh.parts={{0,clip}};
    auto panel=[&](unsigned color,float center,float half,float z,float source) {
        auto draw=scene.draws[color];
        const float quad[]={center-half,-.75f,z-source,center-half,.75f,z-source,
                            center+half,-.75f,z-source,center+half,.75f,z-source};
        std::memcpy(draw.vb.data(),quad,sizeof quad);
        return draw;
    };
    good_render::Camera old{},current{};
    old.front[2]=old.up[1]=current.front[2]=current.up[1]=1;
    old.position[2]=-1.25f;
    NativeStereo combined;
    for(int pass=0;pass<2;++pass) {
        NativeStereo earlier,truth;
        const auto live=panel(1,0,1.5f,4,0);
        const auto outer=panel(2,4.4f,.18f,4,0);
        const auto stale=panel(0,0,1.25f,3.994f,-1.25f);
        SurfaceMesh both;
        both.parts={{0,clip},{1,clip}};
        earlier.init(eyes.dev.Get(),{stale,panel(2,4.4f,.18f,4,-1.25f)},both);
        combined.init(eyes.dev.Get(),{live},mesh);
        truth.init(eyes.dev.Get(),{live,outer},both);
        expect(combined.rollAngles(earlier,old,1000,current,1100),"Missing source history");
        auto before=target.render(combined,0,false,true,false,true,false,1.25f);
        expect(std::count(before.color.begin(),before.color.end(),colors[0])>1000,
               "Fixture missed the original overlap or stale reference survived reuse");
        target.render(combined,0,false,true,false,false);
        combined.keepPrimaryDepth(clip.lens);
        for(float x:{-.032f,.032f}) {
            auto reference=target.render(truth,x,false,true,false,false,false,1.25f);
            auto actual=target.render(combined,x,false,true,false,true,false,1.25f);
            unsigned changed=0,depthMismatch=0,maxDelta=0;
            for(size_t k=0;k<reference.color.size();++k) {
                changed+=reference.color[k]!=actual.color[k];
                if(reference.depth[k]!=actual.depth[k]) {
                    ++depthMismatch;
                    maxDelta=std::max(maxDelta,UINT(std::abs(int(reference.depth[k])-int(actual.depth[k]))));
                }
            }
            std::printf("Fresh surface %d at %.3f | red %u blue %u | color %u depth %u delta %u\n",pass,x,
                unsigned(std::count(actual.color.begin(),actual.color.end(),colors[0])),
                unsigned(std::count(actual.color.begin(),actual.color.end(),colors[2])),changed,depthMismatch,maxDelta);
            expect(std::count(reference.color.begin(),reference.color.end(),colors[2])>100 &&
                   reference.color==actual.color && reference.depth==actual.depth,
                   "Historical patch moved fresh pixels or the offscreen post was lost");
        }
        ComPtr<ID3D11ShaderResourceView> bound;
        eyes.ctx->GSGetShaderResources(0,1,&bound);
        expect(!bound,"Reference depth leaked to another pass");
    }
    std::puts("PASS: current surface wins a 6 mm discrepancy, offscreen geometry and exact stereo depth survive reuse.");
}
void compareGearHistory(Device& eyes,Target& target,const Scene& scene) {
    // Use game-scale clip coordinates and a camera facing world +X. The
    // whole old scene shares one opaque draw, without skinning attributes.
    constexpr float units=39.37f;
    const auto clip=ClipSource::perspective({1,1},units,.1f*units,100.f*units);
    SurfaceMesh mesh;
    mesh.parts.push_back({0,clip});
    auto blank=[&](unsigned color) {
        auto d=scene.draws[color];
        d.indices.clear(); d.vb.clear();
        const float projection[]{clip.zScale,clip.zBias};
        std::memcpy(d.cb.data(),projection,sizeof(projection));
        return d;
    };
    auto quad=[&](Snapshot& d,float x,float y,float halfWidth,float halfHeight,float halfDepth=0.f) {
        const auto first=UINT(d.vb.size()/d.stride);
        for(int vx:{-1,1}) for(int vy:{-1,1}) {
            const float p[]{(x+vx*halfWidth)*units,(y+vy*halfHeight)*units,(4+vy*halfDepth)*units};
            auto start=d.vb.size();
            d.vb.resize(start+sizeof(p));
            std::memcpy(d.vb.data()+start,p,sizeof(p));
        }
        for(unsigned i:{0u,1u,2u,2u,1u,3u}) d.indices.push_back(first+i);
    };
    auto scenery=blank(0);
    quad(scenery,0,-2,.5f,0,.6f);    // Floor directly below the character.
    quad(scenery,0,.6f,1.6f,.25f);   // Broad wall inside the exclusion radius.
    quad(scenery,2.45f,1,.2f,.3f);   // Small prop away from the captured feet.
    auto withGear=scenery;
    quad(withGear,0,-.5f,.8f,.1f);   // Rigid rifle.
    quad(withGear,0,1.7f,.5f,.3f);   // Mounted rider's equipment.
    auto fresh=blank(1);
    quad(fresh,2.4f,-.5f,.8f,.1f);   // Same weapon after a 3.5 m strafe.
    good_render::Camera old{};
    old.front[0]=old.up[1]=1;
    old.position[0]=30;old.position[1]=2;old.position[2]=1200;
    auto current=old;
    current.position[2]-=1.1f;
    const WalkAvatar feet{{34,0,1200},true},moved{{34,0,1196.5f},true};
    for(bool seeded:{false,true}) {
        current.front[0]=seeded?-1.f:1.f;
        auto build=[&](NativeStereo& next,const Snapshot& previous,bool tracked) {
            NativeStereo prior;
            prior.init(eyes.dev.Get(),{previous},mesh);
            next.init(eyes.dev.Get(),{fresh},mesh);
            const auto avatar=tracked?feet:WalkAvatar{};
            if(seeded) {
                NativeStereo sweep;
                sweep.init(eyes.dev.Get(),{fresh},mesh);
                CameraDelta delta;
                expect(relativeCamera(old,current,delta) && sweep.append(std::move(prior),delta,true,1000) &&
                       next.seedWalking(sweep,current,current,1100,avatar),"Gear sweep setup failed");
            } else {
                expect(next.rollAngles(prior,old,1000,current,1100,avatar,moved),"Gear history setup failed");
            }
        };
        NativeStereo reference,untracked,filtered;
        build(reference,scenery,false);
        build(untracked,withGear,false);
        build(filtered,withGear,true);
        for(float x:{-.032f,.032f}) {
            auto render=[&](NativeStereo& r){return target.render(r,x,false,true,false,true,seeded);};
            const auto wanted=render(reference),ghost=render(untracked),clean=render(filtered);
            expect(wanted.color!=ghost.color && wanted.depth!=ghost.depth,"Fixture did not expose stale gear");
            expect(wanted.color==clean.color && wanted.depth==clean.depth &&
                   std::count(clean.color.begin(),clean.color.end(),colors[0])>500,
                   "Old gear persisted or adjacent scenery changed");
            if(!seeded) expect(std::count(clean.color.begin(),clean.color.end(),colors[1])>100,
                               "Current equipment disappeared");
        }
    }
    std::puts("PASS: both eyes reject rigid gear in walking and sweep history while preserving scenery.");
}
void compareImageHistory(Device& eyes,Target& target,const Scene& pristine) {
    const auto compact=vr::switches::compactHistory.on(),share=vr::switches::shareHistory.on();
    auto camera=[](float z) {
        good_render::Camera c{};
        c.front[2]=c.up[1]=1;
        c.position[2]=z;
        return c;
    };
    // A pooled wall, the live palette also used by a solid draw, and a
    // private overlay. Only the last image can go back to its pool.
    std::array<Image,2> reference;
    const bool pages=vr::switches::sharePages.on();
    constexpr UINT pageBytes=256;
    auto resident=[&](Scene& scene,bool onlyOverlay) {
        std::array<uint8_t,pageBytes> data{};
        for(size_t i=0;i<scene.draws.size();++i) {
            const auto& bytes=pristine.draws[i].vb;
            expect(bytes.size()<=64,"Fixture vertex stride");
            std::memcpy(data.data()+64*i,bytes.data(),bytes.size());
        }
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=pageBytes;b.BindFlags=D3D11_BIND_VERTEX_BUFFER;b.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA input{data.data(),0,0};
        ComPtr<ID3D11Buffer> page;
        check(eyes.dev->CreateBuffer(&b,&input,&page),"Shared vertex page");
        for(UINT i=onlyOverlay?2:0;i<scene.draws.size();++i) {
            auto& draw=scene.draws[i];
            auto& m=draw.meshRange=std::make_shared<MeshRange>();
            m->offset=draw.vbOffset=64*i;
            m->bytes=draw.vbBytes=UINT(pristine.draws[i].vb.size());
            m->pageBytes=pageBytes;
            m->vertex=page;m->ready=true;
            draw.reuseMesh=true;
            draw.vb.clear();
        }
    };
    for(int variant:{0,1,2,3}) {
        vr::LiveSwitch::set("compact-history",variant!=0);
        vr::LiveSwitch::set("share-history",variant>=2);
        vr::LiveSwitch::set("share-pages",variant==3);
        auto base=pristine;
        resident(base,false);
        auto first=base;
        // The transient page has exactly the same bytes as the wall's
        // page. Only identity distinguishes a shared page from a new one.
        resident(first,true);
        std::weak_ptr<BlockTexture> wall,overlay;
        NativeStereo prior;
        {
            NativeStereo::LightViews input;
            auto add=[&](unsigned i,std::weak_ptr<BlockTexture>& lease) {
                auto tile=std::make_shared<BlockTexture>();
                auto image=std::make_shared<TransientImage>();
                image->blocks=std::make_shared<BlockTicket>();
                const uint16_t rgb[]{0xf800,0,0,0,0x07e0,0,0,0,0x001f,0,0,0};
                D3D11_TEXTURE2D_DESC d{};
                d.Format=image->format=DXGI_FORMAT_BC1_UNORM;
                d.Width=image->w=12;d.Height=image->h=4;
                d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
                d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                tile->size=image->pitch=sizeof(rgb);
                D3D11_SUBRESOURCE_DATA data{rgb,image->pitch,0};
                check(eyes.dev->CreateTexture2D(&d,&data,&tile->surface),"History fixture texture");
                check(eyes.dev->CreateShaderResourceView(tile->surface.Get(),nullptr,&tile->view),"History fixture view");
                input.blocks.tiles.push_back({image,tile});
                lease=tile;
                auto& m=first.draws[i].material;
                m=std::make_shared<Material>(*m);
                m->textures[0]=image;
            };
            add(0,wall);add(2,overlay);
            first.draws[2].overlay=OverlayBlend::Add;
            prior.init(eyes.dev.Get(),first.draws,first.mesh,std::move(input),false);
        }
        expect(prior.count()==3 && !wall.expired() && !overlay.expired(),"Initial image leases");
        const auto gross=prior.primaryBytes();
        const auto kept=gross-(variant?24:0)-(variant==3?pageBytes:0);
        NativeStereo live;
        prior.handOffCache(live);
        SurfaceMesh blue;
        blue.parts.push_back(pristine.mesh.parts[2]);
        live.init(eyes.dev.Get(),base.draws,blue,{},false);
        expect(live.rollAngles(prior,camera(0),1000,camera(5.5f),1100),"Image history adoption");
        expect(!wall.expired() && overlay.expired()==(variant!=0),"Released the wrong pooled image");
        expect(live.rollingBytes()==kept-(variant>=2?sizeof(colors):0)-(variant==3?pageBytes:0),"Wrong cost under shared primary");
        NativeStereo fresh;
        // Same palette bytes, different image. The full standalone amount
        // must be charged again, and both eyes must still see the wall.
        fresh.init(eyes.dev.Get(),pristine.draws,blue,{},false);
        expect(fresh.rollAngles(live,camera(5.5f),1100,camera(6.f),1200) &&
               fresh.rollingBytes()==kept && !wall.expired(),"Primary rotation or pool lifetime");
        for(size_t eye=0;eye<2;++eye) {
            auto picture=target.render(fresh,eye?.032f:-.032f,false,true,true,true,true);
            expect(std::count(picture.color.begin(),picture.color.end(),colors[0])>100,"Missing wall");
            if(!variant) reference[eye]=std::move(picture);
            else expect(picture.color==reference[eye].color && picture.depth==reference[eye].depth,
                        "Historical image cost changed the eye pixels");
        }
    }
    vr::LiveSwitch::set("compact-history",compact);
    vr::LiveSwitch::set("share-history",share);
    vr::LiveSwitch::set("share-pages",pages);
    std::puts("PASS: retained buffers and textures keep the wall, release the overlay and preserve both eyes.");
}
void compareReplacedLights(Device& eyes,Target& target,const Scene& pristine) {
    auto camera=[](float z) {
        good_render::Camera c{}; c.front[2]=c.up[1]=1; c.position[2]=z; return c;
    };
    const auto compact=switches::compactHistory.on(),release=switches::releaseViewLights.on();
    constexpr unsigned bytes=512u*512*4;
    Scene walls=pristine;
    auto& m=walls.draws[0].material;
    m=std::make_shared<Material>(*m);
    m->program=std::make_shared<PixelProgram>(*m->program);
    m->program->textures=1|(1u<<14)|(1u<<13);
    m->program->code=compile(R"(
        Texture2D<float4> palette:register(t0);
        Texture2D<float4> light:register(t14);
        Texture2D<float4> other:register(t13);
        SamplerState pointFilter:register(s0);
        float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            float a=light.Load(int3(16,10,0)).r, b=other.Load(int3(10,16,0)).r;
            return a>.11 && a<.2 && b>.11 && b<.2 ? palette.Sample(pointFilter,uv):float4(0,0,0,1);
        })","ps_5_0");
    m->viewLight13=m->viewLight14=true;
    for(unsigned i:{13u,14u}) {
        auto& z=*(m->textures[i]=std::make_shared<TransientImage>());
        z.w=z.h=512;z.pitch=4*z.w;z.format=DXGI_FORMAT_R8G8B8A8_UNORM;
        z.pixels.assign(bytes,i==13?255:4);
    }
    SurfaceMesh blue,wall;
    blue.parts.push_back(pristine.mesh.parts[2]);
    wall.parts.push_back(pristine.mesh.parts[0]);
    std::array<Image,2> reference;
    for(unsigned pass:{0u,1u,2u,3u}) {
        const bool replaced=pass==1,shared=pass==3;
        LiveSwitch::set("compact-history",true);
        LiveSwitch::set("release-view-lights",pass!=0);
        // A surface can also use a light through a normal image slot.
        // Retire only a resource that is no longer read by any slot.
        if(shared) {
            m->program->textures|=1u<<7;
            m->textures[7]=m->textures[14];
        }
        NativeStereo prior,live;
        prior.init(eyes.dev.Get(),walls.draws,wall,{},false);
        const auto gross=prior.primaryBytes();
        expect(prior.count()==1 && gross>=bytes*2,"Light fixture");
        live.init(eyes.dev.Get(),pristine.draws,blue,{},false);
        expect(live.rollAngles(prior,camera(0),1000,camera(5.5f),1100,{},{},{},pass!=2),
               "Historical light setup");
        const auto freed=bytes*(shared ? 1u : (replaced?2u:0u));
        expect(live.rollingBytes()==gross-freed,"Wrong replacement charge or aliased texture dropped");
        NeutralLight neutral;
        for(size_t eye=0;eye<2;++eye) {
            auto img=target.render(live,eye?.032f:-.032f,false,true,true,true,true,0,&neutral);
            expect(std::count(img.color.begin(),img.color.end(),colors[0])>100,"Neutral light bind missing");
            if(!pass) reference[eye]=std::move(img);
            else expect(img.color==reference[eye].color && img.depth==reference[eye].depth,
                        "Releasing replaced lights changed pixels");
        }
        if(replaced) {
            NativeStereo changed;
            changed.init(eyes.dev.Get(),pristine.draws,blue,{},false);
            changed.rollAngles(live,camera(5.5f),1100,camera(6),1200);
            expect(!changed.rollingDraws(),"Released lighting reused in original shade mode");
        }
    }
    LiveSwitch::set("compact-history",compact);
    LiveSwitch::set("release-view-lights",release);
    std::puts("PASS: only replaced lights retired, protected aliases, both eyes identical.");
}

void compareHistory(Device& source,Device& eyes,Target& target,Scene scene) {
    auto camera=[](float metres,float yaw=0.f) {
        good_render::Camera c{};
        c.up[1]=1;
        c.front[0]=std::sin(yaw);
        c.front[2]=std::cos(yaw);
        c.position[2]=metres;
        return c;
    };
    // Synthetic overlays and skinning attributes are present only on the
    // first sample. Rebind the filtered stream across each omitted draw.
    auto effect=scene.draws[1];
    effect.overlay=OverlayBlend::Add;
    scene.draws.push_back(effect);
    auto skinned=scene.draws[2];
    skinned.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
    scene.draws.push_back(skinned);
    const auto clip=scene.mesh.parts.front().source;
    SurfaceMesh mixed,blue;
    for(unsigned i:{0u,3u,1u,4u,2u}) mixed.parts.push_back({i,clip});
    blue.parts.push_back({2,clip});
    // A 32 m boom swing is a jump in camera-only mode. With synchronized
    // avatars the old view should survive both the turn and its next update.
    {
        NativeStereo first,turned,step;
        first.init(eyes.dev.Get(),scene.draws,blue);
        turned.init(eyes.dev.Get(),scene.draws,blue);
        step.init(eyes.dev.Get(),scene.draws,blue);
        const auto start=camera(0),end=camera(32,3.14159265f);
        const WalkAvatar a{{0,0,16},true},b{{0,0,16.5f},true};
        expect(!turned.rollAngles(first,start,1000,end,1100),"Camera jump retained ordinary views");
        expect(turned.rollAngles(first,start,1000,end,1100,a,a) && turned.rollingViews()==1,
               "Character-locked geometry vanished during a large orbit");
        expect(step.rollAngles(turned,end,1100,camera(32.5f,3.14159265f),1200,a,b) &&
               step.rollingViews()==1 && step.rollingDraws()==1,
               "Character-locked geometry vanished on the next refresh");
    }
    // Full slots at the instant a boom turns through the next sector.
    // A 30 degree neighbour fits the desktop edge but is below the
    // independent 35 degree turn threshold. Neither remote view sees
    // the green panel. Both eyes need the neighbour even though the
    // newly saved front hasn't moved far enough to draw yet.
    const auto priorSpread=switches::spanHistory.on();
    for(bool spread:{false,true}) for(float sign:{-1.f,1.f}) {
        LiveSwitch::set("span-history",spread);
        auto orbit=[&](float degrees) {
            auto c=camera(0,sign*degrees*.01745329252f);
            c.fov=1.221730476f;c.aspect=16.f/9;
            c.position[0]=-16*c.front[0];c.position[2]=-16*c.front[2];
            return c;
        };
        auto panels=scene.draws;
        auto& v=panels[1].vb;
        for(size_t k=0;k<v.size();k+=sizeof(float)) {
            float value;
            std::memcpy(&value,v.data()+k,sizeof value);
            value*=14.f;
            std::memcpy(v.data()+k,&value,sizeof value);
        }
        SurfaceMesh green;
        green.parts.push_back({1,clip});
        NativeStereo first;
        first.init(eyes.dev.Get(),panels,blue);
        auto prev=orbit(170);
        uint64_t tick=100;
        const WalkAvatar feet{{0,-5,0},true};
        for(float yaw:{135.f,30.f,0.f,-2.f}) {
            NativeStereo next;
            next.init(eyes.dev.Get(),panels,yaw==30.f?green:blue);
            auto now=orbit(yaw);
            expect(next.rollAngles(first,prev,tick,now,tick+300,feet,feet),"Orbit test failed to retain history");
            first=std::move(next);
            prev=now;tick+=300;
        }
        expect(first.rollingViews()==2,"Unexpected active orbit history count");
        for(float x:{-.032f,.032f}) {
            auto view=target.render(first,x);
            expect(std::count(view.color.begin(),view.color.end(),colors[1])>100,
                   "Distant views displaced the only one covering the lens edge");
        }
        if(!spread) continue; // The new policy additionally protects the arc ends.
        // Observe the near wall once. Sweep almost half a revolution
        // away, then return with the panel missing from the desktop
        // feed. It should still be visible from the wider eye frustum
        // on the second and third pass. Exercise the real reservation,
        // activation, stereo and expiry paths, not only the score.
        NativeStereo arc,spare;
        arc.init(eyes.dev.Get(),panels,green);
        tick=500;prev=orbit(30);
        auto turn=[&](float yaw,uint64_t dt) {
            spare.init(eyes.dev.Get(),panels,blue);
            auto now=orbit(yaw);
            spare.rollAngles(arc,prev,tick,now,tick+dt,feet,feet);
            std::swap(arc,spare);
            prev=now;tick+=dt;
        };
        auto wall=[&](bool expected) {
            for(float x:{-.032f,.032f}) {
                auto view=target.render(arc,x);
                const auto count=std::count(view.color.begin(),view.color.end(),colors[1]);
                expect(expected?count>100:count==0,expected?"Lost the turn end on a rapid return":
                                                           "Expired turn end survived a time jump");
            }
        };
        for(unsigned cycle=0;cycle<2;++cycle) {
            for(unsigned i=1;i<=36;++i) {
                const float s=.5f-.5f*std::cos(i*6.283185307f/36.f);
                const float start=!cycle && i<18 ? 30.f : -2.f;
                turn(start-(start+145.f)*s,42);
            }
            wall(true);
        }
        turn(-2,12001);
        wall(false);
    }
    LiveSwitch::set("span-history",priorSpread);
    std::puts("PASS: both lens edges protected, arc ends survive rapid returns in stereo and expire.");
    NativeStereo live;
    // Simulate a pooled BC1 lease and a real vertex export. The first
    // keyframe must keep the lease and private VB after producer reuse.
    std::weak_ptr<BlockTexture> lease;
    {
        auto first=scene;
        StreamPublisher publisher;
        StreamReader reader;
        first.upload(source,publisher);
        auto inputs=NativeStereo::acquireLights(eyes.dev.Get(),eyes.ctx.Get(),first.draws,nullptr,nullptr,&reader);
        auto tile=std::make_shared<BlockTexture>();
        auto image=std::make_shared<TransientImage>();
        image->blocks=std::make_shared<BlockTicket>();
        const uint16_t bands[]{0xf800,0,0,0,0x07e0,0,0,0,0x001f,0,0,0};
        D3D11_TEXTURE2D_DESC d{};
        d.Format=image->format=DXGI_FORMAT_BC1_UNORM;
        d.Width=image->w=12;d.Height=image->h=4;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        tile->size=image->pitch=sizeof(bands);
        D3D11_SUBRESOURCE_DATA data{bands,image->pitch,0};
        check(eyes.dev->CreateTexture2D(&d,&data,&tile->surface),"BC1 history texture");
        check(eyes.dev->CreateShaderResourceView(tile->surface.Get(),nullptr,&tile->view),"BC1 history view");
        inputs.blocks.tiles.push_back({image,tile});
        lease=tile;
        auto material=std::make_shared<Material>(*scene.draws[0].material);
        material->textures[0]=image;
        for(auto& draw:first.draws) draw.material=material;
        live.init(eyes.dev.Get(),first.draws,mixed,std::move(inputs));
        auto overwrite=scene;
        overwrite.draws[0].vb=overwrite.draws[1].vb=scene.draws[2].vb;
        overwrite.upload(source,publisher);
        auto replacement=NativeStereo::acquireLights(eyes.dev.Get(),eyes.ctx.Get(),overwrite.draws,nullptr,nullptr,&reader);
        expect(replacement.vb!=nullptr,"producer failed to replace shared stream");
    }
    expect(live.count()==5 && live.overlayDraws()==1,"incomplete rolling fixture");
    const auto firstBytes=live.primaryBytes();
    // Walk at 5 m/s, with no changes of heading. Keyframes are expected
    // at 0 m, 7 m and 14 m, though no individual step crosses either gate.
    uint64_t time=1000;
    auto previous=camera(0);
    for(unsigned tick=1;tick<=36;++tick) {
        NativeStereo next;
        live.handOffCache(next);
        next.init(eyes.dev.Get(),scene.draws,blue,{},false);
        auto current=camera(tick*.5f);
        expect(next.rollAngles(live,previous,time,current,time+100),"small step lost keyframes");
        expect(!live.count() && !live.rollingBytes(),"source kept committed geometry");
        if(tick==1) expect(!next.rollingViews() && next.rollingBytes()==firstBytes,"seed not held privately");
        if(tick==2) expect(next.rollingViews()==1 && next.rollingDraws()==3 && !next.overlayDraws(),
                           "retained skinning or overlays");
        expect(next.rollingViews()<=3 && next.count()<=6 &&
               NativeStereo::fitsRolling(next.primaryBytes(),next.rollingBytes()),"unbounded rolling scene");
        live=std::move(next);
        previous=current;
        time+=100;
    }
    expect(live.rollingViews()==3 && live.rollingDraws()==5,"movement did not preserve distant rear sample");
    expect(!lease.expired(),"retained blocks returned to the pool too early");
    NativeStereo direct;
    direct.init(eyes.dev.Get(),scene.draws,blue,{},false);
    for(float z:{14.f,7.f,0.f}) {
        NativeStereo reference;
        reference.init(eyes.dev.Get(),scene.draws,z ? blue : scene.mesh,{},!z);
        CameraDelta pose;
        expect(relativeCamera(camera(z),previous,pose) && direct.append(std::move(reference),pose,true),
               "direct history reference failed");
    }
    Image left;
    for(float x:{-.032f,.032f}) {
        const auto expected=target.render(direct,x,false,false,true,true,true);
        const auto rear=target.render(live,x,false,true,true,true,true);
        expect(rear.color==expected.color && rear.depth==expected.depth && live.submission().merged==5 &&
               !live.submission().supplemental,"retained history differs from direct current camera");
        expect(std::count(rear.color.begin(),rear.color.end(),colors[0])>0,"oldest panel disappeared");
        const auto empty=target.render(live,x,false,true,true,false,true);
        expect(std::all_of(empty.depth.begin(),empty.depth.end(),[](UINT z){return !z;}),
               "old depths leaked into primary-only rendering");
        if(x<0) left=rear;
        else expect(left.color!=rear.color && left.depth!=rear.depth,"rear scene has no disparity");
    }
    NativeStereo next;
    next.init(eyes.dev.Get(),scene.draws,blue);
    auto reject=[&](good_render::Camera current,uint64_t now) {
        expect(!next.rollAngles(live,previous,time,current,now) && next.count()==1 &&
               !next.rollingBytes() && live.count()==6,"rejected history altered a valid packet");
    };
    reject({},time+100);
    reject(camera(18.f),time-1);
    reject(camera(18.f),time+12001);
    reject(camera(30.f),time+100);
    reject(camera(44.f,3.f),time+100);
    const auto reverse=camera(18.f,3.14159265f);
    expect(next.rollAngles(live,previous,time,reverse,time+100),"natural camera turn rejected");
    expect(next.rollingViews()==3 && next.rollingDraws()==5,"unexpected history after turn");
    for(float x:{-.032f,.032f}) {
        auto turned=target.render(next,x);
        expect(std::count(turned.color.begin(),turned.color.end(),colors[0])>0,
               "translation and yaw did not bring the retained red panel into view");
    }
    // The previous observation itself is fresh, but all older keyframes
    // have expired. A new dormant sample must not project anything stale.
    NativeStereo expired;
    expired.init(eyes.dev.Get(),scene.draws,blue);
    expect(expired.rollAngles(next,reverse,time+100,reverse,time+12100) &&
           !expired.rollingViews() && expired.count()==1,"expired frames survived");
    expect(lease.expired(),"expired blocks were not returned to the pool");
    // Recreate a two-keyframe budget under draw pressure, then under the
    // walk's memory pressure. Repeated VBs are charged fully but backed by
    // the private buffer cache. Only the first observation has the red panel.
    for(bool bytes:{false,true}) {
        NativeStereo walk;
        SurfaceMesh reds,blues;
        const size_t n=bytes?49:1000;
        if(bytes) for(auto& d:scene.draws) d.vb.resize(3u<<20);
        reds.parts.assign(n,scene.mesh.parts[0]);
        blues.parts.assign(n,scene.mesh.parts[2]);
        walk.init(eyes.dev.Get(),scene.draws,reds);
        previous=camera(0);
        for(float metres:{7.f,14.f,17.f}) {
            NativeStereo nextStep;
            walk.handOffCache(nextStep);
            nextStep.init(eyes.dev.Get(),scene.draws,blues);
            const auto current=camera(metres);
            expect(nextStep.rollAngles(walk,previous,time,current,time+200),"Budgeted step lost all keyframes");
            walk=std::move(nextStep);previous=current;time+=200;
        }
        expect(walk.count()==3*n && walk.rollingViews()==2 && walk.rollingBudgetDrops()==1 &&
               NativeStereo::fitsRolling(walk.primaryBytes(),walk.rollingBytes()),"Keyframe budget");
        for(float x:{-.032f,.032f}) {
            const auto rear=target.render(walk,x,false,true,false,true,true);
            expect(std::count(rear.color.begin(),rear.color.end(),colors[0])>0,"Budget evicted farther rear panel");
        }
    }
    std::puts("Walking history: 18 m, 36 updates, both rear eyes match direct geometry, invalid jumps rejected.");
}
void compareSeed(Device& game,Device& eyes,Target& target,Scene scene) {
    auto camera=[](float z,float yaw=0.f) {
        good_render::Camera c{};
        c.front[0]=std::sin(yaw); c.front[2]=std::cos(yaw);
        c.up[1]=1; c.position[2]=z;
        return c;
    };
    const auto anchor=camera(0),start=camera(.5f);
    auto back=camera(1);back.front[2]=-1;
    const uint64_t begin=126000;
    auto delta=[](const good_render::Camera& from,const good_render::Camera& to) {
        CameraDelta d{};
        expect(relativeCamera(from,to,d),"Bad test pose");
        return d;
    };
    auto effect=scene.draws[0];
    effect.overlay=OverlayBlend::Add;
    auto skin=scene.draws[2];
    skin.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
    scene.draws.push_back(effect);
    scene.draws.push_back(skin);
    const auto clip=scene.mesh.parts.front().source;
    SurfaceMesh blue,panels,mixed;
    blue.parts.push_back({2,clip});
    for(UINT i:{0u,1u}) panels.parts.push_back({i,clip});
    for(UINT i:{3u,0u,4u,1u}) mixed.parts.push_back({i,clip});
    auto front=[&](NativeStereo& r) { r.init(eyes.dev.Get(),scene.draws,blue,{},false); };
    auto append=[&](NativeStereo& r,const SurfaceMesh& mesh,const CameraDelta& d,uint64_t time) {
        NativeStereo other;
        other.init(eyes.dev.Get(),scene.draws,mesh);
        expect(other.count()==mesh.parts.size() && r.append(std::move(other),d,true,time),"Seed setup");
    };
    NativeStereo sweep,walk,wrong;
    front(sweep);front(walk);
    append(sweep,mixed,delta(back,anchor),begin-120000);
    {
        NativeStereo control;
        front(control);
        append(control,panels,delta(back,anchor),begin-120000);
        for(float x:{-.032f,.032f}) {
            const auto expected=target.render(control,x,false,true,false,true,true);
            const auto actual=target.render(sweep,x,false,true,false,true,true);
            expect(sweep.submission().merged==2 && actual.color==expected.color && actual.depth==expected.depth,
                   "Saved side view exposed an old actor before walking started");
        }
    }
    wrong.init(game.dev.Get(),scene.draws,blue);
    expect(!wrong.seedWalking(sweep,anchor,start,begin) && !walk.seedWalking(sweep,anchor,{},begin) &&
           !walk.seedWalking(sweep,anchor,camera(3.f),begin) && !walk.seedWalking(sweep,anchor,back,begin) &&
           !walk.seedWalking(sweep,anchor,start,begin+1) && !walk.seedWalking(sweep,anchor,start,5000) &&
           sweep.count()==5 && walk.count()==1 && !walk.rollingBytes(),"Bad handoff mutated a camera packet");
    const auto bytes=sweep.savedBytes();
    expect(walk.seedWalking(sweep,anchor,start,begin) && !sweep.count() && !sweep.savedBytes() &&
           walk.rollingBytes()==bytes && walk.rollingDraws()==2 && walk.rollingSeeds()==1 &&
           !walk.mergedCount() && !walk.overlayDraws(),"Fresh handoff did not filter frozen actors");
    auto previous=start;
    uint64_t time=begin;
    auto move=[&](const good_render::Camera& current,uint64_t now) {
        NativeStereo next;
        front(next);
        expect(next.rollAngles(walk,previous,time,current,now),"Lost rolling seed");
        walk=std::move(next);previous=current;time=now;
    };
    auto verify=[&]() {
        NativeStereo reference;
        front(reference);
        append(reference,panels,delta(back,previous),begin);
        Image left;
        for(float x:{-.032f,.032f}) {
            const auto expected=target.render(reference,x,false,false,true,true,true);
            const auto actual=target.render(walk,x,false,true,true,true,true);
            expect(actual.color==expected.color && actual.depth==expected.depth &&
                   std::count(actual.color.begin(),actual.color.end(),colors[0])>0 &&
                   walk.submission().merged==2 && !walk.submission().supplemental,"Seed stereo or depth drift");
            if(x<0) left=actual;
            else expect(left.depth!=actual.depth,"Seed lost disparity");
        }
    };
    verify();
    move(camera(2.5f),begin+200);verify();
    move(camera(4.f,.13f),begin+400);verify();
    move(start,begin+12000);
    expect(walk.rollingSeeds()==1,"Premature seed timeout");
    move(start,begin+12001);
    expect(!walk.rollingSeeds() && !walk.rollingViews(),"Stale sweep survived time limit");
    move(camera(2.f),begin+12201);
    expect(!walk.rollingSeeds() && walk.rollingViews()==1,"Ordinary walking failed to resume");

    // A 32 m orbit is valid even though the walking radius is only 25 m.
    // Replacing the manual front must preserve angle timestamp and budget.
    back.position[2]=32;
    NativeStereo initial;
    front(initial);front(sweep);front(walk);
    append(initial,panels,delta(back,anchor),begin-500);
    expect(sweep.inheritAngles(initial,delta(anchor,start)) &&
           walk.seedWalking(sweep,start,start,begin),"Rebased orbit seed");
    previous=start;time=begin;
    move(camera(1.f),begin+100);
    expect(walk.rollingSeeds()==1,"Third-person orbit counted as walking");
    move(camera(25.5f),begin+1500);
    expect(walk.rollingSeeds()==1,"Premature distance expiry");
    move(camera(25.75f),begin+1600);
    expect(!walk.rollingSeeds(),"Stale seed survived distance limit");

    // Use three 147 MiB payloads plus the fresh front. Only two angle
    // packets fit. The rear must win even though it arrived last.
    back.position[2]=1;
    for(auto& d:scene.draws) d.vb.resize(3u<<20);
    SurfaceMesh dense,sidePanels;
    dense.parts.assign(49,scene.mesh.parts[0]);
    sidePanels.parts.assign(49,scene.mesh.parts[2]);
    front(sweep);
    append(sweep,sidePanels,delta(camera(0,1.570796f),anchor),begin-1000);
    append(sweep,sidePanels,delta(camera(0,-1.570796f),anchor),begin-800);
    append(sweep,dense,delta(back,anchor),begin-500);
    walk.init(eyes.dev.Get(),scene.draws,sidePanels);
    expect(walk.seedWalking(sweep,anchor,start,begin) && walk.rollingSeeds()==2 &&
           walk.rollingBudgetDrops()==1 && NativeStereo::fitsRolling(walk.primaryBytes(),walk.rollingBytes()),
           "Seed budget crossed into manual limits");
    for(float x:{-.032f,.032f}) {
        const auto rear=target.render(walk,x,false,true,false,true,true);
        expect(std::count(rear.color.begin(),rear.color.end(),colors[0])>0,"Rear seed lost priority");
    }
    // Once forward movement starts adding its own packets, the older
    // opposite view must outlive the side view under memory pressure.
    previous=start;time=begin;
    for(float z:{7.5f,9.f}) {
        NativeStereo next;
        next.init(eyes.dev.Get(),scene.draws,sidePanels);
        const auto now=camera(z);
        expect(next.rollAngles(walk,previous,time,now,time+300),"Pressure lost all views");
        walk=std::move(next);time+=300;previous=now;
    }
    expect(walk.rollingSeeds()==1 && walk.rollingViews()==2,"Rolling transition failed under pressure");
    for(float x:{-.032f,.032f}) {
        const auto rear=target.render(walk,x,false,true,false,true,true);
        expect(std::count(rear.color.begin(),rear.color.end(),colors[0])>0,"First new keyframe displaced the rear");
    }
    std::puts("PASS: frozen sweep to stereo walk, direct geometry, age, orbit, radius and budget.");
}
void compareMerged(Device& eyes,Target& target,Scene scene) {
    constexpr size_t mib=1024*1024;
    static_assert(NativeStereo::fitsMerge(220*mib,36*mib));
    static_assert(!NativeStereo::fitsMerge(220*mib,36*mib+1));
    static_assert(NativeStereo::fitsMerge(672*mib,224*mib,true));
    static_assert(!NativeStereo::fitsMerge(672*mib,224*mib+1,true));
    static_assert(!NativeStereo::fitsMerge(SIZE_MAX,1,true));
    static_assert(NativeStereo::fitsRefresh(224*mib,672*mib));
    static_assert(!NativeStereo::fitsRefresh(224*mib+1,672*mib));
    static_assert(!NativeStereo::fitsRefresh(SIZE_MAX,1));
    static_assert(NativeStereo::fitsRolling(140*mib,372*mib));
    static_assert(!NativeStereo::fitsRolling(140*mib+1,372*mib));
    static_assert(!NativeStereo::fitsRolling(SIZE_MAX,1));
    static_assert(NativeStereo::manualDrawLimit==4800 && NativeStereo::rollingDrawLimit==3840);
    {
        // All four manually selected views may consume a full 1,200 draws
        // each. A larger replacement must leave the prior sweep intact.
        const CameraDelta identity{{1,0,0,0,1,0,0,0,1},{}};
        SurfaceMesh packet;
        packet.parts.assign(1200,scene.mesh.parts[0]);
        NativeStereo sweep,refresh,over;
        sweep.init(eyes.dev.Get(),scene.draws,packet);
        for(int i=1;i<4;++i) {
            NativeStereo sideView;
            sideView.init(eyes.dev.Get(),scene.draws,packet);
            expect(sweep.append(std::move(sideView),identity,true),"Dense manual view rejected");
        }
        refresh.init(eyes.dev.Get(),scene.draws,packet);
        packet.parts.push_back(scene.mesh.parts[0]);
        over.init(eyes.dev.Get(),scene.draws,packet);
        expect(sweep.count()==4800 && !sweep.append(std::move(over),identity,true) &&
               !over.inheritAngles(sweep,identity) && over.count()==1201 && sweep.count()==4800,
               "Manual draw overflow altered the sweep");
        expect(refresh.inheritAngles(sweep,identity) && refresh.count()==4800,
               "Dense manual front replacement rejected");
    }
    auto supplemental=scene.draws[0];
    supplemental.overlay=OverlayBlend::Add;
    supplemental.cb=scene.draws[2].cb;
    scene.draws.push_back(supplemental);
    // Put the optional blue contribution directly after the red panel.
    scene.mesh.parts.insert(scene.mesh.parts.begin()+1,SurfacePart{3,scene.mesh.parts[0].source});
    NativeStereo primary,combined;
    primary.init(eyes.dev.Get(),scene.draws,scene.mesh);
    combined.init(eyes.dev.Get(),scene.draws,scene.mesh);
    for(int i=1;i<=3;++i) {
        NativeStereo next;
        next.init(eyes.dev.Get(),scene.draws,scene.mesh);
        CameraDelta delta{{1,0,0,0,1,0,0,0,1},{.22f*i,.54f*i,-.16f*i}};
        if(i==1) {
            constexpr float c=.70710678f;
            delta=CameraDelta{{c,0,-c,0,1,0,c,0,c},{.22f,.54f,-.16f}};
        }
        expect(combined.append(std::move(next),delta,true),"opt-in multi-view merge");
    }
    expect(combined.count()==16 && combined.overlayDraws()==4,"merged source flags lost");
    for(bool overlays:{false,true}) for(float x:{-.032f,.032f}) {
        auto before=target.render(primary,x,false,false,overlays);
        auto all=target.render(combined,x,false,true,overlays);
        expect(combined.submission().merged==(overlays?12u:9u) &&
               combined.submission().supplemental==(overlays?4u:0u),"incorrect merged overlay count");
        auto anchor=target.render(combined,x,false,true,overlays,false);
        expect(!combined.submission().merged && combined.submission().draws==(overlays?4u:3u) &&
               combined.submission().supplemental==(overlays?1u:0u),"primary-only draw selection");
        expect(before.color==anchor.color && before.depth==anchor.depth,"primary comparison retained another angle");
        expect(all.depth!=anchor.depth && all.color!=anchor.color,"merged source did not contribute pixels");
        auto repeated=target.render(combined,x,false,false,overlays);
        expect(all.color==repeated.color && all.depth==repeated.depth,"overlay or merged state changed on replay");
    }
    // Replace the primary with just one panel, then compare re-anchoring
    // against directly capturing the same angles in the new coordinate system.
    NativeStereo fresh,direct;
    SurfaceMesh onlyBlue;
    onlyBlue.parts.push_back(scene.mesh.parts.back());
    fresh.init(eyes.dev.Get(),scene.draws,onlyBlue,{},false);
    direct.init(eyes.dev.Get(),scene.draws,onlyBlue,{},false);
    const CameraDelta oldToNew{{0,1,0,-1,0,0,0,0,1},{.125f,.25f,-.125f}};
    expect(!fresh.inheritAngles(combined,{}) && !fresh.inheritAngles(primary,oldToNew) &&
           combined.count()==16 && fresh.count()==1,"invalid adoption mutated the scene");
    for(int i=1;i<=3;++i) {
        NativeStereo packet;
        packet.init(eyes.dev.Get(),scene.draws,scene.mesh);
        auto delta=oldToNew;
        if(i==1) {
            // Yaw before roll. Reversing the order gives a different basis.
            constexpr float c=.70710678f;
            delta=CameraDelta{{0,c,-c,-1,0,0,0,c,c},{}};
        }
        delta.translation[0]=.125f-.54f*i;
        delta.translation[1]=.25f+.22f*i;
        delta.translation[2]=-.125f-.16f*i;
        expect(direct.append(std::move(packet),delta,true),"direct reference angle failed");
    }
    expect(fresh.inheritAngles(combined,oldToNew) && combined.count()==0 && fresh.count()==13 &&
           fresh.mergedCount()==12 && fresh.overlayDraws()==3 && !fresh.inheritAngles(direct,oldToNew),
           "old primary retained or supplemental origins lost");
    combined.init(eyes.dev.Get(),{},{}); // Retiring the donor cannot invalidate transferred resources.
    for(bool overlays:{false,true}) for(float x:{-.032f,.032f}) {
        const auto control=target.render(direct,x,false,false,overlays);
        const auto inherited=target.render(fresh,x,false,true,overlays);
        expect(control.color==inherited.color && control.depth==inherited.depth,
               "moved supplements do not match direct camera composition");
        target.render(fresh,x,false,true,overlays,false);
        expect(fresh.submission().draws==1 && fresh.submission().merged==0,
               "new primary includes expired geometry");
    }
    SurfaceMesh repeated;
    for(UINT k=0;k<384;++k) repeated.parts.push_back(scene.mesh.parts[k%4]);
    NativeStereo retained;
    retained.init(eyes.dev.Get(),scene.draws,repeated);
    for(int k=0;k<3;++k) {
        NativeStereo angle;
        angle.init(eyes.dev.Get(),scene.draws,repeated);
        expect(retained.append(std::move(angle),oldToNew,true),"repeated fixture merge");
    }
    std::array<double,12> samples{};
    for(auto& elapsed:samples) {
        NativeStereo next;
        next.init(eyes.dev.Get(),scene.draws,repeated);
        auto start=std::chrono::steady_clock::now();
        expect(next.inheritAngles(retained,oldToNew),"lost retained views on subsequent refresh");
        elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        expect(next.count()==1536 && next.mergedCount()==1152,"retained draw count grew with refresh");
        retained=std::move(next);
    }
    std::sort(samples.begin(),samples.end());
    std::printf("Adopt 1152 retained draws, release 384 primary | median of 12 ms %.4f\n",
                (samples[5]+samples[6])*.5);
}
// One sparse transform per object used to evade every byte sampled by
// ConstantPage. Exercise page saturation and exact reuse independently
// of GPU timing. Include dense and shared inputs to expose trade-offs.
void constantPackingCost() {
    constexpr UINT rows=1300,bytes=512;
    for(unsigned kind=0;kind<3;++kind) {
        std::vector<std::vector<uint8_t>> blocks(rows,std::vector<uint8_t>(bytes,1));
        for(UINT i=0;i<rows;++i) {
            auto& block=blocks[i];
            if(!kind) std::memcpy(block.data()+196,&i,sizeof(i));
            else if(kind==1) {
                uint32_t x=i+13;
                for(auto& b:block) {x=x*1664525u+1013904223u;b=uint8_t(x>>24);}
            } else block[128]=uint8_t(i%4);
        }
        const UINT unique=kind==2?4:rows;
        std::vector<uint8_t> scratch;
        std::array<double,9> times{};
        for(auto& ms:times) {
            const auto start=std::chrono::steady_clock::now();
            ConstantPage page(unique*bytes,&scratch);
            for(UINT i=0;i<rows;++i) {
                ConstantRanges range;
                expect(page.add(blocks[i],range,0) && range.first[0]==(i%unique)*bytes/16 &&
                       range.count[0]==bytes/16,"incorrect packed constant offset or extent");
            }
            ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            expect(page.unique()==unique && page.bytes()==unique*bytes,"incorrect packed constant count");
            for(UINT i=rows;i--;) {
                ConstantRanges range;
                expect(page.add(blocks[i],range,4) && range.first[4]==(i%unique)*bytes/16,
                       "packed constants changed during reverse lookup on a full page");
            }
        }
        std::sort(times.begin(),times.end());
        std::printf("Constants | %s | %u draws, %u unique | median of 9 packing ms %.4f\n",
                    !kind?"translation":kind==1?"dense":"shared",rows,unique,times[4]);
    }
}
void compareSubmission(Device& eyes,Target& target,const Scene& source) {
    Scene scene=source;
    // Test a sparse slot changing from a real resource to null and back.
    // The first two draws share one PS but select different constant ranges.
    auto ps=std::make_shared<PixelProgram>();
    ps->textures=1u<<13;
    ps->samplers=1u<<7;
    ps->constants=1u<<3;
    ps->code=compile(R"(
        cbuffer Adjustment:register(b3) {float4 shift;};
        Texture2D<float4> colors:register(t13);
        SamplerState filterState:register(s7);
        float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return colors.Sample(filterState,uv+shift.xy);
        })","ps_5_0");
    for(UINT i=0;i<2;++i) {
        auto& draw=scene.draws[i];
        draw.material=std::make_shared<Material>(*draw.material);
        auto& m=*draw.material;
        m.program=ps;
        m.textures[13]=std::move(m.textures[0]);
        m.samplers[7]=m.samplers[0];
        if(i) m.samplers[7].AddressU=D3D11_TEXTURE_ADDRESS_WRAP;
        const float shift[]{i?1.f:1.f/3,0,0,0};
        m.constants[3].resize(sizeof(shift));
        std::memcpy(m.constants[3].data(),shift,sizeof(shift));
    }
    for(bool pack:{false,true}) {
        NativeStereo renderer,second;
        renderer.init(eyes.dev.Get(),scene.draws,scene.mesh,{},pack);
        second.init(eyes.dev.Get(),source.draws,source.mesh,{},!pack);
        const CameraDelta translated{{1,0,0,0,1,0,0,0,1},{0,.8f,-.4f}};
        expect(renderer.append(std::move(second),translated) && renderer.count()==6,
               "mixed packed and unpacked material batches");
        for(bool blank:{false,true}) for(float x:{-.032f,.032f}) {
            const auto ref=target.render(renderer,x,blank,false);
            const auto control=renderer.submission();
            const auto changed=target.render(renderer,x,blank,true);
            const auto fast=renderer.submission();
            expect(ref.color==changed.color && ref.depth==changed.depth,
                   "state reuse changed texture, constants or eye transform");
            expect(control.draws==6 && control.bindingCalls==60 && control.transformUploads==6 &&
                   fast.draws==6 && fast.bindingCalls<60 && fast.transformUploads==2 &&
                   fast.samplerSlots==35 && fast.textureSlots==(blank?32u:34u),
                   "full or optimized counts differ from expected submissions");
        }
        // Alternate t13/s7/b3 with t0/s0. Both ends of the sparse update
        // must install and clear bindings, including after a skipped draw.
        auto gapped=scene.draws;
        auto skipped=gapped[1];
        skipped.overlay=OverlayBlend::Add;
        gapped.push_back(std::move(skipped));
        const SurfacePart omitted{3,scene.mesh.parts[1].source};
        SurfaceMesh sparse;
        sparse.parts={scene.mesh.parts[0],omitted,scene.mesh.parts[2],omitted,scene.mesh.parts[1]};
        NativeStereo alternating;
        alternating.init(eyes.dev.Get(),gapped,sparse,{},pack);
        for(float x:{-.032f,.032f}) {
            const auto full=target.render(alternating,x,false,false);
            vr::DriverCalls meter;
            const auto partial=target.render(alternating,x);
            const auto calls=meter.take();
            const auto& stats=alternating.submission();
            expect(full.color==partial.color && full.depth==partial.depth &&
                   stats.draws==3 && stats.textureSlots==20 && stats.samplerSlots==20 &&
                   calls.textures==5 && calls.slots==20,"sparse state lost a binding or resent unchanged slots");
        }
    }
    // A shared input object is a valid shortcut for this init only. Recycle
    // its address for a different program in a later packet while the old
    // draws are still on screen. Both must keep their own actual bytecode.
    {
        NativeStereo old,fresh,expected;
        old.init(eyes.dev.Get(),scene.draws,scene.mesh);
        const auto original=target.render(old,.032f);
        *ps=*source.draws[0].material->program;
        for(UINT i=0;i<2;++i) scene.draws[i].material->textures[0]=scene.draws[i].material->textures[13];
        old.handOffCache(fresh);
        fresh.init(eyes.dev.Get(),scene.draws,scene.mesh);
        expected.init(eyes.dev.Get(),source.draws,source.mesh);
        const auto retained=target.render(old,.032f);
        const auto next=target.render(fresh,.032f);
        const auto reference=target.render(expected,.032f);
        expect(original.color!=reference.color && retained.color==original.color && retained.depth==original.depth &&
               next.color==reference.color && next.depth==reference.depth,
               "program identity leaked between prepared packets");
    }
    // Typical replay draw count. Measure command submission only, without
    // the host verification map. Avoid using a timing threshold as a test.
    SurfaceMesh mesh;
    for(unsigned i=0;i<384;++i) mesh.parts.push_back(source.mesh.parts[i%3]);
    NativeStereo renderer;
    renderer.init(eyes.dev.Get(),source.draws,mesh);
    auto full=target.render(renderer,.032f,false,false);
    auto baseline=renderer.submission();
    auto reduced=target.render(renderer,.032f);
    auto delta=renderer.submission();
    expect(full.color==reduced.color && full.depth==reduced.depth && delta.draws==384 &&
           delta.transformUploads==1 && delta.bindingCalls<baseline.bindingCalls/3 &&
           delta.textureSlots==16 && delta.samplerSlots==16,"redundant state was submitted");
    {
        // The count by kind that the log prints agrees with what was sent.
        vr::DriverCalls meter;
        target.render(renderer,.032f,false,false);
        const auto all=meter.take();
        target.render(renderer,.032f);
        const auto few=meter.take(),none=meter.take();
        expect(all.passes>=1 && all.draws==384*all.passes && all.programs==all.draws &&
               all.uploads==baseline.transformUploads*all.passes && all.textures==all.draws &&
               all.slots==baseline.textureSlots*all.passes,"the full count by kind is wrong");
        expect(few.passes==all.passes && few.draws==all.draws && few.uploads==few.passes &&
               few.slots==16*few.passes && few.programs<all.programs/3 && few.constants<all.constants &&
               few.estimateMs()<all.estimateMs() && !none.draws && !none.passes,"the reduced count by kind is wrong");
        std::printf("Driver calls for 384 draws. Full state: draws with a program change %u, texture sets %u, constant sets %u, uploads %u, other %u. Reused state: %u, %u, %u, %u, %u.\n",
                    all.programs,all.textures,all.constants,all.uploads,all.other,
                    few.programs,few.textures,few.constants,few.uploads,few.other);
    }
    std::array<double,12> ordinary{},reused{};
    for(size_t i=0;i<ordinary.size();++i) for(int order=0;order<2;++order) {
        const bool useDelta=(i+order)%2==0;
        auto image=target.render(renderer,.032f,false,useDelta);
        (useDelta?reused:ordinary)[i]=renderer.submission().cpuMs;
        expect(full.color==image.color && full.depth==image.depth,"alternating state trial changed output");
    }
    auto median=[](auto& samples) {
        std::sort(samples.begin(),samples.end());
        return (samples[5]+samples[6])*.5;
    };
    std::printf("Repeated fixture | draws %u | bindings %u -> %u | uploads %u -> %u | median of 12 submission ms %.3f -> %.3f\n",
                delta.draws,baseline.bindingCalls,delta.bindingCalls,baseline.transformUploads,delta.transformUploads,
                median(ordinary),median(reused));
}
}
int main(int argc,char** argv) try {
    using namespace vr;
    Device game,eyes;
    if(argc==2 && (std::string_view(argv[1])=="--resident-indices" || std::string_view(argv[1])=="--resident-warp")) {
        const bool warp=std::string_view(argv[1])=="--resident-warp";
        if(warp) check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                                      &eyes.dev,nullptr,&eyes.ctx),"resident WARP device");
        else if(!eyes.create()) {std::puts("SKIP: hardware D3D11 unavailable");return 77;}
        residentIndexTrial(eyes,warp);
        return 0;
    }
    if(!game.create()) {std::puts("SKIP: hardware D3D11 unavailable");return 77;}
    if(argc==2 && std::string_view(argv[1])=="--history-cost") return historyCost(game);
    if(argc==2 && std::string_view(argv[1])=="--scenery-cost") return sceneryCost(game);
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    check(game.dev.As(&dxgi),"source DXGI device");
    check(dxgi->GetAdapter(&adapter),"source adapter");
    expect(eyes.create(adapter.Get()),"second device unavailable");
    if(argc==2 && std::string_view(argv[1])=="--placements") {
        expect(switches::placementPages.on() && switches::keepIndices.on() &&
               switches::reuseConstants.on(),"unexpected shipping buffer defaults");
        Target output(eyes);
        comparePlacements(eyes,output,Scene{});
        return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--budget") {
        Target output(eyes);
        sceneryBudgetTrial(eyes,output);
        return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--packing") {
        Target output(eyes);
        constantPackingCost();
        packingTrial(eyes,output);
        return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--state") {
        Target output(eyes);
        compareSubmission(eyes,output,Scene{});
        return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--history") {
        // These cases need no tiled resources.
        Scene scene;
        Target output(eyes);
        compareImageHistory(eyes,output,scene);
        compareReplacedLights(eyes,output,scene);
        compareStill(eyes,output,scene);
        for(bool stall:{false,true}) compareCatalog(eyes,output,scene,stall);
        compareGearHistory(eyes,output,scene);
        compareFreshSurface(eyes,output,scene);
        return 0;
    }
    if(!StreamPublisher::supported(game.dev.Get()) || !StreamPublisher::supported(eyes.dev.Get())) {
        std::puts("SKIP: tiled resources unavailable");return 77;
    }
    StreamPublisher publisher;
    StreamReader reader;
    Scene host;
    NativeStereo reference;
    reference.init(eyes.dev.Get(),host.draws,host.mesh);
    expect(reference.count()==3 && !reference.failed(),"CPU control incomplete");
    Target target(eyes);
    compareSubmission(eyes,target,host);
    compareMerged(eyes,target,host);
    compareStill(eyes,target,host);
    for(bool stall:{false,true}) compareCatalog(eyes,target,host,stall);
    compareFreshSurface(eyes,target,host);
    compareGearHistory(eyes,target,host);
    compareHistory(game,eyes,target,host);
    compareSeed(game,eyes,target,host);
    auto left=target.render(reference,-.032f,false,false);
    auto right=target.render(reference,.032f,false,false);
    expect(left.color!=right.color && left.depth!=right.depth,"control lacks eye disparity");
    for(auto value:colors) for(auto* image:{&left,&right})
        expect(std::count(image->color.begin(),image->color.end(),value)>1000,"control panel missing");
    NativeStereo renderer;
    for(UINT pass=0;pass<4;++pass) {
        auto batch=host;
        if(pass%2) {
            // The X of each green vertex comes from the companion stream.
            // Its primary data alone would produce a zero-width panel.
            auto& part=batch.draws[1];
            part.vs=std::make_shared<Program>();
            part.vs->code=compile(R"(
                cbuffer Camera : register(b0) {float4 lens;};
                struct V {float4 pos:SV_Position; float2 uv:TEXCOORD0;};
                V main(float3 p:POSITION,float x:TEXCOORD0) {
                    V o; o.pos=float4(x,p.y,p.z*lens.x+lens.y,p.z); o.uv=lens.zw; return o;
                })","vs_5_0");
            part.layout.push_back({"TEXCOORD",0,DXGI_FORMAT_R32_FLOAT,0,1,0});
            part.splitVertices=part.transientGeometry=true;
            part.instanceStride=4;
            for(size_t at=0;at<part.vb.size();at+=part.stride) {
                part.instances.insert(part.instances.end(),part.vb.begin()+at,part.vb.begin()+at+4);
                std::memset(part.vb.data()+at,0,4);
            }
        }
        batch.upload(game,publisher);
        auto imports=NativeStereo::acquireLights(eyes.dev.Get(),eyes.ctx.Get(),batch.draws,nullptr,nullptr,&reader);
        expect(batch.draws[0].streamedVB->state==StreamTicket::done,"shared stream not imported");
        // Release to the producer before starting the builder. Keep two
        // intentionally invalid ranges in the same batch as valid geometry.
        auto invalid=batch.draws[0];
        invalid.vbOffset=UINT_MAX-3;
        batch.draws.push_back(invalid);
        invalid=batch.draws[1];
        invalid.vbBytes-=invalid.stride;
        batch.draws.push_back(invalid);
        for(UINT i:{3u,4u}) batch.mesh.parts.push_back({i,host.mesh.parts[0].source});
        auto builder=std::async(std::launch::async,[&] {
            renderer.init(eyes.dev.Get(),batch.draws,batch.mesh,std::move(imports));
        });
        builder.get();
        expect(renderer.count()==3 && renderer.failed()==2,"accepted bad ranges or lost a valid draw");
        for(float x:{-.032f,.032f}) {
            auto test=target.render(renderer,x);
            const auto& control=x<0?left:right;
            expect(test.color==control.color,"streamed color differs from CPU control");
            expect(test.depth==control.depth,"streamed depth differs from CPU control");
        }
        // No new ticket. An earlier frame must not satisfy this batch.
        renderer.init(eyes.dev.Get(),batch.draws,batch.mesh);
        expect(renderer.count()==1 && renderer.failed()==4,"reused stale stream or dropped CPU fallback");
    }
    std::puts("PASS: streamed and CPU eye color/depth identical, mixed vertex sources, malformed and stale streams rejected.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
