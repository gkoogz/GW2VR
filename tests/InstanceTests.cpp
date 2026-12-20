// One six-index mesh. Slot 1 carries three independent positions, sizes and
// texture coordinates. The calibration and material devices are separate.
#include "NativeStereo.h"
#include "WarpReplay.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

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
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> color,staging;
    ComPtr<ID3D11RenderTargetView> target;
    NativeStereo native;
    Renderer() {
        expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
              D3D11_SDK_VERSION,&device,nullptr,&ctx)),"Private instance device");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&color)) &&
               SUCCEEDED(device->CreateRenderTargetView(color.Get(),nullptr,&target)),"Eye color");
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=0;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&staging)),"Eye readback");
    }
    std::array<uint32_t,width> scan(NativeStereo& scene,int side,bool rear=false,bool late=false) {
        Eye eye;
        eye.up=.6f;eye.down=-.6f;eye.position[0]=side*.032f;
        if(rear) {eye.orientation[1]=1;eye.orientation[3]=0;}
        scene.draw(ctx.Get(),target.Get(),width,height,eye);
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
    input[1]=1;
    expect(colliding.add(input,second,0) && first.first[0]!=second.first[0],"Sparse sample collision shared bytes");
    input[1]=0;
    expect(colliding.add(input,again,0) && again.first[0]==first.first[0] && colliding.bytes()==512,
           "De-duplication failed at the page limit");
    input[1]=2;
    expect(!colliding.add(input,again,1) && !again.count[1],"Oversized buffer exposed an invalid range");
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
    draw.instances.pop_back();
    r.native.init(r.device.Get(),{draw},mesh);
    expect(!r.native.count(),"Accepted truncated instance buffer");
    replaySnapshots({draw},&mesh);
    expect(mesh.parts.empty() && mesh.vertices.empty(),"Calibrated truncated instance buffer");
}
} // namespace
int main() try {
    Renderer r;
    replay(r,false);
    replay(r,true);
    shaderTurn(r);
    walking(r);
    expect(r.device->GetDeviceRemovedReason()==S_OK,"Lost instance device");
    std::puts("PASS: instanced stream calibration, three UV selections, two draw orders, 8/4 px disparity and truncation.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Instance test failed. %s\n",e.what());
    return 1;
}
