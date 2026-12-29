// Synthetic materials on two independent WARP devices. The replay receives
// only the transient Snapshot, after all source COM objects are released.
#include "MaterialCapture.h"
#include "TestDevice.h"
#include "NativeStereo.h"
#include "PlayerParts.h"
#include "LitStereo.h"
#include "GeometryPages.h"
#include "Diffuse.h"
#include "HeadView.h"
#include <DirectXMath.h>
#include <cmath>
#include <limits>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>

namespace vr {
struct MapHandoffTest {
    // Complete a second lane deterministically *after* the map starts.
    // The cancelled game capture can be followed by a same-instance resume.
    static void run(ID3D11Device* gpu,ID3D11DeviceContext* ctx,const Snapshot& draw,ClipSource clip) {
        auto require=[](bool ok,const char* why){if(!ok)throw std::runtime_error(why);};
        lab::Eyes eyes;
        Bridge bridge;
        FrameInfo info{};
        lab::show=lab::continuous=lab::rememberTurns=true;
        good_render::Camera camera{};
        camera.front[2]=camera.up[1]=1;camera.fov=1.f;camera.aspect=1.5f;
        auto finish=[&](unsigned seq) {
            auto result=std::make_unique<NativeStereo>();
            SurfaceMesh mesh;mesh.parts.push_back({0,clip});
            result->init(gpu,{draw},mesh);
            require(result->count()==1,"Bad handoff fixture");
            eyes.building_=seq;eyes.nextTime_=GetTickCount64();eyes.incoming_=camera;
            eyes.incoming_.position[0]=float(seq);
            std::promise<std::unique_ptr<NativeStereo>> ready;
            eyes.pending_=ready.get_future();ready.set_value(std::move(result));
            return eyes.prepare(gpu,ctx,info,bridge);
        };
        require(finish(8) && eyes.canHold(),"Did not acquire the last live scene");
        auto* original=eyes.live_.get();
        lab::mapThrough=10;
        Eye left{},right{};left.position[0]=-.032f;right.position[0]=.032f;
        for(unsigned sequence:{9u,10u}) {
            require(!finish(sequence),"A pre-map capture became live on the map");
            require(consumedBatch==sequence,"Did not retire the completed pre-map packet");
            require(!eyes.prepare(gpu,ctx,info,bridge) && consumedBatch==sequence,
                    "A repeated map pair rewound retirement to the held picture");
            require(eyes.hold(left,right) && eyes.pictureSequence()==8 && eyes.live_.get()==original &&
                    eyes.anchor_.position[0]==8,
                    "A late build displaced the held map scene");
            require(!eyes.seat().aim && canRecapture(sequence) && !lab::shown,
                    "Held map did not release the producer or incorrectly authorized aim");
        }
        require(finish(11) && eyes.canHold() && eyes.anchor_.position[0]==11,
                "First new world not adopted after map");
        std::puts("PASS: two delayed builds, held map, and same-instance resume.");
    }
};

// The test of names against each eye on both ways to the headset, with the
// real passes for solid things and for water before it.
struct NameCoverTest {
    static constexpr float tanX=.25f,tanY=.15f;
    static void expect(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
    static Eye eye(int i) {
        Eye e;
        e.position[0]=i?.032f:-.032f;
        e.left=-tanX;e.right=tanX;e.down=-tanY;e.up=tanY;
        return e;
    }
    struct Image {
        ComPtr<ID3D11Texture2D> texture;ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11ShaderResourceView> view;
        Image(ID3D11Device* d,EyeExtent size,DXGI_FORMAT format,const void* data=nullptr,UINT pixel=4) {
            D3D11_TEXTURE2D_DESC t{};
            t.Width=size.width;t.Height=size.height;t.Format=format;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
            t.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            const D3D11_SUBRESOURCE_DATA init{data,pixel*size.width,0};
            expect(SUCCEEDED(d->CreateTexture2D(&t,data?&init:nullptr,&texture)) &&
                   SUCCEEDED(d->CreateRenderTargetView(texture.Get(),nullptr,&target)) &&
                   SUCCEEDED(d->CreateShaderResourceView(texture.Get(),nullptr,&view)),"Name cover image");
        }
        // Green pixels. Nothing else in this world is green.
        unsigned lit(ID3D11Device* d,ID3D11DeviceContext* c) const {
            D3D11_TEXTURE2D_DESC t{};
            texture->GetDesc(&t);
            t.Usage=D3D11_USAGE_STAGING;t.BindFlags=0;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Texture2D> copy;
            D3D11_MAPPED_SUBRESOURCE m{};
            expect(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&copy)),"Name cover readback");
            c->CopyResource(copy.Get(),texture.Get());
            expect(SUCCEEDED(c->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)),"Read name cover");
            unsigned n=0;
            for(UINT y=0;y<t.Height;++y) {
                const auto* p=static_cast<const uint8_t*>(m.pData)+size_t(m.RowPitch)*y;
                for(UINT x=0;x<t.Width;++x)n+=p[4*x+1]>128 && p[4*x]<60;
            }
            c->Unmap(copy.Get(),0);
            return n;
        }
    };
    static void run(ID3D11Device* world,ID3D11DeviceContext* ctx,const Snapshot& ground,const Snapshot& water,
                    const ClipSource& clip,Lens lens,float farMetres,UINT width,UINT height) {
        // A post at 5 m that ends 3 cm to the right of the middle covers
        // different parts of a name at 20 m for the two eyes.
        const auto depth=[&] {
            std::vector<float> z(size_t(width)*height);
            for(UINT y=0;y<height;++y)for(UINT x=0;x<width;++x)
                z[size_t(y)*width+x]=(((2*(x+.5f)/width-1)*lens.tanX)*5>.03f?5.f:30.f)/farMetres;
            return z;
        }();
        const std::vector<UINT> black(size_t(width)*height,0xff000000);
        const Image picture(world,{width,height},DXGI_FORMAT_R8G8B8A8_UNORM,black.data());
        const Image native(world,{width,height},DXGI_FORMAT_R32_FLOAT,depth.data());
        good_render::Camera camera{};
        camera.front[2]=camera.up[1]=1;camera.fov=2*std::atan(lens.tanY);camera.aspect=lens.tanX/lens.tanY;
        lab::Eyes eyes;
        eyes.lit_.init(world);
        eyes.live_=std::make_unique<NativeStereo>();
        SurfaceMesh mesh;mesh.parts={{0,clip},{1,clip}};
        eyes.live_->init(world,{ground,water},mesh);
        expect(eyes.live_->refractiveInputs()!=0 && !eyes.live_->failed(),"No water to test");
        auto& f=eyes.lighting_.info;
        eyes.lighting_.world=picture.view;eyes.lighting_.depth=native.view;
        f.width=width;f.height=height;f.zFar=farMetres;f.lens=lens;f.camera=camera;f.sequence=1;f.capturedMs=GetTickCount64();
        eyes.anchor_=camera;eyes.mode_=lab::solidSurfaces;eyes.replay_=true;
        // One green name, on the interface of this frame.
        constexpr unsigned W=960,H=576;
        auto hud=std::make_shared<HudFrame>();
        hud->width=W;hud->height=H;hud->nameRows=H;hud->namePass=true;hud->letterWidth=512;hud->letterRows=256;
        hud->lens=lens;hud->camera=camera;hud->generation=1;hud->sequence=1;hud->time=hud->decodedMs=GetTickCount64();
        WorldCaption name{440,280,520,296,20};
        name.isolated=true;name.contact={480,296};name.ink={16,20,1};name.band=1.27f;
        hud->labels={name};
        std::vector<UINT> art(size_t(W)*hud->rows());
        for(unsigned y=0;y<16;++y) {
            std::fill_n(art.begin()+size_t(H+280+y)*W+440,80,0xff00ff00);
            std::fill_n(art.begin()+size_t(2*H+20+y)*W+16,80,0xff00ff00);
        }
        Settings settings;settings.gameHud=false;settings.worldLabels=true;settings.nameSize=100;settings.worldScale=1;
        const auto present=[&](ID3D11Device* d,ID3D11DeviceContext* c,HudDraw& draw,Sample& sample) {
            sample.hud=hud;sample.info.cameraOnly=true;sample.info.width=W;sample.info.height=H;sample.info.generation=1;
            sample.hudColor=Image(d,{W,hud->rows()},DXGI_FORMAT_R8G8B8A8_UNORM,art.data()).view;
            hud->time=hud->decodedMs=GetTickCount64();
            const auto pair=draw.prepare(c,sample,settings,hud->time);
            expect(pair.names,"Name was not accepted");
            return pair;
        };
        // The part of the name beside the post, as this eye sees it.
        const auto expected=[&](int i,EyeExtent size) {
            const float at=eye(i).position[0],left=((440.f/W)*2-1)*lens.tanX*20,right=-left;
            const float edge=at+(.03f-at)*4,open=(std::min(edge,right)-left)/20;
            return open/(2*tanX)*size.width*(16.f/H*2*lens.tanY)/(2*tanY)*size.height;
        };
        struct Cover {unsigned before=lab::nameCover.load();~Cover(){lab::nameCover=before;lab::hasLighting=false;}} restore;
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        // The two independent D3D devices share the same adapter. Always
        // creating a WARP reader makes hardware world images unreadable.
        ComPtr<IDXGIDevice> dx;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIAdapter1> details;
        DXGI_ADAPTER_DESC1 desc{};
        expect(SUCCEEDED(world->QueryInterface(IID_PPV_ARGS(&dx))) &&
               SUCCEEDED(dx->GetAdapter(&adapter)) && SUCCEEDED(adapter.As(&details)) &&
               SUCCEEDED(details->GetDesc1(&desc)),"World adapter");
        const bool warpDevice=(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)!=0;
        const EyeExtent sizes[2][2]{{{500,300},{500,300}},{{500,300},{400,240}}};
        for(const auto& size:sizes) {
            unsigned seen[2][2]{};
            lab::hasLighting=true; // the end of a world thread clears it
            // Drawn at once, on the thread of the world.
            HudDraw draw;Sample sample;
            const auto pair=present(world,ctx,draw,sample);
            for(int i=0;i<2;++i) {
                const Image out(world,size[i],format);
                const auto e=eye(i);
                eyes.draw(ctx,out.target.Get(),size[i].width,size[i].height,e,unsigned(i),nullptr,0,&draw,&pair,&e);
                expect(eyes.clear_ && eyes.solidDepth()!=eyes.depth(),"Water was not drawn");
                seen[0][i]=out.lit(world,ctx);
            }
            // Handed to the headset thread and shown from there.
            Bridge bridge;
            WorldThread thread(world,bridge);
            const int slot=thread.pairs.begin();
            auto& made=thread.pairs[unsigned(slot)];
            EyeWarp warp;
            expect(warp.init(world),"Cannot keep a picture");
            thread.images(world,made,{size[0],size[1]},format);
            for(int i=0;i<2;++i) {
                made.seats[i]=eye(i);
                thread.draw(world,ctx,eyes,warp,made,unsigned(i),eye(i),0,settings);
                expect(made.eye[i].clear,"The depth below the water did not come along");
            }
            made.seat=eyes.seat();
            D3D11_QUERY_DESC event{D3D11_QUERY_EVENT,0};
            ComPtr<ID3D11Query> done;
            expect(SUCCEEDED(world->CreateQuery(&event,&done)),"Pair query");
            ctx->End(done.Get());ctx->Flush();
            for(const auto start=GetTickCount64();ctx->GetData(done.Get(),nullptr,0,0)!=S_OK;Sleep(1))
                expect(GetTickCount64()-start<10000,"Pair not finished");
            thread.pairs.sent(unsigned(slot));thread.pairs.ready(unsigned(slot));
            ComPtr<ID3D11Device> headset;ComPtr<ID3D11DeviceContext> c;
            expect(test::create(warpDevice,adapter.Get(),D3D11_CREATE_DEVICE_BGRA_SUPPORT,&headset,&c),"Headset device");
            HeadView head;
            HudDraw later;Sample again;
            expect(head.init(headset.Get()),"Headset thread");
            const auto shown=present(headset.Get(),c.Get(),later,again);
            bool fresh=false;
            const auto* got=head.newest(thread,fresh);
            expect(got && fresh,"No pair for the headset");
            for(int i=0;i<2;++i) {
                const Image out(headset.Get(),size[i],format);
                const auto e=eye(i);
                expect(head.draw(c.Get(),out.target.Get(),size[i].width,size[i].height,*got,unsigned(i),e,false),"Pair not shown");
                head.front(c.Get(),out.target.Get(),size[i].width,size[i].height,unsigned(i),*got,e,e,later,shown,nullptr,0,1,GetTickCount64());
                seen[1][i]=out.lit(headset.Get(),c.Get());
            }
            for(int way=0;way<2;++way) {
                const float l=expected(0,size[0]),r=expected(1,size[1]);
                std::printf("Name behind water and beside a post, %s, %ux%u and %ux%u: %u and %u pixels, expected %.0f and %.0f.\n",
                            way?"headset thread":"world thread",size[0].width,size[0].height,size[1].width,size[1].height,seen[way][0],seen[way][1],l,r);
                expect(std::abs(seen[way][0]-l)<.05f*l && std::abs(seen[way][1]-r)<.05f*r,
                       "A name is tested against water or against the wrong eye");
            }
        }
        std::puts("PASS: names behind water, each eye with its own cover, on both threads.");
        // The whole eye, water, name and display response, drawn in the
        // headset picture and by way of the add-on's own world picture.
        {
            lab::hasLighting=true;
            const auto bytes=[&](const Image& image) {
                D3D11_TEXTURE2D_DESC t{};
                image.texture->GetDesc(&t);
                t.Usage=D3D11_USAGE_STAGING;t.BindFlags=0;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                ComPtr<ID3D11Texture2D> copy;
                D3D11_MAPPED_SUBRESOURCE m{};
                expect(SUCCEEDED(world->CreateTexture2D(&t,nullptr,&copy)),"Whole eye readback");
                ctx->CopyResource(copy.Get(),image.texture.Get());
                expect(SUCCEEDED(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)),"Read whole eye");
                std::vector<uint32_t> out(size_t(t.Width)*t.Height);
                for(UINT y=0;y<t.Height;++y)
                    std::memcpy(out.data()+size_t(y)*t.Width,static_cast<const uint8_t*>(m.pData)+size_t(m.RowPitch)*y,4*t.Width);
                ctx->Unmap(copy.Get(),0);
                for(auto& v:out) v&=0xffffff; // the headset ignores alpha, or the desk opening replaces it
                return out;
            };
            float bend[28]{};
            for(unsigned i=0;i<28;++i) bend[i]=.01f*float(int(i%5)-2);
            const Image curve(world,{7,1},DXGI_FORMAT_R32G32B32A32_FLOAT,bend);
            const EyeExtent size{500,300};
            HudDraw draw;Sample sample;
            const auto pair=present(world,ctx,draw,sample);
            std::vector<uint32_t> shot[3];
            for(int way=0;way<3;++way) {
                // 0: no display response. 1: in the headset picture. 2: own picture.
                eyes.lighting_.separated=way!=0;
                eyes.lighting_.displayCurve=way?curve.view:nullptr;
                lab::ownWorld=way==2;
                const std::vector<UINT> old(size_t(size.width)*size.height,0x40c020f0);
                const Image out(world,size,format,old.data());
                const auto e=eye(0);
                // The first pair of a scene leaves the light the later ones
                // read (LightMemory.h). Compare pairs that only read.
                eyes.draw(ctx,out.target.Get(),size.width,size.height,e,0,nullptr,0,&draw,&pair,&e);
                const unsigned before=eyes.ownResolves_;
                eyes.draw(ctx,out.target.Get(),size.width,size.height,e,0,nullptr,0,&draw,&pair,&e);
                expect(eyes.ownResolves_-before==(way==2?1u:0u),"The own world picture was used at the wrong time");
                shot[way]=bytes(out);
            }
            lab::ownWorld=true;
            {   // The headset's picture is taken late (LateImage.h): the same
                // eye, asked for once, untouched until then. Without an own
                // picture it is taken first.
                eyes.lighting_.separated=true;eyes.lighting_.displayCurve=curve.view;
                for(const bool own:{true,false}) {
                    lab::ownWorld=own;
                    const std::vector<UINT> old(size_t(size.width)*size.height,0x40c020f0);
                    const Image kind(world,size,format,old.data()),out(world,size,format,old.data());
                    const auto fresh=bytes(out);
                    const auto e=eye(0);
                    unsigned asked=0;
                    bool untouched=false;
                    const unsigned late=eyes.lateTakes;
                    eyes.takeDisplay=[&] {++asked;untouched=bytes(out)==fresh;return out.target.Get();};
                    eyes.draw(ctx,kind.target.Get(),size.width,size.height,e,0,nullptr,0,&draw,&pair,&e);
                    eyes.takeDisplay=nullptr;
                    expect(asked==1 && untouched && eyes.lateTakes-late==(own?1u:0u),"The headset picture was not taken once and at the right time");
                    expect(bytes(kind)==fresh,"The eye was drawn into a picture that was not taken");
                    expect(bytes(out)==shot[own?2:1],"Taking the headset picture late changed the eye");
                }
                lab::ownWorld=true;
                std::puts("PASS: the headset picture taken late or first, the same bytes.");
            }
            {   // A rig switches the own picture off while the game runs: the old route, the same eye.
                expect(LiveSwitch::set("own-picture",false),"The own world picture has no switch");
                eyes.lighting_.separated=true;eyes.lighting_.displayCurve=curve.view;
                const std::vector<UINT> old(size_t(size.width)*size.height,0x40c020f0);
                const Image out(world,size,format,old.data());
                const auto e=eye(0);
                const unsigned own=eyes.ownResolves_;
                eyes.draw(ctx,out.target.Get(),size.width,size.height,e,0,nullptr,0,&draw,&pair,&e);
                LiveSwitch::set("own-picture",true);
                expect(eyes.ownResolves_==own,"The switched-off own world picture was still used");
                expect(bytes(out)==shot[1],"The switched-off own world picture left another eye");
            }
            eyes.lighting_.separated=false;eyes.lighting_.displayCurve=nullptr;
            size_t graded=0,differ=0;
            for(size_t i=0;i<shot[1].size();++i) {graded+=shot[0][i]!=shot[1][i];differ+=shot[1][i]!=shot[2][i];}
            std::printf("Whole eye with water and a name, %ux%u: display response changed %zu pixels, the own world picture %zu.\n",
                        size.width,size.height,graded,differ);
            expect(graded>1000,"The display response was not applied");
            expect(!differ,"The own world picture changed the eye");
        }
    }
};
} // namespace vr
namespace {
using namespace vr;
static_assert(MaterialCapture::programFits(1200,5u<<20,8192));
static_assert(MaterialCapture::programFits(32767,(96u<<20)-256,256));
static_assert(!MaterialCapture::programFits(32768,0,256));
static_assert(!MaterialCapture::programFits(512,(96u<<20)-255,256));
static_assert(!MaterialCapture::programFits(0,SIZE_MAX,256));
using Microsoft::WRL::ComPtr;
constexpr UINT w=500,h=300;
constexpr Lens lens{1.f,float(h)/w};
constexpr float n=.1f,f=100.f;

void expect(bool ok,const char* reason) {
    if(!ok) throw std::runtime_error(reason);
}
struct Device {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    explicit Device(ID3D11Device* device=nullptr) {
        if(device) {gpu=device;gpu->GetImmediateContext(&ctx);return;}
        expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
             D3D11_SDK_VERSION,&gpu,nullptr,&ctx)),"Create WARP device");
    }
    void wait() {
        const D3D11_QUERY_DESC d{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> fence;
        expect(SUCCEEDED(gpu->CreateQuery(&d,&fence)),"Create staging fence");
        ctx->End(fence.Get());
        ctx->Flush();
        const auto start=GetTickCount64();
        HRESULT hr;
        while((hr=ctx->GetData(fence.Get(),nullptr,0,0))==S_FALSE) {
            expect(GetTickCount64()-start<5000,"WARP staging timeout");
            Sleep(1);
        }
        expect(hr==S_OK,"WARP staging fence");
    }
};

ComPtr<ID3DBlob> compile(const char* text,const char* profile) {
    ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(text,std::strlen(text),nullptr,nullptr,nullptr,"main",profile,
                         D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors)))
        throw std::runtime_error(errors ? static_cast<const char*>(errors->GetBufferPointer()) :
                                 "Material shader compilation failed");
    return code;
}
// A completed event does not yet mean that every copy can be read on some
// drivers. The product comes back at a later callback (DrawBatch::stageInputs).
unsigned lateReads=0;
template<class Try> bool comeBack(Try ready) {
    if(ready()) return true;
    ++lateReads;
    for(const auto start=GetTickCount64();GetTickCount64()-start<1000;) {
        Sleep(1);
        if(ready()) return true;
    }
    return false;
}
bool read(ID3D11DeviceContext* c,ID3D11Buffer* buffer,std::vector<uint8_t>& bytes) {
    D3D11_BUFFER_DESC d{};
    buffer->GetDesc(&d);
    bytes.resize(d.ByteWidth);
    D3D11_MAPPED_SUBRESOURCE m{};
    HRESULT hr=E_FAIL;
    comeBack([&] {
        hr=c->Map(buffer,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
        return hr!=DXGI_ERROR_WAS_STILL_DRAWING;
    });
    if(FAILED(hr)) return false;
    std::memcpy(bytes.data(),m.pData,d.ByteWidth);
    c->Unmap(buffer,0);
    return true;
}
void assign(std::vector<uint8_t>& bytes,const void* data,size_t nbytes) {
    const auto* ptr=static_cast<const uint8_t*>(data);
    bytes.assign(ptr,ptr+nbytes);
}

ComPtr<ID3DBlob> stripped(const ComPtr<ID3DBlob>& code) {
    ComPtr<ID3DBlob> result;
    expect(SUCCEEDED(D3DStripShader(code->GetBufferPointer(),code->GetBufferSize(),
                                  D3DCOMPILER_STRIP_REFLECTION_DATA,&result)),
           "Strip pixel shader reflection data");
    return result;
}

void rejectPrimitiveId(Device& source, MaterialCapture& capture) {
    // The caller has all required resources bound. The only incompatible
    // input is the primitive ID, which our inserted GS cannot supply.
    auto code=compile(R"(
        Texture2D<float4> pattern:register(t3);
        SamplerState textureSampler:register(s2);
        float4 main(float2 uv:TEXCOORD0, uint id:SV_PrimitiveID):SV_Target {
            return pattern.Sample(textureSampler,uv)*(1.0+(id&1u));
        })","ps_5_0");
    for (const auto& bytes : {code,stripped(code)}) {
        expect(!supportsMaterialInputs(bytes->GetBufferPointer(),bytes->GetBufferSize()),
               "Accepted an unforwarded primitive ID");
        ComPtr<ID3D11PixelShader> ps;
        expect(SUCCEEDED(source.gpu->CreatePixelShader(bytes->GetBufferPointer(),bytes->GetBufferSize(),
                                                      nullptr,&ps)), "Primitive ID fixture");
        capture.program(ps.Get(),bytes->GetBufferPointer(),bytes->GetBufferSize());
        source.ctx->PSSetShader(ps.Get(),nullptr,0);
        MaterialCapture::Pending pending;
        capture.sample(source.ctx.Get(),pending);
        expect(!pending.data,"Primitive ID shader reached material staging");
    }
}

std::shared_ptr<Material> capture() {
    Device source;
    auto* c=source.ctx.Get();
    auto code=compile(R"(
        Texture2D<float4> pattern:register(t3);
        SamplerState textureSampler:register(s2);
        cbuffer Tint:register(b1) { float4 gain; }
        float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return gain*pattern.Sample(textureSampler,uv);
        })","ps_5_0");
    ComPtr<ID3D11PixelShader> ps;
    expect(SUCCEEDED(source.gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),
                                                  nullptr,&ps)),"Source pixel shader");
    MaterialCapture capture;
    capture.program(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
    c->PSSetShader(ps.Get(),nullptr,0);

    // Odd row size forces a compact copy across any driver row padding.
    constexpr uint32_t red=0xff0000ff,green=0xff00ff00,blue=0xffff0000,magenta=0xffff00ff;
    const uint32_t colors[3][7]{
        {green,green,green,green,green,green,green},
        {magenta,magenta,magenta,magenta,magenta,magenta,magenta},
        {red,red,red,red,blue,blue,blue}
    };
    D3D11_TEXTURE2D_DESC td{};
    td.Width=7; td.Height=3;
    td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
    td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA pixels{colors,sizeof(colors[0]),0};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
    expect(SUCCEEDED(source.gpu->CreateTexture2D(&td,&pixels,&texture)) &&
           SUCCEEDED(source.gpu->CreateShaderResourceView(texture.Get(),nullptr,&srv)),"Pattern texture");
    D3D11_SAMPLER_DESC sd{};
    sd.AddressU=D3D11_TEXTURE_ADDRESS_WRAP;
    sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
    sd.MaxAnisotropy=1;
    sd.MaxLOD=D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> sampler;
    expect(SUCCEEDED(source.gpu->CreateSamplerState(&sd,&sampler)),"Pattern sampler");
    c->PSSetSamplers(2,1,sampler.GetAddressOf());

    const float gain[4]{.5f,.75f,1,1};
    D3D11_BUFFER_DESC bd{};
    bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    bd.ByteWidth=sizeof(gain);
    const D3D11_SUBRESOURCE_DATA constants{gain,0,0};
    ComPtr<ID3D11Buffer> tint;
    expect(SUCCEEDED(source.gpu->CreateBuffer(&bd,&constants,&tint)),"Tint constants");
    c->PSSetConstantBuffers(1,1,tint.GetAddressOf());

    MaterialCapture::Pending missing,pending;
    capture.sample(c,missing);
    expect(!missing.data,"Material with a missing texture was accepted");
    c->PSSetShaderResources(3,1,srv.GetAddressOf());
    rejectPrimitiveId(source,capture);
    auto ordinary=stripped(code);
    expect(supportsMaterialInputs(ordinary->GetBufferPointer(),ordinary->GetBufferSize()),
           "Rejected compatible stripped pixel shader");
    c->PSSetShader(ps.Get(),nullptr,0);
    capture.sample(c,pending);
    expect(pending.data!=nullptr,"Valid material rejected");
    expect(pending.data->program->fixedCoverage,"opaque shader missed the depth-only path");
    auto cutout=stripped(compile(R"(
        Texture2D<float4> pattern:register(t3);
        SamplerState textureSampler:register(s2);
        float4 main(float2 uv:TEXCOORD0):SV_Target {
            float4 color=pattern.Sample(textureSampler,uv);
            clip(color.a-.4); return color;
        })","ps_5_0"));
    ComPtr<ID3D11PixelShader> cutShader;
    expect(SUCCEEDED(source.gpu->CreatePixelShader(cutout->GetBufferPointer(),cutout->GetBufferSize(),
                                                  nullptr,&cutShader)),"cutout pixel shader");
    capture.program(cutShader.Get(),cutout->GetBufferPointer(),cutout->GetBufferSize());
    c->PSSetShader(cutShader.Get(),nullptr,0);
    MaterialCapture::Pending tested;
    capture.sample(c,tested);
    expect(tested.data && !tested.data->program->fixedCoverage,"discard shader marked depth-only");
    // Change both source resources after the copies were scheduled.
    c->ClearState();
    const uint32_t blank[3][7]{};
    c->UpdateSubresource(texture.Get(),0,nullptr,blank,sizeof(blank[0]),0);
    c->UpdateSubresource(tint.Get(),0,nullptr,blank,0,0);
    source.wait();
    capture.resolve(c);
    expect(!capture.take(c,missing,read),"Materialized a missing texture");
    auto material=capture.take(c,pending,read);
    // Repeated BC textures are frozen within a single rendering pass.
    // An updated DEFAULT texture must be observed on the next capture.
    const bool enabled=blockTransferEnabled.exchange(false);
    for(auto format:{DXGI_FORMAT_BC1_UNORM,DXGI_FORMAT_BC7_UNORM,DXGI_FORMAT_BC6H_UF16,
                     DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB}) {
        const bool rgba=format==DXGI_FORMAT_B8G8R8A8_UNORM || format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        td.MipLevels=rgba?3:1;
        const UINT pitch=format==DXGI_FORMAT_BC1_UNORM ? 8u:16u;
        const UINT bytes=rgba?64:pitch;
        td.Width=td.Height=4;td.Format=format;
        ComPtr<ID3D11Texture2D> tile;
        ComPtr<ID3D11ShaderResourceView> tileView;
        expect(SUCCEEDED(source.gpu->CreateTexture2D(&td,nullptr,&tile)) &&
               SUCCEEDED(source.gpu->CreateShaderResourceView(tile.Get(),nullptr,&tileView)),"BC surface material");
        std::shared_ptr<TransientImage> previous;
        for(uint64_t generation:{3ull,9ull}) {
            capture.nextFrame();
            c->PSSetShader(ps.Get(),nullptr,0);c->PSSetSamplers(2,1,sampler.GetAddressOf());
            c->PSSetConstantBuffers(1,1,tint.GetAddressOf());
            const uint64_t first[8]{generation,generation+17};
            c->UpdateSubresource(tile.Get(),0,nullptr,first,pitch,0);
            c->PSSetShaderResources(3,1,tileView.GetAddressOf());
            MaterialCapture::Pending opaque,again;
            capture.sample(c,opaque);
            // More binds than the per-frame plane limit must leave room for
            // a changed resource in the subsequent transparent pass.
            for(int draw=0;draw<2050;++draw) {
                MaterialCapture::Pending repeated;
                capture.sample(c,repeated);
                expect(opaque.data && repeated.data && opaque.data->textures[3]==repeated.data->textures[3],
                       "Repeated opaque draws exhausted material budget");
            }
            capture.sample(c,again);
            const uint64_t updated[8]{generation+1,generation+18};
            c->UpdateSubresource(tile.Get(),0,nullptr,updated,pitch,0);
            MaterialCapture::Pending a,b;
            capture.sample(c,a,true,true);capture.sample(c,b,true,true);
            source.wait();capture.resolve(c);
            auto op=capture.take(c,opaque,read),op2=capture.take(c,again,read);
            const auto one=capture.take(c,a,read),two=capture.take(c,b,read);
            expect(op && op2 && one && op->textures[3]==op2->textures[3] &&
                   op->textures[3]!=one->textures[3] && op->textures[3]->pixels.size()==bytes &&
                   !std::memcmp(op->textures[3]->pixels.data(),first,bytes),
                   "Primary texture leaked across material passes");
            expect(one && two && one->textures[3]==two->textures[3] && one->textures[3]!=previous,
                   "Repeated surface texture was not scoped to this pass");
            previous=one->textures[3];
            expect(previous && previous->pixels.size()==bytes && !std::memcmp(previous->pixels.data(),updated,bytes),
                   "Stale compressed material");
        }
    }
    blockTransferEnabled=enabled;
    std::puts(capture.finish().c_str());
    expect(material && material->program && material->program->textures==(1u<<3) &&
           material->program->samplers==(1u<<2) && material->program->constants==(1u<<1),
           "Incorrect shader register masks");
    auto image=material->textures[3];
    expect(image && image->w==7 && image->h==3 && image->pitch==sizeof(colors[0]) &&
           image->pixels.size()==sizeof(colors) && !std::memcmp(image->pixels.data(),colors,sizeof(colors)),
           "Incorrect texture staging or row pitch");
    expect(material->samplers[2].AddressU==D3D11_TEXTURE_ADDRESS_WRAP &&
           material->constants[1].size()==sizeof(gain) &&
           !std::memcmp(material->constants[1].data(),gain,sizeof(gain)),"Sampler or constants changed");
    return material;
}

Snapshot fixture() {
    Snapshot s;
    s.material=capture();
    auto code=compile(R"(
        cbuffer Camera:register(b0) { row_major float4x4 lens; }
        struct V { float4 clip:SV_Position; float2 uv:TEXCOORD0; };
        V main(float3 p:POSITION,float2 uv:TEXCOORD0) {
            V v; v.clip=mul(float4(p,1),lens); v.uv=uv; return v;
        })","vs_5_0");
    s.vs=std::make_shared<Program>();
    assign(s.vs->code,code->GetBufferPointer(),code->GetBufferSize());
    s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0},
              {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,12}};
    struct Vertex { float x,y,z,u,v; };
    std::vector<Vertex> vertices;
    auto panel=[&](float z,float x,float y,float v) {
        const auto base=UINT(vertices.size());
        // U extends from 1 to 2. Only a restored wrap sampler reveals the
        // red half of the far panel. V selects a different row per surface.
        for(int i=0;i<4;++i) vertices.push_back({i%2 ? x:-x,i/2 ? -y:y,z,i%2 ? 2.f:1.f,v});
        for(UINT i:{0u,1u,2u,2u,1u,3u}) s.indices.push_back(base+i);
    };
    panel(2,.32f,.32f,1.f/6); // The first panel's green centre must remain visible.
    panel(4,3.2f,1.6f,5.f/6);
    s.stride=sizeof(Vertex);
    assign(s.vb,vertices.data(),vertices.size()*s.stride);
    DirectX::XMFLOAT4X4 projection;
    DirectX::XMStoreFloat4x4(&projection,DirectX::XMMatrixPerspectiveFovLH(
        2*std::atan(lens.tanY),float(w)/h,n,f));
    assign(s.cb,&projection,sizeof(projection));
    return s;
}

struct Pixel { uint8_t r,g,b,a; };
using Image=std::vector<Pixel>;
struct Replay:Device {
    NativeStereo native;
    ComPtr<ID3D11Texture2D> out,stage;
    ComPtr<ID3D11RenderTargetView> target;
    explicit Replay(const std::vector<Snapshot>& draws,ID3D11Device* device=nullptr):Device(device) {
        SurfaceMesh mesh;
        mesh.parts.push_back({0,ClipSource::perspective(lens,1,n,f)});
        native.init(gpu.Get(),draws,mesh);
        expect(native.count()==1 && native.images()==1 && !native.failed() && !native.mipViews(),
               "Material draw was incomplete or rejected");
        D3D11_TEXTURE2D_DESC td{};
        td.Width=w; td.Height=h; td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(gpu->CreateTexture2D(&td,nullptr,&out)) &&
               SUCCEEDED(gpu->CreateRenderTargetView(out.Get(),nullptr,&target)),"Stereo target");
        td.BindFlags=0;
        td.Usage=D3D11_USAGE_STAGING;
        td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        expect(SUCCEEDED(gpu->CreateTexture2D(&td,nullptr,&stage)),"Stereo readback");
    }
    Image draw(float offset,bool skip,NeutralLight* stable=nullptr,bool animate=false,float yaw=0,bool effects=false) {
        Eye eye;
        eye.position[0]=offset*std::cos(yaw);
        eye.position[2]=-offset*std::sin(yaw);
        eye.orientation[1]=std::sin(.5f*yaw);
        eye.orientation[3]=std::cos(.5f*yaw);
        eye.down=-lens.tanY; eye.up=lens.tanY;
        const float black[4]{};
        ctx->ClearRenderTargetView(target.Get(),black);
        if(animate) native.drawEye(ctx.Get(),target.Get(),w,h,eye,false,true,stable);
        else native.draw(ctx.Get(),target.Get(),w,h,eye,skip,true,false,true,stable);
        if(effects) native.draw(ctx.Get(),target.Get(),w,h,eye,false,true,true,false,stable,true);
        ctx->CopyResource(stage.Get(),out.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        expect(SUCCEEDED(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&map)),"Map stereo image");
        Image pixels(w*h);
        for(UINT y=0;y<h;++y)
            std::memcpy(&pixels[y*w],static_cast<const BYTE*>(map.pData)+y*map.RowPitch,w*sizeof(Pixel));
        ctx->Unmap(stage.Get(),0);
        return pixels;
    }
};

void lightDepth(const Snapshot& base,ID3D11Device* gameDevice=nullptr,ID3D11Device* eyeDevice=nullptr) {
    Device game(gameDevice);
    Replay xr({base},eyeDevice);
    auto* c=game.ctx.Get();
    MaterialCapture capture;
    auto code=compile(R"(
        Texture2D<float> atlas:register(t2);
        SamplerComparisonState light:register(s2);
        float4 main(float2 uv:TEXCOORD0) : SV_Target {
            float visible=atlas.SampleCmpLevelZero(light,frac(uv),.5);
            return float4(visible,atlas.Load(int3(4,4,0)),0,1);
        })","ps_5_0");
    ComPtr<ID3D11PixelShader> ps;
    expect(SUCCEEDED(game.gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),"Comparison program");
    capture.program(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
    D3D11_TEXTURE2D_DESC d{};
    d.Format=DXGI_FORMAT_R24G8_TYPELESS;d.Width=d.Height=128;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_DEPTH_STENCIL;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    ComPtr<ID3D11Texture2D> map;
    ComPtr<ID3D11DepthStencilView> z;
    ComPtr<ID3D11ShaderResourceView> v;
    D3D11_DEPTH_STENCIL_VIEW_DESC ds{};
    ds.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;ds.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
    D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels=1;
    expect(SUCCEEDED(game.gpu->CreateTexture2D(&d,nullptr,&map)) &&
        SUCCEEDED(game.gpu->CreateDepthStencilView(map.Get(),&ds,&z)) &&
        SUCCEEDED(game.gpu->CreateShaderResourceView(map.Get(),&srv,&v)),"Comparison resource");
    D3D11_SAMPLER_DESC sd{};
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
    sd.ComparisonFunc=D3D11_COMPARISON_LESS;sd.MaxLOD=FLT_MAX;sd.MaxAnisotropy=1;
    ComPtr<ID3D11SamplerState> sampler;
    expect(SUCCEEDED(game.gpu->CreateSamplerState(&sd,&sampler)),"Comparison sampler");
    D3D11_VIEWPORT vp{0,0,128,128,0,1};
    c->PSSetShader(ps.Get(),nullptr,0);c->PSSetSamplers(2,1,sampler.GetAddressOf());
    c->PSSetShaderResources(2,1,v.GetAddressOf());
    c->RSSetViewports(1,&vp);
    MaterialCapture::Pending screen;
    capture.sample(c,screen);
    expect(!screen.data,"Game camera depth was accepted as a shadow atlas");
    vp.Width=w;vp.Height=h;
    c->RSSetViewports(1,&vp);
    SurfaceMesh mesh;
    mesh.parts.push_back({0,ClipSource::perspective(lens,1,n,f)});
    LightReader shadows;
    enum Route { staged, accelerated, partial, delayed, busy, resumed };
    std::shared_ptr<LightTicket> waiting;
    for(const auto route:{staged,accelerated,partial,delayed,busy,resumed})for(float depth:{.25f,.75f}) {
        capture.nextFrame();
        capture.shareComparison(route!=staged);
        ID3D11ShaderResourceView* none{};
        c->PSSetShaderResources(2,1,&none);
        c->ClearDepthStencilView(z.Get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,depth,149);
        c->PSSetShaderResources(2,1,v.GetAddressOf());
        MaterialCapture::Pending a,b;
        capture.sample(c,a);capture.sample(c,b);
        c->PSSetShaderResources(2,1,&none);
        c->ClearDepthStencilView(z.Get(),D3D11_CLEAR_DEPTH,1.f-depth,0);
        capture.finishComparison(c,route!=partial);
        game.wait();
        capture.mapReadback(c);
        comeBack([&] {return capture.retryBusy(c);});
        capture.copyReadback();capture.unmapReadback(c);
        auto draw=base;
        draw.material=capture.take(c,a,read);
        auto other=capture.take(c,b,read);
        expect(draw.material && other && draw.material->textures[2] &&
            draw.material->textures[2]==other->textures[2],"Missing shared light-depth snapshot");
        auto& image=*draw.material->textures[2];
        const bool shared=bool(image.light);
        expect(shared==image.pixels.empty(),"Ambiguous shadow transfer");
        if(route==staged || route==partial || route==busy)expect(!shared,"Unrequested or occupied shadow was shared");
        else if(!gameDevice)expect(shared,"WARP did not publish or resume shadow transfer");
        if(route==delayed && depth>.5f && shared) {
            waiting=image.light;
            continue;
        }
        if(route==busy && depth>.5f && waiting) {
            expect(waiting->state.load()==LightTicket::fresh,"A later frame consumed the outstanding shadow");
            expect(shadows.open(xr.gpu.Get(),waiting,image.w,image.h,DXGI_FORMAT_R32_FLOAT) &&
                   shadows.copy(xr.ctx.Get()),"Delayed import no longer available");
        }
        auto views=NativeStereo::acquireLights(xr.gpu.Get(),xr.ctx.Get(),{draw},nullptr,nullptr,nullptr,
                                                nullptr,nullptr,nullptr,nullptr,&shadows);
        expect(bool(views.comparisonView)==shared,"Missing private shadow view");
        xr.native.init(xr.gpu.Get(),{draw},mesh,std::move(views));
        expect(xr.native.count()==1,"Comparison draw was rejected");
        for(float side:{-.032f,.032f}) {
            const auto pixel=xr.draw(side,false)[w*h/2+w/2];
            expect(pixel.r==(depth>.5f?255:0) && std::abs(int(pixel.g)-depth*255)<2,
                "Incorrect depth channel, comparison sampler or stale shadow");
        }
    }
    std::printf("Copies not yet readable when their event had finished: %u.\n",lateReads);
    std::puts("PASS: staged, GPU, interrupted and resumed shadow transfers retain the comparison in both eyes.");
}
void retainedViewLight(const Snapshot& original) {
    Snapshot farPanel=original,nearPanel=original;
    farPanel.indices.erase(farPanel.indices.begin(),farPanel.indices.begin()+6);
    nearPanel.indices.resize(6);
    Snapshot auxiliary=nearPanel;
    {
        Device source;
        MaterialCapture capture;
        auto* c=source.ctx.Get();
        // Identical bytes. Only the mutable, single-level bindings qualify.
        const std::vector<uint32_t> red(512*512,0xffff0000u);
        auto image=[&](D3D11_USAGE usage) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=d.Height=512;
            d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
            d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Usage=usage;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if(usage==D3D11_USAGE_DEFAULT) d.BindFlags|=D3D11_BIND_RENDER_TARGET;
            const D3D11_SUBRESOURCE_DATA data{red.data(),512*4,0};
            ComPtr<ID3D11Texture2D> texture;
            ComPtr<ID3D11ShaderResourceView> view;
            expect(SUCCEEDED(source.gpu->CreateTexture2D(&d,&data,&texture)) &&
                   SUCCEEDED(source.gpu->CreateShaderResourceView(texture.Get(),nullptr,&view)),
                   "View-light fixture texture");
            return view;
        };
        auto light=image(D3D11_USAGE_DEFAULT),ordinary=image(D3D11_USAGE_IMMUTABLE);
        ComPtr<ID3D11SamplerState> sampler;
        expect(SUCCEEDED(source.gpu->CreateSamplerState(&original.material->samplers[2],&sampler)),
               "View-light fixture sampler");
        c->PSSetSamplers(0,1,sampler.GetAddressOf());
        auto sample=[&](UINT slot,ID3D11ShaderResourceView* view,MaterialCapture::Pending& pending) {
            const std::string shader="Texture2D<float4> pattern:register(t"+std::to_string(slot)+");"+R"(
                SamplerState lookup:register(s0);
                float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                    return pattern.Sample(lookup,pos.xy/512.0+uv*.001);
                })";
            auto code=compile(shader.c_str(),"ps_5_0");
            ComPtr<ID3D11PixelShader> ps;
            expect(SUCCEEDED(source.gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),
                                                          nullptr,&ps)),"View-light fixture shader");
            capture.program(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
            c->PSSetShader(ps.Get(),nullptr,0);
            c->PSSetShaderResources(slot,1,&view);
            capture.sample(c,pending);
        };
        MaterialCapture::Pending alias,lit,plain;
        // t13 is staged on CPU even on devices supporting shared lights.
        // The same SRV at t14 should inherit the pixels and retain its role.
        sample(13,light.Get(),alias);
        sample(14,light.Get(),lit);
        sample(14,ordinary.Get(),plain);
        source.wait();
        capture.resolve(c);
        nearPanel.material=capture.take(c,lit,read);
        farPanel.material=capture.take(c,plain,read);
        expect(alias.data && alias.data->viewLight13 && !alias.data->viewLight14 && nearPanel.material && farPanel.material &&
               nearPanel.material->viewLight14 && !farPanel.material->viewLight14 &&
               nearPanel.material->textures[14]==alias.data->textures[13] &&
               !nearPanel.material->textures[14]->light,"Lost view-light provenance on CPU staging");
        auxiliary.material=capture.take(c,alias,read);
    }
    Replay replay({farPanel});
    Replay secondary({farPanel});
    NativeStereo previous;
    SurfaceMesh mesh;
    for(unsigned i=0;i<2;++i) mesh.parts.push_back({i,ClipSource::perspective(lens,1,n,f)});
    previous.init(replay.gpu.Get(),{farPanel,nearPanel},mesh);
    CameraDelta identity{{1,0,0,0,1,0,0,0,1},{}};
    expect(previous.count()==2 && replay.native.append(std::move(previous),identity),
           "Failed to retain CPU-staged light");
    NativeStereo priorAux;
    priorAux.init(secondary.gpu.Get(),{farPanel,auxiliary},mesh);
    expect(priorAux.count()==2 && secondary.native.append(std::move(priorAux),identity),
           "Failed to retain auxiliary view light");
    NeutralLight stable;
    stable.intensity(.25f);
    for(float offset:{-.032f,.032f}) {
        auto pixels=replay.draw(offset,false,&stable);
        const auto a=pixels[w*150+100],b=pixels[w*150+250];
        expect(a.r==255 && !a.g && !a.b && b.r>=63 && b.r<=64 && b.g==b.r && b.b==b.r &&
               replay.native.submission().neutralBinds==1,"Retained light leaked or replaced a normal material");
        const auto raw=replay.draw(offset,false)[w*150+250];
        expect(raw.r==255 && !raw.g && !raw.b && !replay.native.submission().neutralBinds,
               "Neutral light persisted without an explicit request");
        const auto other=secondary.draw(offset,false,&stable);
        const auto unmodified=other[w*150+100],replaced=other[w*150+250];
        expect(unmodified.r==255 && !unmodified.g && !unmodified.b && replaced.r>=63 &&
               replaced.r<=64 && replaced.g==replaced.r && replaced.b==replaced.r &&
               secondary.native.submission().neutralBinds==1,"Auxiliary screen light survived in one eye");
    }
}

double centre(const Image& image,bool nearPanel) {
    const UINT row=nearPanel ? h/2 : h/2-70;
    double sum=0;
    unsigned count=0;
    for(UINT x=0;x<w;++x) {
        const auto& p=image[w*row+x];
        if(nearPanel ? p.g>170 : (p.r>110 || p.b>240)) {
            sum+=x+.5;
            ++count;
        }
    }
    expect(count==(nearPanel ? 80u : 400u),"Incorrect panel coverage");
    return sum/count;
}

void diffuseFallback(const Snapshot& original) {
    Snapshot s=original;
    s.material=std::make_shared<Material>();
    auto program=s.material->program=std::make_shared<PixelProgram>();
    program->textures=program->samplers=1;
    s.material->samplers[0]=original.material->samplers[2];
    auto image=s.material->textures[0]=std::make_shared<TransientImage>(*original.material->textures[3]);
    // Alpha on the green panel is zero. The opaque fallback must preserve
    // the panel, while a shader with an explicit discard should expose red.
    for(UINT x=0;x<image->w;++x) image->pixels[x*4+3]=0;
    // Pure colours in a first texture count as dye channels and fade to grey
    // (see polishedPart), so a stand-in for real artwork must be paler.
    for(size_t i=0;i<image->pixels.size();++i) if(i%4!=3 && !image->pixels[i]) image->pixels[i]=128;
    const auto pale=[](unsigned v){return v>=120 && v<=124;}; // 128*.9+6.4
    expect(diffuseShader({}).empty() && diffuseShader(original.material->program->code).empty(),
           "Accepted missing or non-vertex bytecode");
    program->code=diffuseShader(s.vs->code);
    expect(!program->code.empty(),"Could not link TEXCOORD0 diffuse fallback");
    Replay opaque({s});
    for(float offset:{-.032f,.032f}) {
        const auto pixels=opaque.draw(offset,false);
        const auto a=pixels[w*150+100],b=pixels[w*150+250],c=pixels[w*150+400];
        if(!(a.r>220 && pale(a.g) && pale(a.b) && c.b>220 && pale(c.r) && pale(c.g))) {
            std::printf("Left %u/%u/%u, right %u/%u/%u\n",a.r,a.g,a.b,c.r,c.g,c.b);
            throw std::runtime_error("Diffuse fallback lost t0, wrap sampler or UV linkage");
        }
        expect(b.g>220 && pale(b.r) && pale(b.b) && b.a==255,
               "Opaque diffuse fallback discarded gloss alpha");
    }
    // The exact same valid bytecode is now cached. A pending translation
    // must never enter replay, even when the cache would otherwise hit.
    SurfaceMesh mesh;
    mesh.parts.push_back({0,ClipSource::perspective(lens,1,n,f)});
    program->needsDiffuse=true;
    opaque.native.init(opaque.gpu.Get(),{s},mesh);
    expect(!opaque.native.count() && opaque.native.failed()==1,
           "Pending diffuse translation reached native replay");
    program->code.clear();

    auto vs=compile(R"(
        cbuffer Camera:register(b0) { row_major float4x4 lens; }
        struct V { float4 clip:SV_Position; float4 uvData:TEXCOORD2; };
        V main(float3 p:POSITION,float2 uv:TEXCOORD0) {
            V v; v.clip=mul(float4(p,1),lens); v.uvData=float4(0,0,uv.y,uv.x); return v;
        })","vs_5_0");
    auto ps=stripped(compile(R"(
        Texture2D<float4> diffuse:register(t0);
        SamplerState surfaceSampler:register(s0);
        float4 main(float4 pos:SV_Position,float4 uvData:TEXCOORD2):SV_Target {
            float4 c=diffuse.Sample(surfaceSampler,uvData.wz);
            clip(c.a-0.4); return c;
        })","ps_5_0"));
    s.vs=std::make_shared<Program>();
    assign(s.vs->code,vs->GetBufferPointer(),vs->GetBufferSize());
    expect(diffuseShader(s.vs->code).empty(),"Guessed UVs without TEXCOORD0 or a direct t0 sample");
    assign(program->diffuseSource,ps->GetBufferPointer(),ps->GetBufferSize());
    MaterialCapture worker;
    std::vector<Snapshot> batch{s,s,s};
    batch.back().vs=std::make_shared<Program>();
    std::puts(worker.finishDiffuse(batch).c_str());
    expect(batch[0].material && batch[0].material->program && batch[1].material &&
           !batch[0].material->program->needsDiffuse && !batch[0].material->program->code.empty() &&
           batch[0].material->program==batch[1].material->program,
           "Could not link and reuse packed t0 coordinates from stripped shader");
    expect(!batch[2].material && batch[2].indices==s.indices && s.material->program==program &&
           program->needsDiffuse && program->code.empty(),"Shared fallback leaked to an invalid VS");
    Replay cutout({batch.front()});
    const auto pixels=cutout.draw(0,false);
    const auto centrePixel=pixels[w*150+250],rightPixel=pixels[w*150+400];
    expect(centrePixel.r>220 && pale(centrePixel.g) && pale(centrePixel.b) &&
           rightPixel.b>220 && pale(rightPixel.g) && pale(rightPixel.r),
           "Packed diffuse UVs or alpha cutout changed");
}

void packedConstants(Replay& replay,const Snapshot& source,const Image& left,const Image& right) {
    // Force the first VS range to occupy all 4096 shader constants. Its
    // offscreen projection and black PS tint must never reach later draws.
    Snapshot hidden=source;
    hidden.cb.resize(65536,0);
    const float shift=5;
    std::memcpy(hidden.cb.data()+8*sizeof(float),&shift,sizeof(shift));
    hidden.material=std::make_shared<Material>(*source.material);
    hidden.material->constants[1].assign(16,0);
    std::vector<Snapshot> batch{hidden,source,source};
    SurfaceMesh mesh;
    for(unsigned i=0;i<3;++i) mesh.parts.push_back({i,ClipSource::perspective(lens,1,n,f)});
    D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
    const bool canOffset=SUCCEEDED(replay.gpu->CheckFeatureSupport(
        D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof(options))) && options.ConstantBufferOffsetting;
    for(bool packed:{false,true,false}) {
        replay.native.init(replay.gpu.Get(),batch,mesh,{},packed);
        expect(replay.native.count()==3 && !replay.native.failed(),"Missing constant-buffer draw");
        if(packed && canOffset) {
            expect(replay.native.packedDraws()==3 && replay.native.packedRanges()==4 &&
                   replay.native.packedBytes()==65536+3*256,"Incorrect alignment, range count or duplicate folding");
        } else expect(!replay.native.packedDraws() && !replay.native.packedBytes(),
                      "Legacy constant binding path was bypassed");
        const auto a=replay.draw(-.032f,false),b=replay.draw(.032f,false);
        expect(!std::memcmp(a.data(),left.data(),a.size()*sizeof(Pixel)) &&
               !std::memcmp(b.data(),right.data(),b.size()*sizeof(Pixel)),
               "Constant ranges changed colour or geometry in a stereo eye");
    }
    std::printf("Multi-draw constant offsets supported %u, both eye images identical.\n",unsigned(canOffset));
}
void detailBudget() {
    const auto color=MaterialCapture::colorQuality;
    expect(!color(0,0,DXGI_FORMAT_BC3_UNORM) && color(1,0,DXGI_FORMAT_BC3_UNORM)==1 &&
           !color(1,1,DXGI_FORMAT_BC1_UNORM) && color(1,1,DXGI_FORMAT_BC1_UNORM_SRGB)==1 &&
           color(2,2,DXGI_FORMAT_BC3_UNORM)==2 && !color(2,1,DXGI_FORMAT_BC5_UNORM) &&
           !color(2,14,DXGI_FORMAT_BC3_UNORM),"Texture detail touched an unrelated binding");
    for(UINT stride:{8u,16u}) {
        BlockDetail budget;
        const UINT height=stride==8?1024:1536;
        const size_t increase=3u*64*64*stride;
        expect(budget.allow(1,stride,height,0,128,increase),"No detail on the first capture");
        budget.upgradedRows=128;
        expect(!budget.allow(2,stride,height,128,128,increase),"First capture reserved multiple shelves");
        // A complete page of 256-square ordinary mips gets no upgrades
        // on the next pass, including for High. Pressure then decays.
        for(UINT i=0;i<(height/64)*(BlockDetail::width/64);++i) budget.observe(64,64);
        budget.next();
        expect(budget.forecast==height && !budget.allow(2,stride,height,0,128,increase),
               "Dense atlas lost space for ordinary mips");
        budget.observe(64,64);
        budget.next();
        expect(budget.allow(1,stride,height,0,128,increase) &&
               !budget.allow(2,stride,height,height-128,128,increase),"Incorrect atlas reserve");
        budget.extra=size_t(3)*stride/8*(1u<<20);
        expect(!budget.allow(1,stride,height,0,0,increase) && budget.allow(2,stride,height,0,0,increase),
               "Normal and High transfer limits");
        budget.extra*=2;
        expect(!budget.allow(2,stride,height,0,0,increase),"High transfer cap exceeded");
    }
}
void stackedWater(Replay& xr,const Snapshot& solid,const Snapshot& pane,const Snapshot& sheet,
                  const NativeStereo::Refraction& inputs) {
    constexpr unsigned mask=Material::reflection|Material::softDepth|Material::background;
    const auto clip=ClipSource::perspective(lens,1,n,f);
    SurfaceMesh mesh;mesh.parts={{0,clip},{1,clip}};
    Eye eye;eye.up=1;eye.down=-1;
    auto* ctx=xr.ctx.Get();
    D3D11_MAPPED_SUBRESOURCE data{};
    // Replay the same water as an opaque, refractive surface with the
    // half-alpha cyan material in front of it, behind it or both. Each
    // rebuilt scene changes depth order, while both eyes move and the
    // surface pass is switched off and back on without a rebuild.
    const auto layerAt=[&](float scale) {
        auto layer=pane;
        for(unsigned i=0;i<4;++i) {
            float pos[3]{};
            auto* vertex=layer.vb.data()+i*layer.stride;
            std::memcpy(pos,vertex,sizeof pos);
            for(auto& v:pos) v*=scale;
            std::memcpy(vertex,pos,sizeof pos);
        }
        return layer;
    };
    const auto matches=[](Pixel p,int count) {
        if(!count) return p.r==255 && p.g==64 && p.b==180;
        // Each cyan layer halves the red and halves the distance of
        // green and blue to 255. Allow one UNORM rounding step.
        const int div=1<<count;
        return std::abs(int(p.r)-255/div)<=1 && std::abs(int(p.g)-(255-191/div))<=1 &&
               std::abs(int(p.b)-(255-75/div))<=1;
    };
    unsigned checked=0,exact=0;
    for(unsigned scene=0;scene<4;++scene) {
        std::vector<Snapshot> layers;
        if(scene==1 || scene==2) layers.push_back(layerAt(2.f));
        if(scene==3) layers.push_back(layerAt(.75f));
        if(scene!=1) layers.push_back(layerAt(.5f));
        xr.native.init(xr.gpu.Get(),{solid,sheet},mesh,{},true,&layers,clip);
        expect(xr.native.refractiveInputs()==mask && xr.native.surfaceMask()==std::vector<uint8_t>(layers.size(),1),
               "Layered view lost water or its foreground during rebuild");
        for(unsigned step=0;step<12;++step) {
            const bool enabled=step<4 || step>=8;
            xr.native.enableSurfaces(enabled);
            const int active=!enabled || scene==1 ? 0 : scene==3 ? 2 : 1;
            // The centre of the finite patch stays inside each surface.
            // Their outer edges move independently with distance and eye.
            const float angle=step*.523598776f;
            for(int side:{-1,1}) {
                auto v=eye;
                v.position[0]=side*.032f;
                v.orientation[0]=.011f*std::sin(angle);
                v.orientation[1]=.011f*std::cos(angle);
                v.orientation[3]=std::sqrt(1.f-.011f*.011f);
                xr.native.draw(ctx,xr.target.Get(),w,h,v);
                xr.native.draw(ctx,xr.target.Get(),w,h,v,false,true,false,false,nullptr,false,nullptr,nullptr,&inputs);
                const auto pixels=[&](auto inspect) {
                    ctx->CopyResource(xr.stage.Get(),xr.out.Get());
                    expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&data)),"Read stacked layers");
                    for(UINT y=0;y<h;++y) {
                        const auto* row=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(data.pData)+y*data.RowPitch);
                        for(UINT x=0;x<w;++x) inspect(y*w+x,row[x]);
                    }
                    ctx->Unmap(xr.stage.Get(),0);
                };
                // Independent reference. Intersect a ray through each
                // pixel with the test rectangles in metres. Inspect the
                // patch even when the water draw itself has a hole.
                using namespace DirectX;
                const auto q=XMVectorSet(v.orientation[0],v.orientation[1],v.orientation[2],v.orientation[3]);
                constexpr uint8_t edge=254,outside=255;
                std::vector<uint8_t> expected(w*h,outside);
                for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x) {
                    const auto direction=XMVector3Rotate(
                        XMVectorSet(2.f*(x+.5f)/w-1.f,1.f-2.f*(y+.5f)/h,-1.f,0),q);
                    XMFLOAT3 r;
                    XMStoreFloat3(&r,direction);
                    const float tx=-r.x/r.z,ty=-r.y/r.z;
                    const auto margin=[&](float z) {
                        return std::min({.16f-std::abs(tx+v.position[0]/z),ty-.63f,.95f-ty});
                    };
                    // Accept either coverage along the subpixel raster edge.
                    constexpr float epsilon=.00005f;
                    const float water=margin(2.f);
                    if(water< -epsilon) continue;
                    const float nearPane=active>=1 ? margin(1.f) : -1.f;
                    const float farPane=active>=2 ? margin(1.5f) : -1.f;
                    expected[y*w+x]=water<epsilon || std::abs(nearPane)<epsilon || std::abs(farPane)<epsilon
                        ? edge : uint8_t((nearPane>0)+(farPane>0));
                }
                unsigned missing=0;
                pixels([&](UINT at,Pixel p){
                    const bool drawn=matches(p,0);
                    if(expected[at]==edge && !drawn) expected[at]=outside;
                    else if(drawn!=(expected[at]!=outside)) ++missing;
                });
                xr.native.draw(ctx,xr.target.Get(),w,h,v,false,true,true,false,nullptr,true);
                unsigned probes=0,failed=0;
                bool center=false;
                pixels([&](UINT at,Pixel p) {
                    if(expected[at]==outside) return;
                    ++probes;
                    if(at==30*w+w/2) center=matches(p,active);
                    if(expected[at]!=edge) {
                        ++exact;
                        if(!matches(p,expected[at])) ++failed;
                        return;
                    }
                    for(int i=0;i<=active;++i) if(matches(p,i)) return;
                    ++failed;
                });
                if(!center || missing || failed || probes<1000) std::fprintf(stderr,
                    "Water scene %u, step %u, eye %d, centre %d, %u coverage errors, %u bad of %u.\n",
                    scene,step,side,int(center),missing,failed,probes);
                expect(center && !missing && !failed && probes>=1000,"Transparency erased water or leaked through it");
                checked+=probes;
            }
        }
    }
    expect(exact*100>=checked*99,"Too few exact water layer checks");
    std::printf("PASS: %u water samples (%u exact) in 96 eye images, depth order, transparency switches and rebuilds.\n",
                checked,exact);
}
void screenPane(const Snapshot& solid,const Snapshot& pane,ID3D11Device* rendering) {
    Device game;
    MaterialCapture capture;
    auto code=compile(R"(
        Texture2D<float4> scene:register(t14);
        Texture2D<float> depth:register(t12);
        SamplerState s:register(s14);
        cbuffer Screen:register(b0) { float2 viewport;float2 material; };
        float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            float2 at=p.xy*viewport;
            return float4(scene.Sample(s,at).r,depth.Sample(s,at),material.x*1024,1);
        })","ps_5_0");
    ComPtr<ID3D11PixelShader> ps;
    expect(SUCCEEDED(game.gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),"Refraction PS");
    capture.program(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
    auto make=[](Device& dev,UINT width,UINT height,DXGI_FORMAT format,const void* pixels=nullptr) {
        D3D11_TEXTURE2D_DESC d{};d.Width=width;d.Height=height;d.Format=format;
        d.SampleDesc.Count=d.ArraySize=d.MipLevels=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> view;
        D3D11_SUBRESOURCE_DATA init{pixels,4*width,0};
        expect(SUCCEEDED(dev.gpu->CreateTexture2D(&d,pixels?&init:nullptr,&tex)) &&
               SUCCEEDED(dev.gpu->CreateShaderResourceView(tex.Get(),nullptr,&view)),"Refraction input");
        return view;
    };
    auto bg=make(game,2048,1024,DXGI_FORMAT_B8G8R8A8_UNORM);
    auto depth=make(game,2048,1024,DXGI_FORMAT_R32_FLOAT);
    const float params[]={1.f/2048,1.f/1024,1.f/2048,1.f/1024};
    D3D11_BUFFER_DESC bd{};bd.ByteWidth=sizeof(params);bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA init{params,0,0};
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11SamplerState> sampler;
    expect(SUCCEEDED(game.gpu->CreateBuffer(&bd,&init,&cb)) &&
           SUCCEEDED(game.gpu->CreateSamplerState(&solid.material->samplers[2],&sampler)),"Screen resources");
    auto c=game.ctx.Get();
    D3D11_VIEWPORT vp{0,0,2048,1024,0,1};
    c->RSSetViewports(1,&vp);c->PSSetShader(ps.Get(),nullptr,0);
    c->PSSetShaderResources(14,1,bg.GetAddressOf());c->PSSetShaderResources(12,1,depth.GetAddressOf());
    c->PSSetConstantBuffers(0,1,cb.GetAddressOf());c->PSSetSamplers(14,1,sampler.GetAddressOf());
    MaterialCapture::Pending pending;
    capture.sample(c,pending,true,true);c->ClearState();game.wait();capture.resolve(c);
    auto glass=pane;
    glass.material=capture.take(c,pending,read);
    expect(glass.material && glass.material->screenInputs==(Material::background|Material::softDepth) &&
           !glass.material->textures[12] && !glass.material->textures[14],"Captured a desktop image for refraction");
    const auto clip=ClipSource::perspective(lens,1,n,f);
    SurfaceMesh mesh;mesh.parts={{0,clip}};
    auto invalid=glass;
    invalid.material=std::make_shared<Material>(*glass.material);
    invalid.material->sourceH/=2;
    Replay xr({solid},rendering);
    std::vector<Snapshot> surfaces{glass,invalid};
    xr.native.init(xr.gpu.Get(),{solid},mesh,{},true,&surfaces,clip);
    expect(xr.native.surfaceMask()==std::vector<uint8_t>{1,0},"Unknown scale claimed coverage");
    xr.native.enableSurfaces(true);
    std::vector<UINT> red(w*h);
    std::vector<float> z(w*h);
    for(UINT i=0;i<w*h;++i) {
        red[i]=i%w>w/3?255:0;
        z[i]=i/w>20?.25f:0;
    }
    auto color=make(xr,w,h,DXGI_FORMAT_R8G8B8A8_UNORM,red.data());
    auto soft=make(xr,w,h,DXGI_FORMAT_R32_FLOAT,z.data());
    auto* ctx=xr.ctx.Get();
    Eye eye;eye.up=1;eye.down=-1;
    xr.native.draw(ctx,xr.target.Get(),w,h,eye);
    xr.native.draw(ctx,xr.target.Get(),w,h,eye,false,true,true,false,nullptr,true,color.Get(),soft.Get());
    ComPtr<ID3D11SamplerState> bound;
    ctx->PSGetSamplers(14,1,&bound);
    expect(bound!=nullptr,"Screen image substitution dropped the same-numbered sampler");
    ctx->CopyResource(xr.stage.Get(),xr.out.Get());
    D3D11_MAPPED_SUBRESOURCE data{};
    expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&data)),"Read refraction");
    const auto row=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(data.pData)+30*data.RowPitch);
    const Pixel result=row[w/2];
    ctx->Unmap(xr.stage.Get(),0);
    expect(result.r==255 && result.g==64 && result.b==128,"Stale eye size, depth or modified material constants");
    std::puts("PASS: screen UVs, refraction, soft depth and preserved material parameters.");
    // The same view can be overwritten between layers. Lighting changes
    // in the target alone must never start a fresh refraction snapshot.
    {
        capture.nextFrame();
        auto desktop=make(game,2048,1024,DXGI_FORMAT_B8G8R8A8_UNORM);
        ComPtr<ID3D11Resource> output,input;
        desktop->GetResource(&output);bg->GetResource(&input);
        ComPtr<ID3D11RenderTargetView> target;
        expect(SUCCEEDED(game.gpu->CreateRenderTargetView(output.Get(),nullptr,&target)),"Version target");
        float dark[]={0,0,0,1},light[]={.6f,.25f,.1f,1};
        c->RSSetViewports(1,&vp);c->PSSetShader(ps.Get(),nullptr,0);
        c->PSSetShaderResources(12,1,depth.GetAddressOf());
        c->PSSetConstantBuffers(0,1,cb.GetAddressOf());c->PSSetSamplers(14,1,sampler.GetAddressOf());
        MaterialCapture::Pending reads[4];
        for(int i=0;i<4;++i) {
            c->ClearRenderTargetView(target.Get(),i==0 || i==3?dark:light);
            if(i==0 || i==2) c->CopyResource(input.Get(),output.Get());
            c->PSSetShaderResources(14,1,bg.GetAddressOf());
            c->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
            capture.sample(c,reads[i],true,true);
            c->OMSetRenderTargets(0,nullptr,nullptr);
            ID3D11ShaderResourceView* none=nullptr;c->PSSetShaderResources(14,1,&none);
        }
        auto paintCode=compile("float4 main():SV_Target{return float4(.6,.25,.1,1);}","ps_5_0");
        ComPtr<ID3D11PixelShader> paintPS;
        expect(SUCCEEDED(game.gpu->CreatePixelShader(paintCode->GetBufferPointer(),paintCode->GetBufferSize(),
            nullptr,&paintPS)),"Emission shader");
        capture.program(paintPS.Get(),paintCode->GetBufferPointer(),paintCode->GetBufferSize());
        c->PSSetShader(paintPS.Get(),nullptr,0);
        MaterialCapture::Pending emit;
        capture.sample(c,emit,true,true);
        c->ClearState();game.wait();capture.resolve(c);
        Snapshot layer[4]={pane,pane,pane,pane};
        for(int i=0;i<4;++i) {
            layer[i].material=capture.take(c,reads[i],read);
            expect(bool(layer[i].material),"Missing scene sampler");
        }
        const auto a=layer[0].material->backgroundVersion,b=layer[2].material->backgroundVersion;
        expect(a && b>a && layer[1].material->backgroundVersion==a &&
               layer[3].material->backgroundVersion==b,"Incorrect source image versions");
        auto glow=pane;glow.overlay=OverlayBlend::Add;
        glow.material=capture.take(c,emit,read);
        expect(glow.material && !glow.material->screenInputs,"Emission became a scene sampler");
        std::vector<Snapshot> packet{layer[0],layer[1],glow,layer[2],glow,layer[3]};
        xr.native.init(xr.gpu.Get(),{solid},mesh,{},true,&packet,clip);
        xr.native.enableSurfaces(true);
        std::vector<UINT> black(w*h);
        auto scratch=make(xr,w,h,DXGI_FORMAT_R8G8B8A8_UNORM,black.data());
        for(float shift:{-.032f,0.f,.032f}) for(bool reuse:{false,true}) {
            Eye view=eye;view.position[0]=shift;
            xr.native.draw(ctx,xr.target.Get(),w,h,view);
            ctx->ClearRenderTargetView(xr.target.Get(),dark);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ComPtr<ID3D11Resource> resource;scratch->GetResource(&resource);
            ctx->CopyResource(resource.Get(),xr.out.Get());
            xr.native.draw(ctx,xr.target.Get(),w,h,view,false,reuse,true,false,nullptr,true,
                NativeStereo::SceneInput::localScratch(scratch.Get()),soft.Get(),nullptr,nullptr,
                shift==0?xr.native.walkingDepth():nullptr);
            expect(xr.native.submission().backgroundCopies==2,"Refraction made a redundant full eye copy");
            ctx->CopyResource(xr.stage.Get(),xr.out.Get());
            D3D11_MAPPED_SUBRESOURCE map{};
            expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&map)),"Read late refraction");
            const auto px=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(map.pData)+30*map.RowPitch)[w/2];
            ctx->Unmap(xr.stage.Get(),0);
            if(px.r!=153) std::printf("scene versions %u %u red %u expected 153\n",a,b,unsigned(px.r));
            expect(px.r==153 && px.g==64 && px.b==128,"Scene input erased earlier emission or fed back a later draw");
        }
        capture.nextFrame();
        // A pathological pass cannot cause a full-frame copy per draw.
        SceneColorVersions versions;
        ComPtr<ID3D11Texture2D> sample;
        expect(SUCCEEDED(input.As(&sample)),"Scene sampler texture");
        D3D11_TEXTURE2D_DESC format{};sample->GetDesc(&format);
        UINT last=0;
        for(int i=0;i<9;++i) {
            c->ClearRenderTargetView(target.Get(),i%2?dark:light);
            c->CopyResource(input.Get(),output.Get());
            c->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
            last=versions.sample(c,sample.Get(),format);
            c->OMSetRenderTargets(0,nullptr,nullptr);
        }
        game.wait();versions.resolve(c);
        unsigned distinct=0;
        for(UINT i=1;i<=last;++i) if(versions.version(i)!=versions.version(i-1)) ++distinct;
        expect(last==9 && distinct==4 && versions.version(last)==last,"Background copy limit or last version lost");
        versions.reset();
        expect(!versions.version(last),"Version survived a surface reset");
        // GW2 can use the same texture first for deferred illumination
        // and then for a copy of the scene. Only the unchanged light
        // rows on the original resource qualify for early compositing.
        auto stageLight=[&]() {
            c->OMSetRenderTargets(0,nullptr,nullptr);
            c->ClearRenderTargetView(target.Get(),light);
            c->CopyResource(input.Get(),output.Get());
            versions.illumination(c,sample.Get(),format);
            c->ClearRenderTargetView(target.Get(),dark);
            c->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        };
        stageLight();
        const auto illumination=versions.sample(c,sample.Get(),format);
        c->CopyResource(input.Get(),output.Get());
        const auto samePointer=versions.sample(c,sample.Get(),format);
        c->ClearRenderTargetView(target.Get(),light);
        c->CopyResource(input.Get(),output.Get());
        const auto restored=versions.sample(c,sample.Get(),format);
        c->OMSetRenderTargets(0,nullptr,nullptr);
        game.wait();versions.resolve(c);
        expect(illumination && versions.light(illumination) && !versions.light(samePointer) &&
               versions.version(samePointer)==samePointer && versions.light(restored),
               "Lost the role of a reused lighting texture");
        versions.reset();
        expect(!versions.light(illumination),"Lighting evidence survived reset");
        stageLight();
        c->ClearRenderTargetView(target.Get(),light);
        const auto ambiguous=versions.sample(c,sample.Get(),format);
        c->OMSetRenderTargets(0,nullptr,nullptr);
        game.wait();versions.resolve(c);
        expect(!versions.light(ambiguous) && versions.version(ambiguous)==ambiguous,
               "Equal scene and light were classified by pointer alone");
        versions.reset();
        std::puts("PASS: original scene ordering, identical view rewrites, frozen samples and independent stereo.");
    }
    auto reflectCode=compile(R"(
        Texture2D<float4> mirrored:register(t10);
        Texture2D<float4> scene:register(t14);
        Texture2D<float> depth:register(t12);
        SamplerState s:register(s2);
        cbuffer Screen:register(b0) { float2 material;float2 viewport; };
        float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            float2 at=p.xy*viewport;
            return float4(scene.Sample(s,at).r,depth.Sample(s,at),mirrored.Sample(s,at).g*material.x*2,1);
        })","ps_5_0");
    expect(SUCCEEDED(game.gpu->CreatePixelShader(reflectCode->GetBufferPointer(),reflectCode->GetBufferSize(),
           nullptr,ps.ReleaseAndGetAddressOf())),"Opaque refraction shader");
    capture.program(ps.Get(),reflectCode->GetBufferPointer(),reflectCode->GetBufferSize());
    c->RSSetViewports(1,&vp);c->PSSetShader(ps.Get(),nullptr,0);
    c->PSSetShaderResources(10,1,bg.GetAddressOf());c->PSSetShaderResources(12,1,depth.GetAddressOf());
    c->PSSetShaderResources(14,1,bg.GetAddressOf());
    c->PSSetConstantBuffers(0,1,cb.GetAddressOf());c->PSSetSamplers(2,1,sampler.GetAddressOf());
    const float revised[]={.5f,.25f,1.f/2048,1.f/1024};
    c->UpdateSubresource(cb.Get(),0,nullptr,revised,0,0);
    MaterialCapture::Pending liquid;
    capture.sample(c,liquid);c->ClearState();game.wait();capture.resolve(c);
    auto sheet=pane;
    sheet.material=capture.take(c,liquid,read);
    sheet.surfaceOnly=false;sheet.overlay=OverlayBlend::None;
    constexpr unsigned mask=Material::reflection|Material::softDepth|Material::background;
    expect(sheet.material && sheet.material->refractive && sheet.material->screenInputs==mask &&
           !sheet.material->textures[10] && !sheet.material->textures[12] && !sheet.material->textures[14],
           "Eye-dependent opaque inputs became diffuse maps");
    expect(sheet.material->program->viewport==std::vector<ViewportScale>{{2,3,false}},"Missing alternate viewport swizzle");
    ViewportUse usage;std::vector<ViewportScale> probe;
    usage.inspect("dcl_input_ps_siv linear noperspective v10.xyzw, position",probe);
    usage.inspect("mul r2.zw, v10.xxxy, cb0[5].xxyx",probe);
    usage.inspect("mul r2.zw, cb0[5].xxyx, v10.xxxy",probe);
    usage.inspect("div r1.xy, v10.xyxx, cb0[3].zwzz",probe);
    usage.inspect("mad r1.xy, v1.xyxx, cb0[3].zwzz, r1.zzzz",probe);
    usage.inspect("mul r1.xy, v10.xyxx, cb0[r2.x].zwzz",probe);
    usage.inspect("add r6.yz, v10.xxyx, l(0.000000, -0.500000, -0.500000, 0.000000)",probe);
    usage.inspect("mad r5.xy, r6.zyxx, cb0[3].yxxx, r1.zwzz",probe);
    usage.inspect("mov r6.yz, v8.xxyx",probe);
    usage.inspect("mad r5.xy, r6.zyxx, cb0[4].yxxx, r1.zwzz",probe);
    expect(probe==std::vector<ViewportScale>{{21,20,false},{14,15,true},{12,13,false}},"Invalid or ambiguous viewport bindings");
    mesh.parts.push_back({1,clip});
    {
        // Nothing reflects here. The post, the ground and the water before it.
        auto pool=compile(R"(
            Texture2D<float4> scene:register(t14);
            Texture2D<float> depth:register(t12);
            SamplerState s:register(s2);
            cbuffer Screen:register(b0) { float2 material;float2 viewport; };
            float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                float2 at=p.xy*viewport;
                return float4(scene.Sample(s,at).r*.2,0,saturate(depth.Sample(s,at))*.2,1);
            })","ps_5_0");
        expect(SUCCEEDED(game.gpu->CreatePixelShader(pool->GetBufferPointer(),pool->GetBufferSize(),
               nullptr,ps.ReleaseAndGetAddressOf())),"Water shader");
        capture.program(ps.Get(),pool->GetBufferPointer(),pool->GetBufferSize());
        c->RSSetViewports(1,&vp);c->PSSetShader(ps.Get(),nullptr,0);
        c->PSSetShaderResources(12,1,depth.GetAddressOf());c->PSSetShaderResources(14,1,bg.GetAddressOf());
        c->PSSetConstantBuffers(0,1,cb.GetAddressOf());c->PSSetSamplers(2,1,sampler.GetAddressOf());
        MaterialCapture::Pending pond;
        capture.sample(c,pond);c->ClearState();game.wait();capture.resolve(c);
        auto river=sheet,ground=solid;
        river.material=capture.take(c,pond,read);
        expect(river.material && river.material->refractive,"Water is not refractive");
        struct Vertex {float x,y,z,u,v;};
        const auto place=[](Snapshot& s,std::initializer_list<std::array<float,4>> parts) {
            std::vector<Vertex> v;
            s.indices.clear();
            for(const auto& q:parts) { // left, right, half height, distance
                const auto base=UINT(v.size());
                for(int i=0;i<4;++i)v.push_back({i%2?q[1]:q[0],i/2?-q[2]:q[2],q[3],1.1f,5.f/6});
                for(UINT i:{0u,1u,2u,2u,1u,3u})s.indices.push_back(base+i);
            }
            assign(s.vb,v.data(),v.size()*sizeof(Vertex));
        };
        place(ground,{{{.03f,6,4,5}},{{-40,40,25,30}}});
        place(river,{{{-15,15,10,10}}});
        NameCoverTest::run(xr.gpu.Get(),xr.ctx.Get(),ground,river,clip,lens,f,w,h);
    }
    xr.native.init(xr.gpu.Get(),{solid,sheet},mesh);
    expect(xr.native.refractiveInputs()==mask && !xr.native.screenInputs(),"Incorrect pass for opaque refraction");
    std::vector<UINT> green(w*h,0x0000b400);
    auto reflected=make(xr,w,h,DXGI_FORMAT_R8G8B8A8_UNORM,green.data());
    NativeStereo::Refraction inputs{color.Get(),soft.Get(),reflected.Get()};
    // Refractives contribute a separate source witness on the actual
    // lens. No main colour target or walking depth can be touched.
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    D3D11_DEPTH_STENCIL_VIEW_DESC ds{};
    ds.Format=DXGI_FORMAT_D32_FLOAT;ds.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11Texture2D> ticket,stage;
    ComPtr<ID3D11DepthStencilView> out;
    expect(SUCCEEDED(xr.gpu->CreateTexture2D(&desc,nullptr,&ticket)) &&
           SUCCEEDED(xr.gpu->CreateDepthStencilView(ticket.Get(),&ds,&out)),"Create transmission witness");
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    expect(SUCCEEDED(xr.gpu->CreateTexture2D(&desc,nullptr,&stage)),"Read transmission witness");
    ctx->ClearDepthStencilView(out.Get(),D3D11_CLEAR_DEPTH,0,0);
    xr.native.sourceTransmission(ctx,out.Get(),w,h,eye,color.Get(),soft.Get());
    ctx->CopyResource(stage.Get(),ticket.Get());
    expect(SUCCEEDED(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&data)),"Map transmission witness");
    auto* witness=reinterpret_cast<const float*>(static_cast<const BYTE*>(data.pData)+30*data.RowPitch);
    const bool measured=witness[w/2]>0 && !witness[0];
    ctx->Unmap(stage.Get(),0);
    expect(measured,"Refractive solid failed to report source coverage");
    xr.native.draw(ctx,xr.target.Get(),w,h,eye);
    const auto before=xr.native.submission().draws;
    expect(before==1,"Refraction sampled its own framebuffer");
    xr.native.draw(ctx,xr.target.Get(),w,h,eye,false,true,false,false,nullptr,false,nullptr,nullptr,&inputs);
    expect(xr.native.submission().draws==before+1,"Refraction was skipped or duplicated");
    ctx->CopyResource(xr.stage.Get(),xr.out.Get());
    expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&data)),"Read reflective layer");
    const auto water=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(data.pData)+30*data.RowPitch)[w/2];
    ctx->Unmap(xr.stage.Get(),0);
    expect(water.r==255 && water.g==64 && water.b==180,"Opaque refraction did not use the eye-specific inputs");
    std::puts("PASS: opaque refraction reads distinct eye colour, linear depth and mirror attachments.");
    // Give the entire sheet, including the sky above the older depth
    // edge fixture, the same three independent source channel values.
    std::fill(z.begin(),z.end(),.25f);
    std::fill(red.begin(),red.end(),255u);
    auto fullColor=make(xr,w,h,DXGI_FORMAT_R8G8B8A8_UNORM,red.data());
    auto fullDepth=make(xr,w,h,DXGI_FORMAT_R32_FLOAT,z.data());
    stackedWater(xr,solid,pane,sheet,{fullColor.Get(),fullDepth.Get(),reflected.Get()});
}
void orderedEmission(const Snapshot& solid,const Snapshot& pane) {
    Device game;
    MaterialCapture capture;
    auto* c=game.ctx.Get();
    auto material=[&](const char* text) {
        auto code=compile(text,"ps_5_0");
        ComPtr<ID3D11PixelShader> ps;
        expect(SUCCEEDED(game.gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),
            "Untextured particle shader");
        capture.program(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
        c->PSSetShader(ps.Get(),nullptr,0);
        MaterialCapture::Pending pending;
        capture.sample(c,pending,true,true);
        game.wait(); capture.resolve(c);
        auto m=capture.take(c,pending,read);
        capture.nextFrame();
        return m;
    };
    auto core=pane,flare=pane;
    core.material=material("float4 main():SV_Target {return float4(.04,.08,.16,.80);}");
    flare.material=material("float4 main(float2 uv:TEXCOORD0):SV_Target {return float4(.8,.8,saturate(uv.x),1);}");
    expect(core.material && flare.material && core.material->program->colorOnly &&
           flare.material->program->colorOnly,"Procedural surface removed");
    expect(!material("float main(float4 pos:SV_Position):SV_Target {return pos.x;}"),"View-bound mask accepted");
    core.overlay=OverlayBlend::Alpha;
    flare.overlay=OverlayBlend::Add;
    const auto projection=ClipSource::perspective(lens,1,n,f);
    SurfaceMesh mesh;mesh.parts={{0,projection}};
    Replay xr({solid});
    // A late triangle can be in the original sky colour only when
    // all three of its vertices are at infinity. Keep the same program
    // and material for the finite, mixed and fully pinned cases.
    for(int mode:{0,1,2}) {
        auto sheet=flare;
        for(unsigned i=0;i<4;++i) {
            const float z=mode==0 || (mode==1 && (i==1 || i==2)) ? f*.6f : f;
            const float corner[]={(i%2?.2f:-.2f)*z,(i<2?.55f:.43f)*z,z};
            std::memcpy(sheet.vb.data()+i*sheet.stride,corner,sizeof corner);
        }
        std::vector<Snapshot> sheets{sheet};
        xr.native.init(xr.gpu.Get(),{solid},mesh,{},true,&sheets,projection);
        xr.native.enableSurfaces(true);
        for(float offset:{-.032f,.032f}) for(bool owned:{false,true}) {
            Eye eye;eye.position[0]=offset;eye.up=lens.tanY;eye.down=-lens.tanY;
            auto* ctx=xr.ctx.Get();
            xr.native.draw(ctx,xr.target.Get(),w,h,eye);
            xr.native.draw(ctx,xr.target.Get(),w,h,eye,false,true,true,false,nullptr,true,
                           nullptr,nullptr,nullptr,nullptr,nullptr,owned);
            ctx->CopyResource(xr.stage.Get(),xr.out.Get());
            D3D11_MAPPED_SUBRESOURCE data{};
            expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&data)),"Read sky material");
            auto px=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(data.pData)+28*data.RowPitch)[w/2];
            ctx->Unmap(xr.stage.Get(),0);
            if((px.r>190)!=(mode!=2 || !owned))
                std::printf("sky fixture mode %d offset %.3f integrated %d red %u\n",mode,offset,int(owned),unsigned(px.r));
            expect((px.r>190)==!(owned && mode==2),"A foreground material was lost or the sky was drawn twice");
        }
    }
    std::puts("PASS: both eyes, owner required, finite and mixed-depth triangles retained.");
    for(unsigned reverse=0;reverse<2;++reverse) {
        std::vector<Snapshot> emit{flare,core};
        if(reverse) std::swap(emit.front(),emit.back());
        ledger::Counters a,b;
        emit.front().witness={&a};emit.back().witness={&b};
        xr.native.init(xr.gpu.Get(),{solid},mesh,{},true,&emit,projection);
        expect(xr.native.surfaceMask()==std::vector<uint8_t>({1,1}),"ordered material was rejected");
        xr.native.enableSurfaces(true);
        for(unsigned i=0;i<4;++i) {
            ledger::EyeScope eyeNumber(i%2);
            Eye eye;eye.up=1;eye.down=-1;eye.position[0]=(i%2)?.032f:-.032f;
            auto* ctx=xr.ctx.Get();
            xr.native.draw(ctx,xr.target.Get(),w,h,eye);
            xr.native.draw(ctx,xr.target.Get(),w,h,eye,false,true,true,false,nullptr,true);
            ctx->CopyResource(xr.stage.Get(),xr.out.Get());
            D3D11_MAPPED_SUBRESOURCE data{};
            expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&data)),"Read ordered packet");
            auto pixel=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(data.pData)+30*data.RowPitch)[w/2];
            ctx->Unmap(xr.stage.Get(),0);
            // Dark core after glow: .8 * .2 + .04 * .8 = .192.
            // In reverse order: .04 * .8 + .8 = .832.
            expect(std::abs(int(pixel.r)-(reverse?212:49))<=1,"Alpha and additive order changed");
        }
        for(auto* item:{&a,&b}) expect(item->counts[ledger::Prepared]==1 &&
            item->counts[ledger::Both]==1 && item->counts[ledger::Left]==1 &&
            item->counts[ledger::Right]==1,"duplicate or absent color submission");
    }
    // Same source geometry and equation in both draws. LESS rejects a
    // coincident replacement. LESS_EQUAL accepts it. Exercise the state
    // transition even when there is no blend-state transition.
    auto ink=solid;
    ink.indices.resize(6);
    ink.material=core.material;
    ink.surfaceOnly=true;
    ink.overlay=OverlayBlend::Captured;
    ink.factors={D3D11_BLEND_ONE,D3D11_BLEND_ZERO};
    auto over=ink;
    over.material=flare.material;
    over.strictDepth=true;
    for(bool strict:{true,false}) {
        std::vector<Snapshot> passes{ink,over};
        passes[1].strictDepth=strict;
        xr.native.init(xr.gpu.Get(),{solid},mesh,{},true,&passes,projection);
        xr.native.enableSurfaces(true);
        for(float offset:{-.032f,.032f}) {
            Eye eye;eye.position[0]=offset;
            auto* ctx=xr.ctx.Get();
            xr.native.draw(ctx,xr.target.Get(),w,h,eye);
            xr.native.draw(ctx,xr.target.Get(),w,h,eye,false,true,true,false,nullptr,true);
            ctx->CopyResource(xr.stage.Get(),xr.out.Get());
            D3D11_MAPPED_SUBRESOURCE data{};
            expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&data)),"Read coincident effects");
            auto pixel=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(data.pData)+(h/2)*data.RowPitch)[w/2];
            ctx->Unmap(xr.stage.Get(),0);
            expect(std::abs(int(pixel.r)-(strict?10:204))<=1,"Read-only replacement leaked through equal depth");
        }
    }
    std::puts("PASS: strict and inclusive coplanar replacement in both eyes.");
    // The gap pose has an independent game camera. Moving it laterally
    // must move its flare by the same amount as a relative eye motion.
    std::vector<Snapshot> none;
    const CameraDelta identity{{1,0,0,0,1,0,0,0,1},{}};
    std::vector<BetweenFrame> gap{{identity,1000,{flare}}};
    const auto flash=[&](float offset,float eyeOffset,uint64_t clock,bool first) {
        gap.front().toCurrent.translation[0]=offset;
        if(first) {
            xr.native.init(xr.gpu.Get(),{solid},mesh,{},true,&none,projection,&gap);
            expect(xr.native.surfaceMask().empty(),"Missed flare claimed primary surface coverage");
            xr.native.enableSurfaces(true);
        }
        Eye eye;eye.position[0]=eyeOffset;
        if(clock) xr.native.beginPair(clock);
        auto* ctx=xr.ctx.Get();
        xr.native.draw(ctx,xr.target.Get(),w,h,eye);
        xr.native.draw(ctx,xr.target.Get(),w,h,eye,false,true,true,false,nullptr,true);
        ctx->CopyResource(xr.stage.Get(),xr.out.Get());
        D3D11_MAPPED_SUBRESOURCE data{};
        expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&data)),"Read transient packet");
        std::vector<int> row(w);
        auto pixels=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(data.pData)+30*data.RowPitch);
        for(unsigned i=0;i<w;++i) row[i]=pixels[i].r;
        ctx->Unmap(xr.stage.Get(),0);
        return row;
    };
    ledger::Counters once;
    gap[0].draws[0].witness={&once};
    const auto neutral=flash(0,0,1040,true);
    expect(xr.native.submission().supplemental==1 && neutral[w/2]>=202,
           "The interframe emission did not reach the late pass");
    const auto turned=flash(.27f,0,1045,true);
    expect(turned!=neutral,"Earlier camera was left at the primary pose");
    {
        ledger::EyeScope first(0);
        expect(flash(.27f,0,1057,false)==turned,"Reused eye pair forgot the transient pose");
    }
    {
        ledger::EyeScope second(1);
        expect(flash(.27f,0,0,false)==turned && once.counts[ledger::Both]==1,"Different lifetime between eyes");
    }
    const auto off=flash(.27f,0,1069,false);
    expect(!xr.native.submission().supplemental && off!=turned,"Transient survived its display window");
    expect(flash(0,0,1126,true)==off && !xr.native.submission().supplemental,"Expired capture revived");
    expect(flash(0,0,999,true)==off && !xr.native.submission().supplemental,"Future pose was displayed");
    // Compare the actual effect signature outside the opaque panels too.
    const auto eyeShift=flash(0,-.27f,1045,true);
    size_t matching=0,different=0;
    for(unsigned i=0;i<w;++i) {
        if(turned[i]>=202 && eyeShift[i]>=202) ++matching;
        different+=(turned[i]>=202)!=(eyeShift[i]>=202);
    }
    expect(matching>5 && different<3,"Translated transient did not track the original projection");
    std::puts("PASS: emission order, both eyes, original pose, no double ownership and transient expiry.");
}

// A mount's shiny part: solid, with a dye mask first and a compressed
// environment cube. It must keep its own shader, and fall back only when
// the cube is missing. The fallback must not show the mask as red.
void polishedPart(const Snapshot& solid) {
    Device game;
    MaterialCapture capture;
    auto code=compile(R"(
        Texture2D<float4> mask:register(t0);
        TextureCube<float4> env:register(t5);
        SamplerState s:register(s0);
        float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            float4 m=mask.Sample(s,uv);
            return float4(env.SampleLevel(s,float3(uv.x-1.5,0,1),1).rgb*m.r,1);
        })","ps_5_0");
    ComPtr<ID3D11PixelShader> ps;
    expect(SUCCEEDED(game.gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),"Polished shader");
    capture.program(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
    ComPtr<ID3D11SamplerState> sampler;
    expect(SUCCEEDED(game.gpu->CreateSamplerState(&solid.material->samplers[2],&sampler)),"Polished sampler");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=4;d.ArraySize=d.MipLevels=1;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count=1;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    std::array<UINT,16> red;red.fill(0xff0000ffu);
    D3D11_SUBRESOURCE_DATA flat{red.data(),16,0};
    ComPtr<ID3D11Texture2D> mask,cube;
    ComPtr<ID3D11ShaderResourceView> maskView,cubeView;
    expect(SUCCEEDED(game.gpu->CreateTexture2D(&d,&flat,&mask)) &&
           SUCCEEDED(game.gpu->CreateShaderResourceView(mask.Get(),nullptr,&maskView)),"Dye mask");
    d.Width=d.Height=8;d.ArraySize=6;d.MipLevels=4;d.Format=DXGI_FORMAT_BC1_UNORM;
    d.MiscFlags=D3D11_RESOURCE_MISC_TEXTURECUBE;d.Usage=D3D11_USAGE_IMMUTABLE; // as the game's own files are
    // Green at the second level of every face, blue elsewhere.
    const uint8_t green[8]{0xe0,0x07,0xe0,0x07},blue[8]{0x1f,0,0x1f,0};
    uint8_t top[32];for(int i=0;i<4;++i) std::memcpy(top+8*i,blue,8);
    D3D11_SUBRESOURCE_DATA faces[24]{};
    for(UINT i=0;i<24;++i) faces[i]={i%4==0?top:i%4==1?green:blue,i%4==0?16u:8u,0};
    expect(SUCCEEDED(game.gpu->CreateTexture2D(&d,faces,&cube)) &&
           SUCCEEDED(game.gpu->CreateShaderResourceView(cube.Get(),nullptr,&cubeView)),"Compressed cube");
    auto* c=game.ctx.Get();
    auto run=[&](ID3D11ShaderResourceView* env) {
        c->PSSetShader(ps.Get(),nullptr,0);c->PSSetSamplers(0,1,sampler.GetAddressOf());
        c->PSSetShaderResources(0,1,maskView.GetAddressOf());
        c->PSSetShaderResources(5,1,&env);
        MaterialCapture::Pending pending;
        capture.sample(c,pending);
        c->ClearState();game.wait();capture.resolve(c);
        return capture.take(c,pending,read);
    };
    auto exact=run(cubeView.Get());
    expect(exact && !exact->program->needsDiffuse && exact->program->cubes==(1u<<5) &&
           exact->textures[5] && exact->textures[5]->cubeMips==2,"Solid polished material was simplified");
    auto count=capture.takeSubstitutes();
    expect(count.polished==1 && !count.simple && !count.missed,"Polished draw miscounted");
    // What the game can't change is read back once, not for every capture.
    const auto first=capture.keptImages();
    capture.nextFrame();
    const auto clip=ClipSource::perspective(lens,1,n,f);
    SurfaceMesh mesh;mesh.parts={{0,clip}};
    auto centre=[&](std::shared_ptr<Material> m) {
        auto part=solid;part.material=std::move(m);
        // Sample the middle of the environment's front face.
        std::vector<Snapshot> batch{part};
        capture.finishDiffuse(batch);
        Replay xr({solid});
        xr.native.init(xr.gpu.Get(),batch,mesh);
        expect(xr.native.count()==1 && !xr.native.failed(),"Polished part was rejected");
        Eye eye;eye.up=1;eye.down=-1;
        auto* ctx=xr.ctx.Get();
        xr.native.draw(ctx,xr.target.Get(),w,h,eye);
        ctx->CopyResource(xr.stage.Get(),xr.out.Get());
        D3D11_MAPPED_SUBRESOURCE data{};
        expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&data)),"Read polished part");
        Pixel best{};unsigned seen=0;
        for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x) {
            const auto p=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(data.pData)+y*data.RowPitch)[x];
            if(p.r+p.g+p.b>30) {best=p;++seen;}
        }
        ctx->Unmap(xr.stage.Get(),0);
        expect(seen>50,"Polished part is missing");
        return best;
    };
    auto shown=centre(exact);
    expect(shown.g>200 && shown.r<20 && shown.b<20,"Wrong level or colour from the compressed cube");
    // In the game a solid material also reads the light of its view at t14,
    // at the pixel's own place. A polished one must keep its shader all the same.
    {
        auto lit=compile(R"(
            Texture2D<float4> mask:register(t0);
            TextureCube<float4> env:register(t5);
            Texture2D<float4> light:register(t14);
            SamplerState s:register(s0);
            float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                float4 m=mask.Sample(s,uv);
                return float4(env.SampleLevel(s,float3(uv.x-1.5,0,1),1).rgb*m.r*light.Sample(s,p.xy/512.0).rgb,1);
            })","ps_5_0");
        ComPtr<ID3D11PixelShader> own;
        expect(SUCCEEDED(game.gpu->CreatePixelShader(lit->GetBufferPointer(),lit->GetBufferSize(),nullptr,&own)),"Lit polished shader");
        capture.program(own.Get(),lit->GetBufferPointer(),lit->GetBufferSize());
        D3D11_TEXTURE2D_DESC v{};
        v.Width=v.Height=512;v.Format=DXGI_FORMAT_B8G8R8A8_UNORM;v.MipLevels=v.ArraySize=v.SampleDesc.Count=1;
        v.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        const std::vector<uint32_t> white(512*512,0xffffffffu);
        const D3D11_SUBRESOURCE_DATA all{white.data(),512*4,0};
        ComPtr<ID3D11Texture2D> light;ComPtr<ID3D11ShaderResourceView> lightView;
        expect(SUCCEEDED(game.gpu->CreateTexture2D(&v,&all,&light)) &&
               SUCCEEDED(game.gpu->CreateShaderResourceView(light.Get(),nullptr,&lightView)),"Light of the view");
        // The same picture at t13 first: that one is copied to memory, and
        // this eye, which imports no shared light, can show it.
        auto other=compile(R"(
            Texture2D<float4> light:register(t13);
            SamplerState s:register(s0);
            float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {return light.Sample(s,p.xy/512.0+uv*.001);})","ps_5_0");
        ComPtr<ID3D11PixelShader> aliased;
        expect(SUCCEEDED(game.gpu->CreatePixelShader(other->GetBufferPointer(),other->GetBufferSize(),nullptr,&aliased)),"Second reader of the light");
        capture.program(aliased.Get(),other->GetBufferPointer(),other->GetBufferSize());
        MaterialCapture::Pending alias,pending;
        c->PSSetShader(aliased.Get(),nullptr,0);c->PSSetSamplers(0,1,sampler.GetAddressOf());
        c->PSSetShaderResources(13,1,lightView.GetAddressOf());
        capture.sample(c,alias);
        c->ClearState();
        c->PSSetShader(own.Get(),nullptr,0);c->PSSetSamplers(0,1,sampler.GetAddressOf());
        c->PSSetShaderResources(0,1,maskView.GetAddressOf());
        c->PSSetShaderResources(5,1,cubeView.GetAddressOf());
        c->PSSetShaderResources(14,1,lightView.GetAddressOf());
        capture.sample(c,pending);
        c->ClearState();game.wait();capture.resolve(c);
        const auto kept=capture.take(c,pending,read);
        std::printf("The cube of the place: kept images used %zu in the first capture and %zu in the next, %zu bytes not read back again. ",
                    first,capture.keptImages(),capture.keptBytes());
        expect(!first && capture.keptImages()==1 && capture.keptBytes()>=6*24 && kept && kept->textures[5]==exact->textures[5],
               "An environment cube the game can't change was read back again");
        count=capture.takeSubstitutes();
        std::printf("A polished part that reads the light of its view: kept %u, missed %u, simplified %u. ",count.polished,count.missed,count.simple);
        expect(kept && !kept->program->needsDiffuse && kept->program->cubes==(1u<<5) && kept->textures[5] &&
               kept->textures[5]->cubeMips==2 && kept->textures[14] && kept->viewLight14 && !kept->screenInputs && !kept->refractive,
               "A polished part that reads the light of its view was simplified");
        expect(count.polished==1 && !count.simple && !count.missed,"Lit polished draw miscounted");
        shown=centre(kept);
        std::printf("In the eye %u/%u/%u.\n",shown.r,shown.g,shown.b);
        expect(shown.g>200 && shown.r<20 && shown.b<20,"A lit polished part lost its cube in the eye");
    }
    auto simple=run(nullptr);
    expect(simple && simple->program->needsDiffuse,"No fallback without the cube");
    count=capture.takeSubstitutes();
    expect(count.missed==1 && count.simple==1,"Fallback miscounted");
    shown=centre(simple);
    expect(std::abs(int(shown.r)-int(shown.b))<8 && shown.r>40,"Dye mask is still red");
    // The log of a session has to say why a part is drawn simplified.
    char causes[120];count.causes(causes,sizeof causes);
    std::printf("A polished part without its cube: %s. ",causes);
    expect(!std::strcmp(causes,"exact inputs missing 1"),"Wrong reason for the fallback");
    char losses[120];count.losses(losses,sizeof losses);
    std::printf("Its own material failed for: %s. ",losses);
    expect(!std::strcmp(losses,"t5 1"),"The input that could not be copied is not named");
    // Three tries in a row failed: the next draws don't pay for another.
    for(int i=0;i<4;++i) run(nullptr);
    count=capture.takeSubstitutes();
    std::printf("Four more draws without the cube: tried %u, simplified %u. ",count.missed,count.simple);
    expect(count.missed==2 && count.simple==4 && !count.polished,"A program whose inputs keep missing was tried on every draw");
    // The next capture tries once, and the capture after the cube is back
    // shows the part with its own look again.
    capture.nextFrame();
    run(nullptr);run(nullptr);run(nullptr);
    count=capture.takeSubstitutes();
    std::printf("Three draws in the next capture: tried %u. ",count.missed);
    expect(count.missed==1 && count.simple==3 && !count.polished,"A program whose inputs keep missing is not tried once per capture");
    capture.nextFrame();
    auto back=run(cubeView.Get());
    count=capture.takeSubstitutes();
    std::printf("The cube is back in the capture after: kept %u, simplified %u.\n",count.polished,count.simple);
    expect(back && !back->program->needsDiffuse && count.polished==1 && !count.simple && !count.missed,
           "A polished part stayed simplified after its cube was back");
    // A rig compares both looks and their cost in the same minute. The
    // switch is read where a capture begins.
    expect(LiveSwitch::set("own-material",false),"The game's own material has no switch");
    auto during=run(cubeView.Get());
    capture.nextFrame();
    auto plain=run(cubeView.Get());
    count=capture.takeSubstitutes();
    LiveSwitch::set("own-material",true);
    auto stillPlain=run(cubeView.Get());
    capture.nextFrame();
    auto own=run(cubeView.Get());
    const auto after=capture.takeSubstitutes();
    std::printf("Switch \"own-material\" off: kept %u, tried %u, simplified %u. On again: kept %u, simplified %u.\n",
                count.polished,count.missed,count.simple,after.polished,after.simple);
    expect(during && !during->program->needsDiffuse && plain && plain->program->needsDiffuse && count.polished==1 &&
           count.simple==1 && !count.missed,"The switch did not choose the plain material from the next capture on");
    expect(stillPlain && stillPlain->program->needsDiffuse && own && !own->program->needsDiffuse && after.polished==1 &&
           after.simple==1 && !after.missed,"The switch did not bring the game's own material back");
    auto looped=compile(R"(
        Texture2D<float4> mask:register(t0);
        SamplerState s:register(s0);
        cbuffer lights:register(b0) {uint count;float3 tint[8];}
        float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            float3 sum=0;
            [loop] for(uint i=0;i<count;++i) sum+=tint[i]*mask.SampleLevel(s,uv+i,0).rgb;
            return float4(sum,1);
        })","ps_5_0");
    expect(SUCCEEDED(game.gpu->CreatePixelShader(looped->GetBufferPointer(),looped->GetBufferSize(),nullptr,ps.ReleaseAndGetAddressOf())),"Looped shader");
    capture.program(ps.Get(),looped->GetBufferPointer(),looped->GetBufferSize());
    run(nullptr);run(nullptr);
    capture.takeSubstitutes().causes(causes,sizeof causes);
    std::printf("Two draws of a program with a loop: %s.\n",causes);
    expect(!std::strcmp(causes,"loop 2"),"A program with a loop is not named as the reason");
    std::puts("PASS: solid polished part keeps its shader and compressed cube, and a mask never reads as red.");
}

void transparentPane(const Snapshot& solid,ID3D11Device* rendering=nullptr) {
    // All vertices are outside the desktop projection, above its top
    // plane. A wider headset must still see the correct reflection mip.
    Device game;
    MaterialCapture capture;
    auto code=compile(R"(
        TextureCube<float4> env:register(t13);
        SamplerState cubeSampler:register(s2);
        float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return float4(env.SampleLevel(cubeSampler,float3(uv.x-1.5,0,1),1).rgb,.5);
        })","ps_5_0");
    ComPtr<ID3D11PixelShader> ps;
    expect(SUCCEEDED(game.gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),"Cube shader");
    capture.program(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
    ComPtr<ID3D11SamplerState> sampler;
    expect(SUCCEEDED(game.gpu->CreateSamplerState(&solid.material->samplers[2],&sampler)),"Reflection sampler");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=2;d.ArraySize=6;d.MipLevels=2;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count=1;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.MiscFlags=D3D11_RESOURCE_MISC_TEXTURECUBE;
    UINT red[]={255,255,255,255},cyan=0xffffff00;
    D3D11_SUBRESOURCE_DATA faces[12]{};
    for(UINT i=0;i<12;++i) faces[i]={i==9?&cyan:red,(i%2)?4u:8u,0};
    ComPtr<ID3D11Texture2D> cube;
    ComPtr<ID3D11ShaderResourceView> view;
    expect(SUCCEEDED(game.gpu->CreateTexture2D(&d,faces,&cube)) &&
           SUCCEEDED(game.gpu->CreateShaderResourceView(cube.Get(),nullptr,&view)),"Reflection cube");
    auto* c=game.ctx.Get();
    c->PSSetShader(ps.Get(),nullptr,0);c->PSSetSamplers(2,1,sampler.GetAddressOf());
    c->PSSetShaderResources(13,1,view.GetAddressOf());
    MaterialCapture::Pending pending;
    capture.sample(c,pending,true,true);
    c->ClearState();game.wait();capture.resolve(c);
    auto pane=solid;
    pane.material=capture.take(c,pending,read);
    expect(pane.material && pane.material->program->cubes==(1u<<13) &&
           pane.material->textures[13]->cubeMips==2,"Reflection data missing");
    pane.surfaceOnly=true;pane.overlay=OverlayBlend::Alpha;pane.indices.resize(6);
    for(int i=0;i<4;++i) {
        float y=i<2?1.9f:1.26f;
        std::memcpy(pane.vb.data()+i*pane.stride+sizeof(float),&y,sizeof y);
    }
    const auto clip=ClipSource::perspective(lens,1,n,f);
    SurfaceMesh mesh;mesh.parts={{0,clip}};
    Replay xr({solid});
    auto broken=pane;broken.material=std::make_shared<Material>(*pane.material);
    broken.material->textures[13].reset();
    // Only the last entry has a usable material. It must reach both eyes
    // even if earlier draws took the source path past the old 512 limit.
    std::vector<Snapshot> transparent(SurfaceLimits::draws);
    transparent.front()=broken;
    transparent.back()=pane;
    xr.native.init(xr.gpu.Get(),{solid},mesh,{},true,&transparent,clip);
    std::vector<uint8_t> expected(transparent.size(),0);
    expected.back()=1;
    expect(xr.native.surfaceMask()==expected,"Incorrect surface coverage at the packet limit");
    xr.native.enableSurfaces(true);
    double centres[2]{};
    for(int i=0;i<2;++i) {
        Eye eye;eye.up=1;eye.down=-1;eye.position[0]=i?.032f:-.032f;
        auto* ctx=xr.ctx.Get();
        xr.native.draw(ctx,xr.target.Get(),w,h,eye);
        xr.native.draw(ctx,xr.target.Get(),w,h,eye,false,true,true,false,nullptr,true);
        ctx->CopyResource(xr.stage.Get(),xr.out.Get());
        D3D11_MAPPED_SUBRESOURCE data{};
        expect(SUCCEEDED(ctx->Map(xr.stage.Get(),0,D3D11_MAP_READ,0,&data)),"Read native pane");
        const Pixel* row=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(data.pData)+30*data.RowPitch);
        unsigned count=0;
        for(UINT x=0;x<w;++x) if(!row[x].r && row[x].g>=127 && row[x].g<=128 && row[x].g==row[x].b) {
            ++count;centres[i]+=x;
        }
        ctx->Unmap(xr.stage.Get(),0);
        expect(count==80,"Offscreen glass lost or incorrect mip or blend");
        centres[i]/=count;
    }
    expect(std::abs(centres[0]-centres[1]-8)<.05,"Offscreen pane has wrong stereo disparity");
    screenPane(solid,pane,rendering);
    orderedEmission(solid,pane);
    std::puts("PASS: offscreen glass, original cube mip, alpha, missing-resource fallback and 64 mm eye spacing.");
}
void residentGeometry(const Snapshot& base) {
    Device game;
    Replay xr({base});
    auto original=xr.draw(.032f,false);
    auto immutable=[](Device& device,UINT bind,const void* bytes,UINT length) {
        D3D11_BUFFER_DESC d{};
        d.Usage=D3D11_USAGE_IMMUTABLE;d.ByteWidth=length;d.BindFlags=bind;
        D3D11_SUBRESOURCE_DATA src{};src.pSysMem=bytes;
        ComPtr<ID3D11Buffer> buffer;
        expect(SUCCEEDED(device.gpu->CreateBuffer(&d,&src,&buffer)),"Immutable fixture buffer");
        return buffer;
    };
    auto vb=immutable(game,D3D11_BIND_VERTEX_BUFFER,base.vb.data(),UINT(base.vb.size()));
    auto ib=immutable(game,D3D11_BIND_INDEX_BUFFER,base.indices.data(),UINT(4*base.indices.size()));
    auto privatePage=immutable(xr,D3D11_BIND_VERTEX_BUFFER,base.vb.data(),UINT(base.vb.size()));
    D3D11_BUFFER_DESC v{},i{};
    vb->GetDesc(&v);ib->GetDesc(&i);
    auto ticket=std::make_shared<StreamTicket>();
    ticket->bytes=v.ByteWidth;
    MeshResidency bank;
    auto read=[&](Snapshot& s,UINT count=12) {
        return bank.acquire(s,vb.Get(),v,0,v.ByteWidth,ib.Get(),i,0,4,count);
    };
    auto first=base;
    first.streamedVB=ticket;first.vbBytes=ticket->bytes;
    bank.start(2,true);
    expect(!read(first) && first.meshRange && !first.reuseMesh,"New range required");
    first.meshRange->publish(first,privatePage.Get(),ticket);
    expect(!first.meshRange->ready,"Reused an unfinished import");
    ticket->state=StreamTicket::done;
    auto invalid=first;
    invalid.indices[0]=first.vbBytes/first.stride;
    first.meshRange->publish(invalid,privatePage.Get(),ticket);
    expect(!first.meshRange->ready,"Out-of-bounds indices persisted");
    first.meshRange->publish(first,privatePage.Get(),ticket);
    bank.start(3,true);
    auto fresh=base;
    fresh.vb.clear();fresh.indices.clear();
    v.Usage=D3D11_USAGE_DEFAULT;
    expect(!read(fresh),"Reused a mutable vertex buffer");
    v.Usage=D3D11_USAGE_IMMUTABLE;i.Usage=D3D11_USAGE_DYNAMIC;
    expect(!read(fresh),"Reused a mutable index buffer");
    i.Usage=D3D11_USAGE_IMMUTABLE;
    fresh.instanceStride=12;
    expect(!read(fresh),"Reused instances");
    fresh.instanceStride=0;
    ++fresh.stride;
    expect(!read(fresh),"Reused a different descriptor");
    --fresh.stride;
    expect(!read(fresh,9),"Reused a different index range");
    expect(read(fresh) && fresh.reuseMesh && bank.report.reused==1 &&
           bank.report.saved==v.ByteWidth+i.ByteWidth,"Failed to reuse a private page");
    // Use the same VB/IB range with two different placement slices.
    // Only the mesh may be borrowed. Positions, count and order belong to
    // this draw and a missing placement must drop it, not repeat old rows.
    {
        auto placed=base;
        placed.vb.clear();placed.indices.clear();placed.instanceStride=16;placed.instanceCount=2;
        placed.layout.push_back({"OFFSET",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,1,1});
        auto reuse=[&](Snapshot& s,UINT length){
            return bank.acquire(s,vb.Get(),v,0,length,ib.Get(),i,0,4,12,true);
        };
        placed.splitVertices=true;
        expect(!reuse(placed,v.ByteWidth),"Borrowed a split vertex stream");
        placed.splitVertices=false;placed.singlePlacement=true;
        expect(!reuse(placed,v.ByteWidth),"Borrowed a normalized placement");
        placed.singlePlacement=false;
        expect(!reuse(placed,v.ByteWidth-base.stride),"Borrowed from an incomplete source prefix");
        expect(reuse(placed,v.ByteWidth),"Did not borrow an immutable instanced mesh");
        auto next=placed;next.instanceCount=1;
        const float rows[12]{11,12,13,14,21,22,23,24,31,32,33,34};
        auto source=immutable(game,D3D11_BIND_VERTEX_BUFFER,rows,sizeof rows);
        StagePool pool;
        GeometryPages transfers;
        GeometryPages::Indices jobs;
        std::vector<GeometryPages::Slice> spans(4);
        std::vector<Snapshot> batch{placed,next,placed,placed};
        expect(!transfers.stageInstances(game.ctx.Get(),pool,15,{source.Get(),0,16},spans[0]),"Exceeded placement budget");
        expect(transfers.stageInstances(game.ctx.Get(),pool,1024,{source.Get(),16,32},spans[0]) &&
               transfers.stageInstances(game.ctx.Get(),pool,1024,{source.Get(),0,16},spans[1]),"Stage current instance rows");
        spans[2]=spans[1];
        spans[3]=spans[0];spans[3].at=UINT_MAX;
        game.wait();
        expect(transfers.mapReady(game.ctx.Get()),"Map placement page");
        expect(transfers.resolve(batch,spans,jobs)==2 && batch.size()==2 &&
               !std::memcmp(batch[0].instances.data(),rows+4,32) && !std::memcmp(batch[1].instances.data(),rows,16) &&
               batch[0].borrowed && batch[0].borrowed==batch[1].borrowed &&
               batch[0].triangles()==base.indices && batch[1].triangles()==base.indices &&
               transfers.stats.payload==48 && !transfers.stats.gpuBytes && jobs.jobs.empty(),
               "Stale, incomplete or misaligned instance rows");
        transfers.unmap(game.ctx.Get(),pool);
    }
    // Run well past two old compulsory clears. The range may only be
    // reused for a fresh identity match in every capture.
    for(unsigned seq=4;seq<=128;++seq) {
        bank.start(seq,true);
        auto visible=base;
        visible.vb.clear();visible.indices.clear();
        expect(read(visible) && visible.meshRange==fresh.meshRange &&
               bank.report.reused==1,"Discarded a hot immutable mesh on timer");
    }
    // An unused page still releases its references. A consumer of
    // the original range must be able to finish even after eviction.
    for(unsigned seq=129;seq<=177;++seq) bank.start(seq,true);
    auto expired=base;
    expect(!read(expired) && expired.meshRange && expired.meshRange!=fresh.meshRange,
           "Kept an idle range indefinitely");
    expired.streamedVB=ticket;expired.vbBytes=ticket->bytes;
    expired.meshRange->publish(expired,privatePage.Get(),ticket);
    expect(expired.meshRange->ready,"Failed to repopulate after idle time");
    // Simulate a gap in captures while the consumer still owns the page.
    bank.start(179,true);
    auto gap=base;
    expect(!read(gap),"Retained references across a gap in captures");
    {
        // Turn from a small scene to a large one, then expose a third
        // range. Seed the empty bank first. When both are full, evict
        // the small, less useful page even though it was seeded first.
        bank.clear();
        bank.start(1,true,1);
        auto narrow=base;
        narrow.streamedVB=ticket;narrow.vbBytes=ticket->bytes;
        expect(!read(narrow) && narrow.meshRange,"Missing first seed");
        narrow.meshRange->publish(narrow,privatePage.Get(),ticket);
        std::vector<uint8_t> padded(2u<<20);
        std::copy(base.vb.begin(),base.vb.end(),padded.begin());
        auto large=immutable(game,D3D11_BIND_VERTEX_BUFFER,padded.data(),UINT(padded.size()));
        auto third=immutable(game,D3D11_BIND_VERTEX_BUFFER,padded.data(),UINT(padded.size()));
        D3D11_BUFFER_DESC big{};large->GetDesc(&big);
        auto request=[&](Snapshot& s,ID3D11Buffer* source) {
            return bank.acquire(s,source,big,0,big.ByteWidth,ib.Get(),i,0,4,12);
        };
        auto seed=base;
        seed.streamedVB=ticket;seed.vbBytes=ticket->bytes;
        bank.start(2,true,4);
        expect(!request(seed,large.Get()) && !seed.meshRange,"Seeded before the cooldown");
        bank.start(3,true,5);
        expect(!request(seed,large.Get()) && seed.meshRange,"Failed to open a second page");
        seed.meshRange->publish(seed,privatePage.Get(),ticket);
        for(unsigned seq=4;seq<=12;++seq) {
            bank.start(seq,true,seq+2);
            auto y=base,z=base;
            expect(read(y) && request(z,large.Get()),"A hot range went missing");
        }
        auto entering=base;
        expect(!request(entering,third.Get()) && !entering.meshRange,"Reused a different source");
        bank.start(13,true,15);
        auto x=base,y=base;
        expect(!request(entering,third.Get()) && entering.meshRange &&
               !read(x) && request(y,large.Get()) && y.meshRange==seed.meshRange,
               "Ignored the transfer cost when replacing the colder page");
        bank.start(14,false);
        auto off=base;
        expect(!request(off,large.Get()) && !off.meshRange,"Disabled bank retained a mesh");
    }
    bank.clear();
    first={};invalid={};ticket.reset();vb.Reset();ib.Reset();privatePage.Reset();
    GeometryPages pages;
    GeometryPages::Indices jobs;
    std::vector<Snapshot> current{fresh};
    pages.resolve(current,std::vector<GeometryPages::Slice>(1),jobs);
    expect(current.size()==1 && current.front().indices.empty() && current.front().triangles()==base.indices &&
           current.front().borrowed==fresh.meshRange->topology && jobs.jobs.empty(),
           "Missed or double-rebased resident indices");
    SurfaceMesh mesh;
    mesh.parts={{0,ClipSource::perspective(lens,1,n,f)}};
    xr.native.init(xr.gpu.Get(),current,mesh);
    auto reused=xr.draw(.032f,false);
    expect(xr.native.count()==1 && !std::memcmp(original.data(),reused.data(),original.size()*sizeof(Pixel)),
           "Resident draw changed the visible image");
    std::puts("PASS: immutable ranges, two devices, index bounds, transfer reuse, invalidation and pixel equality.");
}

void actorOrder(const Snapshot& base) {
    auto skin=[&](unsigned slot,float x) {
        auto draw=base;
        draw.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
        draw.animationSlot=slot;
        draw.cb.resize(2048);
        for(unsigned j=0;j<9;++j) {
            float a[12]={1,0,0,x, 0,1,0,float(j*3), 0,0,1,25};
            std::memcpy(draw.cb.data()+16*(19+j*4),a,sizeof a);
        }
        return draw;
    };
    auto a=skin(3,-100),b=skin(9,100);
    PoseGroup pair;
    pair.here.add(3);pair.here.add(9);
    auto baseFeed=std::make_shared<AnimationFeed>();
    baseFeed->scene=1;
    baseFeed->repeated.push_back(pair);
    baseFeed->locate({a,b},1000,nullptr);
    expect(baseFeed->root(3).count==8,"Missing skeletal placement");
    auto shuffled=[&](float x,float y,unsigned expectCount) {
        auto frame=std::make_shared<AnimationFrame>();
        auto one=skin(3,x),two=skin(9,y);
        frame->time=1030;
        expect(frame->place(3,one.cb.data(),UINT(one.cb.size())) &&
               frame->place(9,two.cb.data(),UINT(two.cb.size())),"Pack mob group");
        baseFeed->resolve(*frame);
        expect(frame->count==expectCount && frame->matched==expectCount,"Wrong crowd coverage");
        return frame;
    };
    auto reordered=shuffled(101,-102,2);
    expect(reordered->rows[9].first==0 && reordered->rows[3].first==a.cb.size(),"Identical models exchanged poses");
    shuffled(1500,1490,0);
    shuffled(-100,-98,0);
    shuffled(-95,730,1);
    auto third=std::make_shared<AnimationFeed>();
    third->scene=2;
    pair.before=pair.here;pair.here={};pair.here.add(8);pair.here.add(2);
    third->repeated.push_back(pair);
    third->locate({skin(8,102),skin(2,-97)},1040,baseFeed.get());
    expect(third->toPrevious[2]==3 && third->toPrevious[8]==9 &&
           third->fromPrevious[3]==2 && third->fromPrevious[9]==8,"Crowd swapped on scene adoption");
    auto absent=std::make_shared<AnimationFrame>();
    absent->time=1045;
    expect(absent->place(3,a.cb.data(),UINT(a.cb.size())),"Incomplete group fixture");
    baseFeed->resolve(*absent);
    expect(!absent->count && !absent->rows[3].bytes,"Actor left stale poses");
    auto crossing=std::make_shared<AnimationFeed>();
    crossing->repeated=baseFeed->repeated;
    crossing->locate({skin(3,5),skin(9,-4)},1027,nullptr);
    baseFeed=crossing;
    shuffled(0,1,0);
    std::puts("PASS: reordered mobs, crossings, displacement, disappearance and cross-scene association.");
}

// Validate admission without a device, including the case in which
// the new pose already fills the dynamic constant buffer.
void poseLimits() {
    auto feed=std::make_shared<AnimationFeed>();
    feed->scene=14;
    auto old=std::make_shared<AnimationFrame>();
    auto next=std::make_shared<AnimationFrame>();
    old->scene=next->scene=14;
    old->ordinal=2;next->ordinal=3;
    old->time=72;next->time=88;
    std::array<uint8_t,272> data{};
    data[271]=17;
    expect(old->place(5,data.data(),272) && old->place(6,data.data(),272) &&
           next->place(8,data.data(),272),"Pose limit fixture");
    CameraDelta origin{};
    origin.translation[0]=.5f;
    auto hold=[&] {return PoseContinuity::prepare(*feed,*next,*old,origin,nullptr);};
    expect(!hold(),"Unconfirmed roster admitted poses");
    feed->ready=true;
    expect(!hold(),"Unused rows entered a sparse pose");
    feed->ready=false;
    feed->selected[5]=1;
    feed->ready=true;
    const auto kept=hold();
    expect(kept && kept->bytes()==512 && kept->count()==1,"Bad carry size or count");
    auto read=[&](unsigned slot,unsigned bytes) {
        return PoseContinuity::lookup(*next,origin,kept.get(),14,slot,bytes);
    };
    const auto row=read(5,272);
    expect(row && row.retained && row.time==72 && row.ordinal==2 && row.scene==14 &&
           row.camera->translation[0]==.5f && !read(5,256) && !read(6,272) &&
           !read(0,272) && !read(AnimationFrame::maxSlots+1,272),"Bad sparse pose identity");
    expect(row.slice->valid(next->data.size()+kept->bytes(),272) &&
           PoseContinuity::bytes(*next,kept.get(),row,5)[271]==17,
           "Incorrect sparse upload");
    next->time=60;
    expect(!hold(),"Admitted backwards time");
    next->time=88;next->scene=16;
    expect(!hold(),"Crossed a scene gap");
    next->scene=14;next->ordinal=2;
    expect(!hold(),"Repeated an old update");
    next->ordinal=3;
    next->data.resize(AnimationFrame::maxBytes-256);
    expect(!hold(),"Exceeded the upload budget");
    next->data.resize(AnimationFrame::maxBytes-512);
    expect(hold()!=nullptr,"Exact fit did not use the available space");
    // Two selected pieces of the same actor need two rows. At the
    // boundary even a single valid row must not advance in isolation.
    feed->selected[6]=1;
    feed->cohort[5]=feed->cohort[6]=5;
    feed->pieces.emplace_back();
    expect(!hold(),"A full packet left half of the actor ahead");
    next->data.resize(AnimationFrame::maxBytes-1024);
    const auto full=hold();
    expect(full && full->count()==2 && full->bytes()==1024,"Complete group failed exact fit");
    feed->selected[6]=0;feed->cohort[5]=feed->cohort[6]=0;feed->pieces.clear();
    ++old->rows[5].first;
    expect(!hold(),"Retained an invalid prior range");
    auto sparse=std::make_shared<AnimationFrame>();
    auto a=data,b=data;b[0]=11;
    expect(sparse->place(40,a.data(),272,a.data(),272) && sparse->place(1,a.data(),272,a.data(),272) &&
           sparse->place(3,b.data(),272,b.data(),272),"Sparse repack setup");
    sparse->rows[1]={};--sparse->count;
    sparse->repack();
    expect(sparse->data.size()==1024 && sparse->rows[40].first==0 && sparse->rows[3].first==512 &&
           sparse->data[512]==11 && sparse->vertices.size()==544 && sparse->rows[3].vertexOffset==272 &&
           sparse->vertices[272]==11,"Repacking reordered ranges or corrupted the surviving pose");
    std::puts("PASS: same-scene animation admission, alignment, slot identity and upload limit.");
}

// Real ranged constant buffers, two consecutive skinned draws and two
// eyes. When a pose contains only one binding the other must neither jump
// to the base animation nor inherit the newer binding's camera.
void sparseUpdates(const Snapshot& base) {
    good_render::Camera camera{};
    camera.front[2]=1;camera.up[1]=1;camera.aspect=float(w)/h;camera.fov=2*std::atan(lens.tanY);
    WalkAvatar feet{{0,0,2},true};
    auto constants=[&](float x) {
        DirectX::XMFLOAT4X4 result;
        DirectX::XMStoreFloat4x4(&result,DirectX::XMMatrixTranslation(x,0,0)*
            DirectX::XMMatrixPerspectiveFovLH(camera.fov,camera.aspect,n,f));
        return result;
    };
    auto panel=[&](unsigned slot,float x) {
        auto actor=base;
        actor.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
        actor.indices.resize(6);
        actor.animationSlot=slot;
        const auto m=constants(x);
        assign(actor.cb,&m,sizeof m);
        return actor;
    };
    std::vector<Snapshot> actors{panel(2,-1.2f),panel(5,1.2f)};
    const auto source=ClipSource::perspective(lens,1,n,f);
    SurfaceMesh mesh;
    mesh.parts={{0,source},{1,source}};
    auto feed=std::make_shared<AnimationFeed>();
    feed->scene=7;
    feed->select(actors,mesh,{});
    Replay xr({base});
    auto start=[&] {
        xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
        expect(xr.native.count()==2,"Missing sparse animation fixture");
    };
    start();
    auto update=[&](const std::shared_ptr<AnimationFeed>& stream,unsigned ordinal,uint64_t t,
                    float origin,unsigned left,float x,unsigned right,float y) {
        auto frame=std::make_shared<AnimationFrame>();
        frame->time=t;frame->ordinal=ordinal;
        frame->camera=camera;frame->camera.position[0]=origin;
        frame->player=feet;
        const auto a=constants(x-origin),b=constants(y-origin);
        if(left) expect(frame->place(left,&a,sizeof a),"Left actor update");
        if(right) expect(frame->place(right,&b,sizeof b),"Right actor update");
        stream->publish(frame);
        xr.native.animate(xr.ctx.Get(),camera,feet,1000,t+6);
    };
    auto check=[&](float a,float b,bool animate=true) {
        for(float offset:{-.032f,.032f}) {
            auto image=xr.draw(offset,false,nullptr,animate);
            for(unsigned i=0;i<2;++i) {
                double sum=0;
                unsigned count=0;
                for(unsigned p=i*w/2;p<(i+1)*w/2;++p)
                    if(image[w*(h/2)+p].g>170) {sum+=p+.5;++count;}
                const double wanted=w*.5+(double(i?b:a)-offset)*w*.25;
                if(count!=80 || std::abs(sum/count-wanted)>.05) {
                    std::printf("Actor %u, expected %.2f, got %.2f, coverage %u\n",i,wanted,count?sum/count:0,count);
                    throw std::runtime_error("A partial update rewound a draw or used the wrong camera");
                }
            }
        }
    };
    check(-1.2f,1.2f);
    update(feed,2,1016,.16f,2,-.96f,5,.88f);
    check(-.96f,.88f);
    update(feed,3,1032,-.24f,2,-.80f,0,0);
    check(-.80f,.88f);
    expect(xr.native.poseTravel().continued==1,"Missing sparse update counter");
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,1045);
    expect(!xr.native.poseTravel().continued,"Counted the same sparse pose twice");
    check(-.80f,.88f);
    update(feed,4,1048,.08f,2,-.64f,0,0);
    check(-.64f,.88f);
    update(feed,5,1064,-.08f,0,0,5,.72f);
    check(-.64f,.72f);
    // While the successor is being prepared only the second draw is
    // linked. Old constants must never create a draw in the successor.
    auto next=std::make_shared<AnimationFeed>();
    next->scene=8;next->prior=feed;next->link(12,5);next->link(14,2);
    update(next,2,1080,.32f,0,0,12,.56f);
    check(-.64f,.56f);
    update(next,3,1096,-.08f,14,-.88f,0,0);
    check(-.88f,.56f);
    check(-1.2f,1.2f,false);
    // Both updates above belong to the incoming scene. Its first
    // presentation must keep their own timestamps, rebased to the new
    // camera. The first scene's slot numbers have no meaning here.
    NativeStereo prior=std::move(xr.native);
    actors={panel(14,-1.2f),panel(12,1.2f)};
    next->select(actors,mesh,{});
    feed=next;
    start();
    xr.native.inheritAnimation(prior);
    auto newCamera=camera;
    newCamera.position[0]=.16f;
    xr.native.animate(xr.ctx.Get(),newCamera,feet,1070,1140);
    check(-1.04f,.40f);
    check(-1.2f,1.2f,false);
    // Repeat with a later start. The earlier actor pose predates this
    // scene, so its rest position must win even though the slots match.
    start();
    xr.native.inheritAnimation(prior);
    xr.native.animate(xr.ctx.Get(),newCamera,feet,1088,1140);
    check(-1.04f,1.2f);
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,0);
    check(-1.2f,1.2f);
    feed=std::make_shared<AnimationFeed>();
    actors={panel(2,-1.2f),panel(5,1.2f)};
    feed->scene=7;feed->select(actors,mesh,{});
    start();
    update(feed,2,1096,-.16f,0,0,5,.80f);
    check(-1.2f,.80f);
    std::puts("PASS: sparse pose order, alternating cameras, successor, reference, pause and scene reset.");
}

#include "PoseRecoveryTests.inl"
#include "ParticleTests.inl"

// One character rendered with two update mechanisms. Compare the actual
// eye buffers against complete, independently rebuilt scenes. Include a
// third draw so a stale vertex binding can also fail the comparison.
void streamedActor(const Snapshot& base,ID3D11Device* device=nullptr,UINT requestedEdge=0) {
    good_render::Camera camera{};
    camera.front[2]=1;camera.up[1]=1;camera.aspect=float(w)/h;camera.fov=2*std::atan(lens.tanY);
    WalkAvatar feet{{0,0,2},true};
    const auto source=ClipSource::perspective(lens,1,n,f);
    auto material=std::make_shared<Material>(*base.material);
    material->textures[0]=material->textures[3];
    auto panel=[&](unsigned slot,float x,float origin) {
        auto d=base;
        d.material=material;d.animationSlot=slot;
        d.indices.resize(6);d.vb.resize(4*d.stride);
        const bool stream=slot==3;
        d.transientGeometry=stream;
        if(stream) for(unsigned i=0;i<4;++i) {
            auto* ptr=d.vb.data()+i*d.stride;
            float v;
            std::memcpy(&v,ptr,4);v+=x;std::memcpy(ptr,&v,4);
        }
        DirectX::XMFLOAT4X4 matrix;
        DirectX::XMStoreFloat4x4(&matrix,DirectX::XMMatrixTranslation((stream?0:x)-origin,0,0)*
            DirectX::XMMatrixPerspectiveFovLH(camera.fov,camera.aspect,n,f));
        assign(d.cb,&matrix,sizeof matrix);
        if(slot==2) {
            d.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
            d.cb.resize(512);
            const float joint[]={1,0,0,0,0,1,0,0,0,0,1,2};
            std::memcpy(d.cb.data()+19*16,joint,sizeof joint);
        }
        return d;
    };
    auto scene=[&](float dx) {
        return std::vector<Snapshot>{panel(2,-.8f+dx,0),panel(3,.56f+dx,0),panel(0,1.60f,0)};
    };
    auto actors=scene(0);
    SurfaceMesh mesh;
    mesh.parts={{0,source},{1,source},{2,source}};
    const auto& part=actors[1];
    PlayerGeometry::Inputs inputs;
    inputs.add({3,reinterpret_cast<const uint8_t*>(part.indices.data()),part.vb.data(),
        UINT(part.indices.size()*4),4,UINT(part.vb.size())});
    auto feed=std::make_shared<AnimationFeed>();
    // Equal-looking private images can originate from different game
    // views. A missing input, a foreign view or a nonlocal vertex
    // must not link the meshes, even if the images share storage.
    for(unsigned test=0;test<6;++test) {
        auto invalid=std::make_shared<AnimationFeed>();
        invalid->scene=7;invalid->reference=source;invalid->streamed[3]=1;
        invalid->sourceImage[2]=1;
        invalid->sourceImage[3]=test==0?2:test==1?0:1;
        auto probe=actors;
        auto& piece=probe[1];
        if(test==2) piece.indices[0]=UINT_MAX;
        if(test==3) {
            const float bad=std::numeric_limits<float>::quiet_NaN();
            std::memcpy(piece.vb.data(),&bad,sizeof bad);
        }
        if(test==4) for(auto& id:piece.indices) ++id;
        PlayerGeometry::Inputs streams;
        if(test!=5) streams.add({3,reinterpret_cast<const uint8_t*>(piece.indices.data()),piece.vb.data(),
            UINT(piece.indices.size()*4),4,UINT(piece.vb.size())});
        invalid->prioritize(probe,camera,feet,streams);
        expect(!probe[1].animatedVertices && invalid->pieces.empty() &&
               !invalid->cohort[2] && !invalid->cohort[3],"Unsafe streamed geometry association");
    }
    feed->scene=7;feed->reference=source;feed->streamed[3]=1;
    feed->sourceImage[2]=feed->sourceImage[3]=1;
    feed->prioritize(actors,camera,feet,inputs);
    feed->select(actors,mesh,{});
    expect(feed->selected[2] && feed->selected[3] && feed->cohort[2] &&
           feed->cohort[2]==feed->cohort[3] && feed->pieces.size()==1,"Unverified player group");
    // Rebuild the reference on the same device. A graphics card and WARP
    // can place the corner of one identical triangle a pixel apart.
    Replay xr({base},device),oracle({base},device);
    xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
    expect(xr.native.count()==3,"Missing actor draws");
    PlayerPresentation monitor;
    scenery::PlayerEvidence evidence{};
    uint64_t now=1000;
    const auto compare=[&](float dx,bool animate=true,float yaw=0) {
        auto reference=scene(dx);
        oracle.native.init(oracle.gpu.Get(),reference,mesh);
        for(float eye:{-.032f,.032f}) {
            auto truth=oracle.draw(eye,false,nullptr,false,yaw);
            auto observed=xr.draw(eye,false,nullptr,animate,yaw);
            if(animate) monitor.submit(eye>0,xr.native.submission().player,1000,now,evidence);
            unsigned changed=0,green=0;
            for(size_t i=0;i<truth.size();++i) {
                changed+=std::memcmp(&truth[i],&observed[i],sizeof(Pixel))!=0;
                green+=truth[i].g>170;
            }
            if(green<15000 || changed) {
                std::printf("Actor dx %.2f eye %.3f coverage %u changed %u\n",dx,eye,green,changed);
                throw std::runtime_error("Streamed actor diverged from the full scene");
            }
        }
    };
    auto update=[&](const std::shared_ptr<AnimationFeed>& channel,unsigned ordinal,uint64_t t,
                    float dx,float origin,bool body,bool piece) {
        auto packet=std::make_shared<AnimationFrame>();
        packet->time=t;packet->ordinal=ordinal;packet->player=feet;
        packet->player.position[0]+=dx;
        packet->camera=camera;packet->camera.position[0]=origin;
        auto a=panel(2,-.8f+dx,origin),b=panel(3,.56f+dx,origin);
        if(body) expect(packet->place(2,a.cb.data(),UINT(a.cb.size())),"Actor constants");
        if(piece) expect(packet->place(3,b.cb.data(),UINT(b.cb.size()),b.vb.data(),UINT(b.vb.size())),
                         "Actor vertices");
        expect(packet->place(25,base.cb.data(),UINT(base.cb.size())),"Independent update");
        channel->publish(packet);
        now=t+1;
        xr.native.animate(xr.ctx.Get(),camera,feet,1000,now);
    };
    compare(0);
    update(feed,2,1016,.16f,.08f,true,true);
    compare(.16f);
    update(feed,3,1032,-.16f,-.24f,true,false);
    compare(.16f);
    update(feed,4,1048,.24f,.16f,false,true);
    compare(.16f);
    update(feed,5,1064,-.24f,-.08f,true,true);
    compare(-.24f);
    compare(0,false);
    auto next=std::make_shared<AnimationFeed>();
    next->scene=8;next->prior=feed;next->link(2,2);
    update(next,2,1080,.08f,.16f,true,false);
    compare(-.24f);
    next->link(3,3);
    update(next,3,1096,.24f,-.16f,true,true);
    compare(.24f);
    if(evidence.pairs!=7 || evidence.joined!=7 || evidence.parts!=14 || evidence.streamed!=7 ||
       evidence.animated!=12 || evidence.retained!=6 || evidence.changed!=4 || evidence.reversed ||
       evidence.mixed || evidence.unequal) {
        std::printf("Actor pairs %u joined %u parts %u streamed %u animated %u retained %u changes %u errors %u/%u/%u\n",
                    evidence.pairs,evidence.joined,evidence.parts,evidence.streamed,evidence.animated,
                    evidence.retained,evidence.changed,evidence.reversed,evidence.mixed,evidence.unequal);
        throw std::runtime_error("Unreliable player timing evidence");
    }
    PlayerSubmission a,b;
    a.note(1,false,1040,false);a.note(1,true,1040,false);
    b.note(1,false,1040,false);b.note(1,true,0,false);
    monitor.submit(0,a,1000,1130,evidence);monitor.submit(1,b,1000,1130,evidence);
    monitor.submit(0,a,1000,1140,evidence);monitor.submit(1,a,1000,1140,evidence);
    expect(evidence.mixed==1 && evidence.unequal==1 && evidence.reversed==1,"Missed split or reversed pose");
    std::puts("PASS: player pose, streamed attachment, rebind, sparse ticks and scene handoff match both reference eyes.");
    // Reuse the verified scene for one 120 ms admission interval.
    // Walk and yaw together. At two steps one attachment is absent.
    // Both eyes must match a full rebuild at the last coherent pose
    // viewed through the *current* head orientation.
    feed=std::make_shared<AnimationFeed>();
    feed->scene=9;feed->reference=source;feed->streamed[3]=1;
    feed->sourceImage[2]=feed->sourceImage[3]=1;
    feed->prioritize(actors,camera,feet,inputs);
    feed->select(actors,mesh,{});
    xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
    monitor={};evidence={};
    float target=0;
    for(unsigned step=1;step<=10;++step) {
        const float dx=(int(step)-5)*.048f;
        const bool missing=step==4 || step==8;
        if(!missing) target=dx;
        update(feed,step+1,1000+11*step,dx,(int(step)-6)*.032f,true,!missing);
        compare(target,true,.15f*std::sin(.67f*step));
    }
    expect(evidence.changed==8 && !evidence.mixed && !evidence.unequal && evidence.retained==4,
           "Head rotation changed player pose continuity");
    std::puts("PASS: ten walking stereo pairs with yaw reversals and two missing attachment samples.");
    poseRecovery(xr,camera,target);
    // An intervening update can arrive between the last complete body
    // and the headset poll. A late frame's bystanders cannot consume
    // the only presentation slot for a verified local pose.
    feed->origin=1000;
    const float rescuedDx=.176f;
    auto joined=std::make_shared<AnimationFrame>();
    joined->time=1115;joined->ordinal=12;joined->scene=feed->scene;
    joined->player=feet;joined->camera=camera;joined->registered=true;
    auto moving=panel(2,-.8f+rescuedDx,0),cloth=panel(3,.56f+rescuedDx,0);
    expect(joined->place(2,moving.cb.data(),UINT(moving.cb.size())) &&
           joined->place(3,cloth.cb.data(),UINT(cloth.cb.size()),cloth.vb.data(),UINT(cloth.vb.size())),
           "Complete player packet");
    feed->accept(joined);
    auto crowd=std::make_shared<AnimationFrame>();
    crowd->time=1119;crowd->ordinal=13;crowd->scene=feed->scene;
    crowd->player=feet;crowd->camera=camera;crowd->registered=true;
    expect(crowd->place(25,base.cb.data(),UINT(base.cb.size())),"Bystander update");
    feed->accept(crowd);
    now=1180;
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,now);
    expect(xr.native.poseTravel().rescued==1,"Complete body evicted before display");
    compare(rescuedDx,true,.06f);
    now=1190;
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,now);
    expect(!xr.native.poseTravel().rescued,"Replayed an old player update twice");
    compare(rescuedDx,true,-.06f);
    std::puts("PASS: complete pose survived a newer bystander sample without rewind.");
    // Simulate a terrain update taking 320 ms to reach the eyes. Only
    // independently registered, complete bodies cross the second interval.
    const auto deliver=[&](unsigned serial,uint64_t t,float dx,unsigned reject=0,unsigned delay=80) {
        auto packet=std::make_shared<AnimationFrame>();
        packet->time=t;packet->ordinal=serial;packet->scene=feed->scene+1;
        packet->camera=camera;packet->player=feet;packet->player.position[0]+=dx;
        packet->registered=reject!=1;
        packet->fromPrevious[2]=5;packet->fromPrevious[3]=reject==2?0:6;
        if(reject==3)packet->player.position[0]+=7.f;
        if(reject==4)packet->camera.aspect*=.97f;
        auto a=panel(2,-.8f+dx,0),b=panel(3,.56f+dx,0);
        expect(packet->place(5,a.cb.data(),UINT(a.cb.size())) &&
               packet->place(6,b.cb.data(),UINT(b.cb.size()),b.vb.data(),UINT(b.vb.size())),
               "Slow terrain packet");
        feed->accept(packet);
        now=t+delay;
        xr.native.animate(xr.ctx.Get(),camera,feet,1000,now);
    };
    float lastDx=rescuedDx;
    const auto prior=evidence.changed;
    for(unsigned trial=0;trial<8;++trial) {
        const unsigned reject=trial%2==0?0u:trial/2+1;
        const float dx=(int(trial)-5)*.04f;
        deliver(20+trial,1140+trial*14,dx,reject);
        expect(xr.native.poseTravel().bridged==unsigned(!reject),"Unsafe or missed pose on older mesh");
        if(!reject)lastDx=dx;
        compare(lastDx,true,trial%2?.06f:-.06f);
    }
    deliver(28,1240,.184f);
    expect(xr.native.poseTravel().bridged==1,"Dropped complete pose at mesh lifetime boundary");
    compare(.184f,true,.04f);
    deliver(29,1241,-.18f);
    expect(!xr.native.poseTravel().bridged,"Stretched mesh validity beyond the second interval");
    compare(.184f,true,-.04f);
    expect(evidence.changed-prior==5 && !evidence.reversed && !evidence.mixed && !evidence.unequal,
           "Mixed, lost or reversed verified late poses");
    std::puts("PASS: five independent complete poses on 220-320 ms terrain matched full rebuilds in stereo.");
    // An eye pair can land just after a deadline. Show a more recent,
    // complete character only on the first poll across that boundary.
    // A previous poll that already missed its chance closes the window.
    for(unsigned check=0;check<8;++check) {
        feed=std::make_shared<AnimationFeed>();
        feed->scene=20+check;feed->reference=source;feed->streamed[3]=1;feed->origin=1000;
        feed->sourceImage[2]=feed->sourceImage[3]=1;
        feed->prioritize(actors,camera,feet,inputs);
        feed->select(actors,mesh,{});
        xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
        monitor={};evidence={};
        if(check!=5)xr.native.animate(xr.ctx.Get(),camera,feet,1000,check==4?1152:1075);
        const auto delay=check==0?125u:check==1?160u:check==2?161u:155u;
        const auto sample=check==7?1100ull:1031ull;
        // Cases 3 and 6 are missing a verified camera or streamed part.
        deliver(2,sample,.166f,check==3?1:check==6?2:0,delay);
        const bool accepted=check<2;
        expect(xr.native.poseTravel().lastChance==unsigned(accepted),"Late pose accounting");
        compare(accepted?.166f:0.f,true,-.05f);
        expect(evidence.animated==(accepted?2u:0u) && !evidence.mixed && !evidence.unequal,
               "Late sample bypassed the deadline or player group");
    }
    std::puts("PASS: first eligible late player poll matched both rebuilt eyes. Six invalid deliveries kept the base.");

    // Readback can complete after the last poll, and the first display of
    // a new scene can be the first opportunity to show its own actor.
    // Compare actual pixels in each eye against a complete rebuild.
    auto roster=[&](unsigned id) {
        auto channel=std::make_shared<AnimationFeed>();
        channel->scene=id;channel->origin=1000;channel->reference=source;channel->streamed[3]=1;
        channel->sourceImage[2]=channel->sourceImage[3]=1;
        channel->prioritize(actors,camera,feet,inputs);
        channel->select(actors,mesh,{});
        return channel;
    };
    for(unsigned check=0;check<21;++check) {
        auto outgoing=roster(40);
        feed=roster(41);
        monitor={};evidence={};
        if(check<2) {
            xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,outgoing);
            xr.native.animate(xr.ctx.Get(),camera,feet,950,1180);
            NativeStereo previous=std::move(xr.native);
            if(!check)feed->prior=outgoing;
            xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
            xr.native.inheritAnimation(previous);
        } else {
            xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
            xr.native.animate(xr.ctx.Get(),camera,feet,1000,check==2?1325:1492);
        }
        auto sample=std::make_shared<AnimationFrame>();
        sample->time=check<2?1094:check==2?1241:check==5?1361:1360;
        sample->offeredAt=check<2?1210:check==2?1379:check==4?1491:check==11?1521:1510;
        if(check>=15) {
            sample->offeredAt=1492;
            if(check!=19)sample->capture=AnimationFrame::Capture::Update;
        }
        sample->scene=feed->scene;sample->ordinal=2;sample->camera=camera;sample->player=feet;
        sample->player.position[0]+=.166f;
        sample->compact=check!=13;sample->conflict=check==7;sample->registered=check!=8;
        if(check==9)sample->camera.fov+=.1f;
        if(check==10 || check==20)sample->player.position[0]+=7;
        if(check==14)feed->origin=999;
        auto torso=panel(2,-.8f+.166f,0),fabric=panel(3,.56f+.166f,0);
        expect(sample->place(2,torso.cb.data(),UINT(torso.cb.size())),"Compact torso");
        if(check!=12)expect(sample->place(3,fabric.cb.data(),UINT(fabric.cb.size()),fabric.vb.data(),UINT(fabric.vb.size())),
                            "Compact clothing");
        feed->accept(sample);
        if(check==17) {
            // Reject this packet once, then retry within its age limit.
            // A second look cannot acquire a new first-poll exemption.
            auto wrong=camera;wrong.fov+=.1f;
            xr.native.animate(xr.ctx.Get(),wrong,feet,1000,1492);
        }
        if(check==7 || check==8 || check==12)
            expect(!std::atomic_load(&feed->latest) && !std::atomic_load(&feed->completePlayer),"Partial compact capture displaced normal updates");
        now=check<2?1250:check==2?1397:check==16?1492:(check==6 || check==18)?1521:1520;
        xr.native.animate(xr.ctx.Get(),camera,feet,1000,now);
        const bool tied=check==15 || check==16;
        const bool allowed=!check || check==2 || check==3 || check==13 || tied;
        const auto& travel=xr.native.poseTravel();
        expect(travel.lastChance==unsigned(allowed) && travel.compact==unsigned(allowed && sample->compact) &&
               travel.ownSpan==unsigned(allowed && check>=2) && travel.afterRead==unsigned(check==3 || check==13 || tied) &&
               travel.clockTie==unsigned(tied),
               "Wrong actor recovery on handoff or late readback");
        compare(allowed?.166f:0.f,true,check%2?.05f:-.056f);
        expect(evidence.animated==(allowed?2u:0u) && !evidence.reversed && !evidence.unequal && !evidence.mixed,
               "Recovery split or rewound an actor");
        xr.native.animate(xr.ctx.Get(),camera,feet,1000,now+1);
        expect(!xr.native.poseTravel().lastChance,"Recovery refreshed a pose twice");
    }
    std::puts("PASS: late actor handoffs, bounded scene and readback times, coherent stereo endpoints.");

    // The slow scene is still being prepared. Verify both eye images
    // against an independent rebuild, including broken correspondences.
    using CaptureKind=AnimationFrame::Capture;
    auto livePacket=[&](CaptureKind kind,uint64_t time) {
        auto sample=std::make_shared<AnimationFrame>();
        sample->time=time;sample->offeredAt=time+62;
        sample->scene=kind==CaptureKind::Boundary?40:41;
        sample->ordinal=2;sample->camera=camera;sample->player=feet;
        sample->player.position[0]+=.166f;
        sample->capture=kind;sample->registered=true;
        sample->liveOrigin=1000;
        sample->fromPrevious[2]=2;sample->fromPrevious[3]=3;
        auto torso=panel(2,-.8f+.166f,0),fabric=panel(3,.56f+.166f,0);
        expect(sample->place(2,torso.cb.data(),UINT(torso.cb.size())),"Live torso");
        expect(sample->place(3,fabric.cb.data(),UINT(fabric.cb.size()),fabric.vb.data(),UINT(fabric.vb.size())),
               "Live attachment");
        return sample;
    };
    for(unsigned check=0;check<17;++check) {
        feed=roster(40);
        monitor={};evidence={};
        xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
        const auto kind=check==1?CaptureKind::Boundary:check==2?CaptureKind::Update:
                        check==3?CaptureKind::Base:CaptureKind::Early;
        auto sample=livePacket(kind,check==4?2001:check==5?2000:1650);
        now=sample->time+78;
        if(check==6)sample->fromPrevious[3]=0;
        if(check==7)sample->fromPrevious[2]=0;
        if(check==8)sample->scene+=1;
        if(check==9)sample->liveOrigin=999;
        if(check==10)sample->registered=false;
        if(check==11)sample->conflict=true;
        if(check==12)sample->offeredAt=sample->time-1;
        if(check==13)sample->player.position[0]+=7;
        if(check==14)sample->camera.fov+=.01f;
        if(check==15)now=sample->time+161;
        if(check==16)sample->rows[3].vertexBytes-=4;
        feed->accept(sample);
        xr.native.animate(xr.ctx.Get(),camera,feet,1000,now);
        const bool allowed=check<3 || check==5;
        compare(allowed?.166f:0.f,true,check%2?.036f:-.056f);
        expect(evidence.animated==(allowed?2u:0u) && !evidence.reversed && !evidence.mixed && !evidence.unequal,
               "Live pose was incomplete or used the wrong scene");
    }
    // Nothing from the preceding scene is visible in this table until
    // the actual new body and all links have been checked. A revoked
    // attachment invalidates both the saved pose and an inherited one.
    for(unsigned check=0;check<7;++check) {
        auto outgoing=roster(40);
        auto sample=livePacket(CaptureKind::Early,1650);
        outgoing->accept(sample);
        xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,outgoing);
        xr.native.animate(xr.ctx.Get(),camera,feet,1000,1720);
        NativeStereo previous=std::move(xr.native);
        feed=roster(41);
        feed->ready.store(false);feed->prior=outgoing;feed->origin=1500;
        feed->link(2,2);feed->link(3,3);
        if(check==2)feed->unlink(3);
        if(check==3)feed->unlink(2);
        if(check==4)feed->origin=1651;
        if(check==5)feed->prior.reset();
        if(check==6)feed->toPrevious[3]=0;
        feed->standby=sample;
        feed->select(actors,mesh,{});
        const bool confirmed=check<2;
        // His parts alone are no pose of the crowd.
        expect(!feed->standby && !std::atomic_load(&feed->latest) &&
               bool(std::atomic_load(&feed->completePlayer))==confirmed,
               "New roster reused a revoked or unverified pose");
        monitor={};evidence={};now=1730;
        xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
        if(check!=1)xr.native.inheritAnimation(previous);
        xr.native.animate(xr.ctx.Get(),camera,feet,feed->origin,now);
        compare(confirmed?.166f:0.f,true,-.054f);
        expect(evidence.animated==(confirmed?2u:0u) && !evidence.mixed && !evidence.unequal,
               "A revoked player link crossed a scene transition");
    }
    std::puts("PASS: independent poses through slow scene transfers and revoked body links in both eyes.");

    // The desktop and headset now have different aspect ratios. Put
    // solid geometry behind the original actor instead of clear depth.
    auto wall=panel(0,0,0);
    for(unsigned i=0;i<4;++i) {
        float pos[]={i%2?10.f:-10.f,i/2?-8.f:8.f,4.f};
        std::memcpy(wall.vb.data()+i*wall.stride,pos,sizeof pos);
    }
    actors.push_back(wall);
    mesh.parts.push_back({3,source});
    // Exercise pose ownership independently, and again with the full
    // contour path. With contours active a confirmed desktop silhouette
    // must stay out even with the pose labels deliberately withheld.
    const bool contours=switches::cleanEdges.on();
    for(bool marked:{false,true}) for(bool circle:{false,true}) {
        if(marked && !contours) continue;
        expect(LiveSwitch::set("clean-edges",marked),"Missing edge control");
        std::printf("Pose ownership, edges %s.\n",marked?"on":"off");
        feed=std::make_shared<AnimationFeed>();
        feed->scene=(marked?12:10)+unsigned(circle);feed->reference=source;feed->streamed[3]=1;
        feed->sourceImage[2]=feed->sourceImage[3]=1;
        feed->prioritize(actors,camera,feet,inputs);
        feed->select(actors,mesh,{});
        xr.native.init(xr.gpu.Get(),actors,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
        expect(!xr.native.poseCoverage().depth,"Reused a tagged surface across scenes");
        poseScreen(xr,camera,device!=nullptr,actors,*feed,feet,requestedEdge,circle);
    }
}

// Draw the real thing between two poses. The picture has to sit between
// them, end exactly on the newer one, and follow the seat when it is the
// player's own part. 20 pixels are .16 m at this depth.
void betweenPoses(const Snapshot& base) {
    auto actor=base;
    actor.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
    actor.animationSlot=3;
    actor.cb.resize(512);
    SurfaceMesh mesh;
    mesh.parts={{0,ClipSource::perspective(lens,1,n,f)}};
    auto feed=std::make_shared<AnimationFeed>();
    feed->reference=mesh.parts[0].source;
    feed->select({actor},mesh,{});
    feed->cohort[3]=1;
    Replay xr({base});
    xr.native.init(xr.gpu.Get(),{actor},mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
    const auto center=centre(xr.draw(0,false),true);
    good_render::Camera camera{};
    camera.front[2]=1;camera.up[1]=1;camera.aspect=float(w)/h;camera.fov=2*std::atan(lens.tanY);
    auto update=[&](float x,unsigned ordinal,uint64_t time,float orbit) {
        auto pose=std::make_shared<AnimationFrame>();
        pose->time=time;pose->clock=double(time);pose->ordinal=ordinal;
        pose->player={{x,0,2},true};pose->camera=camera;pose->camera.position[0]=orbit;
        auto constants=actor.cb;
        const auto projection=DirectX::XMMatrixPerspectiveFovLH(camera.fov,camera.aspect,n,f);
        DirectX::XMFLOAT4X4 moved;
        DirectX::XMStoreFloat4x4(&moved,DirectX::XMMatrixTranslation(x-orbit,0,0)*projection);
        std::memcpy(constants.data(),&moved,sizeof moved);
        expect(pose->place(3,constants.data(),UINT(constants.size())),"Pack a moving pose");
        std::atomic_store(&feed->latest,std::shared_ptr<const AnimationFrame>(pose));
    };
    const WalkAvatar start{{0,0,2},true};
    auto at=[&] {return centre(xr.draw(0,false,nullptr,true),true)-center;};
    update(0,1,1010,.3f);
    xr.native.animate(xr.ctx.Get(),camera,start,1000,1020,1020);
    expect(std::abs(at())<.05,"First pose moved");
    update(.16f,2,1050,-.2f);
    xr.native.animate(xr.ctx.Get(),camera,start,1000,1060,1060);
    const float span=xr.native.poseMotion().span;
    expect(xr.native.poseMotion().blended==1 && span>10 && span<100 && std::abs(at())<.05,"Did not start from the shown pose");
    xr.native.animate(xr.ctx.Get(),camera,start,1000,1070,1060+span/2);
    expect(std::abs(at()-10)<.05,"Not halfway between the two poses");
    // The seat of this pair is 8 cm further than the shown body.
    const WalkAvatar seat{{.16f,0,2},true};
    xr.native.animate(xr.ctx.Get(),camera,start,1000,1070,1060+span/2,&seat);
    expect(std::abs(at()-20)<.05,"The player's body left the seat");
    // Switched off halfway. The captured pose has to come back at once.
    xr.native.animate(xr.ctx.Get(),camera,start,1000,1072,0,&seat);
    expect(std::abs(at()-20)<.05 && !xr.native.poseMotion().blended && !xr.native.poseMotion().seated,"Half a pose stayed with the setting off");
    xr.native.animate(xr.ctx.Get(),camera,start,1000,1115,1061+span);
    expect(std::abs(at()-20)<.05,"Did not finish on the captured pose");
    xr.native.animate(xr.ctx.Get(),camera,start,1000,1116,1200,&seat);
    expect(std::abs(at()-20)<.05,"A resting body was displaced");
    expect(std::abs(centre(xr.draw(0,false),true)-center)<.05,"Blending changed the reference scene");
    std::puts("PASS: rendered pose between two samples, exact end, player on the seat, original reference.");
}

// The body has a pose of its own. The sword has not and is still drawn
// from the complete scene. Both have to arrive at the seat in both eyes,
// and nothing may stay behind. A bystander's equal sword does not move.
void ridingParts(const Snapshot& base) {
    for(bool posed:{true,false}) for(bool overlay:{false,true}) {
        auto body=base,sword=base;
        body.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
        body.animationSlot=3;body.cb.resize(512);
        if(overlay) sword.overlay=OverlayBlend::Add;
        SurfaceMesh mesh;
        const auto source=ClipSource::perspective(lens,1,n,f);
        mesh.parts={{0,source}};
        good_render::Camera camera{};
        camera.front[2]=1;camera.up[1]=1;camera.aspect=float(w)/h;camera.fov=2*std::atan(lens.tanY);
        const WalkAvatar start{{0,0,2},true},seat{{.16f,0,2},true};
        // One of the two at a time, so the picture shows which one moved.
        const auto image=[&](const Snapshot& s,bool mine,bool seated,float eye) {
            auto draw=s;draw.rider=mine?PlayerParts::Proven:PlayerParts::None;
            auto feed=std::make_shared<AnimationFeed>();
            feed->reference=source;feed->select({draw},mesh,{});
            if(draw.animationSlot) {feed->member[3]=draw.rider;}
            feed->sorted=true;
            Replay xr({base});
            xr.native.init(xr.gpu.Get(),{draw},mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
            if(posed) {
                auto pose=std::make_shared<AnimationFrame>();
                pose->time=1010;pose->clock=1010;pose->ordinal=1;pose->player=start;pose->camera=camera;
                expect(pose->place(3,body.cb.data(),UINT(body.cb.size())),"Pack the body");
                std::atomic_store(&feed->latest,std::shared_ptr<const AnimationFrame>(pose));
            }
            xr.native.animate(xr.ctx.Get(),camera,start,1000,1020,1020,seated?&seat:nullptr);
            const bool late=s.overlay!=OverlayBlend::None;
            const auto out=centre(xr.draw(eye,false,nullptr,true,0,late),true);
            const auto spread=xr.native.submission().spread;
            expect((seated ? spread.parts==unsigned(mine) : spread.parts<=unsigned(mine)) && spread.split<.001f,"The split is not reported as zero");
            expect(!s.animationSlot || !posed || !seated || spread.bound==unsigned(mine),"The body lost its pose");
            // The game's own picture is the reference and stays.
            expect(late || std::abs(centre(xr.draw(eye,false),true)-centre(Replay({base}).draw(eye,false),true))<.05,"The reference moved");
            return out;
        };
        for(float eye:{-.032f,.032f}) {
            const double b=image(body,true,true,eye)-image(body,true,false,eye);
            const double s=image(sword,true,true,eye)-image(sword,true,false,eye);
            const double other=image(sword,false,true,eye)-image(sword,false,false,eye);
            expect(std::abs(b-20)<.05 && std::abs(s-20)<.05,"Body and sword are apart");
            expect(std::abs(other)<.01,"Someone else's sword was moved");
        }
    }
    std::puts("PASS: a sword without a pose stays with the body in both eyes, solid and blended. Another one stays in place.");
}

void betweenScenes(const Snapshot& base) {
    auto actor=base;
    actor.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
    actor.animationSlot=3;
    actor.cb.resize(16656); // exercise a large, non-256-byte-aligned draw
    SurfaceMesh mesh;
    mesh.parts={{0,ClipSource::perspective(lens,1,n,f)}};
    auto feed=std::make_shared<AnimationFeed>();
    feed->select({actor},mesh,{});
    expect(feed->selected[3],"Verified skin was omitted");
    Replay xr({base});
    xr.native.init(xr.gpu.Get(),{actor},mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
    expect(xr.native.count()==1,"Actor program rejected");
    const auto center=centre(xr.draw(0,false),true);
    good_render::Camera camera{};
    camera.front[2]=1;camera.up[1]=1;camera.aspect=float(w)/h;camera.fov=2*std::atan(lens.tanY);
    WalkAvatar feet{{0,0,2},true};
    auto update=[&](float advance,unsigned ordinal,float orbit) {
        auto pose=std::make_shared<AnimationFrame>();
        pose->time=1000+ordinal*16;pose->ordinal=ordinal;
        pose->player=feet;pose->camera=camera;pose->camera.position[0]=orbit;
        auto constants=actor.cb;
        const auto projection=DirectX::XMMatrixPerspectiveFovLH(camera.fov,camera.aspect,n,f);
        DirectX::XMFLOAT4X4 moved;
        DirectX::XMStoreFloat4x4(&moved,DirectX::XMMatrixTranslation(advance-orbit,0,0)*projection);
        std::memcpy(constants.data(),&moved,sizeof moved);
        expect(pose->place(1,actor.cb.data(),64) &&
               pose->place(3,constants.data(),UINT(constants.size())),"Pack actor constants");
        expect(!pose->place(3,constants.data(),64) && !pose->place(0,constants.data(),64) &&
               !pose->place(5,constants.data(),65),"Ambiguous or invalid pose accepted");
        std::atomic_store(&feed->latest,std::shared_ptr<const AnimationFrame>(pose));
    };
    update(.16f,1,.6f);
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,1030);
    const auto left=centre(xr.draw(-.032f,false,nullptr,true),true);
    expect(xr.native.submission().skinUpdates==1 && xr.native.submission().poseOrdinal==1,"Fresh left pose missing");
    update(-.16f,2,-.5f); // may arrive between eyes
    const auto right=centre(xr.draw(.032f,false,nullptr,true),true);
    expect(xr.native.submission().poseOrdinal==1 && std::abs(left-right-8)<.05 &&
           std::abs(.5*(left+right)-center-20)<.05,"Eyes used different poses or the wrong capture camera");
    expect(std::abs(centre(xr.draw(0,false),true)-center)<.05,"Pose affected the original reference");
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,1040);
    expect(std::abs(centre(xr.draw(0,false,nullptr,true),true)-center+20)<.05,"Lost later animation sample");
    auto next=std::make_shared<AnimationFeed>();
    next->scene=1;next->prior=feed;next->link(9,3);
    auto moved=actor;moved.animationSlot=9;
    next->refreshPrior({moved},camera,feet,1045);
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,1050);
    expect(std::abs(centre(xr.draw(0,false,nullptr,true),true)-center)<.05 &&
           xr.native.submission().skinUpdates==1 && xr.native.submission().poseScene==1,
           "Later scene did not replace the corresponding actor");
    auto pose=std::make_shared<AnimationFrame>();
    pose->ordinal=2;pose->time=1060;pose->player=feet;pose->camera=camera;
    pose->camera.position[0]=.16f;
    expect(pose->place(9,moved.cb.data(),UINT(moved.cb.size())),"Subsequent pose");
    next->publish(pose);
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,1070);
    expect(std::abs(centre(xr.draw(0,false,nullptr,true),true)-center-20)<.05,"Lost cross-scene pose");
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,1125);
    expect(std::abs(centre(xr.draw(0,false,nullptr,true),true)-center-20)<.05,"Pose rewound during a slow capture");
    next->select({moved},mesh,{});
    NativeStereo before=std::move(xr.native);
    auto handoff=[&](bool related,uint64_t now) {
        next->prior=related?feed:std::shared_ptr<AnimationFeed>{};
        xr.native.init(xr.gpu.Get(),{moved},mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,next);
        xr.native.inheritAnimation(before);
        xr.native.animate(xr.ctx.Get(),camera,feet,1045,now);
        return centre(xr.draw(0,false,nullptr,true),true)-center;
    };
    expect(std::abs(handoff(false,1170))<.05,"Retired channel crossed a world change");
    expect(std::abs(handoff(true,1170)-20)<.05,"Incoming scene reset a pose already seen by both eyes");
    xr.native.animate(xr.ctx.Get(),camera,feet,1000,0);
    expect(std::abs(centre(xr.draw(0,false,nullptr,true),true)-center)<.05,"Menu retained a live pose");
    CameraDelta delta{};
    expect(!pose->relative(camera,feet,1000,1121,delta),"Accepted an unverified late replacement");
    // A published frame is immutable. Submit a separate verified sample.
    pose=std::make_shared<AnimationFrame>(*pose);
    ++pose->ordinal;
    pose->registered=true;
    expect(pose->relative(camera,feet,1000,1121,delta),"Discarded a verified 61 ms old pose");
    expect(!pose->relative(camera,feet,1000,1181,delta),"Revived an expired pose");
    expect(!pose->relative(camera,feet,939,1121,delta),"Exceeded the source-to-pose interval");
    expect(!pose->relative(camera,feet,1000,1059,delta),"Accepted a future pose");
    next->accept(pose);
    handoff(false,1168);
    xr.native.animate(xr.ctx.Get(),camera,feet,1045,1170);
    expect(std::abs(centre(xr.draw(0,false,nullptr,true),true)-center-20)<.05,
           "Freshly verified pose did not reach the eye on an older scene");
    camera.fov+=.1f;
    expect(!pose->relative(camera,feet,1000,1070,delta),"Pose crossed a projection change");
    std::puts("PASS: independent animated mesh, offset camera, stereo latch, source reference and expiry.");
}

void run() {
    detailBudget();
    const std::vector<Snapshot> draws{fixture()};
    actorOrder(draws.front());
    residentGeometry(draws.front());
    betweenScenes(draws.front());
    poseLimits();
    sparseUpdates(draws.front());
    streamedActor(draws.front());
    particleMotion(draws.front());
    transparentPane(draws.front());
    polishedPart(draws.front());
    betweenPoses(draws.front());
    ridingParts(draws.front());
    lightDepth(draws.front());
    Replay replay(draws);
    const auto left=replay.draw(-.032f,false);
    const auto control=replay.draw(-.032f,true);
    const auto right=replay.draw(.032f,false);
    for(const auto* image:{&left,&right}) {
        const auto a=(*image)[w*150+100],b=(*image)[w*150+250],c=(*image)[w*150+400];
        std::printf("panel channels R/G/B %u/%u/%u\n",unsigned(a.r),unsigned(b.g),unsigned(c.b));
        expect(a.r>=127 && a.r<=128 && !a.g && !a.b,"Wrapped texture or red tint lost");
        expect(!b.r && b.g>=190 && b.g<=192 && !b.b,"Near panel occluded or green tint lost");
        expect(!c.r && !c.g && c.b==255,"Far texture lost");
    }
    unsigned lit=0;
    for(const auto& p:control) lit+=p.r>32 || p.g>32 || p.b>32;
    expect(!lit,"Texture-free control retained a material");
    const double nearShift=centre(left,true)-centre(right,true);
    const double farShift=centre(left,false)-centre(right,false);
    std::printf("64 mm eye disparity at 2 and 4 m: %.2f and %.2f px\n",nearShift,farShift);
    expect(std::abs(nearShift-8)<.05 && std::abs(farShift-4)<.05,"Incorrect eye order or disparity");
    packedConstants(replay,draws.front(),left,right);
    retainedViewLight(draws.front());
    diffuseFallback(draws.front());
}
} // namespace
#include "TargetOutlineTests.inl"

int main(int argc,char** argv) try {
    // GW2VR_SWITCH_OFF=name,name: one or more live switches off, as in LitStereoTests.
    if(const char* off=std::getenv("GW2VR_SWITCH_OFF")) {
        const std::string names=off;
        for(size_t at=0;at<=names.size();) {
            const size_t end=std::min(names.find(',',at),names.size());
            expect(vr::LiveSwitch::set(names.substr(at,end-at).c_str(),false),"No live switch of that name");
            at=end+1;
        }
    }
    if(argc==2 && !std::strcmp(argv[1],"--residency")) {residentGeometry(fixture());return 0;}
    if(argc==2 && !std::strcmp(argv[1],"--map-handoff")) {
        Device device;
        vr::MapHandoffTest::run(device.gpu.Get(),device.ctx.Get(),fixture(),ClipSource::perspective(lens,1,n,f));
        return 0;
    }
    const UINT requested=argc==2 && !std::strcmp(argv[1],"--frame-200")?6072:
                         argc==2 && !std::strcmp(argv[1],"--frame-100")?3036:0;
    if(requested || (argc==2 && !std::strcmp(argv[1],"--player-hardware"))) {
        Microsoft::WRL::ComPtr<ID3D11Device> gpu;
        if(!vr::test::create(false,nullptr,0,&gpu,nullptr) || !vr::test::hardware(gpu.Get())) return 77;
        streamedActor(fixture(),gpu.Get(),requested);
        if(!requested) {
            particleMotion(fixture(),gpu.Get());
            ComPtr<ID3D11Device> other;
            if(vr::test::create(false,nullptr,0,&other,nullptr) && vr::test::hardware(other.Get()))
                lightDepth(fixture(),gpu.Get(),other.Get());
        }
        return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"--water-hardware")) {
        ComPtr<ID3D11Device> gpu;
        if(!vr::test::create(false,nullptr,0,&gpu,nullptr) || !vr::test::hardware(gpu.Get())) return 77;
        transparentPane(fixture(),gpu.Get());
        return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"--polished")) {polishedPart(fixture());betweenPoses(fixture());ridingParts(fixture());return 0;}
    if(argc==2 && !std::strcmp(argv[1],"--outline-cost")) {
        Microsoft::WRL::ComPtr<ID3D11Device> gpu;
        if(!vr::test::create(false,nullptr,0,&gpu,nullptr) || !vr::test::hardware(gpu.Get())) return 77;
        Device eyes(gpu.Get());
        vr::TargetOutlineTest::cost(eyes.gpu.Get(),eyes.ctx.Get(),fixture());
        return 0;
    }
    if((argc==2 || argc==3) && !std::strcmp(argv[1],"--outline")) { // [folder for the pictures]
        Device eyes;
        vr::TargetOutlineTest::run(eyes.gpu.Get(),eyes.ctx.Get(),fixture(),argc==3?argv[2]:"");
        return 0;
    }
    if(argc!=1) throw std::runtime_error("Expected no arguments, --outline, --frame-100, --frame-200 or --player-hardware");
    run();
    std::puts("PASS: material staging, detail budgets, UV linkage, sampler, tint, depth, disparity, retained light, diffuse fallback and alpha cutout.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
