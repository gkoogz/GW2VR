// Actual production pixel programs. Deliberately make a live object have
// exactly the same depth and material as a wall to test ownership alone.
#include "SceneryLight.h"
#include <cstdio>
#include <vector>

namespace {
using namespace vr;
using namespace vr::scenery;
using Colour=uint32_t;
constexpr UINT w=96,h=64;
constexpr DXGI_FORMAT rgb=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
constexpr Colour surface=0xff608080, red=0xff0000ff, green=0xff00ff00;
constexpr float wall=.08f/20;
constexpr size_t at(unsigned x,unsigned y=31) {return size_t(y)*w+x;}
void expect(bool ok,const char* reason) {
    if(!ok) throw std::runtime_error(reason);
}
struct Target {
    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11RenderTargetView> output;
    void init(ID3D11Device* d,DXGI_FORMAT format,bool write=false) {
        D3D11_TEXTURE2D_DESC t{};
        t.Width=w;t.Height=h;t.Format=format;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
        t.BindFlags=D3D11_BIND_SHADER_RESOURCE|(write?D3D11_BIND_RENDER_TARGET:0);
        check(d->CreateTexture2D(&t,nullptr,&image),"test picture");
        check(d->CreateShaderResourceView(image.Get(),nullptr,&view),"test view");
        if(write) check(d->CreateRenderTargetView(image.Get(),nullptr,&output),"test output");
    }
};
struct Test {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> stage;
    SceneryLight cache;
    FrameInfo frame;
    Eye eyes[2];
    Target raw,lit,z,fill;
    // The full eye shader runs immediately after a cache miss. Nothing
    // rebinds its lamp patterns, normals or optical data in between.
    Target eyeInputs[5];
    void checkEyeInputs() {
        for(UINT i=0;i<5;++i) {
            ComPtr<ID3D11ShaderResourceView> bound;
            ctx->PSGetShaderResources(48+i,1,&bound);
            expect(bound.Get()==eyeInputs[i].view.Get(),"cache displaced a live eye lighting input");
        }
    }
    std::vector<Colour> plain=std::vector<Colour>(w*h,surface);
    std::vector<Colour> picture=std::vector<Colour>(w*h,red);
    std::vector<float> depth=std::vector<float>(w*h,wall);
    std::vector<unsigned> recovery=std::vector<unsigned>(w*h);
    const float up[3]{0,1,0};
    SceneryLight::Request cadence{LightingRate::Adaptive,1000};
    ComPtr<ID3D11PixelShader> paint,terrain;
    void init() {
        frame.sequence=1;frame.capturedMs=1000;frame.generation=4;frame.map=7;
        frame.lens={1,1};frame.zFar=100;frame.width=w;frame.height=h;
        frame.camera.front[2]=1;frame.camera.up[1]=1;frame.camera.position[1]=100;
        eyes[0].left=-1.15f;eyes[0].right=.85f;eyes[0].position[0]=-.032f;
        eyes[1].left=-.9f;eyes[1].right=1.1f;eyes[1].position[0]=.032f;
        raw.init(device.Get(),rgb,true);lit.init(device.Get(),rgb,true);
        z.init(device.Get(),DXGI_FORMAT_R32_FLOAT);fill.init(device.Get(),DXGI_FORMAT_R32_UINT);
        D3D11_TEXTURE2D_DESC t{};lit.image->GetDesc(&t);
        t.BindFlags=0;t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&t,nullptr,&stage),"inspection");
        static const char code[]=R"(
            float4 screenVS(uint i:SV_VertexID):SV_Position {
                return float4(i==1?3:-1,i==2?-3:1,0,1);
            }
            float4 actorPS(float4 p:SV_Position):SV_Target {
                if(p.x<16 || p.x>=24) discard;
                return float4(1,0,0,1);
            }
            float4 groundPS(float4 p:SV_Position):SV_Target {
                return float4(0,1,0,0);
            }
        )";
        ComPtr<ID3DBlob> bytes;
        auto compile=[&](const char* name,const char* profile) {
            ComPtr<ID3DBlob> errors;
            if(FAILED(D3DCompile(code,sizeof(code)-1,nullptr,nullptr,nullptr,name,profile,0,0,&bytes,&errors)))
                throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):name);
        };
        compile("screenVS","vs_5_0");
        ComPtr<ID3D11VertexShader> vs;
        check(device->CreateVertexShader(bytes->GetBufferPointer(),bytes->GetBufferSize(),nullptr,&vs),"triangle");
        ctx->VSSetShader(vs.Get(),nullptr,0);
        bytes.Reset();
        compile("actorPS","ps_5_0");
        check(device->CreatePixelShader(bytes->GetBufferPointer(),bytes->GetBufferSize(),nullptr,&paint),"actor");
        bytes.Reset();
        compile("groundPS","ps_5_0");
        check(device->CreatePixelShader(bytes->GetBufferPointer(),bytes->GetBufferSize(),nullptr,&terrain),"ground");
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
        ctx->RSSetViewports(1,&viewport);
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;sampler.MaxAnisotropy=1;
        ComPtr<ID3D11SamplerState> linear;
        check(device->CreateSamplerState(&sampler,&linear),"linear sampling");
        ctx->PSSetSamplers(0,1,linear.GetAddressOf());
    }
    std::vector<Colour> read(ID3D11Texture2D* image) {
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(stage.Get(),image);
        std::vector<Colour> out(w*h);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&m),"read test result");
        for(UINT y=0;y<h;++y) std::memcpy(&out[at(0,y)],static_cast<char*>(m.pData)+y*m.RowPitch,w*4);
        ctx->Unmap(stage.Get(),0);
        return out;
    }
    void live() {
        auto state=cache.begin(device.Get(),cadence,w,h);
        expect(bool(state),"no cache programs");
        // Replay the real zero-alpha terrain shader, not a pre-tagged image.
        const float clear[4]{0,0,0,1};
        ctx->ClearRenderTargetView(raw.output.Get(),clear);
        ctx->OMSetRenderTargets(1,raw.output.GetAddressOf(),nullptr);
        ctx->OMSetBlendState(state.opaque(true),nullptr,~0u);
        ctx->PSSetShader(terrain.Get(),nullptr,0);
        ctx->Draw(3,0);
        ctx->OMSetBlendState(state.opaque(false),nullptr,~0u);
        ctx->PSSetShader(paint.Get(),nullptr,0);
        ctx->Draw(3,0);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        auto mask=read(raw.image.Get());
        for(UINT x=0;x<w;++x)
            expect(mask[at(x)]==(x>=16 && x<24?0xff:green),"false exclusion of zero-alpha terrain or missed actor");
    }
    void inputs() {
        ctx->UpdateSubresource(raw.image.Get(),0,nullptr,plain.data(),w*4,0);
        ctx->UpdateSubresource(z.image.Get(),0,nullptr,depth.data(),w*4,0);
        ctx->UpdateSubresource(fill.image.Get(),0,nullptr,recovery.data(),w*4,0);
        ID3D11ShaderResourceView* views[]{nullptr,nullptr,z.view.Get(),nullptr,fill.view.Get()};
        ctx->PSSetShaderResources(0,5,views);
        ctx->PSSetShaderResources(10,1,raw.view.GetAddressOf());
        for(UINT i=0;i<5;++i) {
            if(!eyeInputs[i].view) eyeInputs[i].init(device.Get(),rgb);
            ctx->PSSetShaderResources(48+i,1,eyeInputs[i].view.GetAddressOf());
        }
    }
    SceneryLight::Work plan(unsigned side) {
        return cache.plan(device.Get(),ctx.Get(),frame,eyes[side],side,cadence,w,h,rgb,1,up,true);
    }
    void keep(unsigned side) {
        auto work=plan(side);expect(work.record(),"expected new key");
        inputs();
        ctx->UpdateSubresource(lit.image.Get(),0,nullptr,picture.data(),w*4,0);
        cache.record(ctx.Get(),work,lit.image.Get(),raw.image,raw.view,raw.output,false,[&]{ctx->Draw(3,0);});
        checkEyeInputs();
    }
    std::vector<Colour> next(unsigned side) {
        auto work=plan(side);expect(work.plan.read(),"unexpected key replacement");
        inputs();
        float black[4]{};
        ctx->ClearRenderTargetView(lit.output.Get(),black);
        ctx->OMSetRenderTargets(1,lit.output.GetAddressOf(),nullptr);
        cache.read(ctx.Get(),work,[&]{ctx->Draw(3,0);});
        checkEyeInputs();
        return read(lit.image.Get());
    }
    void checkScene() {
        live();
        frame.generation=0;
        cadence.generation=4;
        // The first eye sees a live figure, a restored patch, sky and a
        // nearer post. The other eye sees a different illumination.
        for(unsigned y=0;y<h;++y) {
            for(unsigned x=16;x<24;++x) plain[at(x,y)]&=0xffffff;
            recovery[at(30,y)]=1;
            depth[at(35,y)]=0;
            depth[at(42,y)]=.04f;
            for(unsigned x=78;x<90;++x) depth[at(x,y)]=.08f/2;
            for(unsigned x=60;x<75;++x) picture[at(x,y)]=green;
            picture[at(67,y)]=red; // narrow high-contrast stripe on a uniform material
        }
        keep(0);
        auto left=picture;
        std::fill(picture.begin(),picture.end(),green);
        keep(1);
        cadence.clock+=20;
        auto same=next(0);
        expect(same[at(12)]==red && same[at(64)]==green && same[at(35)]==red,"static or sky missing");
        expect(same[at(67)]==red,"static lighting edge changed");
        expect(next(1)[at(12)]==green,"one eye borrowed the other");
        // This wide, flat patch at two metres passes depth and colour
        // even after a 20 cm sidestep. Only the parallax guard rejects it.
        expect(same[at(81)]==red,"near surface should match an identical view");
        eyes[0].position[0]+=.2f;
        const auto lean=next(0);
        expect(!lean[at(81)] && lean[at(12)]==red,"near surface borrowed light across a large step");
        eyes[0].position[0]=-.032f;
        // The figure crosses a uniform wall, even matching the wall's
        // depth and colour. Old and new footprints must BOTH be live.
        std::fill(plain.begin(),plain.end(),surface);
        std::fill(recovery.begin(),recovery.end(),0);
        std::fill(depth.begin(),depth.end(),wall);
        for(unsigned step=0;step<10;++step) {
            for(unsigned x=48;x<59;++x) plain[at(x)]=x==48+step?surface&0xffffff:surface;
            auto result=next(0);
            expect(!result[at(18)] && !result[at(48+step)],"stale or current actor borrowed the wall");
            expect(!result[at(30)] && !result[at(35)] && !result[at(42)],"recovered, sky or post ghost");
            expect(result[at(77)]==left[at(77)],"stationary wall changed");
        }
        recovery[at(5)]=100;plain[at(9)]=0xffffffff;depth[at(11)]=.06f;
        auto result=next(0);
        expect(!result[at(5)] && !result[at(9)] && !result[at(11)],"new recovery, material or nearer occluder missed");
        // Two pixels to the right along this asymmetric eye's x axis.
        eyes[0].position[0]+=2.f*20*2/w;
        result=next(0);
        expect(result[at(59)]==green && result[at(56)]==red,"parallax direction or distance");
        expect(!result[at(65)],"high-contrast lighting moved with the old pixels");
        expect(!result[at(w-1)] && !result[at(17)] && !result[at(40)],"edge or moving silhouette leaked");
        eyes[0].position[0]=-.032f;
        frame.sequence++;frame.capturedMs+=80;cadence.clock+=60;
        expect(plan(0).record() && plan(1).record(),"old lighting survived a new game update");
        keep(0);
        cadence.clock+=12;
        expect(next(0)[at(80)]==green,"the fresh game's change of light was ignored");
        auto wait=cadence;wait.paused=true;
        expect(!cache.begin(device.Get(),wait,w,h) && plan(0).record(),"normal render kept an old key");
        keep(0);
        auto mismatched=cache.plan(device.Get(),ctx.Get(),frame,eyes[1],1,cadence,w+1,h,rgb,1,up,true);
        expect(mismatched.plan.action==LightPlan::Action::Direct && !cache.begin(device.Get(),cadence,w,h),
               "different eye sizes caused allocation churn");
        cadence.clock+=10001;
        cache.invalidate();expect(plan(0).record() && plan(1).record(),"recenter / map cleanup");
        cache.release();
        expect(!cache.begin(device.Get(),{LightingRate::EveryFrame,1400},w,h),"direct path not restored");
    }
};
}
int main(int argc,char**) try {
    Test t;
    const auto hr=D3D11CreateDevice(nullptr,argc>1?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,
        nullptr,0,nullptr,0,D3D11_SDK_VERSION,&t.device,nullptr,&t.ctx);
    if(FAILED(hr) && argc>1) return 77;
    vr::check(hr,"scenery D3D device");
    t.init();t.checkScene();
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());return 1;
}
