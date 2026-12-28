#include "MaterialCapture.h"
#include "ComputeBindings.h"
#include "TestDevice.h"
#include "NativeStereo.h"
#include "NeutralLight.h"
#include "StereoGpuTime.h"
#include <cstdio>
#include <future>

namespace {
using namespace vr;
constexpr UINT width=773,height=521;
constexpr auto format=DXGI_FORMAT_B8G8R8A8_UNORM;
void expect(bool ok,const char* reason) {
    if(!ok) throw std::runtime_error(reason);
}
struct Device {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    bool create(bool warp,IDXGIAdapter* adapter=nullptr) {
        UINT flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        if(!adapter) flags|=D3D11_CREATE_DEVICE_SINGLETHREADED;
        return vr::test::create(warp,adapter,flags,&gpu,&ctx);
    }
    void fence() {
        D3D11_QUERY_DESC d{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> query;
        check(gpu->CreateQuery(&d,&query),"Capture event");
        ctx->End(query.Get());
        ctx->Flush();
        const auto end=GetTickCount64()+3000;
        HRESULT result;
        while((result=ctx->GetData(query.Get(),nullptr,0,0))==S_FALSE) {
            expect(GetTickCount64()<end,"Event timed out");
            Sleep(1);
        }
        check(result,"Capture fence");
    }
    void verify(ID3D11ShaderResourceView* view,const std::vector<UINT>& expected) {
        expect(view!=nullptr,"Light import failed");
        ComPtr<ID3D11Device> owner;
        view->GetDevice(&owner);
        expect(owner.Get()==gpu.Get(),"Private SRV has wrong owner");
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> source,readback;
        view->GetResource(&resource);
        check(resource.As(&source),"Query private surface");
        D3D11_TEXTURE2D_DESC d{};
        source->GetDesc(&d);
        expect(d.Width==width && d.Height==height && d.Format==format && !d.MiscFlags,
               "Wrong private light descriptor");
        d.BindFlags=0;
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(gpu->CreateTexture2D(&d,nullptr,&readback),"Verification staging texture");
        ctx->CopyResource(readback.Get(),source.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped),"Verification map");
        bool exact=mapped.RowPitch>=width*4;
        for(UINT y=0;y<height && exact;++y)
            exact=std::memcmp(static_cast<const BYTE*>(mapped.pData)+size_t(y)*mapped.RowPitch,
                              expected.data()+size_t(y)*width,width*4)==0;
        ctx->Unmap(readback.Get(),0);
        expect(exact,"Stale or incomplete BGRA light data");
    }
};
// A replayed pixel shader may Load using absolute SV_Position. Check every
// texel, including the last column of non-aligned rows and the far corner.
void timing(Device& eyes,bool warp) {
    StereoGpuTime meter;
    auto ctx=eyes.ctx.Get();
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=desc.Height=128;
    desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Format=format;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target;
    ComPtr<ID3D11RenderTargetView> view;
    check(eyes.gpu->CreateTexture2D(&desc,nullptr,&target),"Timing target");
    check(eyes.gpu->CreateRenderTargetView(target.Get(),nullptr,&view),"Timing RT");
    unsigned valid=0;
    uint64_t previous=0;
    for(unsigned i=1;i<=70;++i) {
        // The timestamp describes its submitting pair, even when collected
        // on a different pair. Change generation just after the first query.
        meter.start(ctx,i<=4?1:2,500+i);
        float rgba[]={.12f,.4f,float(i)/70,1.f};
        ctx->ClearRenderTargetView(view.Get(),rgba);
        meter.finish(ctx);
        const auto span=meter.take();
        expect(std::isfinite(span) && span>=0 && meter.take()==0,"Invalid or duplicate GPU duration");
        if(span>0) {
            ++valid;
            const auto tag=meter.tag();
            expect(tag>=508 && tag%4==0 && tag<500+i && tag>previous,
                   "GPU time came from another generation, a duplicate or the collecting pair");
            previous=tag;
        }
        if(i%4==0) {ctx->Flush();Sleep(3);}
    }
    expect(valid<=16 && (warp || valid>0),"Expected at most 16 valid timing samples after restart");
    std::printf("PASS: asynchronous GPU timing, %u usable results over 70 draws.\n",valid);
}
void verifyNeutral(Device& device,ID3D11ShaderResourceView* view,UINT w,UINT h,int expected=38) {
    expect(view!=nullptr,"Missing neutral light view");
    ComPtr<ID3D11Device> owner;
    view->GetDevice(&owner);
    expect(owner.Get()==device.gpu.Get(),"Neutral light belongs to the wrong device");
    D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
    view->GetDesc(&srv);
    expect(srv.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D && srv.Format==format &&
           srv.Texture2D.MostDetailedMip==0,"Wrong neutral light SRV");
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> tex,stage;
    view->GetResource(&resource);
    check(resource.As(&tex),"Query neutral light texture");
    D3D11_TEXTURE2D_DESC d{};
    tex->GetDesc(&d);
    expect(d.Width==w && d.Height==h && d.ArraySize==1 && d.SampleDesc.Count==1 &&
           (d.BindFlags&D3D11_BIND_SHADER_RESOURCE),"Neutral light does not cover the original screen");
    d.Usage=D3D11_USAGE_STAGING;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    d.BindFlags=d.MiscFlags=0;
    check(device.gpu->CreateTexture2D(&d,nullptr,&stage),"Neutral light staging");
    device.ctx->CopyResource(stage.Get(),tex.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    check(device.ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&map),"Neutral light readback");
    const auto* first=static_cast<const BYTE*>(map.pData);
    bool uniform=first && map.RowPitch>=4*w && std::abs(int(first[0])-expected)<=1 && first[0]==first[1] && first[0]==first[2];
    for(UINT y=0;uniform && y<h;++y) {
        const auto* row=first+size_t(y)*map.RowPitch;
        for(UINT x=0;x<w;++x) if(std::memcmp(first,row+4*x,4)) {uniform=false;break;}
    }
    device.ctx->Unmap(stage.Get(),0);
    expect(uniform,"Neutral light must be uniform nonblack gray");
}
void neutralCache(Device& eyes,Device& other) {
    NeutralLight light;
    auto* ctx=eyes.ctx.Get();
    expect(!light.get(nullptr,width,height) && !light.get(ctx,0,height) && !light.get(ctx,width,0) &&
           !light.get(ctx,511,512) && !light.get(ctx,4097,512) && !light.get(ctx,512,4097),
           "Neutral light accepted invalid input");
    ComPtr<ID3D11ShaderResourceView> minimum=light.get(ctx,512,512);
    verifyNeutral(eyes,minimum.Get(),512,512);
    light.intensity(.42f);
    expect(light.get(ctx,512,512)==minimum.Get(),"Intensity change allocated another texture");
    verifyNeutral(eyes,minimum.Get(),512,512,107);
    light.intensity(-1);
    verifyNeutral(eyes,light.get(ctx,512,512),512,512,8);
    light.intensity(.15f);
    expect(light.get(ctx,512,512)==minimum.Get(),"Neutral light was not reused");
    // Retain every prior reference so the driver cannot recycle an address.
    ComPtr<ID3D11ShaderResourceView> wide=light.get(ctx,4096,64);
    expect(wide.Get()!=minimum.Get(),"Equal-area resize retained the old view");
    verifyNeutral(eyes,wide.Get(),4096,64);
    ComPtr<ID3D11ShaderResourceView> odd=light.get(ctx,width,height);
    verifyNeutral(eyes,odd.Get(),width,height);
    ComPtr<ID3D11DeviceContext> deferred;
    check(eyes.gpu->CreateDeferredContext(0,&deferred),"Deferred context fixture");
    expect(!light.get(deferred.Get(),width,height),"Deferred context accepted a cached map");
    expect(light.get(ctx,width,height)==odd.Get(),"Odd-sized neutral light was not reused");
    ComPtr<ID3D11ShaderResourceView> changed=light.get(other.ctx.Get(),width,height);
    expect(changed.Get()!=odd.Get(),"Neutral light survived a device switch");
    verifyNeutral(other,changed.Get(),width,height);
    verifyNeutral(eyes,odd.Get(),width,height);
    verifyNeutral(eyes,light.get(ctx,2560,1440),2560,1440);
    std::puts("PASS: neutral full-size BGRA light, limits, constant color, reuse, resize and device switch.");
}
void verifyStereo(Device& eyes,std::vector<Snapshot>& batch,NativeStereo::LightViews lights,UINT expected) {
    const char shader[]=R"(
        cbuffer Camera:register(b0) { float4 proj; }
        struct V { float4 clip:SV_Position; float2 uv:TEXCOORD0; };
        V main(float3 p:POSITION) {
            V v;
            v.clip=float4(p.xy,p.z*proj.x+proj.y,p.z);
            v.uv=proj.zw;
            return v;
        })";
    ComPtr<ID3DBlob> code;
    check(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&code,nullptr),
          "Compile private eye fixture");
    auto& s=batch[0];
    s.vs=std::make_shared<Program>();
    const auto* bytes=static_cast<const BYTE*>(code->GetBufferPointer());
    s.vs->code.assign(bytes,bytes+code->GetBufferSize());
    s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0}};
    const float xyz[]={-1,-1,2, 1,-1,2, 0,1,2};
    const auto source=ClipSource::perspective({1,1},1,.1f,100);
    const float projection[]={source.zScale,source.zBias,.5f,.5f};
    s.stride=12;
    s.vb.resize(sizeof(xyz));
    s.cb.resize(sizeof(projection));
    std::memcpy(s.vb.data(),xyz,sizeof(xyz));
    std::memcpy(s.cb.data(),projection,sizeof(projection));
    s.indices={0,1,2};
    SurfaceMesh mesh;
    mesh.parts.push_back({0,source});
    const auto heldLight=lights.view;
    const auto owners=heldLight.use_count();
    NativeStereo native;
    auto worker=std::async(std::launch::async,[&]{
        native.init(eyes.gpu.Get(),batch,mesh,std::move(lights));
        expect(native.lightImports()==1 && native.lightFailures()==0 && native.lightBytes()==width*height*4 &&
               native.count()==1 && !native.failed(),"Private builder did not bind the imported light");
    });
    worker.get();
    expect(heldLight && heldLight.use_count()==owners,
           "Resource builder discarded the lease after copying its shader view");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=128;
    d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.Format=format;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target,probe;
    ComPtr<ID3D11RenderTargetView> view;
    check(eyes.gpu->CreateTexture2D(&d,nullptr,&target),"Private eye texture");
    check(eyes.gpu->CreateRenderTargetView(target.Get(),nullptr,&view),"Private eye target");
    d.BindFlags=0;
    d.Width=d.Height=1;
    d.Usage=D3D11_USAGE_STAGING;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(eyes.gpu->CreateTexture2D(&d,nullptr,&probe),"Eye probe");
    for(float x:{-.032f,.032f}) {
        Eye eye;
        eye.position[0]=x;
        native.draw(eyes.ctx.Get(),view.Get(),128,128,eye);
        const D3D11_BOX centre{64,64,0,65,65,1};
        eyes.ctx->CopySubresourceRegion(probe.Get(),0,0,0,0,target.Get(),0,&centre);
        D3D11_MAPPED_SUBRESOURCE value{};
        check(eyes.ctx->Map(probe.Get(),0,D3D11_MAP_READ,0,&value),"Eye verification map");
        UINT actual{};
        std::memcpy(&actual,value.pData,sizeof(actual));
        eyes.ctx->Unmap(probe.Get(),0);
        if(actual!=expected) std::fprintf(stderr,"Sample %08x expected %08x\n",actual,expected);
        expect(actual==expected,"An eye sampled a stale or unbound light");
    }
}
void mutableAtlas(Device& game,Device& eyes,UINT n) {
    // Arbitrary bit patterns, including denormals, signed zeros and NaNs.
    auto bits=[](UINT i,UINT pass) {
        constexpr UINT special[]{0u,0x80000000u,0x7f800000u,0xff800000u,0x7fc0a123u,0x007fffffu,0x4123abab};
        return i<std::size(special) ? special[i] : (i*0x9e3779b9u)^(pass*0x3243f6a8u);
    };
    const char shader[]=R"(
        Texture2D<float2> map:register(t15);
        SamplerState pointSampler:register(s0);
        float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return float4(map.Sample(pointSampler,uv),0,1);
        })";
    ComPtr<ID3DBlob> blob;
    check(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&blob,nullptr),
          "Compile atlas fixture");
    ComPtr<ID3D11PixelShader> ps;
    check(game.gpu->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&ps),"Atlas shader");
    MaterialCapture capture;
    capture.program(ps.Get(),blob->GetBufferPointer(),blob->GetBufferSize());
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
    sd.MaxAnisotropy=1; sd.MaxLOD=D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> sampler;
    check(game.gpu->CreateSamplerState(&sd,&sampler),"Atlas sampler");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=n;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R32G32_FLOAT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    expect(LightPublisher::atlas(d) && !LightPublisher::eligible(14,d.Format,d),"Atlas eligibility");
    d.Height=n-1;expect(!LightPublisher::atlas(d),"Nonsquare atlas");d.Height=n;
    ComPtr<ID3D11Texture2D> source;
    ComPtr<ID3D11ShaderResourceView> srv;
    LightLease prior;
    check(game.gpu->CreateTexture2D(&d,nullptr,&source),"Atlas source");
    check(game.gpu->CreateShaderResourceView(source.Get(),nullptr,&srv),"Atlas view");
    std::vector<UINT> expected(n*n*2),zeros(n*n*2);
    LightReader imports;
    unsigned onGpu=0,blocks=0;
    auto verify=[&](ID3D11ShaderResourceView* view,UINT bias) {
        ComPtr<ID3D11Resource> in;view->GetResource(&in);
        auto td=d;td.BindFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> temp;
        check(eyes.gpu->CreateTexture2D(&td,nullptr,&temp),"Atlas readback");
        eyes.ctx->CopyResource(temp.Get(),in.Get());
        D3D11_MAPPED_SUBRESOURCE bytes{};
        check(eyes.ctx->Map(temp.Get(),0,D3D11_MAP_READ,0,&bytes),"Map atlas");
        bool good=true;
        for(UINT row=0;row<n;++row) {
            auto p=reinterpret_cast<const UINT*>(static_cast<const BYTE*>(bytes.pData)+row*bytes.RowPitch);
            for(UINT x=0;x<2*n;++x) if(p[x]!=bits(row*2*n+x,bias)) good=false;
        }
        eyes.ctx->Unmap(temp.Get(),0);
        expect(good,"Stale or mutated private RG32 atlas");
    };
    for(int pass=0;pass<3;++pass) {
        auto c=game.ctx.Get();
        capture.nextFrame();
        for(UINT i=0;i<expected.size();++i) expected[i]=bits(i,pass);
        c->UpdateSubresource(source.Get(),0,nullptr,expected.data(),8*n,0);
        c->PSSetShader(ps.Get(),nullptr,0);
        c->PSSetSamplers(0,1,sampler.GetAddressOf());
        c->PSSetShaderResources(15,1,srv.GetAddressOf());
        MaterialCapture::Pending pending[2];
        for(auto& p:pending) capture.sample(c,p);
        c->ClearState();
        c->UpdateSubresource(source.Get(),0,nullptr,zeros.data(),8*n,0);
        game.fence();
        capture.resolve(c);
        std::vector<Snapshot> batch(2);
        auto noCB=[](ID3D11DeviceContext*,ID3D11Buffer*,std::vector<uint8_t>&){return false;};
        for(int i=0;i<2;++i) {
            batch[i].material=capture.take(c,pending[i],noCB);
            expect(batch[i].material && batch[i].material->textures[15] &&
                   batch[i].material->textures[15]==batch[0].material->textures[15],"Atlas alias or capture");
        }
        auto t=batch[0].material->textures[15];
        if(!t->light) {
            expect(t->pixels.size()==expected.size()*sizeof(UINT) &&
                   !std::memcmp(expected.data(),t->pixels.data(),t->pixels.size()),"Invalid fallback atlas");
            continue;
        }
        expect(t->light->handle->width==n && t->light->handle->height==n,"Changed logical atlas dimensions");
        if(t->light->handle->blockTransport) {
            ++blocks;
            expect(AtlasStrips::canShareBlocks(game.gpu.Get()),"Unadvertised atlas transfer");
        }
        expect(!imports.open(eyes.gpu.Get(),t->light,n,n),"Atlas accepted as a BGRA ticket");
        auto image=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),batch,nullptr,nullptr,nullptr,nullptr,nullptr,&imports);
        expect(image.atlasView && !image.source && !image.view && !image.mirror &&
               image.atlas==t && t->pixels.empty(),"Atlas did not cross as private data");
        verify(image.atlasView->srv.Get(),pass);
        if(!pass) prior=image.atlasView;
        if(prior) verify(prior->srv.Get(),0);
        ++onGpu;
    }
    if(onGpu==3) expect(imports.reuses()==1,"Released RG32 atlas was not reused");
    // Simulate the other device refusing the optional transport. The next
    // snapshot must still make the complete round trip via the old route.
    if(blocks) {
        LightPublisher writer;
        LightReader reader;
        auto send=[&] {
            auto t=writer.publish(game.ctx.Get(),source.Get(),DXGI_FORMAT_R32G32_FLOAT);
            game.fence();
            return t;
        };
        auto abandoned=send();
        expect(abandoned && abandoned->handle->blockTransport,"Missing shared atlas");
        abandoned->state=LightTicket::failed;
        game.ctx->UpdateSubresource(source.Get(),0,nullptr,expected.data(),8*n,0);
        auto t=send();
        expect(t && !t->handle->blockTransport && reader.open(eyes.gpu.Get(),t,n,n,d.Format),
               "Failed to resume with the compatible atlas");
        expect(reader.copy(eyes.ctx.Get()),"Compatible transfer failed");
        verify(reader.view()->srv.Get(),2);
    }
    std::printf("  %u x %u shared block transfers %u, compatible transfers %u.\n",n,n,blocks,onGpu-blocks);
    std::printf("PASS: 3 mutable RG32 atlases round tripped. GPU transfers %u, staging %u, reuses %zu.\n",
                onGpu,3-onGpu,imports.reuses());
}
void lifetime(Device& eyes,Device& other) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width=width;d.Height=height;d.Format=format;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    LightPool pool;
    // Five outstanding frames simulate both the active scene and saved
    // views while the next one is copied. No readback on the copy path.
    std::array<LightLease,5> held{};
    std::array<UINT,5> colors{};
    std::vector<UINT> pixels(width*height);
    for(UINT i=0;i<100;++i) {
        auto destination=pool.acquire(eyes.gpu.Get(),d);
        expect(bool(destination),"Private target allocation");
        for(const auto& image:held)
            expect(!image || image->texture.Get()!=destination->texture.Get(),"Reused a live texture");
        std::fill(pixels.begin(),pixels.end(),i*0x01010101u);
        eyes.ctx->UpdateSubresource(destination->texture.Get(),0,nullptr,pixels.data(),width*4,0);
        held[i%held.size()]=std::move(destination);
        colors[i%held.size()]=pixels[0];
    }
    expect(pool.reuses()==94,"Unexpected number of light allocations");
    auto sixth=pool.acquire(eyes.gpu.Get(),d);
    auto extra=pool.acquire(eyes.gpu.Get(),d);
    expect(sixth && extra && sixth!=extra,"Pool saturation overwrote the last view");
    for(auto& image:held) expect(image!=extra && image!=sixth,"Saturation mutated a saved angle");
    d.Width++;
    auto resized=pool.acquire(eyes.gpu.Get(),d);
    D3D11_TEXTURE2D_DESC checkSize{};
    expect(bool(resized),"Resize allocation");
    resized->texture->GetDesc(&checkSize);
    expect(checkSize.Width==d.Width,"Reused a stale resolution");
    auto migrated=pool.acquire(other.gpu.Get(),d);
    ComPtr<ID3D11Device> owner;
    expect(bool(migrated),"Device change allocation");
    migrated->texture->GetDevice(&owner);
    expect(owner.Get()==other.gpu.Get(),"Reused a surface across devices");
    pool={};
    for(size_t i=0;i<held.size();++i) {
        std::fill(pixels.begin(),pixels.end(),colors[i]);
        eyes.verify(held[i]->srv.Get(),pixels);
    }
    std::puts("PASS: 100 private light updates, six allocations, 94 reuses, five saved images exact after resize and reset.");
}
void projectedLight(Device& game,Device& eyes) {
    LightPatterns patterns;
    LightPublisher publish;
    LightReader read;
    D3D11_SAMPLER_DESC s{};
    s.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;s.MaxAnisotropy=1;s.ComparisonFunc=D3D11_COMPARISON_NEVER;
    s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    ComPtr<ID3D11SamplerState> linear,repeat;
    check(game.gpu->CreateSamplerState(&s,&linear),"Lamp sampler");
    s.AddressU=s.AddressV=D3D11_TEXTURE_ADDRESS_WRAP;
    check(game.gpu->CreateSamplerState(&s,&repeat),"Repeat sampler");
    expect(SunShadow::address(linear.Get())==SunShadow::Address::Clamp &&
           SunShadow::address(repeat.Get())==SunShadow::Address::Wrap &&
           SunShadow::address(nullptr)==SunShadow::Address::LitOutside,"Wrong world sampler mode");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=16;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    std::array<ComPtr<ID3D11ShaderResourceView>,LightPatterns::capacity+1> views;
    std::array<UINT,16*16> texels{};
    for(UINT i=0;i<views.size();++i) {
        texels.fill(0xff000000u|((i+1)*0x030201u));
        ComPtr<ID3D11Texture2D> t;
        D3D11_SUBRESOURCE_DATA src{texels.data(),16*4,0};
        check(game.gpu->CreateTexture2D(&d,&src,&t),"Projected lamp source");
        check(game.gpu->CreateShaderResourceView(t.Get(),nullptr,&views[i]),"Lamp SRV");
    }
    expect(patterns.add(views[0].Get(),repeat.Get())==LightPatterns::invalid,"Repeat silently treated as clamp");
    expect(!patterns.pack(game.ctx.Get()),"Empty set produced lights");
    for(UINT n:{5u,1u}) {
        for(UINT i=0;i<n;++i) for(int twice=0;twice<2;++twice)
            expect(patterns.add(views[i].Get(),linear.Get())==i,"Duplicate or reordered light tile");
        auto* sheet=patterns.pack(game.ctx.Get());
        expect(sheet!=nullptr,"Lamp mask pack failed");
        auto ticket=publish.publish(game.ctx.Get(),sheet,d.Format);
        game.fence();
        expect(ticket && read.open(eyes.gpu.Get(),ticket,LightPatterns::width,2*LightPatterns::side,d.Format) &&
               read.copy(eyes.ctx.Get()),"Lamp masks failed to cross devices");
        auto held=read.view();
        expect(held && held->texture,"Missing imported patterns");
        D3D11_TEXTURE2D_DESC desc{};held->texture->GetDesc(&desc);
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> cpu;
        check(eyes.gpu->CreateTexture2D(&desc,nullptr,&cpu),"Lamp readback");
        eyes.ctx->CopyResource(cpu.Get(),held->texture.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check(eyes.ctx->Map(cpu.Get(),0,D3D11_MAP_READ,0,&m),"Check lamp mask");
        bool correct=true;
        for(UINT y=0;y<desc.Height;++y) {
            const auto* row=reinterpret_cast<const UINT*>(static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch);
            for(UINT x=0;x<desc.Width;++x) {
                const UINT i=x/LightPatterns::side+y/LightPatterns::side*LightPatterns::columns;
                correct=correct && row[x]==(i<n?(0xff000000u|(i+1)*0x030201u):0u);
            }
        }
        eyes.ctx->Unmap(cpu.Get(),0);
        expect(correct,"Wrong light or stale texture after a change of scene");
        patterns.reset();
        expect(!patterns.pack(game.ctx.Get()),"Empty packet leaked a previous lamp mask");
    }
    for(UINT i=0;i<views.size();++i)
        expect(patterns.add(views[i].Get(),linear.Get())==(std::min)(i,LightPatterns::invalid),"Unbounded light storage");
    expect(patterns.add(views[3].Get(),linear.Get())==3,"Lost existing mask when full");
    LampPattern projection{};
    float rows[12]{};
    expect(!LightPatterns::describe(projection,0,LightPatterns::side,rows),"Singular projection accepted");
    rows[11]=1;
    expect(!LightPatterns::describe(projection,4,LightPatterns::side,rows),"Projection escaped the sheet");
    std::vector<Lamp> lamps(4);std::vector<LampPattern> ids(4);
    for(UINT i=0;i<4;++i) {lamps[i].position[0]=1000.f*(4-i);ids[i].tile[0]=float(i);}
    const float origin[3]{};
    nearestLamps(lamps,origin,2,&ids);
    expect(lamps.size()==2 && ids.size()==2,"Projected lights dropped when trimming");
    for(size_t i=0;i<2;++i)
        expect(lamps[i].position[0]==1000.f*(4-ids[i].tile[0]),"Lamp was paired with a different image after trimming");
    std::puts("PASS: projected light tiles, cross-device copy, reset, ordering and capacity.");
}
void exercise(Device& game,Device& eyes) {
    const char shader[]=R"(
        Texture2D<float4> light:register(t14);
        Texture2D<float4> aliasMap:register(t13);
        SamplerState linearFilter:register(s0);
        float4 main(float4 position:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return .5*(light.Sample(linearFilter,uv)+aliasMap.Sample(linearFilter,uv));
        })";
    ComPtr<ID3DBlob> blob;
    check(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&blob,nullptr),
          "Compile light fixture");
    ComPtr<ID3D11PixelShader> ps;
    check(game.gpu->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&ps),"Light shader");
    MaterialCapture capture;
    capture.program(ps.Get(),blob->GetBufferPointer(),blob->GetBufferSize());
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
    sd.MaxAnisotropy=1;
    sd.MaxLOD=D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> sampler;
    check(game.gpu->CreateSamplerState(&sd,&sampler),"Light sampler");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=width;d.Height=height;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=format;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    expect(LightPublisher::eligible(14,format,d) && !LightPublisher::eligible(13,format,d) &&
           !LightPublisher::eligible(14,DXGI_FORMAT_R8G8B8A8_UNORM,d),"Incorrect slot or format filter");
    auto smallDescriptor=d;
    smallDescriptor.Height=2;
    expect(!LightPublisher::eligible(14,format,smallDescriptor),"Small ordinary texture entered the light path");
    ComPtr<ID3D11Texture2D> surface;
    ComPtr<ID3D11ShaderResourceView> input;
    check(game.gpu->CreateTexture2D(&d,nullptr,&surface),"Mutable source");
    check(game.gpu->CreateShaderResourceView(surface.Get(),nullptr,&input),"Mutable source view");
    std::vector<UINT> a(width*height),b(width*height),zero(width*height);
    for(UINT i=0;i<width*height;++i) {
        a[i]=i*967u+153u;
        b[i]=~a[i];
    }
    auto publish=[&](const std::vector<UINT>& data) {
        capture.nextFrame();
        auto c=game.ctx.Get();
        c->UpdateSubresource(surface.Get(),0,nullptr,data.data(),width*4,0);
        c->PSSetShader(ps.Get(),nullptr,0);
        c->PSSetSamplers(0,1,sampler.GetAddressOf());
        ID3D11ShaderResourceView* aliases[]={input.Get(),input.Get()};
        c->PSSetShaderResources(13,2,aliases);
        MaterialCapture::Pending pending[2];
        for(auto& p:pending) capture.sample(c,p);
        c->ClearState();
        c->UpdateSubresource(surface.Get(),0,nullptr,zero.data(),width*4,0);
        game.fence();
        capture.mapReadback(c);
        // The intentionally occupied light surface uses CPU staging.
        // A driver may still report WAS_STILL_DRAWING after the event.
        // Only the test waits to verify the exact copy and both aliases.
        const auto deadline=GetTickCount64()+1000;
        while(!capture.retryBusy(c)) {
            expect(GetTickCount64()<deadline,"Busy light staging timeout");
            Sleep(1);
        }
        expect(capture.retryBusy(c),"Ready light remapped");
        std::vector<Snapshot> batch(2);
        auto noConstants=[](ID3D11DeviceContext*,ID3D11Buffer*,std::vector<uint8_t>&){return false;};
        for(unsigned i=0;i<2;++i) {
            batch[i].material=capture.take(c,pending[i],noConstants);
            expect(bool(batch[i].material),"Light texture did not become available after the copy fence");
            const auto& texture=batch[i].material->textures;
            expect(bool(texture[14]),"Light texture missing from t14");
            expect(texture[13]==texture[14],"Aliased t13 and t14 were copied independently");
            expect(texture[14]==batch[0].material->textures[14],"Repeated draw copied the light twice");
        }
        auto copy=std::async(std::launch::async,[&]{capture.copyReadback();});
        copy.get();
        capture.unmapReadback(c);
        expect(!batch[0].material->textures[14]->pendingCopy,"Published a pending light");
        return batch;
    };
    auto first=publish(a);
    const auto& image=first[0].material->textures[14];
    expect(image->pixels.empty() && image->light,"GPU light was CPU staged");
    auto busy=publish(b);
    const auto& fallback=busy[0].material->textures[14];
    expect(!fallback->light && fallback->pixels.size()==b.size()*4 &&
           !std::memcmp(fallback->pixels.data(),b.data(),b.size()*4),"Busy producer did not stage a fresh fallback");
    LightReader wrong;
    expect(!wrong.open(eyes.gpu.Get(),image->light,width+1,height),"Descriptor mismatch accepted");
    LightReader imports;
    auto saved=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),first,&imports);
    expect(saved.view && !NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),first).view,
           "Import failed or a stale ticket was reusable");
    eyes.fence();
    auto second=publish(b);
    const auto& next=second[0].material->textures[14];
    expect(next->pixels.empty() && next->light && next->light!=image->light &&
           next->light->handle==image->light->handle,"Shared allocation not reused with a new ticket");
    const auto report=capture.finish();
    expect(report.find("copied image bytes 0 ")!=std::string::npos,"GPU bytes counted as CPU bytes");
    auto fresh=NativeStereo::acquireLights(eyes.gpu.Get(),eyes.ctx.Get(),second,&imports);
    eyes.verify(fresh.view->srv.Get(),b);
    eyes.verify(saved.view->srv.Get(),a);
    verifyStereo(eyes,first,std::move(saved),a[a.size()/2]);
    verifyStereo(eyes,second,std::move(fresh),b[b.size()/2]);
    check(game.gpu->GetDeviceRemovedReason(),"Producer device removed");
    check(eyes.gpu->GetDeviceRemovedReason(),"Receiver device removed");
    std::puts("PASS: keyed GPU t14 transfer, mutable source, aliases, fallback, private lifetime and reuse.");
}
#include "ShadowDepthTests.inl"
}

int main(int argc,char** argv) try {
    const bool warp=vr::test::software(argc,argv);
    Device game,eyes;
    if(!game.create(warp)) {
        std::puts("Selected D3D11 driver unavailable. Skipping shared light test.");
        return 77;
    }
    vr::ComPtr<IDXGIDevice> dx;
    vr::ComPtr<IDXGIAdapter> adapter;
    vr::check(game.gpu.As(&dx),"Producer DXGI device");
    vr::check(dx->GetAdapter(&adapter),"Producer adapter");
    expect(eyes.create(warp,adapter.Get()) && game.gpu.Get()!=eyes.gpu.Get(),"Private device creation failed");
    timing(eyes,warp);
    neutralCache(eyes,game);
    lifetime(eyes,game);
    projectedLight(game,eyes);
    exercise(game,eyes);
    mutableAtlas(game,eyes,773);
    mutableAtlas(game,eyes,2048);
    scalarShadow(game,eyes,251);
    scalarShadow(game,eyes,2048);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Shared light test failed. %s\n",e.what());
    return 1;
}
