#include "DrawBatch.h"
#include "NativeStereo.h"
#include "BoomProbe.h"
#include <cstdio>
#include <string>
#include <cmath>

namespace {
using namespace vr;
constexpr UINT width=128;
void expect(bool ok,const char* reason) {
    if(!ok) throw std::runtime_error(reason);
}
std::vector<uint8_t> compile(const char* source,const char* profile) {
    ComPtr<ID3DBlob> code;
    check(D3DCompile(source,std::strlen(source),nullptr,nullptr,nullptr,"main",profile,0,0,&code,nullptr),
          "Fixture shader");
    const auto* start=static_cast<const uint8_t*>(code->GetBufferPointer());
    return {start,start+code->GetBufferSize()};
}
struct Fixture {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> output;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11DepthStencilView> depth;
    std::shared_ptr<Program> vs=std::make_shared<Program>();
    std::shared_ptr<PixelProgram> ps=std::make_shared<PixelProgram>();
    ClipSource source=ClipSource::perspective({1,1},1,.1f,100);
    bool single{};
    Fixture(bool one,bool hardware):single(one) {
        const UINT flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT | (one ? UINT(D3D11_CREATE_DEVICE_SINGLETHREADED):0u);
        auto hr=D3D11CreateDevice(nullptr,hardware?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,nullptr,flags,
              nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx);
        if(hardware && FAILED(hr)) {std::puts("No hardware D3D11 adapter.");std::exit(77);}
        check(hr,"Overlay device");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=width;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        check(dev->CreateTexture2D(&d,nullptr,&output),"Private target");
        check(dev->CreateRenderTargetView(output.Get(),nullptr,&target),"Private RTV");
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL;d.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
        ComPtr<ID3D11Texture2D> z;
        check(dev->CreateTexture2D(&d,nullptr,&z),"Fixture depth");
        check(dev->CreateDepthStencilView(z.Get(),nullptr,&depth),"Fixture DSV");
        vs->code=compile(R"(
            cbuffer Projection:register(b0) { float4 coeff; }
            struct V { float4 clip:SV_Position; float2 uv:TEXCOORD0; };
            V main(float3 p:POSITION) {
                V v; v.clip=float4(p.xy,p.z*coeff.x+coeff.y,p.z);
                v.uv=coeff.zw;return v;
            })","vs_5_0");
        ps->textures=ps->samplers=1;
        ps->code=compile(R"(
            Texture2D<float4> colour:register(t0);
            SamplerState surface:register(s0);
            float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                return colour.Sample(surface,uv);
            })","ps_5_0");
    }
    Snapshot panel(float z,UINT color,OverlayBlend mode) {
        Snapshot s;
        s.vs=vs;s.overlay=mode;
        s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0}};
        const float xyz[]={-1,-1,z,1,-1,z,1,1,z,-1,1,z};
        const float coeff[]={source.zScale,source.zBias,.5f,.5f};
        s.indices={0,1,2,2,3,0};
        s.stride=12;
        s.vb.resize(sizeof(xyz));s.cb.resize(sizeof(coeff));
        std::memcpy(s.vb.data(),xyz,sizeof(xyz));
        std::memcpy(s.cb.data(),coeff,sizeof(coeff));
        auto& material=*(s.material=std::make_shared<Material>());
        material.program=ps;
        auto& image=*(material.textures[0]=std::make_shared<TransientImage>());
        image.w=image.h=1;image.pitch=4;
        image.format=DXGI_FORMAT_R8G8B8A8_UNORM;
        image.pixels.resize(4);
        std::memcpy(image.pixels.data(),&color,4);
        auto& sampler=material.samplers[0];
        sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
        sampler.MaxAnisotropy=1;
        return s;
    }
    // What the game's own device shows of a sheet over the ground, both
    // drawn once from the camera with the source's depth test.
    unsigned gameShows(const Snapshot& ground,const Snapshot& top,bool strict) {
        ComPtr<ID3D11VertexShader> v;
        ComPtr<ID3D11PixelShader> p;
        ComPtr<ID3D11InputLayout> layout;
        const auto pixel=compile("cbuffer C:register(b0){float4 c;} float4 main():SV_Target{return float4(c.z*2,0,1-c.z*2,1);}","ps_5_0");
        const D3D11_INPUT_ELEMENT_DESC position{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
        check(dev->CreateVertexShader(vs->code.data(),vs->code.size(),nullptr,&v),"Game vertex program");
        check(dev->CreatePixelShader(pixel.data(),pixel.size(),nullptr,&p),"Game pixel program");
        check(dev->CreateInputLayout(&position,1,vs->code.data(),vs->code.size(),&layout),"Game layout");
        D3D11_DEPTH_STENCIL_DESC z{};
        z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        ComPtr<ID3D11DepthStencilState> solid,readOnly;
        check(dev->CreateDepthStencilState(&z,&solid),"Game depth");
        z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        if(strict) z.DepthFunc=D3D11_COMPARISON_LESS;
        check(dev->CreateDepthStencilState(&z,&readOnly),"Game read-only depth");
        const float clear[4]{};
        ctx->ClearRenderTargetView(target.Get(),clear);
        ctx->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        ctx->OMSetRenderTargets(1,target.GetAddressOf(),depth.Get());
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        D3D11_RASTERIZER_DESC both{};
        both.FillMode=D3D11_FILL_SOLID;both.CullMode=D3D11_CULL_NONE;both.DepthClipEnable=TRUE;
        ComPtr<ID3D11RasterizerState> sides;
        check(dev->CreateRasterizerState(&both,&sides),"Game raster state");
        ctx->RSSetState(sides.Get());
        const D3D11_VIEWPORT vp{0,0,float(width),float(width),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->IASetInputLayout(layout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(v.Get(),nullptr,0);
        ctx->PSSetShader(p.Get(),nullptr,0);
        ctx->GSSetShader(nullptr,nullptr,0);
        for(const auto* s:{&ground,&top}) {
            float coeff[4];
            std::memcpy(coeff,s->cb.data(),sizeof(coeff));
            coeff[2]=s==&top?.25f:0.f; // the sheet paints the red that tinted() counts
            D3D11_BUFFER_DESC d{};
            D3D11_SUBRESOURCE_DATA data{};
            ComPtr<ID3D11Buffer> vb,ib,cb;
            d.ByteWidth=UINT(s->vb.size());d.BindFlags=D3D11_BIND_VERTEX_BUFFER;data.pSysMem=s->vb.data();
            check(dev->CreateBuffer(&d,&data,&vb),"Game vertices");
            d.ByteWidth=UINT(s->indices.size()*sizeof(s->indices[0]));d.BindFlags=D3D11_BIND_INDEX_BUFFER;data.pSysMem=s->indices.data();
            check(dev->CreateBuffer(&d,&data,&ib),"Game indices");
            d.ByteWidth=sizeof(coeff);d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;data.pSysMem=coeff;
            check(dev->CreateBuffer(&d,&data,&cb),"Game constants");
            const UINT stride=12,offset=0;
            ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
            ctx->IASetIndexBuffer(ib.Get(),sizeof(s->indices[0])==4?DXGI_FORMAT_R32_UINT:DXGI_FORMAT_R16_UINT,0);
            ctx->VSSetConstantBuffers(0,1,cb.GetAddressOf());
            ctx->PSSetConstantBuffers(0,1,cb.GetAddressOf());
            ctx->OMSetDepthStencilState(s==&top?readOnly.Get():solid.Get(),0);
            ctx->DrawIndexed(UINT(s->indices.size()),0,0);
        }
        ID3D11Buffer* none=nullptr;
        ctx->VSSetConstantBuffers(0,1,&none);
        ctx->PSSetConstantBuffers(0,1,&none);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->RSSetState(nullptr);
        return tinted(output.Get());
    }
    // A sheet at one height under the camera, from x0 to x1 and z0 to z1.
    Snapshot sheet(float y,float x0,float x1,float z0,float z1,UINT color,OverlayBlend mode) {
        auto s=panel(1,color,mode);
        const float xyz[]={x0,y,z0,x1,y,z0,x1,y,z1,x0,y,z1};
        std::memcpy(s.vb.data(),xyz,sizeof(xyz));
        return s;
    }
    // Pixels of the private picture that a half see-through red sheet tinted.
    unsigned tinted(ID3D11Texture2D* input) {
        D3D11_TEXTURE2D_DESC d{};
        input->GetDesc(&d);
        d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> stage;
        check(dev->CreateTexture2D(&d,nullptr,&stage),"Sheet probe");
        ctx->CopyResource(stage.Get(),input);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&m),"Sheet readback");
        unsigned n{};
        for(UINT y=0;y<d.Height;++y) for(UINT x=0;x<d.Width;++x) {
            const BYTE* p=static_cast<const BYTE*>(m.pData)+y*m.RowPitch+x*4;
            if(p[2]>=100 && p[2]<=156) ++n;
        }
        ctx->Unmap(stage.Get(),0);
        return n;
    }
    UINT centre(ID3D11Resource* input,DXGI_FORMAT format,UINT row=width/2) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=width;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=format;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> stage;
        check(dev->CreateTexture2D(&d,nullptr,&stage),"Probe");
        // A depth-stencil subresource can only be copied in its entirety.
        ctx->CopyResource(stage.Get(),input);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&m),"Probe readback");
        UINT value{};
        std::memcpy(&value,static_cast<const BYTE*>(m.pData)+row*m.RowPitch+(width/2)*4,4);
        ctx->Unmap(stage.Get(),0);
        return value;
    }
    void gate() {
        expect(!captureOverlays.load(),"Experimental overlays must default off");
        DrawBatch capture;
        capture.arm(dev.Get());
        captureOverlays=true;
        expect(!capture.overlays().enabled,"Changed capture option mid-packet");
        capture.arm(dev.Get());
        captureOverlays=false;
        auto& gate=capture.overlays();
        D3D11_DEPTH_STENCIL_DESC z{};
        z.DepthEnable=TRUE;z.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        D3D11_BLEND_DESC d{};
        auto& rt=d.RenderTarget[0];
        rt.BlendEnable=TRUE;
        rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        rt.SrcBlend=D3D11_BLEND_SRC_ALPHA;rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha=D3D11_BLEND_ONE;rt.DestBlendAlpha=D3D11_BLEND_ZERO;
        ComPtr<ID3D11BlendState> state;
        check(dev->CreateBlendState(&d,&state),"Fixture blend");
        ctx->OMSetBlendState(state.Get(),nullptr,~0u);
        auto mode=[&]{return gate.inspect(ctx.Get(),target.Get(),depth.Get(),z,width,width);};
        expect(mode()==OverlayBlend::None,"Accepted unmatched target");
        gate.observe(target.Get(),depth.Get());
        expect(mode()==OverlayBlend::Alpha,"Missed eligible alpha blend");
        z.StencilEnable=TRUE;
        expect(mode()==OverlayBlend::None,"Accepted stencil operation");
        z.StencilEnable=FALSE;z.DepthEnable=FALSE;
        expect(mode()==OverlayBlend::None,"Accepted depth-disabled operation");
        expect(OverlayCapture::mode(d,0)==OverlayBlend::None,"Accepted empty mask");
        d.AlphaToCoverageEnable=TRUE;
        expect(OverlayCapture::mode(d,~0u)==OverlayBlend::None,"Accepted alpha-to-coverage");
        d.AlphaToCoverageEnable=FALSE;rt.DestBlend=D3D11_BLEND_ONE;
        expect(OverlayCapture::mode(d,~0u)==OverlayBlend::AddAlpha,"Missing additive alpha");
        rt.SrcBlend=D3D11_BLEND_ONE;
        expect(OverlayCapture::mode(d,~0u)==OverlayBlend::Add,"Missing additive");
        rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        expect(OverlayCapture::mode(d,~0u)==OverlayBlend::Premultiplied,"Missing premultiplied alpha");
        rt.BlendOp=D3D11_BLEND_OP_SUBTRACT;
        expect(OverlayCapture::mode(d,~0u)==OverlayBlend::None,"Accepted unsupported blend");
        SurfaceBlend factors;
        rt.BlendOp=D3D11_BLEND_OP_ADD;rt.SrcBlend=D3D11_BLEND_ONE;rt.DestBlend=D3D11_BLEND_INV_SRC_COLOR;
        expect(OverlayCapture::mode(d,~0u,&factors)==OverlayBlend::Captured && factors.src==rt.SrcBlend &&
               factors.dst==rt.DestBlend,"Lost original colour factors");
        rt.DestBlend=D3D11_BLEND_DEST_ALPHA;
        expect(OverlayCapture::mode(d,~0u,&factors)==OverlayBlend::None,"Assumed desktop destination alpha");
        ComPtr<ID3D11BlendState> same;
        ctx->OMGetBlendState(&same,nullptr,nullptr);
        expect(same==state,"Source blend state changed");
        ctx->ClearState();
        MaterialCapture materials;
        auto accepts=[&](const std::vector<uint8_t>& code) {
            ComPtr<ID3D11PixelShader> shader;
            check(dev->CreatePixelShader(code.data(),code.size(),nullptr,&shader),"Original overlay PS");
            materials.program(shader.Get(),code.data(),code.size());
            return materials.overlayProgram(shader.Get());
        };
        expect(accepts(ps->code),"Rejected ordinary sampled alpha");
        expect(accepts(compile(R"(
            Texture2D<float4> sprite:register(t3);
            SamplerState s:register(s2);
            float4 main(float2 uv:TEXCOORD0):SV_Target {
                return sprite.Sample(s,uv);
            })","ps_5_0")),"Rejected sprite without texture zero");
        expect(!accepts(compile(R"(
            Texture2D<float4> colour:register(t0);
            Texture2D<float4> softDepth:register(t12);
            SamplerState surface:register(s0);
            float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                return colour.Sample(surface,uv)*softDepth.Sample(surface,uv);
            })","ps_5_0")),"Accepted high screen-space binding");
        expect(!accepts(compile("float4 main():SV_Target{return 1;}","ps_5_0")),
               "Authorized a replacement diffuse shader for transparency");
    }
    // A ring on the ground ignores the depth test and reads the scene depth.
    // Clears stand in for the draws, only the bound state is inspected.
    void groundMark(DrawBatch& batch,ID3D11VertexShader* fullScreen) {
        auto v=compile("cbuffer View:register(b0){row_major float4x4 projection;};"
            "float4 main(float3 p:POSITION):SV_Position {return mul(float4(p,1),projection);}","vs_5_0");
        auto p=compile(R"(Texture2D<float> depth:register(t12);SamplerState s:register(s12);
            float4 main(float4 p:SV_Position):SV_Target {
                float z=depth.Sample(s,p.xy/64);clip(.5-z);return float4(1,0,1,z);})","ps_5_0");
        ComPtr<ID3D11VertexShader> volume;
        ComPtr<ID3D11PixelShader> ring;
        check(dev->CreateVertexShader(v.data(),v.size(),nullptr,&volume),"mark VS");
        check(dev->CreatePixelShader(p.data(),p.size(),nullptr,&ring),"mark PS");
        batch.program(volume.Get(),v.data(),v.size());
        batch.pixel(ring.Get(),p.data(),p.size());
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=width;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;d.Format=DXGI_FORMAT_R32_FLOAT;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> scene;
        ComPtr<ID3D11ShaderResourceView> sceneDepth;
        check(dev->CreateTexture2D(&d,nullptr,&scene),"scene depth");
        check(dev->CreateShaderResourceView(scene.Get(),nullptr,&sceneDepth),"scene depth view");
        good_render::Camera camera{};
        camera.front[2]=camera.up[1]=1;camera.fov=camera.aspect=1;
        good_render::Moment m{};
        m.context=ctx.Get();m.camera=&camera;m.linear_depth=sceneDepth.Get();
        m.width=m.height=width;m.z_far=100;m.moment=good_render::MOMENT_AFTER_OPAQUE;
        batch.opaque(m);
        D3D11_DEPTH_STENCIL_DESC off{},test{};
        test.DepthEnable=TRUE;test.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        ComPtr<ID3D11DepthStencilState> noTest,tested;
        check(dev->CreateDepthStencilState(&off,&noTest),"no depth test");
        check(dev->CreateDepthStencilState(&test,&tested),"depth test");
        ctx->PSSetShader(ring.Get(),nullptr,0);
        ctx->OMSetDepthStencilState(noTest.Get(),0);
        ctx->VSSetShader(volume.Get(),nullptr,0);
        batch.observeMarks(ctx.Get(),width,width,36,false);
        expect(!batch.marks().draws && batch.marks().refused[GroundMarks::DepthInput]==1,"Mark without scene depth accepted");
        ctx->PSSetShaderResources(12,1,sceneDepth.GetAddressOf());
        ctx->VSSetShader(fullScreen,nullptr,0);
        batch.observeMarks(ctx.Get(),width,width,6,false);
        expect(!batch.marks().draws && batch.marks().refused[GroundMarks::Vertex]==1,"A screen pass became a ground mark");
        ctx->VSSetShader(volume.Get(),nullptr,0);
        const float purple[]{1,0,1,1},particle[]{0,1,0,1};
        for(int i=0;i<2;++i) {
            batch.observeMarks(ctx.Get(),width,width,36,false);
            ctx->ClearRenderTargetView(target.Get(),purple);
        }
        ctx->OMSetDepthStencilState(tested.Get(),0);
        batch.observeMarks(ctx.Get(),width,width,36,false);
        ctx->ClearRenderTargetView(target.Get(),particle);
        const auto& marks=batch.marks();
        expect(marks.draws==2 && marks.count==1,"Two consecutive marks did not form one run");
        expect(marks.copies==2,"A run of marks copied the picture more than twice");
        {
            // A see-through draw that shows only BEHIND the scenery, or is not
            // made of whole triangles, is no candidate for the eyes. Each is
            // counted by its reason; solid scenery is not counted at all.
            const auto& turned=batch.surfaceRefusals();
            auto behind=test;
            behind.DepthFunc=D3D11_COMPARISON_GREATER_EQUAL;
            auto writes=test;
            writes.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
            ComPtr<ID3D11DepthStencilState> hidden,solid;
            check(dev->CreateDepthStencilState(&behind,&hidden),"behind test");
            check(dev->CreateDepthStencilState(&writes,&solid),"solid test");
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->OMSetDepthStencilState(solid.Get(),0);
            batch.captureSurface(ctx.Get(),width,width,36,0,0,0,0);
            batch.captureSurface(ctx.Get(),width,width,35,0,0,0,0);
            const bool none=!turned[SurfaceRefusal::Comparison] && !turned[SurfaceRefusal::Shape];
            ctx->OMSetDepthStencilState(hidden.Get(),0);
            batch.captureSurface(ctx.Get(),width,width,36,0,0,0,0);
            ctx->OMSetDepthStencilState(tested.Get(),0);
            batch.captureSurface(ctx.Get(),width,width,35,0,0,0,0);
            std::printf("Turned away: comparison %u, shape %u.\n",turned[SurfaceRefusal::Comparison],turned[SurfaceRefusal::Shape]);
            if(single) expect(none && turned[SurfaceRefusal::Comparison]==1 && turned[SurfaceRefusal::Shape]==1,
                              "A see-through draw turned away from the eyes was not counted by its reason");
            ctx->OMSetDepthStencilState(tested.Get(),0);
        }
        {
            // A sheet laid on the ground is pushed towards the eye. No mark.
            D3D11_RASTERIZER_DESC lifted{};
            lifted.FillMode=D3D11_FILL_SOLID;lifted.CullMode=D3D11_CULL_NONE;lifted.DepthClipEnable=TRUE;lifted.DepthBias=-4;
            ComPtr<ID3D11RasterizerState> sheet,before;
            check(dev->CreateRasterizerState(&lifted,&sheet),"biased raster");
            ctx->RSGetState(&before);
            ctx->RSSetState(sheet.Get());
            batch.observeMarks(ctx.Get(),width,width,21,false);
            expect(marks.draws==2 && marks.count==1,"A biased sheet became a mark or cut the run twice");
            // What the check costs on every draw of the game's scene: one
            // question about the depth state, for solid and see-through alike.
            auto solid=test;
            solid.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
            ComPtr<ID3D11DepthStencilState> writing;
            check(dev->CreateDepthStencilState(&solid,&writing),"depth write");
            constexpr int rounds=200000;
            double cost[2]{};
            for(int kind=0;kind<2;++kind) {
                ctx->OMSetDepthStencilState(kind?tested.Get():writing.Get(),0);
                LARGE_INTEGER a,b,f;
                QueryPerformanceFrequency(&f);QueryPerformanceCounter(&a);
                for(int i=0;i<rounds;++i) batch.observeMarks(ctx.Get(),width,width,36,false);
                QueryPerformanceCounter(&b);
                cost[kind]=1e9*double(b.QuadPart-a.QuadPart)/double(f.QuadPart)/rounds;
            }
            std::printf("Ground mark check for one draw: %.0f ns where it writes depth, %.0f ns where it is see-through.\n",cost[0],cost[1]);
            ctx->RSSetState(before.Get());
        }
        Sample pair;
        expect(marks.runs[0].read(dev.Get(),ctx.Get(),pair),"Mark colours were not published");
        ComPtr<ID3D11Resource> a,b;
        pair.opaqueColor->GetResource(&a);pair.surfaceColor->GetResource(&b);
        expect(centre(a.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==0xff0000ff &&
               centre(b.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==0xffff00ff,"A run of marks holds the wrong colours");
        {
            // A run that is cut off: the game goes back to solid scenery while
            // a mark is open. The half-written pair must not reach the eyes,
            // and the next run publishes as usual with two copies.
            ctx->OMSetDepthStencilState(noTest.Get(),0);
            batch.observeMarks(ctx.Get(),width,width,36,false);
            expect(marks.copies==3 && marks.count==1,"A second run did not open");
            for(int i=0;i<64;++i) batch.observeOpaque(target.Get());
            expect(!marks.count && !marks.copies && !marks.draws,"A run cut off by solid scenery was kept");
            Sample lost;
            expect(!marks.runs[0].read(dev.Get(),ctx.Get(),lost),"A cut-off run left a pair for the eyes");
            const float ground[]{0,0,1,1};
            ctx->ClearRenderTargetView(target.Get(),ground);
            ctx->OMSetDepthStencilState(tested.Get(),0);
            // The rig's census, switched to 0 for this pass: one line per draw.
            expect(LiveSwitch::set("effect-census",false),"The effect census has no switch");
            batch.observeBlend(ctx.Get(),width,width);
            ctx->OMSetDepthStencilState(noTest.Get(),0);
            batch.observeMarks(ctx.Get(),width,width,36,false);
            ctx->ClearRenderTargetView(target.Get(),purple);
            ctx->OMSetDepthStencilState(tested.Get(),0);
            batch.observeMarks(ctx.Get(),width,width,36,false);
            expect(marks.draws==1 && marks.count==1 && marks.copies==2,"The run after a cut-off one was not published with two copies");
            {
                auto& census=batch.census();
                const auto& rows=census.rows();
                expect(census.active() && rows.size()==2,"The census did not note each draw of the see-through pass once");
                expect(rows[0].mark && !rows[0].depthOn && rows[0].n==36 && rows[0].sceneTarget && !rows[0].staged &&
                       !rows[1].mark && rows[1].depthOn && !rows[1].depthWrite && rows[1].depthFunc==D3D11_COMPARISON_LESS_EQUAL,
                       "The census holds another state than the game bound for a mark and a sheet");
                char folder[MAX_PATH]{};
                GetTempPathA(MAX_PATH,folder);
                const auto path=std::string(folder)+"gw2vr-census-test-"+std::to_string(GetCurrentProcessId())+".txt";
                DeleteFileA(path.c_str());
                expect(census.write(path) && !census.active(),"The census was not written");
                std::string text;
                FILE* file=nullptr;
                if(!fopen_s(&file,path.c_str(),"rb") && file) {
                    char part[4096];
                    for(size_t got;(got=std::fread(part,1,sizeof part,file))>0;) text.append(part,got);
                    std::fclose(file);
                }
                DeleteFileA(path.c_str());
                expect(text.find(": 2 draws after the solid picture")!=std::string::npos &&
                       text.find("0 n=36 direct=0")!=std::string::npos && text.find("| mark=1 taken=0")!=std::string::npos &&
                       text.find(" z=1/0/4 ")!=std::string::npos && text.find("| mark=0 taken=0")!=std::string::npos,
                       "The written census does not hold the mark and the sheet");
                LiveSwitch::set("effect-census",true);
            }
            Sample next;
            expect(marks.runs[0].read(dev.Get(),ctx.Get(),next),"The run after a cut-off one cannot be read");
            ComPtr<ID3D11Resource> first,second;
            next.opaqueColor->GetResource(&first);next.surfaceColor->GetResource(&second);
            expect(centre(first.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==0xff0000ff &&
                   centre(second.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==0xffff00ff,"The run after a cut-off one holds the wrong colours");
        }
        {
            // The bold rim of a combo field has a depth test and writes depth,
            // yet it reads the scene depth and paints on the ground it finds.
            // At rest it is left alone, as always. With the rig's switch at 0
            // it is a mark: a run of its own with the colour before and after.
            auto rim=test;
            rim.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
            ComPtr<ID3D11DepthStencilState> writing;
            check(dev->CreateDepthStencilState(&rim,&writing),"rim state");
            struct {unsigned draws,count,copies;} before{marks.draws,marks.count,marks.copies};
            ComPtr<ID3D11BlendState> blended;
            FLOAT factor[4]{};
            UINT sampleMask{};
            ctx->OMGetBlendState(&blended,factor,&sampleMask);
            expect(blended && before.count==1,"The mark test lost its blend or its one run");
            ctx->OMSetDepthStencilState(writing.Get(),0);
            batch.observeMarks(ctx.Get(),width,width,36,false);
            expect(marks.draws==before.draws && marks.count==before.count && marks.copies==before.copies && !batch.writingMark(),
                   "At rest a sheet that writes depth became a ground mark");
            expect(LiveSwitch::set("leave-writing-marks",false),"Marks that write depth have no switch");
            const float ground[]{0,1,1,1},magenta[]{1,0,.5f,1};
            ctx->ClearRenderTargetView(target.Get(),ground);
            batch.observeMarks(ctx.Get(),width,width,36,false);
            const bool taken=marks.draws==before.draws+1 && marks.count==before.count && marks.copies==before.copies+1 &&
                             batch.writingMark();
            ctx->ClearRenderTargetView(target.Get(),magenta);
            // Solid scenery that blends nothing stays out with the switch at 0 too.
            ctx->OMSetBlendState(nullptr,nullptr,~0u);
            batch.observeMarks(ctx.Get(),width,width,36,false);
            const bool solidOut=marks.draws==before.draws+1 && marks.count==before.count+1 && marks.copies==before.copies+2 &&
                                !batch.writingMark();
            LiveSwitch::set("leave-writing-marks",true);
            ctx->OMSetBlendState(blended.Get(),factor,sampleMask);
            ctx->OMSetDepthStencilState(tested.Get(),0);
            expect(taken,"With the rig's switch a blended sheet that writes depth and reads the scene depth is no mark");
            expect(solidOut,"Solid scenery became a ground mark, or the rim's run took more than two copies");
            Sample rimPair;
            expect(marks.count==2 && marks.runs[1].read(dev.Get(),ctx.Get(),rimPair),"The rim's run was not published");
            ComPtr<ID3D11Resource> under,over;
            rimPair.opaqueColor->GetResource(&under);rimPair.surfaceColor->GetResource(&over);
            const auto a=centre(under.Get(),DXGI_FORMAT_B8G8R8A8_UNORM),b=centre(over.Get(),DXGI_FORMAT_B8G8R8A8_UNORM);
            std::printf("Mark that writes depth: ground %08x, with the rim %08x.\n",a,b);
            expect(a==0xff00ffff && b==0xffff0080,"The rim's run holds the wrong colours");
        }
        {
            // The eye side's private copies of a mark's two pictures are made
            // once and written again for each later scene, unless a scene
            // still shows them: then that scene keeps its own.
            D3D11_TEXTURE2D_DESC d{};
            d.Width=d.Height=width;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_RENDER_TARGET;
            ComPtr<ID3D11Texture2D> picture[2];
            ComPtr<ID3D11RenderTargetView> paint[2];
            for(int i=0;i<2;++i) {
                check(dev->CreateTexture2D(&d,nullptr,&picture[i]),"mark picture");
                check(dev->CreateRenderTargetView(picture[i].Get(),nullptr,&paint[i]),"mark picture view");
            }
            const float colour[3][4]{{1,0,0,1},{0,1,0,1},{0,0,1,1}};
            const UINT value[3]{0xffff0000,0xff00ff00,0xff0000ff};
            FrameInfo info{};info.width=info.height=width;info.lens={1,1};info.zFar=100;
            FramePublisher publisher;
            MatchedFrame::Imports cache;
            cache.reuse(true);
            Sample held;
            for(int scene=0;scene<6;++scene) {
                ctx->ClearRenderTargetView(paint[0].Get(),colour[scene%3]);
                ctx->ClearRenderTargetView(paint[1].Get(),colour[(scene+1)%3]);
                MatchedFrame frame;
                Sample mark;
                expect(publisher.capture(ctx.Get(),picture[0].Get(),picture[1].Get(),info,frame,true) &&
                       frame.read(dev.Get(),ctx.Get(),mark,&cache),"A pair of mark pictures was not handed over");
                ComPtr<ID3D11Resource> first,second;
                mark.opaqueColor->GetResource(&first);mark.surfaceColor->GetResource(&second);
                expect(centre(first.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==value[scene%3] &&
                       centre(second.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==value[(scene+1)%3],
                       "A mark picture written again holds another scene's colours");
                // Scenes 0 to 3 share one pair. Scene 3 is kept by a reader, so
                // scene 4 gets its own, and scene 5 writes into that again.
                const unsigned made=scene<4?1u:2u;
                expect(cache.color.made==made && cache.depth.made==made,"Mark pictures were made anew although the last were free, or shared although held");
                if(scene==3) held=mark;
            }
            ComPtr<ID3D11Resource> first,second;
            held.opaqueColor->GetResource(&first);held.surfaceColor->GetResource(&second);
            expect(centre(first.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==value[0] &&
                   centre(second.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==value[1],"A scene's mark pictures were overwritten while it still showed them");
            cache.reuse(false);
            expect(!cache.color.keeps() && !cache.depth.keeps(),"A run that ended kept its pictures");
            std::printf("Mark pictures on the eye side: %u made for 6 scenes (was 6), one of them because a scene still held the last.\n",cache.color.made);
            if(single) {
                // The price of making them anew, at the monitor's size, old and
                // new by turns in the same minute. Processor time of the calls
                // with the driver's queue flushed, not the card's time.
                d.Width=2560;d.Height=1440;
                ComPtr<ID3D11Texture2D> large[2];
                check(dev->CreateTexture2D(&d,nullptr,&large[0]),"large mark picture");
                check(dev->CreateTexture2D(&d,nullptr,&large[1]),"large mark picture");
                info.width=d.Width;info.height=d.Height;
                FramePublisher big;
                MatchedFrame::Imports lane[2];
                lane[1].reuse(true);
                std::vector<double> cost[2];
                LARGE_INTEGER f;
                QueryPerformanceFrequency(&f);
                for(int round=0;round<4;++round) for(int kind=0;kind<2;++kind) {
                    double sum=0;
                    constexpr int reads=30;
                    for(int i=0;i<reads;++i) {
                        MatchedFrame frame;
                        expect(big.capture(ctx.Get(),large[0].Get(),large[1].Get(),info,frame,true),"large pair");
                        ctx->Flush();
                        LARGE_INTEGER a,b;
                        QueryPerformanceCounter(&a);
                        {
                            Sample mark;
                            expect(frame.read(dev.Get(),ctx.Get(),mark,&lane[kind]),"large pair read");
                        }
                        ctx->Flush();
                        QueryPerformanceCounter(&b);
                        sum+=1e6*double(b.QuadPart-a.QuadPart)/double(f.QuadPart);
                    }
                    cost[kind].push_back(sum/reads);
                }
                for(auto& c:cost) std::sort(c.begin(),c.end());
                std::printf("Reading a pair of 2560 x 1440 mark pictures, microseconds per scene over 4 turns each: made anew least %.0f median %.0f, written again least %.0f median %.0f.\n",
                            cost[0][0],.5*(cost[0][1]+cost[0][2]),cost[1][0],.5*(cost[1][1]+cost[1][2]));
            }
        }
        ID3D11ShaderResourceView* none=nullptr;
        ctx->PSSetShaderResources(12,1,&none);
        std::puts("PASS: ground marks isolated between particles, screen passes refused, a cut-off run dropped.");
    }
    void privateLayer() {
        auto v=compile(R"(float4 main(uint id:SV_VertexID):SV_Position {
            return float4(id==1?3:-1,id==2?-3:1,.8,1);
        })","vs_5_0");
        auto p=compile("float4 main():SV_Target {return float4(1,0,0,.5);}","ps_5_0");
        ComPtr<ID3D11VertexShader> vertex;
        ComPtr<ID3D11PixelShader> pixel;
        check(dev->CreateVertexShader(v.data(),v.size(),nullptr,&vertex),"private VS");
        check(dev->CreatePixelShader(p.data(),p.size(),nullptr,&pixel),"private PS");
        ctx->VSSetShader(vertex.Get(),nullptr,0);
        ctx->PSSetShader(pixel.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_VIEWPORT vp{0,0,float(width),float(width),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,target.GetAddressOf(),depth.Get());
        const float clear[]{0,0,1,1};
        ctx->ClearRenderTargetView(target.Get(),clear);
        ctx->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        D3D11_BLEND_DESC b{};
        auto& t=b.RenderTarget[0];
        t.BlendEnable=TRUE;t.SrcBlend=D3D11_BLEND_SRC_ALPHA;t.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        t.BlendOp=t.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        t.SrcBlendAlpha=D3D11_BLEND_ONE;t.DestBlendAlpha=D3D11_BLEND_ZERO;t.RenderTargetWriteMask=7;
        ComPtr<ID3D11BlendState> blend;
        check(dev->CreateBlendState(&b,&blend),"private blend");
        ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
        EffectLayer layer;
        if(single) {
            ComPtr<ID3D11DeviceContext> unavailable;
            const auto hr=dev->CreateDeferredContext(0,&unavailable);
            std::printf("Single-threaded deferred context HRESULT %08lX\n",static_cast<unsigned long>(hr));
            expect(FAILED(hr),"Fixture unexpectedly supports deferred commands");
        }
        expect(layer.prepare(ctx.Get(),width,width) && layer.single==single,"Private target preparation failed");
        expect(layer.begin(ctx.Get(),width,width),"Effect setup");
        expect(!EffectLayer::readyForScene(1,0) && !EffectLayer::readyForScene(62,31) &&
               EffectLayer::readyForScene(63,31),"Effects entered scene before opaque geometry");
        EffectLayer::Background boundary;
        boundary.begin(1);
        for(int i=0;i<64;++i) expect(!boundary.resumed(2),"Unrelated target changed scene colour");
        for(int k=0;k<4;++k) {
            for(int i=0;i<20;++i) expect(!boundary.resumed(1),"Interleaved draws split transparent pass");
            boundary.blended();
        }
        unsigned invalidations=0;
        for(int i=0;i<510;++i) invalidations+=boundary.resumed(1);
        expect(invalidations==1,"Opaque pass after early blend retained stale background");
        unsigned calls=0;
        auto submit=[&](ID3D11DeviceContext* dst) {
            ++calls;
            ComPtr<ID3D11RenderTargetView> bound;
            ctx->OMGetRenderTargets(1,&bound,nullptr);
            if(single) {
                expect(dst==ctx.Get() && bound && bound!=target,"Missing private immediate target");
            } else {
                expect(dst!=ctx.Get() && dst->GetType()==D3D11_DEVICE_CONTEXT_DEFERRED &&
                       bound==target,"Game target changed during deferred copy");
            }
            dst->Draw(3,0);
        };
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        expect(!layer.copy(ctx.Get(),3,submit) && !calls,"Opaque scene draw taken by effect layer");
        ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
        expect(!layer.copy(ctx.Get(),3,submit) && !calls,"Depth-writing draw taken by effect layer");
        D3D11_DEPTH_STENCIL_DESC read{};
        read.DepthEnable=TRUE;read.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        read.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        ComPtr<ID3D11DepthStencilState> readOnly;
        check(dev->CreateDepthStencilState(&read,&readOnly),"read only depth");
        ctx->OMSetDepthStencilState(readOnly.Get(),0);
        if(single) {
            // Reproduce a late refresh aimed at the sky. No opaque mesh
            // has to survive CPU fitting to know what GW2 drew into RT0.
            DrawBatch sky;
            captureOverlays=true;
            expect(sky.arm(dev.Get()),"Sparse capture setup");
            captureOverlays=false;
            sky.allowEffects(true);
            auto observe=[&] { sky.observeBlend(ctx.Get(),width,width); };
            observe();
            expect(!sky.effects().eligible,"Unwitnessed scene target");
            sky.overlays().observe(target.Get(),depth.Get());
            ctx->OMSetDepthStencilState(nullptr,0);
            observe();
            expect(!sky.effects().eligible,"Depth-writing blend entered sky pass");
            ctx->OMSetDepthStencilState(readOnly.Get(),0);
            auto partialViewport=vp;
            partialViewport.Height/=2;
            ctx->RSSetViewports(1,&partialViewport);
            observe();
            expect(!sky.effects().eligible,"Partial viewport entered sky pass");
            ctx->RSSetViewports(1,&vp);
            observe();
            observe();
            expect(sky.effects().eligible==1,"First sparse blend was missed or its background overwritten");
            expect(centre(output.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==0xff0000ff,
                   "Measuring the sparse background modified the game target");
            groundMark(sky,vertex.Get());
            ctx->VSSetShader(vertex.Get(),nullptr,0);ctx->PSSetShader(pixel.Get(),nullptr,0);
            ctx->ClearRenderTargetView(target.Get(),clear);
            ctx->OMSetDepthStencilState(readOnly.Get(),0);
        }
        expect(layer.copy(ctx.Get(),3,submit) && calls==1,"Non-indexed effect rejected");
        ComPtr<ID3D11RenderTargetView> out;ComPtr<ID3D11DepthStencilView> z;
        ComPtr<ID3D11BlendState> saved;
        ctx->OMGetRenderTargets(1,&out,&z);ctx->OMGetBlendState(&saved,nullptr,nullptr);
        expect(out==target && z==depth && saved==blend,"Game output bindings changed");
        expect(centre(output.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==0xff0000ff,"Effect wrote to game image");
        FrameInfo f{};f.width=f.height=width;f.lens={1,1};f.zFar=100;
        MatchedFrame exported;Sample sample;
        expect(layer.publish(ctx.Get(),f,exported) && exported.read(dev.Get(),ctx.Get(),sample),"Effect export");
        ComPtr<ID3D11Resource> color,depthData;
        sample.world->GetResource(&color);sample.depth->GetResource(&depthData);
        auto rgba=centre(color.Get(),DXGI_FORMAT_B8G8R8A8_UNORM);
        auto bits=centre(depthData.Get(),DXGI_FORMAT_R32_FLOAT);
        float d;std::memcpy(&d,&bits,4);
        expect(std::abs(d-.8f)<.00001f && (rgba>>24)==128 && (rgba>>16&255)==128,"Missing alpha or wrong layer depth");
        if(single) {
            // Reuse the prebound target through repeated state swaps and
            // ensure that partial submission cannot leak private bindings.
            for(unsigned i=0;i<64;++i) {
                expect(layer.begin(ctx.Get(),width,width) && layer.copy(ctx.Get(),3,submit),"Lost isolated target");
                ComPtr<ID3D11DepthStencilState> restored;
                ComPtr<ID3D11VertexShader> checkVs;ComPtr<ID3D11PixelShader> checkPs;
                ctx->OMGetDepthStencilState(&restored,nullptr);
                ctx->OMGetRenderTargets(1,&out,&z);ctx->OMGetBlendState(&saved,nullptr,nullptr);
                ctx->VSGetShader(&checkVs,nullptr,nullptr);ctx->PSGetShader(&checkPs,nullptr,nullptr);
                expect(out==target && z==depth && saved==blend && restored==readOnly &&
                       checkVs==vertex && checkPs==pixel,"Game bindings changed across swaps");
            }
            expect(centre(output.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==0xff0000ff,"Game color changed after swaps");
            try {layer.copy(ctx.Get(),3,[](ID3D11DeviceContext*){throw 7;});} catch(int) {}
            ctx->OMGetRenderTargets(1,&out,&z);
            expect(out==target && z==depth,"Private targets leaked after interrupted draw");
        }
        ctx->ClearState();
    }
    void reflectedGeometry() {
        auto wall=panel(6,0xffff0000,OverlayBlend::None);
        auto pane=panel(4,0x800000ff,OverlayBlend::Alpha);
        wall.material->program=std::make_shared<PixelProgram>(*ps);
        wall.material->program->fixedCoverage=true;
        auto cutout=panel(5,0x0000ffff,OverlayBlend::None);
        cutout.material->program=std::make_shared<PixelProgram>(*ps);
        cutout.material->program->code=compile(R"(
            Texture2D<float4> colour:register(t0);
            SamplerState surface:register(s0);
            float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                float4 c=colour.Sample(surface,uv);
                clip(c.a-.5);
                return c;
            })","ps_5_0");
        SurfaceMesh mesh;
        mesh.parts={{0,source},{1,source},{2,source}};
        NativeStereo scene;
        scene.init(dev.Get(),{wall,cutout,pane},mesh);
        good_render::Camera camera{};
        camera.front[2]=camera.up[1]=1;
        {
            // The desired camera lies ten metres beyond the player.
            // Neither the pane at four nor the cutout at five is solid.
            camera.fov=1.1f;camera.aspect=1.6f;
            WalkAvatar avatar{{0,-1.65f,0},true};
            WalkAnchor rig;
            auto seat=rig.measure(camera,avatar,10,1.65f,3.14159265f);
            BoomProbe probe;
            scene.draw(ctx.Get(),target.Get(),width,width,{});
            const auto* original=scene.depthView();
            const auto calls=scene.submission().draws;
            probe.update(dev.Get(),ctx.Get(),scene,camera,seat,false,1000,1);
            expect(std::abs(seat.pos[2]-10)<.001f,"Probe waited for a GPU read");
            // Drain the software command stream with the fixture's own
            // readback, independently of the production polling path.
            centre(output.Get(),DXGI_FORMAT_B8G8R8A8_UNORM);
            probe.update(dev.Get(),ctx.Get(),scene,camera,seat,false,1030,1);
            expect(std::abs(seat.pos[2]-(6-BoomRay::clearance))<.002f,
                   "Opaque wall did not constrain the camera at its inner face");
            expect(scene.depthView()==original && scene.submission().draws==calls,
                   "Collision check touched eye state or draw statistics");
            probe.reset();
            seat=rig.measure(camera,avatar,10,1.65f,3.14159265f);
            probe.update(dev.Get(),ctx.Get(),scene,camera,seat,false,1040,1);
            expect(std::abs(seat.pos[2]-10)<.001f,"Prior map limited a new seat");
        }
        // A submerged lower edge must be clipped. The glass pane in
        // front must never replace the reflection distance of the wall.
        for(float height:{.5f,1.25f}) {
            camera.position[1]=height;
            const auto plane=ReflectionPlane::water(camera,source.lens);
            scene.draw(ctx.Get(),target.Get(),width,width,{},false,true,true,true,
                       nullptr,false,nullptr,nullptr,nullptr,&plane);
            expect(scene.submission().draws==2 && scene.submission().textureSlots==16,
                   "reflection pass did not separate opaque, cutout and transparent draws");
            ComPtr<ID3D11Resource> z;
            scene.depthView()->GetResource(&z);
            for(UINT row=24;row<width/2+3;row+=2) {
                const auto bits=centre(z.Get(),DXGI_FORMAT_R32_TYPELESS,row);
                float d;
                std::memcpy(&d,&bits,sizeof(d));
                const float slope=2*(row+.5f)/width-1;
                const float y=-6*slope-2*height;
                if(y < -height || std::abs(y)>1) {
                    expect(!bits,"submerged or off-wall mesh entered reflection");
                } else {
                    const float metres=height/((d-1)/plane.scale-slope);
                    // D3D rounds the endpoints of the clipped wall to a
                    // 1/256-pixel grid. Test in screen space to account for
                    // depth conditioning when the camera is close to water.
                    const float pixels=width*.5f*height*std::abs(1/metres-1/6.f);
                    if(!(d>0 && pixels<=1.f/256+.0002f))
                        std::fprintf(stderr,"height %.3f row %u slope %.4f raw %.7f measured %.5f\n",height,row,slope,d,metres);
                    expect(d>0 && pixels<=1.f/256+.0002f,"reflected mesh metric depth");
                }
            }
        }
        scene.draw(ctx.Get(),target.Get(),width,width,{});
        expect(centre(output.Get(),DXGI_FORMAT_B8G8R8A8_UNORM)==0xff0000ff,"mirror changed the next eye");
    }
    void replay() {
        auto base=panel(2,0xffff0000,OverlayBlend::None);
        auto front=panel(1,0x800000ff,OverlayBlend::Alpha);
        auto behind=panel(3,0xff00ff00,OverlayBlend::Add);
        front.camera=std::make_shared<Calibration>();
        front.camera->lens=source.lens;front.camera->width=front.camera->height=width;
        front.camera->zFar=100;front.camera->depth.assign(width*width,.01f);
        SurfaceMesh mesh;
        const auto report=replaySnapshots({front},&mesh);
        expect(report.find("depth-estimated 0")!=std::string::npos && mesh.parts.empty(),
               "Read-only overlay voted for the world projection");
        mesh.parts={{0,source},{1,source},{2,source}};
        NativeStereo scene;
        scene.init(dev.Get(),{base,front,behind},mesh);
        expect(scene.count()==3 && scene.overlayDraws()==2,"Overlay preparation failed");
        for(float offset:{-.032f,.032f}) for(bool reuse:{true,false}) {
          UINT depthBits{};
          for(bool show:{false,true,false}) {
            Eye eye;eye.position[0]=offset;
            scene.draw(ctx.Get(),target.Get(),width,width,eye,false,reuse,show && !reuse);
            if(show && reuse) {
                scene.draw(ctx.Get(),target.Get(),width,width,eye,false,true,true,false,nullptr,true);
                expect(scene.submission().draws==3,"Late pass redrew opaque surfaces");
            }
            const auto color=centre(output.Get(),DXGI_FORMAT_B8G8R8A8_UNORM);
            expect(scene.submission().supplemental==(show?2u:0u),"Overlay control was ignored");
            if(show) {
                const UINT r=(color>>16)&255,g=(color>>8)&255,b=color&255;
                expect(r>=127 && r<=129 && !g && b>=126 && b<=128 && (color>>24)==255,
                       "Incorrect alpha, destination or occlusion");
            } else expect(color==0xff0000ff,"Opaque control changed");
            ComPtr<ID3D11Resource> z;
            scene.depthView()->GetResource(&z);
            const auto sample=centre(z.Get(),DXGI_FORMAT_R32_TYPELESS);
            if(!depthBits) depthBits=sample;
            if(!sample || sample!=depthBits) std::fprintf(stderr,"depth %x expected %x eye %.3f\n",sample,depthBits,offset);
            expect(sample && sample==depthBits,"Overlay changed eye depth");
          }
        }
        // A ring laid flat on the ground (Chaos Storm) as a see-through sheet in
        // the plane of solid paving, tested against the depth and writing
        // none. The eyes draw both again from other places. A sheet drawn
        // with the ground's own corners, or lifted off it, must fare there
        // as it does in the game.
        for(bool whole:{false,true}) for(bool strict:{false,true}) {
            auto ground=sheet(-1,-2,2,1.5f,8,0xffff0000,OverlayBlend::None);
            auto lying=sheet(-1,-.5f,.5f,2.5f,4,0x800000ff,OverlayBlend::Alpha);
            auto lifted=sheet(-.999f,-.5f,.5f,2.5f,4,0x800000ff,OverlayBlend::Alpha);
            if(whole) {
                lying=sheet(-1,-2,2,1.5f,8,0x800000ff,OverlayBlend::Alpha);
                lifted=sheet(-.999f,-2,2,1.5f,8,0x800000ff,OverlayBlend::Alpha);
            }
            lying.strictDepth=lifted.strictDepth=strict;
            const unsigned game[2]{gameShows(ground,lying,strict),gameShows(ground,lifted,strict)};
            mesh.parts={{0,source},{1,source}};
            unsigned shown[2]{},least=~0u;
            for(int which:{0,1}) {
                NativeStereo floor;
                floor.init(dev.Get(),{ground,which?lifted:lying},mesh);
                expect(floor.count()==2 && floor.overlayDraws()==1,"A sheet on the ground was not prepared");
                for(float offset:{0.f,-.032f,.032f,.2f}) for(float height:{0.f,.3f}) {
                    Eye eye;eye.position[0]=offset;eye.position[1]=height;
                    floor.draw(ctx.Get(),target.Get(),width,width,eye,false,false,true);
                    const auto n=tinted(output.Get());
                    shown[which]+=n;
                    if(!which) least=std::min(least,n);
                }
            }
            std::printf("Sheet on the ground%s, source test %s: %u pixels lying in the plane, %u lifted 1 mm, least in one view %u. The game's device from its own camera: %u and %u.\n",
                        whole?" with the ground's own corners":"",strict?"LESS":"LESS_EQUAL",shown[0],shown[1],least,game[0],game[1]);
            // With other corners the game's own device loses the lying sheet too
            // (depth fight), so no game art is made that way: reported only.
            expect(shown[1]>=(whole?30000u:1600u) && game[1]>=(whole?3000u:200u),"A sheet lifted off the ground was lost");
            if(whole) expect(strict ? !shown[0] && !game[0] : shown[0]*1000>=shown[1]*995 && game[0]==game[1],
                             "A sheet with the ground's own corners fared differently in the eyes than in the game");
        }
        auto shine=panel(1,0xff000080,OverlayBlend::Captured);
        auto tint=panel(1,0xff808080,OverlayBlend::Captured);
        shine.surfaceOnly=tint.surfaceOnly=true;
        shine.factors={D3D11_BLEND_ONE,D3D11_BLEND_INV_SRC_COLOR};
        tint.factors={D3D11_BLEND_DEST_COLOR,D3D11_BLEND_ZERO};
        auto invalid=tint;
        invalid.factors.dst=D3D11_BLEND_SRC1_COLOR;
        std::vector<Snapshot> packet{shine,tint,invalid};
        mesh.parts={{0,source}};
        scene.init(dev.Get(),{base},mesh,{},true,&packet,source);
        expect(scene.surfaceMask()==std::vector<uint8_t>{1,1,0},"Unsafe blend entered surface replay");
        scene.enableSurfaces(true);
        for(bool reuse:{false,true}) {
            Eye eye;
            scene.draw(ctx.Get(),target.Get(),width,width,eye);
            scene.draw(ctx.Get(),target.Get(),width,width,eye,false,reuse,true,false,nullptr,true);
            const auto value=centre(output.Get(),DXGI_FORMAT_B8G8R8A8_UNORM);
            expect(value==0xff400080,"Original screen and multiply factors lost or reordered");
        }
    }
};
}
int main(int argc,char**) try {
    Fixture f(argc>1,argc>2);
    f.gate();
    f.privateLayer();
    f.reflectedGeometry();
    if(argc==1) f.replay();
    std::puts("PASS: opt-in read-only draw gating, calibration exclusion, alpha, occlusion, stereo depth and toggles.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Overlay fixture failed. %s\n",e.what());
    return 1;
}
